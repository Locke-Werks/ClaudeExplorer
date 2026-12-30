#include "looks/symbiont/organs_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>

// Organs, subagents, task lists and stalks. Their bodies are in organs_mesh.cpp, their
// movement and matter in organ.hlsli. What one is like now goes into Solids::data, and
// Mat::p[0] says where.
namespace cx::wet::symbiont {
namespace {

// Has to match orgState in organ.hlsli.
int state(Solids& s, const OrganLook& l, const Marks& m, bool simple)
{
    const std::array<Vec4, 8> v{{{l.beat, l.work, l.red, l.calm},
                                 {l.glow, l.seed, l.shrivel, l.time},
                                 m.dome,
                                 m.valve[0],
                                 m.valve[1],
                                 m.valve[2],
                                 m.ribs,
                                 {m.flank.x, m.flank.y, m.flank.z, simple ? 1.f : 0.f}}};
    return s.push(v);
}

Mat matter(Skin kind, int at)
{
    Mat m;
    m.color = {.16f, .07f, .24f, 1};
    m.rough = .24f;
    m.soft  = .6f;
    m.kind  = static_cast<float>(kind);
    m.p[0]  = static_cast<float>(at);
    return m;
}

// The same session always has the same form.
int formOf(float seed, int forms) { return std::clamp(static_cast<int>(seed * static_cast<float>(forms)), 0, forms - 1); }

} // namespace

void organ(Solids& s, V3 at, float R, const matter::Axes& a, const OrganLook& l)
{
    const Body b = organBody(s, formOf(l.seed, kOrganForms), R * s.unit() < 110);
    s.mesh(b.mesh, at, a, V3{1, 1, 1} * R, matter(Skin::Organ, state(s, l, b.marks, false)), true);
}

void bud(Solids& s, V3 at, float r, const matter::Axes& a, const OrganLook& l)
{
    const Body b = budBody(s, formOf(l.seed, kBudForms));
    s.mesh(b.mesh, at, a, V3{1, 1, 1} * r, matter(Skin::Bud, state(s, l, b.marks, true)), true);
}

void pod(Solids& s, V3 at, float r, const matter::Axes& a, int beads, int done, const OrganLook& l)
{
    const int look = state(s, l, {}, true);
    s.mesh(podHusk(s), at, a, V3{1, 1, 1} * r, matter(Skin::Bud, look), true);

    // More than there is room for: each pea then stands for several.
    constexpr int kMost = 24;
    const int     shown = std::min(beads, kMost);
    const float   ready = beads > 0 ? static_cast<float>(done) * static_cast<float>(shown) / static_cast<float>(beads) : 0;
    const float   gap   = 1.8f / static_cast<float>(std::max(shown, 5));
    for (int i = 0; i < shown; ++i) {
        const float t    = gap * (static_cast<float>(i) - .5f * static_cast<float>(shown - 1));
        const float size = std::min(.47f * gap * kPodSpan * kPodR, .74f * podWidth(t));
        Mat         m    = matter(Skin::Bud, look);
        m.p[1]           = std::clamp(ready - static_cast<float>(i), 0.f, 1.f);
        m.p[2]           = done < beads && i == static_cast<int>(ready) ? 1.f : 0.f;   // the one that is worked on
        m.p[3]           = static_cast<float>(i);
        const V3 p       = podAt(t) + V3{0, 0, -.25f * size};
        s.mesh(podPea(s), a.at(at, p.x * r, p.y * r, p.z * r), a, V3{1, 1, 1} * (size * r), m, true);
    }
}

void stalk(Solids& s, const Curve& k, const StalkLook& l)
{
    if (l.grown <= .001f)
        return;
    const std::array<Vec4, 5> v{{{k.a.x, k.a.y, k.a.z, l.r0},
                                 {k.b.x, k.b.y, k.b.z, l.r1},
                                 {k.c.x, k.c.y, k.c.z, l.light},
                                 {k.d.x, k.d.y, k.d.z, 0},
                                 {l.hue.r, l.hue.g, l.hue.b, 0}}};
    Mat m   = matter(Skin::Stalk, s.push(v));
    m.p[1]  = l.grown;
    m.p[2]  = l.bead;
    m.p[3]  = l.flow;
    s.mesh(stalkBody(s), {}, matter::Axes{}, {1, 1, 1}, m, true);
}

} // namespace cx::wet::symbiont
