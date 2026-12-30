#include "looks/symbiont/parts.h"

#include <array>

namespace cx::wet::symbiont {

void organ(Solids& s, V3 at, float R, const matter::Axes&, const OrganLook&)
{
    s.ball(at, R, {.color = {.3f, .12f, .3f, 1}, .rough = .3f, .kind = static_cast<float>(Skin::Organ)}, true);
}

void bud(Solids& s, V3 at, float r, const matter::Axes&, const OrganLook&)
{
    s.ball(at, r, {.color = {.3f, .2f, .3f, 1}, .rough = .3f, .kind = static_cast<float>(Skin::Bud)}, true);
}

void pod(Solids& s, V3 at, float r, const matter::Axes& a, int, int, const OrganLook& l) { bud(s, at, r, a, l); }

void stalk(Solids& s, const Curve& k, const StalkLook& l)
{
    std::array<V3, 9> pts{};
    for (std::size_t i = 0; i < pts.size(); ++i)
        pts[i] = k.at(l.grown * static_cast<float>(i) / 8);
    s.tube(pts, 8, {.color = {.3f, .15f, .3f, 1}, .rough = .3f, .kind = static_cast<float>(Skin::Stalk)},
           [&](float t) { return l.r0 + (l.r1 - l.r0) * t; });
}

} // namespace cx::wet::symbiont
