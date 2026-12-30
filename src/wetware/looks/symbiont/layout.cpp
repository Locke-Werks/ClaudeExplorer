#include "looks/symbiont/parts.h"

#include <algorithm>
#include <cmath>

namespace cx::wet::symbiont {

V3 sporeAt(Key key, float age, float R, float M)
{
    const float in = 1.12f * R, u = sat(age / 3600);
    const float r  = std::sqrt(in * in + (M * M - in * in) * u);
    const float a  = kTau * h01(key);
    return {r * std::cos(a), r * std::sin(a), 0};
}

float sporeSize(std::size_t nodes, float R, float M)
{
    const float area = M * M - R * R;
    return std::clamp(.42f * std::sqrt(area / static_cast<float>(nodes + 8)), 3.f, 15.f);
}

bool layout(LayoutTask& task, Layout& out)
{
    out.scale = task.previous ? task.previous->scale : task.fitScale(1, 1, 1);
    const float W = task.W / out.scale, H = task.H / out.scale;
    const auto  n = task.sessions.size();
    for (std::size_t k = 0; k < n; ++k) {
        const Session& s = task.scene.sessions[static_cast<std::size_t>(task.sessions[k])];
        Place          p;
        p.key           = s.key;
        p.x             = W * ((static_cast<float>(k) + .5f) / static_cast<float>(n) - .5f);
        p.hw            = W / static_cast<float>(n) / 2;
        p.hh            = H / 2;
        p.v[kOrganR]    = 90;
        p.v[kMantleR]   = 240;
        p.v[kChamberX]  = p.x;
        p.v[kNameX]     = -80;
        p.v[kNameY]     = 130;
        p.v[kNameSize]  = 24;
        p.v[kNameW]     = 160;
        out.sessions.push_back(p);
    }
    for (const Wanted& w : task.wanted)
        out.panels.push_back(placeFor(w));
    return true;
}

} // namespace cx::wet::symbiont
