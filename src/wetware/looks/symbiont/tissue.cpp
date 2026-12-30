#include "looks/symbiont/parts.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace cx::wet::symbiont {
namespace {

constexpr std::size_t kMostCords = 24;

// The mantles lie about 45 above the plane kFloorZ = 200 of tissue_common.hlsli.
constexpr float kOnFlesh = (kDist + 155) / kDist;

// Thick vessels from organ to organ, as few as join all of them, and the shortest. Two
// numbers of four for each, see cords() in bake.hlsl.
std::vector<Vec4> cords(std::span<const Vec4> organs)
{
    struct End {
        float x, y, R, seed;
    };
    std::vector<End> open;
    for (std::size_t i = 0; i + kOrganStride <= organs.size(); i += kOrganStride)
        open.push_back({organs[i + 1].x, organs[i + 1].y, organs[i + 1].z, organs[i + 4].z});
    std::vector<Vec4> out;
    if (open.empty())
        return out;
    std::vector<End> joined{open.front()};
    open.erase(open.begin());
    while (!open.empty() && out.size() < 2 * kMostCords) {
        std::size_t from = 0, to = 0;
        float       best = 1e30f;
        for (std::size_t j = 0; j < joined.size(); ++j)
            for (std::size_t k = 0; k < open.size(); ++k) {
                const float d = std::hypot(joined[j].x - open[k].x, joined[j].y - open[k].y);
                if (d < best) {
                    best = d;
                    from = j;
                    to   = k;
                }
            }
        const End   a = joined[from], b = open[to];
        const float seed = a.seed + b.seed;
        out.push_back({a.x, a.y, b.x, b.y});
        out.push_back({.10f * std::sin(seed * 37), seed * 6.28f, std::clamp(.085f * (a.R + b.R), 6.f, 15.f), 0});
        joined.push_back(b);
        open.erase(open.begin() + static_cast<std::ptrdiff_t>(to));
    }
    return out;
}

} // namespace

void tissue(Frame& f, Solids& s, std::span<const Vec4> organs, std::span<const Vec4> buds)
{
    // Everything stands around z = 0 and is drawn here on the flesh behind it: where the
    // resting camera sees it there. Lengths grow with it, so that spores lie in their mantle.
    std::vector<Vec4> onFlesh(organs.begin(), organs.end()), budsOn(buds.begin(), buds.end());
    const auto        put = [](Vec4& v) {
        v = {v.x * kOnFlesh, v.y * kOnFlesh, v.z * kOnFlesh, v.w * kOnFlesh};
    };
    for (std::size_t i = 0; i + kOrganStride <= onFlesh.size(); i += kOrganStride) {
        put(onFlesh[i]);
        put(onFlesh[i + 1]);
    }
    for (std::size_t i = 0; i + kBudStride <= budsOn.size(); i += kBudStride) {
        const float here = budsOn[i].w;
        put(budsOn[i]);
        budsOn[i].w = here;
    }
    organs                          = onFlesh;
    buds                            = budsOn;
    const std::vector<Vec4> vessels = cords(organs);

    const float first = 3, afterOrgans = first + static_cast<float>(organs.size());
    const Vec4  head[3] = {
        {static_cast<float>(organs.size() / kOrganStride), static_cast<float>(buds.size() / kBudStride), first,
          afterOrgans},
        {f.W / 2, f.H / 2, static_cast<float>(std::fmod(f.t, 1024.0)), 0},
        {LayoutTask::kStreamH, f.quiet, afterOrgans + static_cast<float>(buds.size()),
          static_cast<float>(vessels.size() / 2)}};
    s.push(head);
    s.push(organs);
    s.push(buds);
    s.push(vessels);

    // The first is drawn once. It has to be the first: the second reads it.
    s.bakes[0]    = {.w = 1024, .h = 1024, .version = 1, .mips = true};
    const float w = std::min(f.W * s.unit() / 2, 1100.f);
    s.bakes[1]    = {.w = static_cast<int>(w), .h = static_cast<int>(w * f.H / f.W), .version = 0, .mips = true};

    // The bloom adds the picture to itself at seven sizes, so little of it goes a long way.
    // Shade at the edges and haze belong to the tissue itself.
    f.style.fullBackground = true;
    f.style.bloom          = .045f;
    f.style.vignette       = .22f;
    f.style.aberration     = 0;
    f.style.scan           = 0;
    f.style.haze0 = f.style.haze1 = {};
}

} // namespace cx::wet::symbiont
