#include "draw/core.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cx::wet {
namespace {

struct P2 {
    float x = 0, y = 0;
};
using Shape4 = std::array<P2, 4>;

// The same camera as in common.hlsli.
P2 project(const Style& s, V3 p)
{
    p = {p.x - s.camX, p.y - s.camY, p.z - s.camZ};
    const float cy = std::cos(s.yaw), sy = std::sin(s.yaw);
    p = {p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
    const float cp = std::cos(s.pitch), sp = std::sin(s.pitch);
    p = {p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp};
    const float cr = std::cos(s.roll), sr = std::sin(s.roll);
    p = {p.x * cr - p.y * sr, p.x * sr + p.y * cr, p.z};
    const float k = s.dist / std::max(s.dist + p.z, 60.f);
    return {p.x * k + s.ox, p.y * k + s.oy};
}

// How far apart two convex shapes are, below 0 how deep they overlap.
float gapBetween(const Shape4& a, const Shape4& b)
{
    float best = -1e9f;
    for (const Shape4* s : {&a, &b}) {
        for (std::size_t e = 0; e < 4; ++e) {
            const P2 p = (*s)[e], q = (*s)[(e + 1) % 4];
            float    nx = q.y - p.y, ny = p.x - q.x;
            const float l = std::sqrt(nx * nx + ny * ny) + 1e-6f;
            nx /= l;
            ny /= l;
            float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
            for (const P2& v : a) {
                a0 = std::min(a0, v.x * nx + v.y * ny);
                a1 = std::max(a1, v.x * nx + v.y * ny);
            }
            for (const P2& v : b) {
                b0 = std::min(b0, v.x * nx + v.y * ny);
                b1 = std::max(b1, v.x * nx + v.y * ny);
            }
            best = std::max(best, std::max(b0 - a1, a0 - b1));
        }
    }
    return best;
}

} // namespace

CheckResult checkClaims(const Canvas& g, const Style& s, float W, float H, float ui)
{
    constexpr float kSlack = 1.5f;   // a shared edge is not an overlap

    std::vector<Shape4> all;
    for (const Claim& c : g.claims)
        all.push_back({project(s, c.c[0]), project(s, c.c[1]), project(s, c.c[2]),
                       project(s, c.c[3])});

    CheckResult r;
    r.areas = static_cast<int>(all.size());

    const float  x0 = -W / 2, y0 = -H / 2, h = LayoutTask::kStreamH * ui;
    const Shape4 top{{{x0, y0}, {x0 + W * .75f, y0}, {x0 + W * .75f, y0 + h}, {x0, y0 + h}}};

    for (std::size_t i = 0; i < all.size(); ++i) {
        for (std::size_t j = i + 1; j < all.size(); ++j)
            if (const float d = gapBetween(all[i], all[j]); d < -kSlack)
                r.problems.push_back("areas " + std::to_string(i) + " and " + std::to_string(j) +
                                     " overlap by " + std::to_string(static_cast<int>(-d)));
        if (const float d = gapBetween(all[i], top); d < -kSlack)
            r.problems.push_back("area " + std::to_string(i) + " reaches into the stream by " +
                                 std::to_string(static_cast<int>(-d)));
        for (const P2& v : all[i]) {
            if (v.x < x0 - kSlack || v.x > -x0 + kSlack || v.y < y0 - kSlack || v.y > -y0 + kSlack) {
                r.problems.push_back("area " + std::to_string(i) + " leaves the picture at " +
                                     std::to_string(static_cast<int>(v.x)) + "," +
                                     std::to_string(static_cast<int>(v.y)));
                break;
            }
        }
    }
    return r;
}

} // namespace cx::wet
