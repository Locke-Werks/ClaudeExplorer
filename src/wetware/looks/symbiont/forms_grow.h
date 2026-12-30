#pragma once

#include "looks/symbiont/parts.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

// What the bodies of nodes grow from. Here x is right, y UP and z towards the viewer;
// Grower turns that into the axes of the look when it writes a vertex.
//
// A vertex says to node.hlsli: uv.x is the glow, and 2 more in a coarse form. uv.y is the
// part, and .1 to .9 in it from the root to the end.
namespace cx::wet::symbiont {

// The same part means the same matter in every kind, and node.hlsli moves by them.
enum Part { kFlesh = 0, kLamp = 1, kBone = 2, kThroat = 3 };

struct P2 {
    float x, y;
};
// Columns around or across and rows along. None in a coarse form leaves the piece out.
struct Res {
    int u, v;
};

inline V3    pol(float a, float r, float z = 0) { return {r * std::sin(a), r * std::cos(a), z}; }
inline float step(float a, float b, float x)
{
    const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
inline float bell(float x, float w) { return std::exp(-x * x / (w * w)); }
inline float sqr(float x) { return x * x; }

// Turned so that what looks up leans towards the viewer.
inline V3 lean(V3 p, float a)
{
    const float c = std::cos(a), s = std::sin(a);
    return {p.x, p.y * c - p.z * s, p.y * s + p.z * c};
}
inline V3 roll(V3 p, float a)   // clockwise
{
    const float c = std::cos(a), s = std::sin(a);
    return {p.x * c + p.y * s, p.y * c - p.x * s, p.z};
}
inline V3 yaw(V3 p, float a)
{
    const float c = std::cos(a), s = std::sin(a);
    return {p.x * c + p.z * s, p.y, p.z * c - p.x * s};
}

// Smooth through all points, evenly by their number.
template <std::size_t N> P2 through(const P2 (&p)[N], float t)
{
    const float x = std::clamp(t, 0.f, 1.f) * static_cast<float>(N - 1);
    const int   n = static_cast<int>(N), i = std::min(static_cast<int>(x), n - 2);
    const float f = x - static_cast<float>(i);
    const auto  q = [&](int k) { return p[static_cast<std::size_t>(std::clamp(k, 0, n - 1))]; };
    const auto  c = [&](float a, float b, float d, float e) {
        return b + .5f * f * (d - a + f * (2 * a - 5 * b + 4 * d - e + f * (3 * (b - d) + e - a)));
    };
    const P2 a = q(i - 1), b = q(i), d = q(i + 1), e = q(i + 2);
    return {c(a.x, b.x, d.x, e.x), c(a.y, b.y, d.y, e.y)};
}
template <std::size_t N> V3 way(const P2 (&p)[N], float t)
{
    const P2 a = through(p, t);
    return {a.x, a.y, 0};
}

// Uneven, -1 to 1, without a grid.
inline float lump(V3 p, float f)
{
    return (std::sin(p.x * f + 1.3f * std::sin(p.y * f * .9f + .7f)) +
            std::sin(p.y * f * 1.1f + 1.7f * std::sin(p.z * f * .8f + 2.f)) +
            std::sin(p.z * f * .95f + 1.1f * std::sin(p.x * f * 1.05f + 4.f))) / 3;
}

// 0 at both ends of a limb and 1 between, round over the lengths a and b.
inline float ends(float t, float a, float b)
{
    const float x = a > 0 && t < a ? 1 - t / a : b > 0 && t > 1 - b ? 1 - (1 - t) / b : 0.f;
    return std::sqrt(std::max(0.f, 1 - x * x));
}

class Grower {
public:
    Grower(Form& f, bool fine, float dense = 1) : fine(fine), f_(f), dense_(dense) {}

    const bool fine;
    int        part  = kFlesh;
    bool       along = false;   // uv.y runs along the piece, not with the height
    float      warp  = .035f;   // how crooked everything is

    // A skin over u and v from 0 to 1, u goes around. at(u, v) is asked a little beyond
    // both ends of u.
    template <class At, class Glow> void skin(Res many, Res few, At at, Glow glow)
    {
        Res r = fine ? many : few;
        if (r.u < 1 || r.v < 1)
            return;
        // What is thin already keeps its columns.
        if (r.u > 8)
            r.u = std::max(8, static_cast<int>(std::lround(static_cast<float>(r.u) * dense_)));
        if (r.v > 8)
            r.v = std::max(8, static_cast<int>(std::lround(static_cast<float>(r.v) * dense_)));
        const auto  base = static_cast<std::uint32_t>(f_.vertices.size());
        const float du = .35f / static_cast<float>(r.u), dv = .35f / static_cast<float>(r.v);
        for (int j = 0; j <= r.v; ++j)
            for (int i = 0; i <= r.u; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(r.u);
                const float v = static_cast<float>(j) / static_cast<float>(r.v);
                // At a pole all u are one point, so the slope is taken beside it.
                const float w = std::clamp(v, dv, 1 - dv);
                const V3    p = grown(at(u, v));
                const V3    n = matter::cross(grown(at(u + du, w)) - grown(at(u - du, w)),
                                              grown(at(u, w + dv)) - grown(at(u, w - dv)));
                put(p, norm(n), glow(u, v), along ? v : .5f + .5f * p.y);
            }
        f_.weave(base, r.u + 1, r.v + 1);
    }

    // A limb along curve(t) with the radius r(t, angle): angle 0 lies in the picture plane,
    // a quarter turn looks along `ref`, where the limb is `flat` times as thick. One column
    // in a coarse form makes it a ribbon.
    template <class C, class R, class G>
    void limb(Res many, Res few, C curve, R r, G glow, float flat = 1, V3 ref = {0, 0, 1})
    {
        const bool ribbon = (fine ? many : few).u == 1;
        const auto at     = [&](float u, float v) {
            const float t    = denser(v);
            const V3    c    = curve(t);
            const V3    d    = norm(curve(std::min(1.f, t + .01f)) - curve(std::max(0.f, t - .01f)));
            const V3    side = norm(matter::cross(d, ref)), up = matter::cross(side, d);
            if (ribbon)
                return c + side * ((2 * u - 1) * r(t, 0.f));
            const float a = kTau * u, q = r(t, a);
            return c + side * (q * std::cos(a)) + up * (q * flat * std::sin(a));
        };
        skin(many, few, at, [&](float u, float v) { return glow(denser(v), kTau * u); });
    }

    // A ball with half sizes `r`, pushed out by push(dir), around the pole `axis`.
    template <class Push, class G>
    void ball(Res many, Res few, V3 c, V3 r, Push push, G glow, V3 axis = {0, 1, 0})
    {
        const V3   a = norm(axis), h = std::fabs(a.z) < .9f ? V3{0, 0, 1} : V3{1, 0, 0};
        const V3   x = norm(matter::cross(a, h)), z = matter::cross(x, a);
        const auto dir = [=](float u, float v) {
            const float s = std::sin(kPi * v), b = kTau * u;
            return a * -std::cos(kPi * v) + x * (s * std::cos(b)) + z * (s * std::sin(b));
        };
        skin(many, few, [&](float u, float v) {
            const V3    d = dir(u, v);
            const float k = push(d);
            return c + V3{d.x * r.x * k, d.y * r.y * k, d.z * r.z * k};
        }, [&](float u, float v) { return glow(dir(u, v)); });
    }
    void bead(V3 c, float r, float glow, Res many = {16, 10}, Res few = {5, 3})
    {
        ball(many, few, c, {r, r, r}, [](V3) { return 1.f; }, [=](V3) { return glow; });
    }

    // Around the axis y: profile(v) gives radius and height, wide(angle, v) widens it, and
    // set(p) puts it into place.
    template <class Profile, class Wide, class Set, class G>
    void turned(Res many, Res few, Profile profile, Wide wide, Set set, G glow)
    {
        skin(many, few, [&](float u, float v) {
            const P2    q = profile(v);
            const float a = kTau * u, k = std::max(q.x, 0.f) * wide(a, v);
            return set(V3{k * std::sin(a), q.y, k * std::cos(a)});
        }, [&](float u, float v) { return glow(kTau * u, v); });
    }

    // One flat triangle, for what has facets.
    void facet(V3 a, V3 b, V3 c, float ga, float gb, float gc)
    {
        const auto base = static_cast<std::uint32_t>(f_.vertices.size());
        const V3   n    = norm(matter::cross(b - a, c - a));
        put(a, n, ga, .5f + .5f * a.y);
        put(b, n, gb, .5f + .5f * b.y);
        put(c, n, gc, .5f + .5f * c.y);
        for (std::uint32_t k = 0; k < 3; ++k)
            f_.indices.push_back(base + k);
    }

private:
    // More rows near both ends, where limbs are round.
    static float denser(float v) { return std::clamp(v - .09f * std::sin(kTau * v), 0.f, 1.f); }
    V3           grown(V3 p) const
    {
        return p + V3{lump({p.y, p.z, p.x}, 2.7f), lump({p.z + 1, p.x, p.y}, 2.7f), lump({p.x, p.y, p.z + 2}, 2.7f)} * warp;
    }
    void put(V3 p, V3 n, float glow, float up)
    {
        SolidVertex x;
        x.p = {p.x, -p.y, -p.z};
        x.n = {n.x, -n.y, -n.z};
        x.u = std::clamp(glow, 0.f, 1.f) + (fine ? 0.f : 2.f);
        x.v = static_cast<float>(part) + .1f + .8f * std::clamp(up, 0.f, 1.f);
        f_.vertices.push_back(x);
    }

    Form& f_;
    float dense_;
};

// By kind, in forms_calls.cpp and forms_life.cpp.
void growRead(Grower& g);
void growEdit(Grower& g);
void growWrite(Grower& g);
void growSearch(Grower& g);
void growShell(Grower& g);
void growBackground(Grower& g);
void growMonitor(Grower& g);
void growWeb(Grower& g);
void growMcp(Grower& g);
void growSkill(Grower& g);
void growSpawn(Grower& g);
void growSend(Grower& g);
void growTasks(Grower& g);
void growPlan(Grower& g);
void growQuestion(Grower& g);
void growWakeup(Grower& g);
void growTool(Grower& g);
void growPrompt(Grower& g);
void growQueued(Grower& g);
void growTold(Grower& g);
void growSays(Grower& g);
void growThinks(Grower& g);
void growStarts(Grower& g);
void growTurnEnds(Grower& g);
void growNotice(Grower& g);
void growPermission(Grower& g);
void growDenied(Grower& g);
void growInterrupt(Grower& g);
void growError(Grower& g);
void growCompaction(Grower& g);
void growModel(Grower& g);
void growMode(Grower& g);
void growHook(Grower& g);
void growContext(Grower& g);
void growFileChange(Grower& g);
void growPlace(Grower& g);
void growConfig(Grower& g);
void growElicit(Grower& g);
void growOther(Grower& g);

} // namespace cx::wet::symbiont
