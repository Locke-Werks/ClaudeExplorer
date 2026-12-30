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

// ------------------------------------------------------------ solids before text

using matter::dot;

// As clipPos in common.hlsli: letters win against what is nearer by less than this share.
constexpr float kNearer = 1 / 1.0012f;
constexpr float kNear   = .08f;   // nearer to the eye than this share nothing is drawn

V3 eyeOf(const Style& s)
{
    V3          p{0, 0, -s.dist};
    const float cr = std::cos(s.roll), sr = std::sin(s.roll);
    p              = {p.x * cr + p.y * sr, -p.x * sr + p.y * cr, p.z};
    const float cp = std::cos(s.pitch), sp = std::sin(s.pitch);
    p              = {p.x, p.y * cp + p.z * sp, -p.y * sp + p.z * cp};
    const float cy = std::cos(s.yaw), sy = std::sin(s.yaw);
    return V3{p.x * cy - p.z * sy, p.y, p.x * sy + p.z * cy} + V3{s.camX, s.camY, s.camZ};
}

// Where text may be: a point of an area, looked at from the eye.
struct Look1 {
    V3          to;      // from the eye, in pixels
    P2          at;      // in the picture
    std::size_t area = 0;
};

// Whether the way from `e` to `e + d` runs into the solid before it is nearly there. All
// in look units.
bool meets(const Solid& s, V3 e, V3 d)
{
    const V3    r = e - s.o;
    const V3    o{dot(r, s.ux), dot(r, s.uy), dot(r, s.uz)}, v{dot(d, s.ux), dot(d, s.uy), dot(d, s.uz)};
    const int   mesh = static_cast<int>(s.mesh + .5f);
    float       t0 = kNear, t1 = kNearer;
    const auto  slab = [&](float at, float to, float half) {
        if (std::fabs(to) < 1e-6f)
            return std::fabs(at) <= half;
        const float a = (-half - at) / to, b = (half - at) / to;
        t0 = std::max(t0, std::min(a, b));
        t1 = std::min(t1, std::max(a, b));
        return t0 < t1;
    };
    if (mesh == 0)
        return slab(o.x, v.x, s.hx) && slab(o.y, v.y, s.hy) && slab(o.z, v.z, s.hz);
    if (mesh == 2 ? !slab(o.y, v.y, s.hy) : !slab(o.y, v.y, s.hy) || !slab(o.x, v.x, s.hx * (1 + std::max(s.taper, 0.f))))
        return false;
    // Round things in steps: none of them is so thin that it matters.
    constexpr int kSteps = 24;
    for (int i = 0; i <= kSteps; ++i) {
        const V3    p   = o + v * (t0 + (t1 - t0) * static_cast<float>(i) / kSteps);
        const float out = std::sqrt(p.x * p.x + p.z * p.z);
        if (mesh == 2) {
            if (std::hypot(out - s.hx, p.y) < s.hy)
                return true;
            continue;
        }
        const float wide = s.hx * (1 + s.taper * (.5f - .5f * p.y / std::max(s.hy, 1e-3f)));
        const float edge = std::max(std::fabs(p.y) - (s.hy - s.round), 0.f);   // into the round end
        const float in   = s.round > 0 ? s.round - std::sqrt(std::max(s.round * s.round - edge * edge, 0.f)) : 0;
        if (out < wide - in)
            return true;
    }
    return false;
}

class Hidden {
public:
    Hidden(const Canvas& g, const Style& s, float W, float H) : style_(s), eye_(eyeOf(s)), W_(W), H_(H)
    {
        for (std::size_t i = 0; i < g.claims.size(); ++i) {
            const Claim& c = g.claims[i];
            for (int y = 0; y < 5; ++y)
                for (int x = 0; x < 9; ++x) {
                    const float u = .03f + .94f * static_cast<float>(x) / 8, v = .06f + .88f * static_cast<float>(y) / 4;
                    const V3    p = mix(mix(c.c[0], c.c[1], u), mix(c.c[3], c.c[2], u), v);
                    all_.push_back({p - eye_, project(s, p), i});
                }
        }
        cells_.resize(kColumns * kRows);
        for (std::size_t i = 0; i < all_.size(); ++i)
            cells_[static_cast<std::size_t>(row(all_[i].at.y) * kColumns + column(all_[i].at.x))].push_back(i);
        hidden_.resize(g.claims.size());
    }

