#include "render/renderer.h"

#include "render/atlas.h"
#include "render/fonts.h"

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <deque>

#include "kPsAdd.h"
#include "kPsDim.h"
#include "kPsDown.h"
#include "kPsFinal.h"
#include "kPsHaze.h"
#include "kPsInst.h"
#include "kPsParticle.h"
#include "kPsShafts.h"
#include "kPsTrailOld.h"
#include "kPsUp.h"
#include "kPsUpAdd.h"
#include "kVsFull.h"
#include "kVsInst.h"
#include "kVsParticle.h"

using Microsoft::WRL::ComPtr;

namespace cx::wet {
namespace {

constexpr int    kLights      = 48;
constexpr int    kShocks      = Canvas::kMostShocks;
constexpr int    kShafts      = 4;
constexpr int    kBloomSteps  = 7;
constexpr double kClockPeriod = 1024;   // as in common.hlsli

// 48 MB of instances. A picture has about 12000.
constexpr std::size_t kMostInstances = 500'000;

// Room for a picture from the start, so that the buffer does not grow in the middle.
constexpr std::size_t kUsualInstances = 16'000;

// Shaders of a slow driver take a while, but one that hangs must not keep the
// program from ending.
constexpr ULONGLONG kWarmUpMostMs = 3000;

// Targets that no picture has used for so many frames are given back.
constexpr std::uint64_t kKeepFrames = 600;

struct F4 {
    float x = 0, y = 0, z = 0, w = 0;
};

// Has to match common.hlsli.
struct Constants {
    float view[2], dist, time;
    float pitch, yaw, ox, oy;
    float camX, camY, camZ, roll;
    float fogLen, focus, blur, dof;
    float dofMost, density, drift, clock;
    Col   haze0, haze1;
    float bloom, aberration, vignette, scan;
    int   nLights, outMode;
    float outWhite, outPeak;
    float outFade, shafts, shaftLength;
    UINT  particleStep;
    float trailKeep, trailLoss, trailScale;
    int   nShafts;
    float trailShift[2];
    int   nShocks;
    float ambient;
    F4    shockAt[kShocks];
    F4    shockRing[kShocks];
    F4    shockEye[kShocks];
    F4    lpos[kLights];
    Col   lcol[kLights];
    F4    lat[kLights];
    F4    shaft[kShafts];
    float user[Style::kUser];
};
static_assert(sizeof(Constants) ==
              16 * (12 + 3 * kShocks + 3 * kLights + kShafts + Style::kUser / 4));

// Has to match particles.hlsl.
struct EmitterData {
    V3    at;
    float depth;
    V3    spreadX;
    float ball;
    V3    spreadY;
    float width;
    V3    a;
    float from;
    V3    b;
    float to;
    V3    c;
    float along;
    V3    d;
    float pull;
    V3    velocity;
    float outward;
    V3    gravity;
    float swirl;
    V3    target;
    float wander;
    float drag, life, vary, age;
    float stagger, size, sizeEnd, stretch;
    Col   color, colorEnd;
    float twinkle;
    UINT  seed0, seed1;
    float lit;
};
static_assert(sizeof(EmitterData) == 240);

struct Target {
    ComPtr<ID3D11Texture2D>          texture;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11RenderTargetView>   rtv;
    int                              w = 0, h = 0;
};

// All targets of one picture size. Monitors of the same size share them.
struct Sized {
    int                             w = 0, h = 0;
    Detail                          detail = Detail::Full;
    std::uint64_t                   used   = 0;
    Target                          scene;
    // Made when wanted.
    Target                          background, backgroundHalf, backgroundFull;
    std::array<Target, kBloomSteps> down, up;
    Target                          shafts;
};

// What a view keeps from frame to frame.
struct Trails {
    int           view = 0, w = 0, h = 0;
    std::uint64_t used = 0;
    Target        now, old;
    std::size_t   before = 0;   // where in the painter's order they were last
    bool          placed = false;
};

// A buffer that is written once per frame and grows.
struct Stream {
    ComPtr<ID3D11Buffer>             buffer;
    ComPtr<ID3D11ShaderResourceView> view;
    std::size_t                      room = 0;
};

struct DrawCall {
    enum class Kind { Shapes, Particles, Trails } kind = Kind::Shapes;
    UINT                                          first = 0, count = 0;
};

float finite(float v, float otherwise) { return std::isfinite(v) ? v : otherwise; }
bool  finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
Col   finite(Col c) { return {finite(c.r, 0), finite(c.g, 0), finite(c.b, 0), finite(c.a, 0)}; }

// As toView in common.hlsli.
V3 toView(const Constants& k, V3 p)
{
    p              = p - V3{k.camX, k.camY, k.camZ};
    const float cy = std::cos(k.yaw), sy = std::sin(k.yaw);
    p              = {p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
    const float cp = std::cos(k.pitch), sp = std::sin(k.pitch);
    p              = {p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp};
    const float cr = std::cos(k.roll), sr = std::sin(k.roll);
    return {p.x * cr - p.y * sr, p.x * sr + p.y * cr, p.z};
}

// Place on the screen in pixels from the middle, and in z the size of one unit there.
V3 onScreen(const Constants& k, V3 p)
{
    const V3    v = toView(k, p);
    const float s = k.dist / std::max(k.dist + v.z, 60.f);
    return {v.x * s + k.ox, v.y * s + k.oy, s};
}

bool isDeviceError(HRESULT hr)
{
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
           hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

// ------------------------------------------------------------------- timing

// Time stamps around the passes, read some frames later without waiting.
class Timer {
public:
    enum Mark { Start, Background, Trail, Shapes, Bloom, Shafts, Free, Final, kMarks };

    bool init(ID3D11Device* device)
    {
        const D3D11_QUERY_DESC stamp{D3D11_QUERY_TIMESTAMP, 0};
        const D3D11_QUERY_DESC span{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        for (Slot& s : slots_) {
            if (FAILED(device->CreateQuery(&span, &s.span)))
                return false;
            for (auto& q : s.marks)
                if (FAILED(device->CreateQuery(&stamp, &q)))
                    return false;
        }
        return true;
    }

    void begin(ID3D11DeviceContext* c)
    {
        collect(c);
        Slot& s = slots_[next_];
        active_ = s.pending ? nullptr : &s;
        if (active_) {
            c->Begin(s.span.Get());
            mark(c, Start);
        }
    }
    void mark(ID3D11DeviceContext* c, Mark m)
    {
        if (active_)
            c->End(active_->marks[m].Get());
    }
    void end(ID3D11DeviceContext* c)
    {
        if (!active_)
            return;
        c->End(active_->span.Get());
        active_->pending = true;
        active_          = nullptr;
        next_            = (next_ + 1) % slots_.size();
    }
    // Reads what is ready, oldest first.
    void collect(ID3D11DeviceContext* c)
    {
        for (std::size_t i = 0; i < slots_.size(); ++i) {
            Slot& s = slots_[(next_ + i) % slots_.size()];
            if (!s.pending)
                continue;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT span{};
            std::array<UINT64, kMarks>          at{};
            if (c->GetData(s.span.Get(), &span, sizeof span, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
                return;
            for (std::size_t m = 0; m < at.size(); ++m)
                if (c->GetData(s.marks[m].Get(), &at[m], sizeof at[m],
                               D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
                    return;
            s.pending = false;
            if (span.Disjoint || span.Frequency == 0 || at[Final] < at[Start])
                continue;
            const auto ms = [&](Mark a, Mark b) {
                return at[b] > at[a] ? static_cast<double>(at[b] - at[a]) * 1000.0 /
                                           static_cast<double>(span.Frequency)
                                     : 0.0;
            };
            result_ = {ms(Start, Shafts) + ms(Free, Final),
                       ms(Start, Background),
                       ms(Background, Trail),
                       ms(Trail, Shapes),
                       ms(Shapes, Bloom),
                       ms(Bloom, Shafts),
                       ms(Free, Final),
                       ms(Shafts, Free)};
            // Nobody has to ask for them.
            if (unread_.size() == kMostUnread)
                unread_.pop_front();
            unread_.push_back(result_);
        }
    }
    const PassTimes& result() const { return result_; }
    bool             next(PassTimes& out)
    {
        if (unread_.empty())
            return false;
        out = unread_.front();
        unread_.pop_front();
        return true;
    }
    void forget()
    {
        result_ = {};
        unread_.clear();
    }

private:
    struct Slot {
        ComPtr<ID3D11Query>                     span;
        std::array<ComPtr<ID3D11Query>, kMarks> marks;
        bool                                    pending = false;
    };
    static constexpr std::size_t kMostUnread = 16;

    std::array<Slot, 6>   slots_;
    std::size_t           next_   = 0;
    Slot*                 active_ = nullptr;
    PassTimes             result_;
    std::deque<PassTimes> unread_;
};

// ----------------------------------------------------------------- renderer

class RendererD3D11 final : public Renderer {
public:
    bool init(std::shared_ptr<FontSet> fonts, IDXGIAdapter* adapter, Kind kind, bool debug);

    ID3D11Device*        device() override { return device_.Get(); }
    ID3D11DeviceContext* context() override { return context_.Get(); }

    Glyphs& beginGlyphs() override
    {
        atlas_.beginFrame();
        return atlas_;
    }
    void render(const Picture& p, const Output& o, ID3D11RenderTargetView* target) override;
    bool renderToPixels(const Picture& p, std::vector<std::uint8_t>& bgra) override;

    double    gpuMs() const override { return timer_.result().total; }
    PassTimes passTimes() const override { return timer_.result(); }
    bool      nextTimes(PassTimes& out) override { return timer_.next(out); }
    double    mapMs() const override { return mapMs_; }
    void      warmUp(std::span<const Picture> pictures, const Output& o) override;
    void      setDetail(Detail detail) override { detail_ = detail; }
    bool      lost() const override
    {
        return lost_ || FAILED(device_->GetDeviceRemovedReason());
    }
    std::uint64_t videoMemory() const override;

private:
    bool ok(HRESULT hr);
    bool draw(const Picture& p, const Output& o, ID3D11RenderTargetView* target);

    // The finest step costs as much as all others together, and goes first.
    std::size_t firstBloom() const { return detail_ == Detail::SmallBloom ? 1 : 0; }

    bool    makeTarget(Target& t, int w, int h, DXGI_FORMAT format);
    Sized*  sizedFor(int w, int h);
    Trails* trailsFor(const Picture& p);
    bool    makeRoom(Stream& s, std::size_t count, UINT stride, UINT bind);
    bool    map(ID3D11Buffer* buffer, D3D11_MAPPED_SUBRESOURCE& to);
    bool    write(ID3D11Buffer* buffer, const void* data, std::size_t bytes);

    void fillConstants(const Picture& p, const Output& o, ID3D11RenderTargetView* target);
    void planDraws(const Picture& p, std::size_t shapes, Trails* trails);
    bool uploadDraws(const Picture& p, std::size_t shapes, std::size_t trailing);

    ID3D11PixelShader* backgroundFor(std::span<const std::uint8_t> code);

    void full(const Target& to, ID3D11PixelShader* ps, ID3D11ShaderResourceView* a = nullptr,
              ID3D11ShaderResourceView* b = nullptr);
    void full(ID3D11RenderTargetView* to, int w, int h, ID3D11PixelShader* ps,
              ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b,
              ID3D11ShaderResourceView* c = nullptr);
    void setTarget(ID3D11RenderTargetView* to, int w, int h);
    void drawShapes(UINT call, const DrawCall& d);

    ComPtr<ID3D11Device>        device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGIAdapter3>       adapter_;
    Atlas                       atlas_;
    Timer                       timer_;

    ComPtr<ID3D11VertexShader> vsFull_, vsInst_, vsParticle_;
    ComPtr<ID3D11PixelShader>  psHaze_, psInst_, psParticle_, psDown_, psUp_, psUpAdd_, psShafts_,
        psTrailOld_, psAdd_, psDim_, psFinal_;
    ComPtr<ID3D11InputLayout>     layoutInst_, layoutParticle_;
    ComPtr<ID3D11BlendState>      over_, add_, most_;
    ComPtr<ID3D11SamplerState>    textSampler_, linearSampler_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11Buffer>          constants_, passFull_, passHalf_;

    Stream instances_, emitters_, firsts_;

    struct Background {
        std::array<std::uint8_t, 16> hash{};
        ComPtr<ID3D11PixelShader>    shader;   // null when the device refused it
    };
    std::vector<Background> backgrounds_;

    std::vector<std::unique_ptr<Sized>>  sized_;
    std::vector<std::unique_ptr<Trails>> trails_;
    Target                               pixels_;   // for renderToPixels
    ComPtr<ID3D11Texture2D>              staging_;

    Constants                k_{};
    std::vector<DrawCall>    draws_;   // reused
    std::vector<UINT>        firstOf_;
    std::vector<std::size_t> order_;

    std::uint64_t frame_  = 0;
    double        mapMs_  = 0;
    Detail       detail_ = Detail::Full;
    bool          lost_   = false;
};

// Anything that fails here fails again in the next frame, so the owner has to start
// over, whether the card is gone or out of memory.
bool RendererD3D11::ok(HRESULT hr)
{
    if (FAILED(hr))
        lost_ = true;
    return SUCCEEDED(hr);
}

bool RendererD3D11::init(std::shared_ptr<FontSet> fonts, IDXGIAdapter* adapter, Kind kind,
                         bool debug)
{
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    const D3D_DRIVER_TYPE   type     = kind == Kind::Software ? D3D_DRIVER_TYPE_WARP
                                       : adapter              ? D3D_DRIVER_TYPE_UNKNOWN
                                                              : D3D_DRIVER_TYPE_HARDWARE;
    // DirectComposition wants BGRA support.
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if (debug)
        flags |= D3D11_CREATE_DEVICE_DEBUG;
    if (FAILED(D3D11CreateDevice(kind == Kind::Software ? nullptr : adapter, type, nullptr, flags,
                                 levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &device_, nullptr,
                                 &context_)))
        return false;

    ComPtr<IDXGIDevice> dxgi;
    if (SUCCEEDED(device_.As(&dxgi))) {
        // Refusal is no reason to stop.
        dxgi->SetGPUThreadPriority(gpuPriority());
        ComPtr<IDXGIAdapter> own;
        if (SUCCEEDED(dxgi->GetAdapter(&own)))
            own.As(&adapter_);
    }

    if (!atlas_.init(device_.Get(), context_.Get(), std::move(fonts)) || !timer_.init(device_.Get()))
        return false;

    const auto vs = [&](const auto& code, ComPtr<ID3D11VertexShader>& out) {
        return SUCCEEDED(device_->CreateVertexShader(code, sizeof code, nullptr, &out));
    };
    const auto ps = [&](const auto& code, ComPtr<ID3D11PixelShader>& out) {
        return SUCCEEDED(device_->CreatePixelShader(code, sizeof code, nullptr, &out));
    };
    if (!vs(kVsFull, vsFull_) || !vs(kVsInst, vsInst_) || !vs(kVsParticle, vsParticle_) ||
        !ps(kPsHaze, psHaze_) || !ps(kPsInst, psInst_) || !ps(kPsParticle, psParticle_) ||
        !ps(kPsDown, psDown_) || !ps(kPsUp, psUp_) || !ps(kPsUpAdd, psUpAdd_) ||
        !ps(kPsShafts, psShafts_) || !ps(kPsTrailOld, psTrailOld_) || !ps(kPsAdd, psAdd_) ||
        !ps(kPsDim, psDim_) || !ps(kPsFinal, psFinal_))
        return false;

    // SV_InstanceID does not know where a draw starts. So each draw gets one number:
    // the start instance picks it, and the step is larger than any draw.
    const D3D11_INPUT_ELEMENT_DESC first{
        "FIRST", 0, DXGI_FORMAT_R32_UINT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 0x40000000};
    if (FAILED(device_->CreateInputLayout(&first, 1, kVsInst, sizeof kVsInst, &layoutInst_)) ||
        FAILED(device_->CreateInputLayout(&first, 1, kVsParticle, sizeof kVsParticle,
                                          &layoutParticle_)))
        return false;

    const auto blend = [&](D3D11_BLEND dest, D3D11_BLEND_OP op, ComPtr<ID3D11BlendState>& out) {
        D3D11_BLEND_DESC d{};
        d.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, dest, op, D3D11_BLEND_ONE, dest, op,
                             D3D11_COLOR_WRITE_ENABLE_ALL};
        return SUCCEEDED(device_->CreateBlendState(&d, &out));
    };
    if (!blend(D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, over_) ||
        !blend(D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, add_) ||
        !blend(D3D11_BLEND_ONE, D3D11_BLEND_OP_MAX, most_))
        return false;

    CD3D11_SAMPLER_DESC sampler(D3D11_DEFAULT);
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    if (FAILED(device_->CreateSamplerState(&sampler, &linearSampler_)))
        return false;
    sampler.Filter        = D3D11_FILTER_ANISOTROPIC;
    sampler.MaxAnisotropy = 4;
    if (FAILED(device_->CreateSamplerState(&sampler, &textSampler_)))
        return false;

    CD3D11_RASTERIZER_DESC raster(D3D11_DEFAULT);
    raster.CullMode = D3D11_CULL_NONE;
    if (FAILED(device_->CreateRasterizerState(&raster, &raster_)))
        return false;

    const CD3D11_BUFFER_DESC constants(sizeof(Constants), D3D11_BIND_CONSTANT_BUFFER,
                                       D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE);
    if (FAILED(device_->CreateBuffer(&constants, nullptr, &constants_)))
        return false;

    for (const float pixel : {1.f, 2.f}) {
        const F4                     value{pixel};
        const CD3D11_BUFFER_DESC     desc(sizeof value, D3D11_BIND_CONSTANT_BUFFER,
                                          D3D11_USAGE_IMMUTABLE);
        const D3D11_SUBRESOURCE_DATA data{&value, 0, 0};
        if (FAILED(device_->CreateBuffer(&desc, &data, pixel == 1.f ? &passFull_ : &passHalf_)))
            return false;
    }
    return true;
}

// ----------------------------------------------------------------- resources

bool RendererD3D11::makeTarget(Target& t, int w, int h, DXGI_FORMAT format)
{
    t                        = {};
    t.w                      = std::max(w, 1);
    t.h                      = std::max(h, 1);
    const CD3D11_TEXTURE2D_DESC desc(format, static_cast<UINT>(t.w), static_cast<UINT>(t.h), 1, 1,
                                     D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
    return ok(device_->CreateTexture2D(&desc, nullptr, &t.texture)) &&
           ok(device_->CreateShaderResourceView(t.texture.Get(), nullptr, &t.view)) &&
           ok(device_->CreateRenderTargetView(t.texture.Get(), nullptr, &t.rtv));
}

Sized* RendererD3D11::sizedFor(int w, int h)
{
    std::erase_if(sized_, [&](const auto& s) { return s->used + kKeepFrames < frame_; });
    Sized* s = nullptr;
    for (const auto& q : sized_)
        if (q->w == w && q->h == h)
            s = q.get();

    if (!s) {
        auto made    = std::make_unique<Sized>();
        made->w      = w;
        made->h      = h;
        made->detail = detail_;
        if (!makeTarget(made->scene, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT))
            return nullptr;
        sized_.push_back(std::move(made));
        s = sized_.back().get();
    }
    s->used = frame_;

    // Another level comes when the card is short of time, so only what differs is
    // made again.
    if (s->detail != detail_) {
        if ((s->detail == Detail::Full) != (detail_ == Detail::Full))
            s->background = s->backgroundHalf = s->backgroundFull = {};
        if ((s->detail == Detail::SmallBloom) != (detail_ == Detail::SmallBloom))
            s->down[0] = s->up[0] = s->shafts = {};
        s->detail = detail_;
    }
    for (std::size_t i = firstBloom(); i < kBloomSteps; ++i) {
        const int bw = w >> (i + 1), bh = h >> (i + 1);
        // The widest step is only read.
        if ((!s->down[i].rtv && !makeTarget(s->down[i], bw, bh, DXGI_FORMAT_R11G11B10_FLOAT)) ||
            (i + 1 < kBloomSteps && !s->up[i].rtv &&
             !makeTarget(s->up[i], bw, bh, DXGI_FORMAT_R11G11B10_FLOAT)))
            return nullptr;
    }
    return s;
}

// Null when there are none in this picture, or when it failed.
Trails* RendererD3D11::trailsFor(const Picture& p)
{
    std::erase_if(trails_, [&](const auto& t) {
        // Another size is another picture, and without a trail it is over.
        return t->used + kKeepFrames < frame_ ||
               (t->view == p.view &&
                (t->w != p.width || t->h != p.height || !(p.style.trail > 0)));
    });
    if (!(p.style.trail > 0))
        return nullptr;

    Trails* t = nullptr;
    for (const auto& q : trails_)
        if (q->view == p.view)
            t = q.get();

    const bool fresh = !t;
    if (fresh) {
        auto made  = std::make_unique<Trails>();
        made->view = p.view;
        made->w    = p.width;
        made->h    = p.height;
        if (!makeTarget(made->now, (p.width + 1) / 2, (p.height + 1) / 2,
                        DXGI_FORMAT_R16G16B16A16_FLOAT) ||
            !makeTarget(made->old, (p.width + 1) / 2, (p.height + 1) / 2,
                        DXGI_FORMAT_R16G16B16A16_FLOAT))
            return nullptr;
        trails_.push_back(std::move(made));
        t = trails_.back().get();
    }
    if (fresh || !(p.dt > 0)) {
        const float black[4] = {0, 0, 0, 1};
        context_->ClearRenderTargetView(t->now.rtv.Get(), black);
        t->placed = false;
    }
    t->used = frame_;
    return t;
}

// `stride` above 0 makes a structured buffer with a view.
bool RendererD3D11::makeRoom(Stream& s, std::size_t count, UINT stride, UINT bind)
{
    if (s.buffer && s.room >= count)
        return true;
    s      = {};
    s.room = std::max<std::size_t>(count + count / 2, 256);

    const bool structured = bind == D3D11_BIND_SHADER_RESOURCE;
    const CD3D11_BUFFER_DESC desc(static_cast<UINT>(s.room * stride), bind, D3D11_USAGE_DYNAMIC,
                                  D3D11_CPU_ACCESS_WRITE,
                                  structured ? D3D11_RESOURCE_MISC_BUFFER_STRUCTURED : 0,
                                  structured ? stride : 0);
    if (!ok(device_->CreateBuffer(&desc, nullptr, &s.buffer)))
        return false;
    return !structured || ok(device_->CreateShaderResourceView(s.buffer.Get(), nullptr, &s.view));
}

// Discard should never wait, but a driver that is out of memory to hand out does.
bool RendererD3D11::map(ID3D11Buffer* buffer, D3D11_MAPPED_SUBRESOURCE& to)
{
    LARGE_INTEGER from, until, rate;
    QueryPerformanceFrequency(&rate);
    QueryPerformanceCounter(&from);
    const HRESULT hr = context_->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &to);
    QueryPerformanceCounter(&until);
    mapMs_ += 1000. * static_cast<double>(until.QuadPart - from.QuadPart) /
              static_cast<double>(rate.QuadPart);
    return ok(hr);
}

bool RendererD3D11::write(ID3D11Buffer* buffer, const void* data, std::size_t bytes)
{
    D3D11_MAPPED_SUBRESOURCE to{};
    if (!map(buffer, to))
        return false;
    std::memcpy(to.pData, data, bytes);
    context_->Unmap(buffer, 0);
    return true;
}

// Compiled shaders carry a hash of themselves after the four letters of their mark.
ID3D11PixelShader* RendererD3D11::backgroundFor(std::span<const std::uint8_t> code)
{
    if (code.size() < 32)
        return psHaze_.Get();

    Background b;
    std::copy_n(code.begin() + 4, b.hash.size(), b.hash.begin());
    for (const Background& known : backgrounds_)
        if (known.hash == b.hash)
            return known.shader ? known.shader.Get() : psHaze_.Get();

    const HRESULT hr = device_->CreatePixelShader(code.data(), code.size(), nullptr, &b.shader);
    if (isDeviceError(hr))
        lost_ = true;
    backgrounds_.push_back(b);
    return b.shader ? backgrounds_.back().shader.Get() : psHaze_.Get();
}

// ----------------------------------------------------------------- one frame

void RendererD3D11::fillConstants(const Picture& p, const Output& o, ID3D11RenderTargetView* target)
{
    const Style& s = p.style;
    const double t = std::isfinite(p.t) ? p.t : 0;
    Constants&   k = k_;
    k              = {};

    k.view[0]    = static_cast<float>(p.width);
    k.view[1]    = static_cast<float>(p.height);
    k.dist       = std::max(finite(s.dist, 2600), 1.f);
    k.time       = static_cast<float>(t);
    k.pitch      = finite(s.pitch, 0);
    k.yaw        = finite(s.yaw, 0);
    k.ox         = finite(s.ox, 0);
    k.oy         = finite(s.oy, 0);
    k.camX       = finite(s.camX, 0);
    k.camY       = finite(s.camY, 0);
    k.camZ       = finite(s.camZ, 0);
    k.roll       = finite(s.roll, 0);
    k.fogLen     = std::max(finite(s.fogLen, 1400), 1.f);
    k.focus      = finite(s.focus, 0);
    k.blur       = finite(s.blur, 0);
    k.dof        = std::max(finite(s.dof, 0), 0.f);
    k.dofMost    = std::clamp(finite(s.dofMost, 0), 0.f, 200.f);
    k.density    = std::max(finite(s.density, 1), 0.f);
    k.drift      = finite(s.drift, 1);
    k.clock      = static_cast<float>(t - std::floor(t / kClockPeriod) * kClockPeriod);
    k.haze0      = finite(s.haze0);
    k.haze1      = finite(s.haze1);
    k.bloom      = finite(s.bloom, 0);
    k.aberration = finite(s.aberration, 0);
    k.vignette   = finite(s.vignette, 0);
    k.scan       = finite(s.scan, 0);
    k.ambient    = std::clamp(finite(s.ambient, 1), 0.01f, 1.f);
    for (std::size_t i = 0; i < std::size(k.user); ++i)
        k.user[i] = finite(s.user[i], 0);

    // Without its finest step the bloom has one part of seven less light.
    if (firstBloom() > 0)
        k.bloom *= static_cast<float>(kBloomSteps) / (kBloomSteps - 1);
    k.particleStep = detail_ == Detail::Full ? 1 : 2;

    std::array<float, kLights> levels{};
    for (const Light& l : p.canvas.lights) {
        if (k.nLights == kLights)
            break;
        if (!finite(l.p) || !std::isfinite(l.r))
            continue;
        const float r      = std::max(l.r, 1.f);
        const V3    at     = onScreen(k, l.p);
        k.lpos[k.nLights]  = {at.x, at.y, r * at.z, 0};
        k.lcol[k.nLights]  = finite(l.c);
        if (k.ambient < 1)
            k.lcol[k.nLights] = k.lcol[k.nLights] * (1 / k.ambient);
        levels[static_cast<std::size_t>(k.nLights)] = k.ambient / std::clamp(finite(l.level, 1), 0.01f, 1.f);
        k.lat[k.nLights++] = {l.p.x, l.p.y, l.p.z, r};
    }

    for (const Shock& q : p.canvas.shocks) {
        if (k.nShocks == kShocks)
            break;
        const float push = q.power * std::exp(-q.age * q.decay);
        if (!finite(q.p) || !(q.age >= 0) || !std::isfinite(push) || !std::isfinite(q.speed) ||
            !(q.width > 0) || std::fabs(push) < 0.05f)
            continue;
        const V3    at          = onScreen(k, q.p);
        const float radius      = q.speed * q.age;
        k.shockAt[k.nShocks]    = {q.p.x, q.p.y, q.p.z, push};
        k.shockRing[k.nShocks]  = {radius, 1 / q.width, radius * at.z, 1 / (q.width * at.z)};
        k.shockEye[k.nShocks++] = {at.x, at.y, push * at.z, 0};
    }

    k.shafts      = std::max(finite(s.shafts, 0), 0.f);
    k.shaftLength = std::clamp(finite(s.shaftLength, 0.5f), 0.f, 1.f);
    if (k.shafts > 0) {
        std::array<std::pair<float, int>, kLights> bright{};
        for (int i = 0; i < k.nLights; ++i) {
            const Col& c                      = k.lcol[i];
            // As bright as it is without dimming, or the others would gain what it loses.
            bright[static_cast<std::size_t>(i)] = {
                std::max({c.r, c.g, c.b}) * k.lpos[i].z * levels[static_cast<std::size_t>(i)], i};
        }
        const auto end = bright.begin() + k.nLights;
        k.nShafts      = std::min(k.nLights, kShafts);
        std::partial_sort(bright.begin(), bright.begin() + k.nShafts, end, std::greater<>());
        const float best = k.nShafts > 0 ? bright[0].first : 0;
        // None that is dark. The weaker ones count for less.
        while (k.nShafts > 0 && !(bright[static_cast<std::size_t>(k.nShafts - 1)].first > 0))
            --k.nShafts;
        for (int i = 0; i < k.nShafts; ++i) {
            const auto& b = bright[static_cast<std::size_t>(i)];
            const F4&   l = k.lpos[b.second];
            k.shaft[i]    = {l.x / k.view[0] + 0.5f, l.y / k.view[1] + 0.5f, l.z / k.view[1],
                             b.first / best * (k.ambient / levels[static_cast<std::size_t>(b.second)])};
        }
    }

    // The share that is left follows the time, so the rate of frames does not matter.
    const float dt  = std::clamp(finite(p.dt, 0), 0.f, 10.f);
    k.trailKeep     = std::pow(std::clamp(finite(s.trail, 0), 0.f, 0.999f), dt);
    k.trailLoss     = 0.01f * dt;
    k.trailScale    = std::pow(std::max(1 + finite(s.trailZoom, 0), 0.05f), dt);
    k.trailShift[0] = finite(s.trailX, 0) * dt / k.view[0];
    k.trailShift[1] = finite(s.trailY, 0) * dt / k.view[1];

    D3D11_RENDER_TARGET_VIEW_DESC desc{};
    target->GetDesc(&desc);
    const bool wide    = desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;
    const bool encodes = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                         desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    k.outMode  = wide || encodes ? 1 : 0;
    k.outWhite = wide && o.hdr ? std::clamp(finite(o.sdrWhite, 80), 1.f, 10000.f) / 80 : 1;
    k.outPeak  = wide && o.hdr ? std::clamp(finite(o.peak, 1), 1.f, 100.f) : 1;
    k.outFade  = std::clamp(finite(o.fade, 1), 0.f, 1.f);
}

// The painter's order: shapes, with particles and the old trails in between.
void RendererD3D11::planDraws(const Picture& p, std::size_t shapes, Trails* trails)
{
    const Canvas& g = p.canvas;
    draws_.clear();

    // The trails lie where the things are that leave them, so panels in front hide
    // them. While nothing leaves any, they stay where they were.
    std::size_t trailsAt = shapes;
    if (trails) {
        if (g.trailsBefore != Canvas::kOnTop) {
            trails->before = g.trailsBefore;
            trails->placed = true;
        }
        if (trails->placed)
            trailsAt = std::min(trails->before, shapes);
    }

    order_.clear();
    for (std::size_t i = 0; i < g.bursts.size(); ++i)
        order_.push_back(i);
    // Indices settle equal places, so no stable sort with its buffer is needed.
    std::sort(order_.begin(), order_.end(), [&](std::size_t a, std::size_t b) {
        return g.bursts[a].before != g.bursts[b].before ? g.bursts[a].before < g.bursts[b].before
                                                        : a < b;
    });

    std::size_t at         = 0;
    const auto  shapesUpTo = [&](std::size_t to) {
        if (to > at)
            draws_.push_back({DrawCall::Kind::Shapes, static_cast<UINT>(at),
                              static_cast<UINT>(to - at)});
        at = std::max(at, to);
    };
    bool       pending   = trails != nullptr;
    const auto oldTrails = [&](std::size_t next) {
        if (pending && trailsAt <= next) {
            shapesUpTo(trailsAt);
            draws_.push_back({DrawCall::Kind::Trails, 0, 1});
            pending = false;
        }
    };

    int room = Canvas::kMostParticles;
    for (const std::size_t i : order_) {
        const Canvas::Burst& b      = g.bursts[i];
        const std::size_t    before = std::min(b.before, shapes);
        const int            count  = std::min(b.e.count, room);
        if (count <= 0 || !(b.e.life > 0))
            continue;
        room -= count;
        oldTrails(before);
        shapesUpTo(before);
        const UINT step = k_.particleStep;
        draws_.push_back({DrawCall::Kind::Particles, static_cast<UINT>(i),
                          (static_cast<UINT>(count) + step - 1) / step});
    }
    oldTrails(shapes);
    shapesUpTo(shapes);
}

bool RendererD3D11::uploadDraws(const Picture& p, std::size_t shapes, std::size_t trailing)
{
    const Canvas& g = p.canvas;

    if (const std::size_t all = shapes + trailing; all > 0) {
        if (!makeRoom(instances_, all, sizeof(Inst), D3D11_BIND_SHADER_RESOURCE))
            return false;
        D3D11_MAPPED_SUBRESOURCE to{};
        if (!map(instances_.buffer.Get(), to))
            return false;
        auto* out = static_cast<Inst*>(to.pData);
        std::copy_n(g.inst.data(), shapes, out);
        std::copy_n(g.trails.data(), trailing, out + shapes);
        context_->Unmap(instances_.buffer.Get(), 0);
    }

    if (!g.bursts.empty()) {
        if (!makeRoom(emitters_, g.bursts.size(), sizeof(EmitterData), D3D11_BIND_SHADER_RESOURCE))
            return false;
        D3D11_MAPPED_SUBRESOURCE to{};
        if (!map(emitters_.buffer.Get(), to))
            return false;
        auto* out = static_cast<EmitterData*>(to.pData);
        for (const Canvas::Burst& b : g.bursts) {
            const Emitter& e = b.e;
            *out++           = {e.at,
                                e.depth,
                                e.spreadX,
                                e.ball,
                                e.spreadY,
                                e.width,
                                e.curve.a,
                                e.from,
                                e.curve.b,
                                e.to,
                                e.curve.c,
                                e.along ? 1.f : 0.f,
                                e.curve.d,
                                e.pull,
                                e.velocity,
                                e.outward,
                                e.gravity,
                                e.swirl,
                                e.target,
                                e.wander,
                                e.drag,
                                e.life,
                                std::clamp(e.vary, 0.f, 0.95f),
                                e.age,
                                e.stagger,
                                e.size,
                                e.sizeEnd,
                                e.stretch,
                                e.color,
                                e.colorEnd,
                                e.twinkle,
                                static_cast<UINT>(e.seed),
                                static_cast<UINT>(e.seed >> 32),
                                e.lit ? 1.f : 0.f};
        }
        context_->Unmap(emitters_.buffer.Get(), 0);
    }

    // One number for each draw, and at the end the one for what leaves trails.
    firstOf_.clear();
    for (const DrawCall& d : draws_)
        firstOf_.push_back(d.first);
    firstOf_.push_back(static_cast<UINT>(shapes));
    return makeRoom(firsts_, firstOf_.size(), sizeof(UINT), D3D11_BIND_VERTEX_BUFFER) &&
           write(firsts_.buffer.Get(), firstOf_.data(), firstOf_.size() * sizeof(UINT));
}

void RendererD3D11::setTarget(ID3D11RenderTargetView* to, int w, int h)
{
    const D3D11_VIEWPORT port{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
    context_->OMSetRenderTargets(1, &to, nullptr);
    context_->RSSetViewports(1, &port);
}

void RendererD3D11::full(ID3D11RenderTargetView* to, int w, int h, ID3D11PixelShader* ps,
                         ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b,
                         ID3D11ShaderResourceView* c)
{
    // What was read last is often what is written now.
    ID3D11ShaderResourceView* const none[3] = {};
    ID3D11ShaderResourceView* const views[] = {a, b, c};
    context_->PSSetShaderResources(2, 3, none);
    setTarget(to, w, h);
    context_->PSSetShaderResources(2, 3, views);
    context_->IASetInputLayout(nullptr);
    context_->VSSetShader(vsFull_.Get(), nullptr, 0);
    context_->PSSetShader(ps, nullptr, 0);
    context_->Draw(3, 0);
}

void RendererD3D11::full(const Target& to, ID3D11PixelShader* ps, ID3D11ShaderResourceView* a,
                         ID3D11ShaderResourceView* b)
{
    full(to.rtv.Get(), to.w, to.h, ps, a, b);
}

void RendererD3D11::drawShapes(UINT call, const DrawCall& d)
{
    const bool shapes = d.kind == DrawCall::Kind::Shapes;
    context_->IASetInputLayout(shapes ? layoutInst_.Get() : layoutParticle_.Get());
    context_->VSSetShader(shapes ? vsInst_.Get() : vsParticle_.Get(), nullptr, 0);
    context_->PSSetShader(shapes ? psInst_.Get() : psParticle_.Get(), nullptr, 0);
    context_->DrawInstanced(6, d.count, 0, call);
}

void RendererD3D11::render(const Picture& p, const Output& o, ID3D11RenderTargetView* target)
{
    if (!target || p.width <= 0 || p.height <= 0 || p.width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        p.height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || lost())
        return;
    ++frame_;
    draw(p, o, target);
}

bool RendererD3D11::draw(const Picture& p, const Output& o, ID3D11RenderTargetView* target)
{
    mapMs_ = 0;
    ID3D11DeviceContext* const c = context_.Get();
    Sized* const               s = sizedFor(p.width, p.height);
    if (!s)
        return false;
    Trails* const trails = trailsFor(p);
    if (lost_)
        return false;

    const std::size_t shapes   = std::min(p.canvas.inst.size(), kMostInstances);
    const std::size_t trailing = trails ? std::min(p.canvas.trails.size(), kMostInstances) : 0;
    fillConstants(p, o, target);
    planDraws(p, shapes, trails);
    if (!uploadDraws(p, shapes, trailing) || !write(constants_.Get(), &k_, sizeof k_))
        return false;

    const int smaller      = detail_ == Detail::Full ? 1 : 2;
    const int divisor      = (p.style.fullBackground ? 1 : p.style.fineHaze ? 2 : 4) * smaller;
    const int shaftDivisor = firstBloom() > 0 ? 8 : 4;
    Target&   background   = p.style.fullBackground ? s->backgroundFull
                             : p.style.fineHaze     ? s->backgroundHalf
                                                    : s->background;
    if (divisor > 1 && !background.rtv &&
        !makeTarget(background, p.width / divisor, p.height / divisor,
                    DXGI_FORMAT_R16G16B16A16_FLOAT))
        return false;
    if (k_.nShafts > 0 && !s->shafts.rtv &&
        !makeTarget(s->shafts, p.width / shaftDivisor, p.height / shaftDivisor,
                    DXGI_FORMAT_R11G11B10_FLOAT))
        return false;

    // The host uses the same context, so nothing is taken for granted.
    ID3D11Buffer* const             buffers[]  = {constants_.Get(), passFull_.Get()};
    ID3D11SamplerState* const       samplers[] = {textSampler_.Get(), linearSampler_.Get()};
    ID3D11Buffer* const             vertices   = firsts_.buffer.Get();
    ID3D11ShaderResourceView* const letters    = atlas_.texture();
    const UINT                      stride = sizeof(UINT), offset = 0;
    c->VSSetConstantBuffers(0, 2, buffers);
    c->PSSetConstantBuffers(0, 2, buffers);
    c->PSSetSamplers(0, 2, samplers);
    c->RSSetState(raster_.Get());
    c->OMSetDepthStencilState(nullptr, 0);
    c->OMSetBlendState(nullptr, nullptr, ~0u);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->IASetVertexBuffers(0, 1, &vertices, &stride, &offset);
    c->VSSetShaderResources(0, 1, instances_.view.GetAddressOf());
    c->VSSetShaderResources(4, 1, emitters_.view.GetAddressOf());
    c->PSSetShaderResources(1, 1, &letters);

    timer_.begin(c);

    // ---- background
    ID3D11PixelShader* const look = backgroundFor(p.background);
    if (divisor == 1) {
        full(s->scene, look);
    } else {
        full(background, look);
        full(s->scene, psUp_.Get(), background.view.Get());
    }
    if (k_.ambient < 1) {
        c->OMSetBlendState(over_.Get(), nullptr, ~0u);
        full(s->scene, psDim_.Get(), nullptr);
        c->OMSetBlendState(nullptr, nullptr, ~0u);
    }
    timer_.mark(c, Timer::Background);

    // ---- trails: what is left of the old ones, for this picture, then the new ones
    // on top for the next. The brighter of the two wins, so that a thing that stands
    // still does not get brighter with every frame.
    if (trails) {
        std::swap(trails->now, trails->old);
        full(trails->now, psTrailOld_.Get(), trails->old.view.Get());
    }
    timer_.mark(c, Timer::Trail);

    // ---- shapes
    setTarget(s->scene.rtv.Get(), s->scene.w, s->scene.h);
    c->OMSetBlendState(over_.Get(), nullptr, ~0u);
    for (std::size_t i = 0; i < draws_.size(); ++i) {
        if (draws_[i].kind == DrawCall::Kind::Trails) {
            c->OMSetBlendState(add_.Get(), nullptr, ~0u);
            full(s->scene, psAdd_.Get(), trails->now.view.Get());
            c->OMSetBlendState(over_.Get(), nullptr, ~0u);
        } else {
            drawShapes(static_cast<UINT>(i), draws_[i]);
        }
    }
    if (trailing > 0) {
        ID3D11ShaderResourceView* const none = nullptr;
        c->PSSetShaderResources(2, 1, &none);
        setTarget(trails->now.rtv.Get(), trails->now.w, trails->now.h);
        c->VSSetConstantBuffers(1, 1, passHalf_.GetAddressOf());
        c->PSSetConstantBuffers(1, 1, passHalf_.GetAddressOf());
        c->OMSetBlendState(most_.Get(), nullptr, ~0u);
        drawShapes(static_cast<UINT>(draws_.size()),
                   {DrawCall::Kind::Shapes, 0, static_cast<UINT>(trailing)});
        c->VSSetConstantBuffers(1, 1, passFull_.GetAddressOf());
        c->PSSetConstantBuffers(1, 1, passFull_.GetAddressOf());
    }
    c->OMSetBlendState(nullptr, nullptr, ~0u);
    timer_.mark(c, Timer::Shapes);

    // ---- bloom
    const std::size_t finest = firstBloom();
    for (std::size_t i = finest; i < kBloomSteps; ++i)
        full(s->down[i], psDown_.Get(),
             i == finest ? s->scene.view.Get() : s->down[i - 1].view.Get());
    for (std::size_t i = kBloomSteps - 1; i-- > finest;)
        full(s->up[i], psUpAdd_.Get(),
             i + 2 == kBloomSteps ? s->down[i + 1].view.Get() : s->up[i + 1].view.Get(),
             s->down[i].view.Get());
    timer_.mark(c, Timer::Bloom);

    // ---- light shafts
    ID3D11ShaderResourceView* shaftView = nullptr;
    if (k_.nShafts > 0) {
        full(s->shafts, psShafts_.Get(), s->down[2].view.Get());
        shaftView = s->shafts.view.Get();
    }
    timer_.mark(c, Timer::Shafts);

    // ---- output. The card waits for a back buffer at the first write to it. All
    // before this goes to the card first, so that it is done by then, and the clear
    // takes the wait, so that it does not count as work.
    const float black[4] = {0, 0, 0, 1};
    c->Flush();
    c->ClearRenderTargetView(target, black);
    timer_.mark(c, Timer::Free);
    full(target, p.width, p.height, psFinal_.Get(), s->scene.view.Get(), s->up[finest].view.Get(),
         shaftView);
    timer_.mark(c, Timer::Final);
    timer_.end(c);

    // Nothing stays bound: the next frame writes to what this one has read.
    ID3D11ShaderResourceView* const none[6] = {};
    ID3D11RenderTargetView* const   noTarget = nullptr;
    c->PSSetShaderResources(0, 6, none);
    c->VSSetShaderResources(0, 6, none);
    c->OMSetRenderTargets(1, &noTarget, nullptr);
    return true;
}

void RendererD3D11::warmUp(std::span<const Picture> pictures, const Output& o)
{
    if (pictures.empty() || lost())
        return;
    // FP16 like the swap chain, because drivers build a shader for a format.
    Target target;
    if (!makeTarget(target, pictures[0].width, pictures[0].height,
                    DXGI_FORMAT_R16G16B16A16_FLOAT) ||
        !makeRoom(instances_, kUsualInstances, sizeof(Inst), D3D11_BIND_SHADER_RESOURCE))
        return;
    for (const Picture& p : pictures)
        render(p, o, target.rtv.Get());
    trails_.clear();

    const D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT, 0};
    ComPtr<ID3D11Query>    done;
    if (!ok(device_->CreateQuery(&desc, &done)))
        return;
    context_->End(done.Get());
    const ULONGLONG end = GetTickCount64() + kWarmUpMostMs;
    while (context_->GetData(done.Get(), nullptr, 0, 0) == S_FALSE && GetTickCount64() < end)
        Sleep(1);
    timer_.collect(context_.Get());
    timer_.forget();
}

bool RendererD3D11::renderToPixels(const Picture& p, std::vector<std::uint8_t>& bgra)
{
    if (p.width <= 0 || p.height <= 0 || p.width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        p.height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || lost())
        return false;

    if (!pixels_.rtv || !staging_ || pixels_.w != p.width || pixels_.h != p.height) {
        staging_.Reset();
        if (!makeTarget(pixels_, p.width, p.height, DXGI_FORMAT_B8G8R8A8_UNORM))
            return false;
        const CD3D11_TEXTURE2D_DESC desc(DXGI_FORMAT_B8G8R8A8_UNORM, static_cast<UINT>(p.width),
                                         static_cast<UINT>(p.height), 1, 1, 0, D3D11_USAGE_STAGING,
                                         D3D11_CPU_ACCESS_READ);
        if (!ok(device_->CreateTexture2D(&desc, nullptr, &staging_)))
            return false;
    }

    ++frame_;
    if (!draw(p, {}, pixels_.rtv.Get()))
        return false;

    context_->CopyResource(staging_.Get(), pixels_.texture.Get());
    D3D11_MAPPED_SUBRESOURCE from{};
    if (!ok(context_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &from)))
        return false;
    const std::size_t row = static_cast<std::size_t>(p.width) * 4;
    bgra.resize(row * static_cast<std::size_t>(p.height));
    for (int y = 0; y < p.height; ++y)
        std::memcpy(bgra.data() + row * static_cast<std::size_t>(y),
                    static_cast<const std::uint8_t*>(from.pData) +
                        static_cast<std::size_t>(from.RowPitch) * static_cast<std::size_t>(y),
                    row);
    context_->Unmap(staging_.Get(), 0);
    return true;
}

std::uint64_t RendererD3D11::videoMemory() const
{
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (!adapter_ ||
        FAILED(adapter_->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
        return 0;
    return info.CurrentUsage;
}

} // namespace

int gpuPriority()
{
    wchar_t     text[8] = {};
    const DWORD n       = GetEnvironmentVariableW(L"WETWARE_GPU_PRIORITY", text, ARRAYSIZE(text));
    if (n == 0 || n >= ARRAYSIZE(text))
        return kGpuPriority;
    wchar_t*   end   = nullptr;
    const long value = std::wcstol(text, &end, 10);
    return end != text && *end == 0 && value >= -7 && value <= 7 ? static_cast<int>(value)
                                                                  : kGpuPriority;
}

std::unique_ptr<Renderer> Renderer::create(std::shared_ptr<Fonts> fonts, IDXGIAdapter* adapter,
                                           Kind kind, bool debug)
{
    // Fonts::load is the only maker of Fonts.
    auto set = std::dynamic_pointer_cast<FontSet>(std::move(fonts));
    if (!set)
        return nullptr;
    auto r = std::make_unique<RendererD3D11>();
    return r->init(std::move(set), adapter, kind, debug) ? std::move(r) : nullptr;
}

} // namespace cx::wet
