#include "render/solid_pass.h"

#include <algorithm>
#include <cmath>

#include "kPsAo.h"
#include "kPsAoBlur.h"
#include "kPsGlass.h"
#include "kPsPrepass.h"
#include "kPsResolve.h"
#include "kPsSolid.h"
#include "kVsShadow.h"
#include "kVsSolid.h"

using Microsoft::WRL::ComPtr;

namespace cx::wet {
namespace {

using matter::Axes;
using matter::cross;
using matter::dot;

// Slots: 5 solids, 6 shadow, 7 occlusion, 8 behind, 9 data, 10 and 11 baked.
constexpr UINT kSolidSlot = 5, kDataSlot = 9, kBakedSlot = 10, kSlots = 12;

struct F4 {
    float x = 0, y = 0, z = 0, w = 0;
};

// Has to match matter.hlsli.
struct SolidConstants {
    F4    sunDir;
    Col   sunColor, sky, ground;
    F4    shadowX, shadowY, shadowZ;
    F4    boxDir[4];
    Col   boxColor[4];
    Col   fog;
    F4    fogAt;
    float unit, lift, taps, unused;
    float studio[16];
};
static_assert(sizeof(SolidConstants) == 16 * (4 + 3 + 8 + 2 + 1 + 4));

// The shapes that solids are instances of. See place() in solid.hlsl.
void makeBox(Form& f, int segs)
{
    std::vector<std::pair<float, float>> at;   // direction, sign
    const auto                           angle = [&](int i) {
        return std::tan(kPi / 4 * static_cast<float>(i) / static_cast<float>(segs));
    };
    for (int i = segs; i >= 0; --i)
        at.push_back({-angle(i), -1.f});
    for (int i = 0; i <= segs; ++i)
        at.push_back({angle(i), 1.f});
    for (int face = 0; face < 6; ++face) {
        const float side = face % 2 ? 1.f : -1.f;
        const int   axis = face / 2;
        const auto  base = static_cast<std::uint32_t>(f.vertices.size());
        for (const auto& [w, sw] : at)
            for (const auto& [u, su] : at) {
                SolidVertex x;
                x.n = norm(axis == 0 ? V3{side, u, w} : axis == 1 ? V3{u, side, w} : V3{u, w, side});
                x.p = axis == 0 ? V3{side, su, sw} : axis == 1 ? V3{su, side, sw} : V3{su, sw, side};
                f.vertices.push_back(x);
            }
        f.weave(base, static_cast<int>(at.size()), static_cast<int>(at.size()));
    }
}

void makeRound(Form& f, int around, int segs)
{
    struct Ring {
        float r, y, nr, ny;
    };
    std::vector<Ring> rings{{0, -1, 0, -1}};
    const auto        angle = [&](int i) { return kPi / 2 * static_cast<float>(i) / static_cast<float>(segs); };
    for (int i = 0; i <= segs; ++i)
        rings.push_back({1, -1, std::sin(angle(i)), -std::cos(angle(i))});
    for (int i = segs; i >= 0; --i)
        rings.push_back({1, 1, std::sin(angle(i)), std::cos(angle(i))});
    rings.push_back({0, 1, 0, 1});
    for (const Ring& r : rings)
        for (int i = 0; i <= around; ++i) {
            const float t = kTau * static_cast<float>(i) / static_cast<float>(around);
            SolidVertex x;
            x.p = {std::cos(t) * r.r, r.y, std::sin(t) * r.r};
            x.n = {std::cos(t) * r.nr, r.ny, std::sin(t) * r.nr};
            f.vertices.push_back(x);
        }
    f.weave(0, around + 1, static_cast<int>(rings.size()));
}

void makeTorus(Form& f)
{
    for (int j = 0; j <= 14; ++j)
        for (int i = 0; i <= 72; ++i) {
            const float t = kTau * static_cast<float>(i) / 72, a = kTau * static_cast<float>(j) / 14;
            SolidVertex x;
            x.p = {std::cos(t), 0, std::sin(t)};
            x.n = {std::cos(t) * std::cos(a), std::sin(a), std::sin(t) * std::cos(a)};
            f.vertices.push_back(x);
        }
    f.weave(0, 73, 15);
}

bool makeBuffer(ID3D11Device* device, const void* data, std::size_t bytes, UINT bind, ComPtr<ID3D11Buffer>& out)
{
    const CD3D11_BUFFER_DESC     desc(static_cast<UINT>(bytes), bind, D3D11_USAGE_IMMUTABLE);
    const D3D11_SUBRESOURCE_DATA from{data, 0, 0};
    return SUCCEEDED(device->CreateBuffer(&desc, &from, &out));
}

bool sameCode(std::span<const std::uint8_t> a, std::span<const std::uint8_t> b)
{
    return a.data() == b.data() && a.size() == b.size();
}

} // namespace

// ----------------------------------------------------------------- resources

void SolidPass::tidy()
{
    const std::uint64_t frame = card_.frame_;
    if (made_ && used_ + kKeepFrames < frame) {
        made_.reset();
        sized_.clear();
        shadows_.clear();
        meshes_.clear();
        benders_.clear();
        baked_.clear();
        insts_ = data_ = formVertices_ = formIndices_ = {};
        opaque_.clear();
        glass_.clear();
        now_    = nullptr;
        shadow_ = nullptr;
        return;
    }
    const auto old = [&](const auto& x) { return x->used + kKeepFrames < frame; };
    std::erase_if(sized_, old);
    std::erase_if(shadows_, old);
    std::erase_if(baked_, old);
    std::erase_if(meshes_, [&](const auto& m) { return m.second.used + kKeepFrames < frame; });
}

bool SolidPass::make()
{
    if (made_)
        return true;
    auto                m = std::make_unique<Common>();
    ID3D11Device* const d = card_.device_.Get();

    Form all;
    for (int i = 0; i < Solids::kShapes; ++i) {
        Form f;
        switch (i) {
        case Solids::BoxLow: makeBox(f, 1); break;
        case Solids::BoxHigh: makeBox(f, 5); break;
        case Solids::RoundLow: makeRound(f, 14, 3); break;
        case Solids::RoundHigh: makeRound(f, 64, 10); break;
        default: makeTorus(f); break;
        }
        m->shapes[static_cast<std::size_t>(i)] = {static_cast<UINT>(all.indices.size()),
                                                  static_cast<UINT>(f.indices.size()),
                                                  static_cast<INT>(all.vertices.size())};
        all.vertices.insert(all.vertices.end(), f.vertices.begin(), f.vertices.end());
        all.indices.insert(all.indices.end(), f.indices.begin(), f.indices.end());
    }
    const auto vs = [&](const auto& code, ComPtr<ID3D11VertexShader>& out) {
        return SUCCEEDED(d->CreateVertexShader(code, sizeof code, nullptr, &out));
    };
    const auto ps = [&](const auto& code, ComPtr<ID3D11PixelShader>& out) {
        return SUCCEEDED(d->CreatePixelShader(code, sizeof code, nullptr, &out));
    };
    const D3D11_INPUT_ELEMENT_DESC in[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"INST", 0, DXGI_FORMAT_R32_UINT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    const CD3D11_BUFFER_DESC constants(sizeof(SolidConstants), D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DYNAMIC,
                                       D3D11_CPU_ACCESS_WRITE);
    const CD3D11_BUFFER_DESC draw(16, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE);

    CD3D11_DEPTH_STENCIL_DESC depth(D3D11_DEFAULT);
    depth.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    CD3D11_DEPTH_STENCIL_DESC read = depth;
    read.DepthWriteMask            = D3D11_DEPTH_WRITE_MASK_ZERO;
    CD3D11_DEPTH_STENCIL_DESC nearer(D3D11_DEFAULT);

    CD3D11_SAMPLER_DESC clamp(D3D11_DEFAULT);
    clamp.Filter                = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    CD3D11_SAMPLER_DESC compare = clamp;
    compare.Filter              = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    compare.ComparisonFunc      = D3D11_COMPARISON_LESS_EQUAL;

    CD3D11_RASTERIZER_DESC raster(D3D11_DEFAULT);
    raster.CullMode                     = D3D11_CULL_NONE;
    const CD3D11_RASTERIZER_DESC quads  = raster;
    raster.MultisampleEnable            = TRUE;
    CD3D11_RASTERIZER_DESC       shadow = raster;
    shadow.SlopeScaledDepthBias         = 1.6f;
    shadow.DepthClipEnable              = FALSE;

    D3D11_BLEND_DESC over{};
    over.RenderTarget[0] = {TRUE,
                            D3D11_BLEND_ONE,
                            D3D11_BLEND_INV_SRC_ALPHA,
                            D3D11_BLEND_OP_ADD,
                            D3D11_BLEND_ONE,
                            D3D11_BLEND_INV_SRC_ALPHA,
                            D3D11_BLEND_OP_ADD,
                            D3D11_COLOR_WRITE_ENABLE_ALL};

    const bool good =
        makeBuffer(d, all.vertices.data(), all.vertices.size() * sizeof(SolidVertex), D3D11_BIND_VERTEX_BUFFER,
                   m->vertices) &&
        makeBuffer(d, all.indices.data(), all.indices.size() * 4, D3D11_BIND_INDEX_BUFFER, m->indices) &&
        SUCCEEDED(d->CreateBuffer(&constants, nullptr, &m->constants)) &&
        SUCCEEDED(d->CreateBuffer(&draw, nullptr, &m->draw)) && vs(kVsSolid, m->vsSolid) &&
        vs(kVsShadow, m->vsShadow) && ps(kPsPrepass, m->psPrepass) && ps(kPsAo, m->psAo) &&
        ps(kPsAoBlur, m->psAoBlur) && ps(kPsSolid, m->psSolid) && ps(kPsGlass, m->psGlass) &&
        ps(kPsResolve, m->psResolve) &&
        SUCCEEDED(d->CreateInputLayout(in, ARRAYSIZE(in), kVsSolid, sizeof kVsSolid, &m->layout)) &&
        SUCCEEDED(d->CreateDepthStencilState(&depth, &m->write)) &&
        SUCCEEDED(d->CreateDepthStencilState(&read, &m->read)) &&
        SUCCEEDED(d->CreateDepthStencilState(&nearer, &m->nearer)) &&
        SUCCEEDED(d->CreateSamplerState(&clamp, &m->clamp)) &&
        SUCCEEDED(d->CreateSamplerState(&compare, &m->compare)) &&
        SUCCEEDED(d->CreateRasterizerState(&raster, &m->raster)) &&
        SUCCEEDED(d->CreateRasterizerState(&shadow, &m->rasterShadow)) &&
        SUCCEEDED(d->CreateRasterizerState(&quads, &m->rasterQuads)) &&
        SUCCEEDED(d->CreateBlendState(&over, &m->over));
    if (!card_.ok(good ? S_OK : E_FAIL))
        return false;
    made_ = std::move(m);
    return true;
}

SolidPass::Sized* SolidPass::sizedFor(int w, int h)
{
    for (const auto& s : sized_)
        if (s->w == w && s->h == h) {
            s->used = card_.frame_;
            return s.get();
        }
    auto s  = std::make_unique<Sized>();
    s->w    = w;
    s->h    = h;
    s->used = card_.frame_;

    ID3D11Device* const         d  = card_.device_.Get();
    const UINT                  uw = static_cast<UINT>(w), uh = static_cast<UINT>(h);
    const UINT                  hw = std::max(uw / 2, 1u), hh = std::max(uh / 2, 1u);
    const CD3D11_TEXTURE2D_DESC color(DXGI_FORMAT_R11G11B10_FLOAT, uw, uh, 1, 1,
                                      D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0,
                                      4);
    const CD3D11_TEXTURE2D_DESC depth(DXGI_FORMAT_D32_FLOAT, uw, uh, 1, 1, D3D11_BIND_DEPTH_STENCIL,
                                      D3D11_USAGE_DEFAULT, 0, 4);
    const CD3D11_TEXTURE2D_DESC half(DXGI_FORMAT_D32_FLOAT, hw, hh, 1, 1, D3D11_BIND_DEPTH_STENCIL);
    ComPtr<ID3D11Texture2D>     full, halved;
    const int                   nw = static_cast<int>(hw), nh = static_cast<int>(hh);
    if (!card_.ok(d->CreateTexture2D(&color, nullptr, &s->many)) ||
        !card_.ok(d->CreateRenderTargetView(s->many.Get(), nullptr, &s->manyRtv)) ||
        !card_.ok(d->CreateShaderResourceView(s->many.Get(), nullptr, &s->manyView)) ||
        !card_.ok(d->CreateTexture2D(&depth, nullptr, &full)) ||
        !card_.ok(d->CreateDepthStencilView(full.Get(), nullptr, &s->manyDsv)) ||
        !card_.ok(d->CreateTexture2D(&half, nullptr, &halved)) ||
        !card_.ok(d->CreateDepthStencilView(halved.Get(), nullptr, &s->halfDsv)) ||
        !card_.makeTarget(s->normals, nw, nh, DXGI_FORMAT_R16G16B16A16_FLOAT) ||
        !card_.makeTarget(s->aoRaw, nw, nh, DXGI_FORMAT_R8_UNORM) ||
        !card_.makeTarget(s->ao, nw, nh, DXGI_FORMAT_R8_UNORM))
        return nullptr;
    sized_.push_back(std::move(s));
    return sized_.back().get();
}

SolidPass::Shadow* SolidPass::shadowFor(int size)
{
    size = std::clamp(size, 256, 4096);
    for (const auto& s : shadows_)
        if (s->size == size) {
            s->used = card_.frame_;
            return s.get();
        }
    auto                                   s = std::make_unique<Shadow>();
    const UINT                             n = static_cast<UINT>(size);
    const CD3D11_TEXTURE2D_DESC            desc(DXGI_FORMAT_R32_TYPELESS, n, n, 1, 1,
                                                D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE);
    const CD3D11_DEPTH_STENCIL_VIEW_DESC   depth(D3D11_DSV_DIMENSION_TEXTURE2D, DXGI_FORMAT_D32_FLOAT);
    const CD3D11_SHADER_RESOURCE_VIEW_DESC view(D3D11_SRV_DIMENSION_TEXTURE2D, DXGI_FORMAT_R32_FLOAT);
    ComPtr<ID3D11Texture2D>                map;
    s->size = size;
    s->used = card_.frame_;
    if (!card_.ok(card_.device_->CreateTexture2D(&desc, nullptr, &map)) ||
        !card_.ok(card_.device_->CreateDepthStencilView(map.Get(), &depth, &s->dsv)) ||
        !card_.ok(card_.device_->CreateShaderResourceView(map.Get(), &view, &s->view)))
        return nullptr;
    shadows_.push_back(std::move(s));
    return shadows_.back().get();
}

const SolidPass::Kept* SolidPass::meshFor(const Mesh& m)
{
    if (const auto it = meshes_.find(m.id); it != meshes_.end()) {
        it->second.used = card_.frame_;
        return &it->second;
    }
    Kept k;
    k.used  = card_.frame_;
    k.count = static_cast<UINT>(m.form.indices.size());
    if (k.count > 0 &&
        !card_.ok(makeBuffer(card_.device_.Get(), m.form.vertices.data(),
                             m.form.vertices.size() * sizeof(SolidVertex), D3D11_BIND_VERTEX_BUFFER, k.vertices) &&
                          makeBuffer(card_.device_.Get(), m.form.indices.data(), m.form.indices.size() * 4,
                                     D3D11_BIND_INDEX_BUFFER, k.indices)
                      ? S_OK
                      : E_FAIL))
        return nullptr;
    return &meshes_.emplace(m.id, std::move(k)).first->second;
}

ID3D11VertexShader* SolidPass::vertexShader(std::span<const std::uint8_t> code, ID3D11VertexShader* otherwise)
{
    if (code.empty())
        return otherwise;
    for (const Bender& b : benders_)
        if (sameCode(b.code, code))
            return b.shader ? b.shader.Get() : otherwise;
    Bender b{code, nullptr};
    card_.device_->CreateVertexShader(code.data(), code.size(), nullptr, &b.shader);
    benders_.push_back(b);
    return b.shader ? b.shader.Get() : otherwise;
}

// ----------------------------------------------------------------- one frame

bool SolidPass::prepare(const Picture& p, Detail detail)
{
    used_ = card_.frame_;
    if (!make() || !upload(p.canvas.solids, detail))
        return false;
    bender_ = vertexShader(p.shaders.vsSolid, made_->vsSolid.Get());

    ID3D11DeviceContext* const c          = card_.context_.Get();
    ID3D11Buffer* const        buffers[]  = {made_->constants.Get(), made_->draw.Get()};
    ID3D11SamplerState* const  samplers[] = {made_->compare.Get(), made_->clamp.Get()};
    c->VSSetConstantBuffers(2, 2, buffers);
    c->PSSetConstantBuffers(2, 2, buffers);
    c->VSSetSamplers(2, 2, samplers);
    c->PSSetSamplers(2, 2, samplers);
    c->VSSetShaderResources(kSolidSlot, 1, insts_.view.GetAddressOf());
    c->VSSetShaderResources(kDataSlot, 1, data_.view.GetAddressOf());
    c->PSSetShaderResources(kDataSlot, 1, data_.view.GetAddressOf());
    return bake(p);
}

bool SolidPass::upload(const Solids& s, Detail detail)
{
    opaque_.clear();
    glass_.clear();
    now_    = nullptr;
    shadow_ = nullptr;

    // The instances in one buffer, and a draw for each list.
    UINT       n     = 0;
    const auto count = [&](const auto& lists, const Solids::Free& form, const std::vector<Solids::Group>& groups,
                           std::vector<Call>& calls, UINT formIndex, INT formBase) {
        for (std::size_t i = 0; i < lists.size(); ++i) {
            const auto size = static_cast<UINT>(lists[i].size());
            if (size > 0)
                calls.push_back({made_->vertices.Get(), made_->indices.Get(), made_->shapes[i % Solids::kShapes], n,
                                 size, i < Solids::kShapes});
            n += size;
        }
        if (!form.form.indices.empty())
            calls.push_back({nullptr, nullptr, {formIndex, static_cast<UINT>(form.form.indices.size()), formBase}, n, 1,
                             true});
        n += static_cast<UINT>(form.mats.size());
        for (const Solids::Group& g : groups) {
            const auto        size = static_cast<UINT>(g.solids.size());
            const Kept* const k    = g.mesh ? meshFor(*g.mesh) : nullptr;
            if (k && k->count > 0)
                calls.push_back({k->vertices.Get(), k->indices.Get(), {0, k->count, 0}, n, size, g.shadow});
            n += size;
        }
    };
    count(s.opaque, s.form, s.groups, opaque_, 0, 0);
    count(s.glass, s.glassForm, s.glassGroups, glass_, static_cast<UINT>(s.form.form.indices.size()),
          static_cast<INT>(s.form.form.vertices.size()));
    if (card_.lost_)
        return false;

    if (n > 0) {
        D3D11_MAPPED_SUBRESOURCE to{};
        if (!card_.makeRoom(insts_, n, sizeof(Solid), D3D11_BIND_SHADER_RESOURCE) || !card_.map(insts_.buffer.Get(), to))
            return false;
        auto*      out  = static_cast<Solid*>(to.pData);
        const auto copy = [&](const std::vector<Solid>& l) { out = std::copy(l.begin(), l.end(), out); };
        for (const auto& l : s.opaque)
            copy(l);
        copy(s.form.mats);
        for (const auto& g : s.groups)
            copy(g.solids);
        for (const auto& l : s.glass)
            copy(l);
        copy(s.glassForm.mats);
        for (const auto& g : s.glassGroups)
            copy(g.solids);
        card_.context_->Unmap(insts_.buffer.Get(), 0);
    }
    if (!s.data.empty() &&
        (!card_.makeRoom(data_, s.data.size(), sizeof(Vec4), D3D11_BIND_SHADER_RESOURCE) ||
         !card_.write(data_.buffer.Get(), s.data.data(), s.data.size() * sizeof(Vec4))))
        return false;
    return sendMeshes(s) && constants(s, detail);
}

bool SolidPass::sendMeshes(const Solids& s)
{
    const Form &a = s.form.form, &b = s.glassForm.form;
    const std::size_t nv = a.vertices.size() + b.vertices.size(), ni = a.indices.size() + b.indices.size();
    if (ni == 0)
        return true;
    D3D11_MAPPED_SUBRESOURCE to{};
    if (!card_.makeRoom(formVertices_, nv, sizeof(SolidVertex), D3D11_BIND_VERTEX_BUFFER) ||
        !card_.makeRoom(formIndices_, ni, 4, D3D11_BIND_INDEX_BUFFER) || !card_.map(formVertices_.buffer.Get(), to))
        return false;
    std::copy(b.vertices.begin(), b.vertices.end(),
              std::copy(a.vertices.begin(), a.vertices.end(), static_cast<SolidVertex*>(to.pData)));
    card_.context_->Unmap(formVertices_.buffer.Get(), 0);
    if (!card_.map(formIndices_.buffer.Get(), to))
        return false;
    std::copy(b.indices.begin(), b.indices.end(),
              std::copy(a.indices.begin(), a.indices.end(), static_cast<std::uint32_t*>(to.pData)));
    card_.context_->Unmap(formIndices_.buffer.Get(), 0);
    for (std::vector<Call>* calls : {&opaque_, &glass_})
        for (Call& c : *calls)
            if (!c.vertices) {
                c.vertices = formVertices_.buffer.Get();
                c.indices  = formIndices_.buffer.Get();
            }
    return true;
}

bool SolidPass::constants(const Solids& s, Detail detail)
{
    const Studio&  t = s.studio;
    SolidConstants k{};
    const V3       l = norm(t.sun);
    Axes           a;
    a.z = l * -1.f;   // the way of the light
    a.x = norm(cross(std::fabs(l.y) < .95f ? kY : kX, a.z));
    a.y = cross(a.z, a.x);

    const float r = std::max(t.radius, 1.f), i = 1 / (2 * r);
    const auto  across = [&](V3 v, float f) { return F4{v.x * f, v.y * f, v.z * f, .5f - dot(v, t.centre) * f}; };
    // sunSize counts texels of a map of 4096, whatever the size of this one.
    k.sunDir     = {l.x, l.y, l.z, t.sunSize / 4096 * 2};
    k.sunColor   = t.sunColor;
    k.sunColor.a = t.shadow;
    k.sky        = t.sky;
    k.sky.a      = t.ao;
    k.ground     = t.ground;
    k.ground.a   = t.aoRadius;
    k.shadowX    = across(a.x, i);
    k.shadowY    = across(a.y, i);
    // Twice as deep, so that what stands in front still throws its shadow.
    k.shadowZ = across(a.z, i / 2);
    for (std::size_t b = 0; b < 4; ++b) {
        const V3 d      = norm(t.box[b].dir);
        k.boxDir[b]     = {d.x, d.y, d.z, t.box[b].size};
        k.boxColor[b]   = t.box[b].c;
        k.boxColor[b].a = t.box[b].edge;
    }
    k.fog   = t.fog;
    k.fog.a = 1 / std::max(t.fogLen, 1.f);
    k.fogAt = {t.fogStart, t.lamps, 0, 0};
    k.unit  = s.unit();
    // A little over three texels.
    k.lift = 3.3f * 2 * r / static_cast<float>(std::clamp(t.shadowSize, 256, 4096));
    k.taps = static_cast<float>(std::clamp(detail == Detail::Full ? t.shadowTaps : t.shadowTaps / 2, 1, 16));
    std::copy(std::begin(t.p), std::end(t.p), std::begin(k.studio));
    return card_.write(made_->constants.Get(), &k, sizeof k);
}

bool SolidPass::bake(const Picture& p)
{
    ID3D11DeviceContext* const    c    = card_.context_.Get();
    const std::span<const std::uint8_t> code = p.shaders.bake;
    ID3D11PixelShader* const      ps   = card_.pixelShader(code);
    if (!ps)
        return true;
    c->OMSetDepthStencilState(nullptr, 0);
    c->OMSetBlendState(nullptr, nullptr, ~0u);
    for (int slot = 0; slot < static_cast<int>(p.canvas.solids.bakes.size()); ++slot) {
        const Solids::Bake& want = p.canvas.solids.bakes[static_cast<std::size_t>(slot)];
        if (want.w <= 0 || want.h <= 0)
            continue;
        Baked* have = nullptr;
        for (const auto& b : baked_)
            if (b->view == p.view && b->slot == slot && sameCode(b->by, code))
                have = b.get();
        const bool fits = have && have->what.w == want.w && have->what.h == want.h && have->what.mips == want.mips;
        if (!have) {
            auto b  = std::make_unique<Baked>();
            b->view = p.view;
            b->slot = slot;
            b->by   = code;
            baked_.push_back(std::move(b));
            have = baked_.back().get();
        }
        if (!fits && !card_.makeTarget(have->target, want.w, want.h, DXGI_FORMAT_R16G16B16A16_FLOAT, want.mips))
            return false;
        have->used = card_.frame_;
        const UINT at = kBakedSlot + static_cast<UINT>(slot);
        if (!fits || want.version == 0 || have->what.version != want.version) {
            ID3D11ShaderResourceView* const none     = nullptr;
            const UINT                      which[4] = {0, static_cast<UINT>(slot), 0, 0};
            c->PSSetShaderResources(at, 1, &none);
            c->VSSetShaderResources(at, 1, &none);
            if (!card_.write(made_->draw.Get(), which, sizeof which))
                return false;
            card_.full(have->target, ps);
            if (want.mips) {
                card_.setTarget(nullptr, 1, 1);
                c->GenerateMips(have->target.view.Get());
            }
            have->what = want;
        }
        // It may still be the target.
        card_.setTarget(nullptr, 1, 1);
        c->PSSetShaderResources(at, 1, have->target.view.GetAddressOf());
        c->VSSetShaderResources(at, 1, have->target.view.GetAddressOf());
    }
    return true;
}

void SolidPass::draw(const std::vector<Call>& calls, bool shadows)
{
    ID3D11DeviceContext* const c      = card_.context_.Get();
    const UINT                 stride = sizeof(SolidVertex), offset = 0;
    ID3D11Buffer*              bound = nullptr;
    c->IASetInputLayout(made_->layout.Get());
    for (const Call& d : calls) {
        if (shadows && !d.shadow)
            continue;
        if (d.vertices != bound) {
            c->IASetVertexBuffers(0, 1, &d.vertices, &stride, &offset);
            c->IASetIndexBuffer(d.indices, DXGI_FORMAT_R32_UINT, 0);
            bound = d.vertices;
        }
        const UINT first[4] = {d.first, 0, 0, 0};
        if (!card_.write(made_->draw.Get(), first, sizeof first))
            return;
        c->DrawIndexedInstanced(d.mesh.count, d.count, d.mesh.first, d.mesh.base, 0);
    }
    // The quads use this slot for their own numbers.
    const UINT four = sizeof(UINT);
    c->IASetVertexBuffers(0, 1, &after_, &four, &offset);
}

bool SolidPass::shadows(const Picture& p, ID3D11Buffer* after)
{
    const Studio& t = p.canvas.solids.studio;
    after_          = after;
    now_            = sizedFor(p.width, p.height);
    occlude_        = t.ao > 0;
    if (!now_)
        return false;
    if (!glass_.empty() && !now_->behind.rtv &&
        !card_.makeTarget(now_->behind, p.width, p.height, DXGI_FORMAT_R16G16B16A16_FLOAT))
        return false;
    if (t.shadow <= 0)
        return true;
    shadow_ = shadowFor(t.shadowSize);
    if (!shadow_)
        return false;

    ID3D11DeviceContext* const c    = card_.context_.Get();
    const float                size = static_cast<float>(shadow_->size);
    const D3D11_VIEWPORT       port{0, 0, size, size, 0, 1};
    c->OMSetBlendState(nullptr, nullptr, ~0u);
    c->OMSetRenderTargets(0, nullptr, shadow_->dsv.Get());
    c->RSSetViewports(1, &port);
    c->RSSetState(made_->rasterShadow.Get());
    c->ClearDepthStencilView(shadow_->dsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
    c->OMSetDepthStencilState(made_->nearer.Get(), 0);
    c->VSSetShader(vertexShader(p.shaders.vsShadow, made_->vsShadow.Get()), nullptr, 0);
    c->PSSetShader(nullptr, nullptr, 0);
    draw(opaque_, true);
    return true;
}

void SolidPass::occlusion()
{
    ID3D11DeviceContext* const c = card_.context_.Get();
    c->RSSetState(made_->raster.Get());
    c->OMSetBlendState(nullptr, nullptr, ~0u);
    if (occlude_) {
        const float zero[4] = {0, 0, 0, 0};
        c->ClearRenderTargetView(now_->normals.rtv.Get(), zero);
        c->ClearDepthStencilView(now_->halfDsv.Get(), D3D11_CLEAR_DEPTH, 0, 0);
        card_.setTarget(now_->normals.rtv.Get(), now_->normals.w, now_->normals.h);
        c->OMSetRenderTargets(1, now_->normals.rtv.GetAddressOf(), now_->halfDsv.Get());
        c->OMSetDepthStencilState(made_->write.Get(), 0);
        c->VSSetShader(bender_, nullptr, 0);
        c->PSSetShader(made_->psPrepass.Get(), nullptr, 0);
        draw(opaque_);
        c->OMSetDepthStencilState(nullptr, 0);
        card_.full(now_->aoRaw, made_->psAo.Get(), now_->normals.view.Get());
        card_.full(now_->ao, made_->psAoBlur.Get(), now_->normals.view.Get(), now_->aoRaw.view.Get());
    }
}

void SolidPass::bindMany()
{
    card_.setTarget(now_->manyRtv.Get(), now_->w, now_->h);
    card_.context_->OMSetRenderTargets(1, now_->manyRtv.GetAddressOf(), now_->manyDsv.Get());
}

void SolidPass::bindLight()
{
    ID3D11ShaderResourceView* const views[] = {insts_.view.Get(), shadow_ ? shadow_->view.Get() : nullptr,
                                               occlude_ ? now_->ao.view.Get() : nullptr, now_->behind.view.Get()};
    card_.context_->PSSetShaderResources(kSolidSlot, 4, views);
}

void SolidPass::opaque(const Picture& p, const Target& scene, ID3D11PixelShader* copy)
{
    ID3D11DeviceContext* const      c       = card_.context_.Get();
    ID3D11ShaderResourceView* const none[7] = {};
    c->OMSetDepthStencilState(nullptr, 0);
    card_.full(now_->manyRtv.Get(), now_->w, now_->h, copy, scene.view.Get(), nullptr);
    c->ClearDepthStencilView(now_->manyDsv.Get(), D3D11_CLEAR_DEPTH, 0, 0);
    c->PSSetShaderResources(2, 7, none);
    bindMany();
    bindLight();
    c->OMSetDepthStencilState(made_->write.Get(), 0);
    c->VSSetShader(bender_, nullptr, 0);
    if (p.canvas.solids.studio.depthFirst) {
        c->PSSetShader(nullptr, nullptr, 0);
        draw(opaque_);
    }
    ID3D11PixelShader* const own = card_.pixelShader(p.shaders.solid);
    c->PSSetShader(own ? own : made_->psSolid.Get(), nullptr, 0);
    draw(opaque_);
    c->OMSetDepthStencilState(made_->read.Get(), 0);
    c->OMSetBlendState(made_->over.Get(), nullptr, ~0u);
}

void SolidPass::glass(const Picture& p)
{
    if (glass_.empty())
        return;
    ID3D11DeviceContext* const      c       = card_.context_.Get();
    ID3D11ShaderResourceView* const none[7] = {};
    c->OMSetBlendState(nullptr, nullptr, ~0u);
    c->OMSetDepthStencilState(nullptr, 0);
    c->PSSetShaderResources(2, 7, none);
    card_.full(now_->behind, made_->psResolve.Get(), now_->manyView.Get());
    c->PSSetShaderResources(2, 3, none);
    bindMany();
    bindLight();
    c->OMSetDepthStencilState(made_->write.Get(), 0);
    c->VSSetShader(bender_, nullptr, 0);
    ID3D11PixelShader* const own = card_.pixelShader(p.shaders.glass);
    c->PSSetShader(own ? own : made_->psGlass.Get(), nullptr, 0);
    draw(glass_);
    c->OMSetDepthStencilState(made_->read.Get(), 0);
    c->OMSetBlendState(made_->over.Get(), nullptr, ~0u);
}

void SolidPass::resolve(const Target& scene)
{
    ID3D11DeviceContext* const      c       = card_.context_.Get();
    ID3D11ShaderResourceView* const none[7] = {};
    c->OMSetBlendState(nullptr, nullptr, ~0u);
    c->OMSetDepthStencilState(nullptr, 0);
    c->PSSetShaderResources(2, 7, none);
    card_.full(scene, made_->psResolve.Get(), now_->manyView.Get());
    c->PSSetShaderResources(2, 3, none);
    c->RSSetState(made_->rasterQuads.Get());
}

void SolidPass::end()
{
    ID3D11ShaderResourceView* const none[kSlots - kSolidSlot] = {};
    card_.context_->PSSetShaderResources(kSolidSlot, kSlots - kSolidSlot, none);
    card_.context_->VSSetShaderResources(kSolidSlot, kSlots - kSolidSlot, none);
}

} // namespace cx::wet
