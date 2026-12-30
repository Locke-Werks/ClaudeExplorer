#include "looks/symbiont/organs_mesh.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>
#include <vector>

namespace cx::wet::symbiont {
namespace {

using namespace matter;

// ------------------------------------------------------------- what they are made from

struct Lobe {
    V3 c, r;
};
struct Vessel {
    V3    from, to;    // where it leaves the body, and the direction it grows in
    float r, length;
    float bow;         // how much it turns on its way, to one side or the other
};
struct Plan {
    std::vector<Lobe>   lobes;           // the first one is the trunk
    V3                  dome;            // direction
    float               domeR;
    std::array<Vec4, 3> valve;           // direction, radius. 0 for none
    V3                  ribAxis, flank;
    float               ribGap, ribUp;
    std::vector<Vessel> vessels;
    V3                  crown;           // direction of its middle
    float               crownR;          // how wide it is
    int                 tentacles;
    float               reach;           // of a tentacle
    int                 hairs;           // around the bulge
    float               fold;            // depth of the seams between lobes
};

// Four organs. All have the root at +y, but no two have the same outline.
Plan organPlan(int form)
{
    switch (form) {
    case 0:   // a heart with two unequal chambers
        return {{{{0, .08f, 0}, {.52f, .62f, .46f}},
                 {{-.33f, -.27f, -.04f}, {.40f, .40f, .38f}},
                 {{.32f, -.30f, .04f}, {.33f, .36f, .34f}},
                 {{.41f, .14f, -.08f}, {.25f, .36f, .30f}},
                 {{-.20f, .42f, -.10f}, {.31f, .34f, .30f}},
                 {{.12f, .60f, .02f}, {.24f, .26f, .24f}}},
                {-.20f, -.10f, -1}, .275f,
                {{{.52f, -.44f, -.72f, .105f}, {.20f, .52f, -.80f, .075f}, {-.66f, .34f, -.62f, .07f}}},
                {.30f, .95f, 0}, {.86f, .18f, -.50f}, .105f, .034f,
                {{{.10f, .60f, .06f}, {.25f, 1, .10f}, .115f, .72f, .5f},
                 {{-.18f, .58f, .06f}, {-.75f, .85f, .15f}, .085f, .74f, -.6f},
                 {{.42f, .36f, .08f}, {1, .65f, .15f}, .075f, .70f, .7f},
                 {{-.50f, .20f, .10f}, {-1, .30f, .20f}, .060f, .62f, .8f},
                 {{.26f, -.48f, .06f}, {.35f, -1, .10f}, .105f, .82f, 2.6f},
                 {{.56f, -.10f, .14f}, {1, -.25f, .25f}, .050f, .55f, -.9f}},
                {-.42f, -.86f, -.36f}, .27f, 17, .46f, 40, .050f};
    case 1:   // a gland: grapes around a large bulge
        return {{{{.02f, .10f, 0}, {.50f, .54f, .44f}},
                 {{-.40f, -.10f, .0f}, {.32f, .34f, .32f}},
                 {{-.24f, -.44f, .02f}, {.29f, .28f, .28f}},
                 {{.16f, -.48f, -.02f}, {.32f, .29f, .30f}},
                 {{.46f, -.18f, .02f}, {.27f, .31f, .30f}},
                 {{.42f, .24f, -.08f}, {.29f, .27f, .28f}},
                 {{-.36f, .32f, -.08f}, {.30f, .28f, .29f}},
                 {{.04f, .56f, -.02f}, {.27f, .28f, .26f}}},
                {.10f, .02f, -1}, .32f,
                {{{-.56f, -.42f, -.72f, .085f}, {-.42f, .50f, -.76f, .09f}, {.66f, .36f, -.66f, .065f}}},
                {.80f, .60f, 0}, {.42f, -.70f, -.56f}, .095f, .026f,
                {{{.02f, .62f, .04f}, {-.12f, 1, .10f}, .120f, .70f, -.5f},
                 {{.34f, .42f, .06f}, {.80f, .80f, .15f}, .080f, .72f, .7f},
                 {{-.40f, .40f, .06f}, {-.90f, .60f, .15f}, .080f, .72f, -.6f},
                 {{-.58f, -.10f, .12f}, {-1, -.10f, .20f}, .060f, .58f, -.9f},
                 {{.60f, -.06f, .12f}, {1, -.05f, .20f}, .070f, .60f, 1.0f},
                 {{-.20f, -.56f, .10f}, {-.35f, -1, .10f}, .085f, .70f, -2.2f}},
                {.34f, -.88f, -.34f}, .24f, 15, .42f, 46, .060f};
    case 2:   // a stomach: one long sack that is slung around a small one
        return {{{{-.10f, .02f, 0}, {.46f, .60f, .44f}},
                 {{.18f, -.42f, 0}, {.42f, .30f, .34f}},
                 {{.46f, -.08f, .02f}, {.24f, .38f, .30f}},
                 {{-.34f, .26f, -.04f}, {.34f, .40f, .34f}},
                 {{.16f, .46f, -.10f}, {.34f, .26f, .30f}},
                 {{-.40f, -.28f, .02f}, {.24f, .28f, .26f}}},
                {.24f, .10f, -1}, .25f,
                {{{-.50f, -.40f, -.74f, .11f}, {-.44f, .56f, -.70f, .08f}, {.34f, -.72f, -.60f, .07f}}},
                {-.35f, .93f, 0}, {-.80f, .05f, -.60f}, .098f, .040f,
                {{{.10f, .60f, .04f}, {.10f, 1, .10f}, .110f, .74f, .7f},
                 {{-.34f, .54f, .04f}, {-.65f, .95f, .10f}, .090f, .70f, .6f},
                 {{.44f, .40f, .06f}, {.95f, .60f, .15f}, .075f, .70f, -.8f},
                 {{.60f, -.20f, .10f}, {1, -.35f, .20f}, .080f, .66f, 1.4f},
                 {{-.54f, -.20f, .12f}, {-1, -.40f, .20f}, .060f, .60f, -1.2f},
                 {{.08f, -.58f, .08f}, {-.20f, -1, .10f}, .100f, .76f, -2.4f}},
                {.52f, -.80f, -.32f}, .25f, 18, .40f, 34, .048f};
    default:  // tall, with a mouth at the top, close to an animal of the deep sea
        return {{{{0, .04f, 0}, {.44f, .68f, .44f}},
                 {{-.02f, -.42f, -.04f}, {.45f, .36f, .40f}},
                 {{-.34f, .10f, .02f}, {.28f, .44f, .32f}},
                 {{.35f, .02f, .02f}, {.27f, .42f, .32f}},
                 {{.22f, .46f, -.10f}, {.27f, .30f, .28f}},
                 {{-.20f, .52f, -.06f}, {.26f, .28f, .27f}}},
                {-.04f, -.36f, -.94f}, .30f,
                {{{.48f, .20f, -.80f, .095f}, {-.42f, .30f, -.82f, .08f}, {.04f, .62f, -.76f, .075f}}},
                {.10f, .99f, 0}, {-.78f, .16f, -.58f}, .090f, .032f,
                {{{0, .66f, .04f}, {.05f, 1, .08f}, .115f, .70f, -.7f},
                 {{.30f, .54f, .05f}, {.65f, .95f, .12f}, .085f, .74f, .6f},
                 {{-.30f, .56f, .05f}, {-.75f, .90f, .12f}, .085f, .74f, -.7f},
                 {{.50f, .20f, .10f}, {1, .30f, .18f}, .070f, .66f, .9f},
                 {{-.50f, .16f, .10f}, {-1, .20f, .18f}, .070f, .66f, -.9f},
                 {{.38f, -.40f, .10f}, {.90f, -.70f, .15f}, .070f, .62f, 1.5f}},
                {0, -.98f, -.18f}, .34f, 22, .44f, 44, .046f};
    }
}

// Three embryos: a large head, a curled tail and one cord.
Plan budPlan(int form)
{
    const float side = form == 1 ? -1.f : 1.f, tall = form == 2 ? .10f : 0.f;
    return {{{{-.06f * side, -.20f - tall, 0}, {.60f, .56f, .54f}},
             {{.26f * side, .26f, .02f}, {.40f, .42f, .40f}},
             {{-.08f * side, .56f, -.08f}, {.36f, .27f, .32f}},
             {{-.42f * side, .36f, -.14f}, {.22f, .22f, .24f}}},
            {-.24f * side, -.26f - tall, -.94f}, .36f,
            {{{.62f * side, .10f, -.72f, .12f}, {}, {}}},
            {.25f * side, .97f, 0}, {.74f * side, .30f, -.52f}, .15f, .045f,
            {{{.10f * side, .66f, .06f}, {.10f * side, 1, .10f}, .15f, .52f, .8f * side},
             {{.46f * side, .40f, .08f}, {side, .50f, .15f}, .07f, .42f, .9f * side},
             {{-.40f * side, .44f, .08f}, {-side, .60f, .15f}, .07f, .40f, -.9f * side}},
            {.18f * side, -.95f, -.24f}, .30f, 9, .36f, 20, .055f};
}

// ------------------------------------------------------------- the body

float smooth01(float a, float b, float x)
{
    const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
float bell(float x) { return std::exp(-x * x); }

float ellipsoid(V3 p, V3 r)
{
    const V3    a{p.x / r.x, p.y / r.y, p.z / r.z}, b{a.x / r.x, a.y / r.y, a.z / r.z};
    const float k = len(a), g = len(b);
    return g > 1e-6f ? k * (k - 1) / g : -std::min({r.x, r.y, r.z});
}

struct Flesh {
    Plan  plan;
    Marks marks;
    bool  features = false;

    // Distance to the lobes, soft where they meet, with a seam pressed in between them.
    float lobes(V3 p) const
    {
        // A slow warp, so that no lobe stays a clean egg.
        p = p + V3{std::sin(p.y * 5.1f + p.z * 3), std::sin(p.x * 4.3f + 1.7f), std::sin(p.x * 3.7f + p.y * 4.7f)} * .022f;
        float d = ellipsoid(p - plan.lobes[0].c, plan.lobes[0].r);
        for (std::size_t i = 1; i < plan.lobes.size(); ++i) {
            const float e = ellipsoid(p - plan.lobes[i].c, plan.lobes[i].r), k = .09f;
            const float h = std::max(k - std::fabs(d - e), 0.f) / k;
            const float seam = plan.fold * bell((d - e) / .045f);
            d = std::min(d, e) - h * h * k * .25f + seam;
        }
        return d;
    }
    float at(V3 p) const
    {
        float d = lobes(p);
        if (!features)
            return d;
        // Ribs of cartilage on one flank. organ.hlsli has the same formula for their color.
        const V3    axis{marks.ribs.x, marks.ribs.y, marks.ribs.z}, flank{marks.flank.x, marks.flank.y, marks.flank.z};
        const float r  = len(p - V3{marks.dome.x, marks.dome.y, marks.dome.z}), R = marks.dome.w;
        const float on = smooth01(.45f, .85f, dot(norm(p), flank)) * smooth01(1.25f, 1.75f, r / R);
        if (on > 0) {
            const float c = std::cos(kPi * dot(p, axis) / marks.ribs.w);
            d -= marks.flank.w * on * c * c * c * c;
        }
        for (std::size_t i = 0; i < marks.valve.size(); ++i) {
            const Vec4& v = marks.valve[i];
            if (v.w <= 0)
                continue;
            const float x = len(p - V3{v.x, v.y, v.z}) / v.w;
            if (x > 3)
                continue;
            // A thick lip, then a funnel.
            d -= v.w * .55f * bell((x - 1.25f) / .42f);
            d += v.w * .95f * (1 - smooth01(.15f, 1.05f, x));
        }
        // The flesh draws back from the bulge, all around it, behind a rolled edge.
        d = lerp(std::max(d, .62f * R - (R * 1.45f - r)), d, smooth01(1.f, 1.5f, r / R));
        d -= .040f * bell((r - 1.24f * R) / (.20f * R));
        const float ball = r - R, k = .022f, h = std::max(k - std::fabs(d - ball), 0.f) / k;
        return std::min(d, ball) - h * h * k * .25f;
    }
    // How far from the middle the skin is in a direction.
    float reach(V3 dir) const
    {
        float t = 1.25f;
        for (int i = 0; i < 64; ++i) {
            const float d = at(dir * t);
            if (d < .0015f)
                break;
            t -= std::max(d * .62f, .0025f);
            if (t < .1f)
                break;
        }
        return t;
    }
};

Flesh fleshOf(Plan of)
{
    Flesh       f{std::move(of), {}};
    const Plan& plan = f.plan;
    const V3    dome = norm(plan.dome);
    const float at   = f.reach(dome) - .42f * plan.domeR;
    f.marks.dome     = {dome.x * at, dome.y * at, dome.z * at, plan.domeR};
    for (std::size_t i = 0; i < plan.valve.size(); ++i) {
        if (plan.valve[i].w <= 0)
            continue;
        const V3 d = norm({plan.valve[i].x, plan.valve[i].y, plan.valve[i].z}), p = d * f.reach(d);
        f.marks.valve[i] = {p.x, p.y, p.z, plan.valve[i].w};
    }
    const V3 axis = norm(plan.ribAxis), flank = norm(plan.flank);
    f.marks.ribs  = {axis.x, axis.y, axis.z, plan.ribGap};
    f.marks.flank = {flank.x, flank.y, flank.z, plan.ribUp};
    f.features    = true;
    return f;
}

// The side of the body that can be seen, as one sheet of n x n points without a pole: a
// square bent to a disc (Shirley and Chiu), laid over the front and a little around it.
void skin(Form& f, const Flesh& flesh, int n)
{
    constexpr float kAround = 2.45f;   // radians from the viewer's side
    const auto      base    = f.vertices.size();
    f.sheet(n, n, [&](float u, float v) {
        const float a = 2 * u - 1, b = 2 * v - 1;
        float       r = 0, w = 0;
        if (std::fabs(a) > std::fabs(b))
            r = a, w = kPi / 4 * (b / a);
        else if (b != 0)
            r = b, w = kPi / 2 - kPi / 4 * (a / b);
        const float t = r * kAround;
        const V3    d{std::sin(t) * std::cos(w), std::sin(t) * std::sin(w), -std::cos(t)};
        return d * flesh.reach(d);
    });
    for (std::size_t i = base; i < f.vertices.size(); ++i) {
        SolidVertex& x = f.vertices[i];
        if (dot(x.n, x.p) < 0)
            x.n = x.n * -1.f;
        // Open to the light, and thin: both from how the distance grows along the normal.
        float open = 0, thin = 0, k = 1;
        for (const float h : {.04f, .09f, .17f, .28f}) {
            open += k * std::max(h - flesh.at(x.p + x.n * h), 0.f) / h;
            thin += k * std::max(h + flesh.at(x.p - x.n * h), 0.f) / h;
            k *= .72f;
        }
        x.u = .98f * std::clamp(1 - .62f * open, 0.f, 1.f);
        x.v = std::clamp(.75f * thin, 0.f, 1.f);
    }
}

// ------------------------------------------------------------- what grows out of it

// A tube with its place along it and its number in uv, see organs_mesh.h.
template <class R>
void limb(Form& f, std::span<const V3> pts, int around, R radius, float part, float number, float from = 0, float to = 1)
{
    const auto base = f.vertices.size();
    f.tube(pts, around, radius);
    const auto each = static_cast<std::size_t>(around + 1);
    for (std::size_t i = base; i < f.vertices.size(); ++i) {
        const float t   = static_cast<float>((i - base) / each) / static_cast<float>(pts.size() - 1);
        f.vertices[i].u = part + .98f * lerp(from, to, t);
        f.vertices[i].v = number;
    }
}

struct Dice {
    std::uint64_t key;
    float         next() { return h01(key++ * 0x9E3779B97F4A7C15ull); }   // 0 to 1
    float         around() { return next() * 2 - 1; }
};

// Grows from `p` along `d` and divides, so that it ends in threads and not in a cut.
void vessel(Form& f, Dice& dice, V3 p, V3 d, float r, float length, float bow, int depth, float from, float number)
{
    const int       n = depth == 0 ? 15 : 10;
    std::vector<V3> pts{p};
    d                = norm(d);
    const float step = length / static_cast<float>(n);
    const float wave = dice.next() * kTau;
    std::vector<V3> dirs{d};
    for (int i = 1; i <= n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        d = spin(d, kZ, bow / static_cast<float>(n) + .20f * std::sin(wave + t * 7.f) * step * 9);
        // It lays itself down on the tissue behind.
        d = norm(d + V3{0, 0, .05f * (1 - 2.2f * t)});
        p = p + d * step;
        pts.push_back(p);
        dirs.push_back(d);
    }
    const bool  splits = depth < 2;
    const float end    = splits ? .50f : .05f;
    const float bulge  = dice.next() * kTau;
    const float to     = splits ? lerp(from, 1.f, .45f) : 1.f;
    limb(f, pts, depth == 0 ? 14 : depth == 1 ? 9 : 6, [&](float t) {
        const float root = depth == 0 ? .55f * bell(t / .13f) : 0.f;   // it swells into the body
        return r * (lerp(1.f, end, std::pow(t, .8f)) + root + .07f * std::sin(bulge + t * 15));
    }, 2, number, from, to);
    if (!splits)
        return;
    // Two at the end, and one that leaves on the way.
    const float turn = .42f + .22f * dice.next();
    vessel(f, dice, pts.back(), spin(d, kZ, turn), r * .50f, length * .52f, .5f * dice.around() + .4f, depth + 1, to, number);
    vessel(f, dice, pts.back(), spin(d, kZ, -turn * .8f), r * .42f, length * .46f, .5f * dice.around() - .4f, depth + 1, to, number);
    const float part = .45f + .2f * dice.next();
    const auto  way  = static_cast<std::size_t>(static_cast<float>(n) * part);
    vessel(f, dice, pts[way], spin(dirs[way], kZ, dice.next() < .5f ? -.95f : .95f), r * .34f, length * .42f,
           .9f * dice.around(), depth + 1, lerp(from, to, part), number);
}

// One tentacle: it leaves along `out` and bends over toward `lean`.
void tentacle(Form& f, V3 root, V3 out, V3 lean, float length, float r, int rows, int around, float part, float number)
{
    std::vector<V3> pts;
    V3              p = root - out * (r * .8f), d = out;
    pts.push_back(p);
    for (int i = 0; i < rows; ++i) {
        d = norm(d + lean * (1.5f / static_cast<float>(rows)));
        p = p + d * (length / static_cast<float>(rows));
        pts.push_back(p);
    }
    limb(f, pts, around, [&](float t) {
        // Thick at the root, a drop at the tip.
        const float slim = lerp(1.f, .26f, std::pow(t, .7f)) + .8f * bell(t / .10f);
        const float drop = .62f * bell((t - .87f) / .085f);
        return r * (slim + drop) * std::sqrt(std::max(1 - std::pow(t, 9.f), 0.f));
    }, part, number);
}

void grow(Form& f, const Flesh& flesh, Dice dice, bool fine)
{
    const Plan& plan   = flesh.plan;
    float       number = 0;
    for (const Vessel& v : plan.vessels)
        vessel(f, dice, v.from, v.to, v.r, v.length, v.bow, fine ? 0 : 1, 0, number++);

    // The crown: two rings, the outer one longer.
    const Axes crown = along(plan.crown);
    for (int i = 0; i < plan.tentacles; ++i) {
        const bool  inner = i % 3 == 2;
        const float w     = kTau * (static_cast<float>(i) + .6f * dice.next()) / static_cast<float>(plan.tentacles);
        const V3    side  = crown.x * std::cos(w) + crown.z * std::sin(w);
        const V3    dir   = norm(crown.y + side * (plan.crownR * (inner ? .55f : 1.15f)));
        const V3    root  = dir * flesh.reach(dir);
        const float long_ = plan.reach * (inner ? .62f : .75f + .45f * dice.next());
        tentacle(f, root, norm(dir + side * .35f), norm(side + V3{0, .25f, 0} + V3{dice.around(), dice.around(), dice.around()} * .5f),
                 long_, fine ? .034f : .055f, fine ? 30 : 16, fine ? 9 : 7, 4, static_cast<float>(i));
    }

    // Hairs that stand around the bulge like lashes.
    const V3   mid{flesh.marks.dome.x, flesh.marks.dome.y, flesh.marks.dome.z};
    const Axes eye = along(mid);
    for (int i = 0; i < plan.hairs; ++i) {
        const float w    = kTau * (static_cast<float>(i) + .7f * dice.next()) / static_cast<float>(plan.hairs);
        const V3    side = eye.x * std::cos(w) + eye.z * std::sin(w);
        const V3    dir  = norm(mid + side * (flesh.marks.dome.w * (1.22f + .16f * dice.next())));
        const V3    root = dir * flesh.reach(dir);
        tentacle(f, root, norm(dir + side * .55f), side, (.085f + .075f * dice.next()) * (fine ? 1.f : 1.5f), fine ? .0085f : .016f,
                 6, 5, 6, static_cast<float>(i));
    }
}

Body bodyOf(Solids& s, std::uint64_t key, std::uint64_t seed, const Flesh& flesh, int n, bool fine)
{
    return {s.keep(key, 3, [&](Form& f) {
                skin(f, flesh, n);
                grow(f, flesh, Dice{seed * 977}, fine);
            }),
            flesh.marks};
}

} // namespace

// The marks are needed for every picture, so what they are found with stays.
Body organBody(Solids& s, int form, bool small)
{
    static const std::array<Flesh, kOrganForms> all{fleshOf(organPlan(0)), fleshOf(organPlan(1)), fleshOf(organPlan(2)),
                                                    fleshOf(organPlan(3))};
    // The same dice for both, or it would change its form with its size.
    const std::uint64_t seed = 0x0E6A00u + static_cast<std::uint64_t>(form);
    return bodyOf(s, seed + (small ? 8 : 0), seed, all[static_cast<std::size_t>(form)], small ? 84 : 132, true);
}
Body budBody(Solids& s, int form)
{
    static const std::array<Flesh, kBudForms> all{fleshOf(budPlan(0)), fleshOf(budPlan(1)), fleshOf(budPlan(2))};
    const std::uint64_t seed = 0x0E6A10u + static_cast<std::uint64_t>(form);
    return bodyOf(s, seed, seed, all[static_cast<std::size_t>(form)], 48, false);
}

// ------------------------------------------------------------------- the pod

V3 podAt(float along)
{
    // Along the lower part of a circle, with the root in the middle of it.
    const float a = along * kPodSpan;
    return {kPodR * std::sin(a), kPodY + kPodR * std::cos(a), 0};
}

float podWidth(float along) { return .045f + .215f * std::pow(std::max(1 - along * along, 0.f), .55f); }

MeshPtr podHusk(Solids& s)
{
    return s.keep(0x0E6A20u, 3, [](Form& f) {
        // Across the husk: 0 and 1 are the lips, which roll outward and are frilled.
        const auto at = [](float u, float v) {
            const float t = 2 * v - 1, w = podWidth(t), a = t * kPodSpan;
            const V3    out{std::sin(a), std::cos(a), 0};
            const float b    = (u * 2 - 1) * 2.0f;
            const float lip  = std::pow(std::fabs(u * 2 - 1), 6.f);
            const float wavy = lip * (.16f * std::sin(t * 31 + (u > .5f ? 1.3f : 0)) + .30f);
            return podAt(t) + out * (std::sin(b) * w * (1.05f + wavy)) + kZ * (std::cos(b) * w * .95f + lip * .04f);
        };
        const auto base = f.vertices.size();
        f.sheet(28, 120, at);
        for (std::size_t i = base; i < f.vertices.size(); ++i)
            f.vertices[i].u = 8 + .98f * f.vertices[i].u;
        for (const float side : {0.f, 1.f}) {
            std::vector<V3> edge;
            for (int i = 0; i < 120; ++i)
                edge.push_back(at(side, static_cast<float>(i) / 119));
            const auto lip = f.vertices.size();
            f.tube(edge, 6, [](float t) { return .008f + .016f * std::sin(t * kPi); });
            for (std::size_t i = lip; i < f.vertices.size(); ++i) {
                f.vertices[i].u = 8 + .98f * side;
                f.vertices[i].v = static_cast<float>((i - lip) / 7) / 119;
            }
        }
        // The stem.
        Dice dice{71};
        vessel(f, dice, {0, kPodY + kPodR + .12f, .06f}, {.1f, 1, .1f}, .085f, .42f, .5f, 1, 0, 0);
    });
}

MeshPtr podPea(Solids& s)
{
    return s.keep(0x0E6A21u, 3, [](Form& f) {
        f.lathe({}, Axes{}, 20, 12, [](float v) { return std::sin(v * kPi); }, [](float v) { return -std::cos(v * kPi); });
        for (SolidVertex& x : f.vertices)
            x.u = 10;
    });
}

// ------------------------------------------------------------------- the stalk

MeshPtr stalkBody(Solids& s)
{
    // Straight and of radius 1: bendOrgan lays it along its curve.
    return s.keep(0x0E6A30u, 3, [](Form& f) {
        f.lathe({}, Axes{}, 10, 26, [](float) { return 1.f; }, [](float v) { return v; });
    });
}

} // namespace cx::wet::symbiont