    void add(const Solid& s, float unit)
    {
        const V3 e = eye_ * (1 / unit);
        for (const Look1& l : all_)
            if (!hidden_[l.area] && meets(s, e, l.to * (1 / unit)))
                hidden_[l.area] = 1;
    }

    // `at` places a vertex of the form, in pixels.
    template <class F> void add(const Form& f, F at)
    {
        std::vector<V3> p;
        std::vector<P2> q;
        for (const SolidVertex& v : f.vertices) {
            p.push_back(at(v));
            q.push_back(project(style_, p.back()));
        }
        for (std::size_t i = 0; i + 2 < f.indices.size(); i += 3)
            triangle({p[f.indices[i]], p[f.indices[i + 1]], p[f.indices[i + 2]]},
                     {q[f.indices[i]], q[f.indices[i + 1]], q[f.indices[i + 2]]});
    }

    const std::vector<char>& result() const { return hidden_; }

private:
    static constexpr int kColumns = 64, kRows = 40;

    int column(float x) const { return std::clamp(static_cast<int>((x / W_ + .5f) * kColumns), 0, kColumns - 1); }
    int row(float y) const { return std::clamp(static_cast<int>((y / H_ + .5f) * kRows), 0, kRows - 1); }

    void triangle(const std::array<V3, 3>& p, const std::array<P2, 3>& q)
    {
        const auto [x0, x1] = std::minmax({q[0].x, q[1].x, q[2].x});
        const auto [y0, y1] = std::minmax({q[0].y, q[1].y, q[2].y});
        const V3 e1 = p[1] - p[0], e2 = p[2] - p[0], r = eye_ - p[0];
        for (int j = row(y0); j <= row(y1); ++j)
            for (int i = column(x0); i <= column(x1); ++i)
                for (const std::size_t k : cells_[static_cast<std::size_t>(j * kColumns + i)]) {
                    const Look1& l = all_[k];
                    if (hidden_[l.area] || l.at.x < x0 || l.at.x > x1 || l.at.y < y0 || l.at.y > y1)
                        continue;
                    const V3    h   = matter::cross(l.to, e2);
                    const float det = dot(e1, h);
                    if (std::fabs(det) < 1e-9f)
                        continue;
                    const float u  = dot(r, h) / det;
                    const V3    c  = matter::cross(r, e1);
                    const float v  = dot(l.to, c) / det;
                    const float t  = dot(e2, c) / det;
                    if (u >= 0 && v >= 0 && u + v <= 1 && t > kNear && t < kNearer)
                        hidden_[l.area] = 1;
                }
    }

    const Style&                          style_;
    V3                                    eye_;
    float                                 W_, H_;
    std::vector<Look1>                    all_;
    std::vector<std::vector<std::size_t>> cells_;
    std::vector<char>                     hidden_;
};

// Opaque ones only: text behind glass is seen through it. What bend() moves is not
// known here.
std::vector<char> hiddenAreas(const Canvas& g, const Style& s, float W, float H)
{
    Hidden        h(g, s, W, H);
    const Solids& m    = g.solids;
    const float   unit = m.unit();
    for (const auto& l : m.opaque)
        for (const Solid& q : l)
            h.add(q, unit);
    h.add(m.form.form, [&](const SolidVertex& v) { return v.p * unit; });
    for (const Solids::Group& group : m.groups)
        for (const Solid& q : group.solids)
            if (group.mesh && q.mesh < 3.5f)
                h.add(group.mesh->form, [&](const SolidVertex& v) {
                    return (q.o + q.ux * (v.p.x * q.hx) + q.uy * (v.p.y * q.hy) + q.uz * (v.p.z * q.hz)) * unit;
                });
    return h.result();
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

    if (g.solids.any()) {
        const std::vector<char> hidden = hiddenAreas(g, s, W, H);
        for (std::size_t i = 0; i < hidden.size(); ++i)
            if (hidden[i])
                r.problems.push_back("a solid stands in front of area " + std::to_string(i));
    }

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
