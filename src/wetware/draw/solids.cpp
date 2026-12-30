#include "draw/solids.h"

#include <atomic>

namespace cx::wet {
namespace {

// Pictures. Two monitors with another layout each share one Solids.
constexpr std::uint64_t kKeepPictures = 120;

bool filled(const std::vector<Solid>& l) { return !l.empty(); }

} // namespace

MeshPtr makeMesh(Form form)
{
    static std::atomic<std::uint64_t> next{1};
    auto                              m = std::make_shared<Mesh>();
    m->form                             = std::move(form);
    m->id                               = next++;
    return m;
}

void Solids::begin(float unit)
{
    unit_ = unit;
    for (auto& l : opaque)
        l.clear();
    for (auto& l : glass)
        l.clear();
    for (Free* f : {&form, &glassForm}) {
        f->form.clear();
        f->mats.clear();
    }
    groups.clear();
    glassGroups.clear();
    data.clear();
    bakes   = {};
    glassAt = kNoGlass;
    studio  = {};
    level   = 1;
    used_   = false;
    ++frame_;
    std::erase_if(kept_, [&](const auto& k) { return k.second.used + kKeepPictures < frame_; });
}

bool Solids::any() const
{
    return std::any_of(opaque.begin(), opaque.end(), filled) || std::any_of(glass.begin(), glass.end(), filled) ||
           !form.form.indices.empty() || !glassForm.form.indices.empty() || !groups.empty() || !glassGroups.empty();
}

void Solids::fill(Solid& s, const Mat& m) const
{
    s.color = m.color;
    s.rough = m.rough;
    s.metal = m.metal;
    s.emit  = m.emit;
    s.soft  = m.soft;
    s.kind  = m.kind;
    s.scale = m.scale;
    s.level = level;
    std::copy(std::begin(m.p), std::end(m.p), std::begin(s.p));
}

Solid& Solids::put(std::vector<Solid>& to, float mesh, V3 c, const matter::Axes& a, float hx, float hy, float hz,
                   float round, float taper, const Mat& m) const
{
    Solid s{};
    fill(s, m);
    s.o     = c;
    s.mesh  = mesh;
    s.ux    = a.x;
    s.uy    = a.y;
    s.uz    = a.z;
    s.hx    = hx;
    s.hy    = hy;
    s.hz    = hz;
    s.round = mesh == 2 ? round : std::min({round, hx, hy, hz});
    s.taper = taper;
    to.push_back(s);
    return to.back();
}

std::uint32_t Solids::material(const Mat& m, bool isGlass)
{
    Free& f = isGlass ? glassForm : form;
    put(f.mats, 3, {}, {}, 1, 1, 1, 0, 0, m);
    return static_cast<std::uint32_t>(f.mats.size() - 1);
}

Solid& Solids::mesh(const MeshPtr& m, V3 o, const matter::Axes& a, V3 size, const Mat& mat, bool bent, bool isGlass)
{
    auto& all = isGlass ? glassGroups : groups;
    auto  g   = std::find_if(all.rbegin(), all.rend(),
                             [&](const Group& q) { return q.mesh == m && q.shadow == mat.shadow; });
    if (g == all.rend()) {
        all.push_back({m, mat.shadow, {}});
        g = all.rbegin();
    }
    return put(g->solids, bent ? 4.f : 3.f, o, a, size.x, size.y, size.z, 0, 0, mat);
}

} // namespace cx::wet
