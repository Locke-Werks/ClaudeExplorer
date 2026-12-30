#include "looks/symbiont/forms_grow.h"

#include <array>

// The bodies of what is said and of what happens to a session.
namespace cx::wet::symbiont {
namespace {

constexpr auto kSmooth = [](V3) { return 1.f; };
constexpr auto kDark   = [](float, float) { return 0.f; };

float num(int i) { return static_cast<float>(i); }

// Two valves that hang together at the bottom, each turned open by `open`.
void valves(Grower& g, float open)
{
    constexpr V3 kHinge{0, -.90f, 0};
    for (const float s : {-1.f, 1.f})
        g.skin({44, 30}, {7, 5}, [&](float u, float v) {
            // Over the back to the lip, and inside to the middle.
            const float b = v < .62f ? kTau / 4 * (v / .62f) : kTau / 4 * (1 - (v - .62f) / .38f), in = step(.62f, .72f, v);
            const float a = kTau * u, ca = std::cos(a), sa = std::sin(a);
            const float ray  = std::atan2(sa, ca + 1.15f), fan = 1 + .055f * std::cos(13 * ray) * std::sin(b);
            const float high = ca > 0 ? .98f : .90f;
            const V3    p{s * .66f * std::cos(b) * (1 - .30f * in), high * ca * std::sin(b) * fan, .74f * sa * std::sin(b) * fan};
            return kHinge + roll(p + V3{s * .025f, .92f, 0} - V3{0, .02f, 0}, s * open);
        }, [](float u, float v) { return bell(v - .64f, .05f) * step(-.95f, -.5f, std::cos(kTau * u)); });
}

} // namespace

// An anemone.
void growPrompt(Grower& g)
{
    static constexpr P2 kFoot[] = {{.56f, -1.02f}, {.46f, -.90f}, {.37f, -.70f}, {.36f, -.48f}, {.44f, -.26f}, {.54f, -.12f}, {.50f, -.03f}, {.30f, -.06f}, {0, -.10f}};
    const auto set = [](V3 p) { return lean(p, .42f) + V3{0, .0f, -.1f}; };
    g.turned({44, 34}, {7, 4}, [](float v) { return through(kFoot, v); },
             [](float a, float v) { return 1 + .06f * std::cos(9 * a) * (1 - step(.5f, .7f, v)); }, set,
             [](float, float v) { return .9f * step(.80f, 1.f, v); });
    g.along     = true;
    g.part      = kBone;
    const int n = g.fine ? 27 : 13;
    for (int k = 0; k < n; ++k) {
        const bool  inner = g.fine && k % 3 == 2;
        const float a = kTau * (num(k) + .3f * std::sin(num(k) * 4.f)) / num(n), l = (inner ? .78f : 1.f) * (1 + .10f * std::sin(num(k) * 2.7f));
        const float out = inner ? .42f : 1.f, turn = .5f * std::sin(num(k) * 1.9f);
        g.limb({7, 13}, {1, 3}, [&](float t) {
            const float r = .40f * (inner ? .6f : 1.f) + l * out * .78f * std::sin(1.75f * t) / .98f * .86f;
            const float y = -.10f + l * (inner ? 1.05f : .80f) * std::sin(1.9f * t) - .20f * t * t;
            const float b = a + turn * t * t * .5f;
            return set({r * std::sin(b), y, r * std::cos(b)});
        }, [&](float t, float) { return (g.fine ? .072f : .075f) * (1 - .55f * t) * (g.fine ? ends(t, 0, .06f) : 1.f) + .034f * bell(t - .93f, .07f); },
               [](float t, float) { return step(.35f, 1.f, t); });
    }
}

// A closed bud on two scales.
void growQueued(Grower& g)
{
    static constexpr P2 kBud[] = {{0, -.66f}, {.34f, -.58f}, {.52f, -.30f}, {.53f, .02f}, {.42f, .36f}, {.24f, .66f}, {.10f, .88f}, {0, 1.02f}};
    const auto fold = [](float a, float v) { return std::remainder(4 * a + 5.5f * v, kTau); };
    g.turned({64, 40}, {8, 6}, [](float v) { return through(kBud, v); },
             [&](float a, float v) { return 1 - .15f * bell(fold(a, v), .55f) + .06f * (fold(a, v) / kPi); }, [](V3 p) { return p; },
             [&](float a, float v) { return .85f * bell(fold(a, v), .42f) * step(.25f, .8f, v) + step(.86f, 1.f, v); });
    for (const float s : {-1.f, 1.f})
        g.limb({20, 24}, {1, 4}, [&](float t) {
            static constexpr P2 kScale[] = {{0, -.74f}, {.34f, -.70f}, {.64f, -.42f}, {.76f, -.06f}, {.98f, .20f}};
            const P2 p = through(kScale, t);
            return V3{s * p.x, p.y, .12f + .05f * t};
        }, [&](float t, float) { return g.fine ? .10f * ends(t, .1f, .3f) : .11f * (1.1f - t); }, [](float t, float) { return .5f * step(.75f, 1.f, t); }, 3.6f);
    g.limb({12, 8}, {1, 1}, [](float t) { return V3{.05f * std::sin(5 * t), -1.05f + .5f * t, 0}; }, [](float t, float) { return .13f + .06f * t; }, kDark);
}

// A forked receptor with a drop in it.
void growTold(Grower& g)
{
    static constexpr P2 kArm[] = {{0, -.62f}, {.16f, -.34f}, {.52f, -.10f}, {.70f, .30f}, {.58f, .74f}};
    g.limb({20, 20}, {5, 3}, [](float t) { return V3{.05f * std::sin(4 * t) - .03f, -1.04f + .66f * t, 0}; },
           [](float t, float a) { return (.20f + .11f * bell(t, .2f) + .05f * t) * (1 + .04f * std::cos(5 * a)) * ends(t, .16f, 0); }, kDark);
    for (const float s : {-1.f, 1.f})
        g.limb({20, 34}, {4, 5}, [&](float t) { const P2 p = through(kArm, t); return V3{s * p.x, p.y + (s > 0 ? .06f * t : 0), 0}; },
               [](float t, float a) { return (.20f - .06f * t + .10f * bell(t - .93f, .10f)) * (1 + .05f * std::cos(4 * a + 8 * t)) * ends(t, 0, .08f); },
               [](float t, float) { return .75f * step(.80f, 1.f, t); });
    g.part = kLamp;
    g.ball({28, 20}, {7, 5}, {0, .36f, .05f}, {.31f, .33f, .31f}, [](V3 d) { return 1 + .75f * std::pow(std::max(0.f, d.y), 7.f); }, [](V3) { return 1.f; });
}

// A bracket fungus.
void growSays(Grower& g)
{
    const auto fan = [&](V3 root, float size, float ahead, Res many, Res few) {
        g.skin(many, few, [=](float u, float v) {
            const float a = (u - .5f) * 3.0f, top = v < .5f ? v * 2 : 2 - v * 2, under = step(.47f, .53f, v);
            const float R = size * (1.02f + .42f * std::max(0.f, std::cos(a))) * (.94f + .08f * std::sqrt(std::fabs(std::cos(4.2f * a))) * top * top) * (many.u > 50 ? 1.f : .9f);
            const float zone = .035f * std::sin(20 * top) * step(.15f, .4f, top) * (1 - under);
            const V3    p = pol(a, R * top, size * (.55f * top * top + zone + .07f * std::cos(9 * a) * top * top) + ahead - .14f * size * under * (1 - top * .3f));
            return root + p;
        }, [](float, float v) {
            const float top = v < .5f ? v * 2 : 2 - v * 2;
            return step(.86f, 1.f, top) + .32f * std::pow(.5f + .5f * std::cos(20 * top), 4.f) * step(.2f, .5f, top);
        });
    };
    g.along = false;
    fan({0, -.66f, -.25f}, 1.06f, 0, {76, 34}, {13, 4});
    fan({-.10f, -.84f, .10f}, .58f, .10f, {48, 24}, {8, 4});
    g.ball({18, 12}, {0, 0}, {0, -.84f, -.05f}, {.26f, .20f, .26f}, kSmooth, [](V3) { return 0.f; });
}

// Brain coral.
void growThinks(Grower& g)
{
    const auto fold = [](V3 d) {
        const V3    q = d + V3{lump(d, 3.4f), lump({d.y, d.z, d.x}, 3.1f), lump({d.z, d.x, d.y}, 3.7f)} * .42f;
        const float w = std::sin(8.5f * std::fabs(q.x) + 2.6f * std::sin(4.4f * q.y) + 2.f * std::sin(4.f * q.z));
        return std::max(bell(w, .42f), 1.2f * bell(d.x + .04f * std::sin(6 * d.y), .075f));
    };
    g.ball({78, 49}, {14, 8}, {0, .04f, 0}, {.96f, .84f, .84f}, [&](V3 d) {
        return 1.03f - (g.fine ? .14f : .05f) * fold(d) - .16f * bell(d.x, .16f) - .10f * step(-.4f, -1.f, d.y);
    }, [&](V3 d) { return .95f * step(.55f, 1.f, fold(d)); }, {0, 1, 0});
    g.limb({16, 8}, {0, 0}, [](float t) { return V3{0, -1.04f + .4f * t, -.1f}; }, [](float t, float) { return .22f * ends(t, .4f, 0); }, kDark);
}

// A seed with two leaves.
void growStarts(Grower& g)
{
    g.ball({28, 18}, {6, 4}, {0, -.70f, 0}, {.31f, .27f, .29f}, [](V3 d) { return 1 - .12f * bell(d.x + .3f * d.y, .10f); },
           [](V3 d) { return .8f * bell(d.x + .3f * d.y, .10f); });
    g.limb({10, 12}, {1, 2}, [](float t) { return V3{.05f * std::sin(3 * t), -.62f + .60f * t, .02f}; }, [](float t, float) { return .085f - .01f * t; }, kDark);
    for (const float s : {-1.f, 1.f}) {
        static constexpr P2 kRib[] = {{0, -.10f}, {.20f, .10f}, {.46f, .30f}, {.76f, .52f}, {.98f, .86f}};
        const auto rib = [&](float t) { P2 p = through(kRib, t); return V3{s * p.x, p.y * (s > 0 ? 1.f : .90f), .10f + .16f * std::sin(kPi * t)}; };
        const auto wide = [](float t) { return .37f * std::pow(std::max(0.f, std::sin(kPi * std::pow(std::clamp(t, 0.f, 1.f), .80f))), .8f) + .012f; };
        if (g.fine)
            g.limb({30, 30}, {0, 0}, rib, [&](float t, float a) { return wide(t) * (1 + .03f * std::cos(24 * t) * std::fabs(std::cos(a))) * (1 - .3f * bell(std::sin(a) - 1, .05f)); },
                   [](float t, float a) { return .9f * bell(std::cos(a), .10f) * (1 - .4f * t) + .55f * bell(std::fabs(std::cos(a)) - 1, .05f) + .4f * step(.85f, 1.f, t); }, .22f);
        else
            g.limb({0, 0}, {2, 5}, rib, [&](float t, float) { return wide(t); }, [](float t, float) { return .25f + .3f * t; }, .1f);
    }
}

// A flat lid with a rim: the operculum that closes a turn.
void growTurnEnds(Grower& g)
{
    static constexpr P2 kLid[] = {{0, -.20f}, {.50f, -.22f}, {.86f, -.17f}, {1.03f, -.05f}, {1.05f, .08f}, {.96f, .17f}, {.84f, .10f}, {.74f, .0f},
                                  {.50f, .06f}, {.30f, .16f}, {.19f, .32f}, {.27f, .52f}, {.20f, .66f}, {0, .70f}};
    g.turned({64, 52}, {12, 7}, [](float v) { return through(kLid, v); },
             [](float a, float v) { return 1 + .022f * std::cos(16 * a) * bell(v - .34f, .12f); }, [](V3 p) { return lean(p, .78f) + V3{0, -.14f, 0}; },
             [](float a, float v) { return .85f * bell(v - .53f, .04f) + .28f * bell(std::remainder(3 * a - 16 * v, kTau), .7f) * step(.55f, .6f, v) * (1 - step(.72f, .78f, v)) + step(.90f, 1.f, v); });
}

// A bell with a clapper.
void growNotice(Grower& g)
{
    static constexpr P2 kBell[] = {{0, .84f}, {.20f, .82f}, {.38f, .68f}, {.46f, .42f}, {.50f, .10f}, {.62f, -.24f}, {.90f, -.50f}, {.94f, -.60f},
                                   {.82f, -.57f}, {.52f, -.26f}, {.40f, .06f}, {.34f, .40f}, {0, .60f}};
    const auto set = [](V3 p) { return lean(p, -.34f) + V3{0, .04f, 0}; };
    g.turned({52, 44}, {10, 6}, [](float v) { return through(kBell, v); },
             [](float a, float v) { return 1 + .05f * std::cos(8 * a) * bell(v - .52f, .14f); }, set,
             [](float, float v) { return .8f * bell(v - .57f, .05f) + .35f * bell(v - .25f, .03f); });
    // The loop it hangs by.
    g.limb({10, 20}, {1, 4}, [&](float t) { return set(V3{0, .92f, 0} + pol(-2.5f + 5.f * t, .13f)); }, [](float, float) { return .055f; }, kDark);
    g.part = kLamp;
    g.limb({8, 8}, {1, 1}, [&](float t) { return set({0, .3f - .95f * t, 0}); }, [](float, float) { return .05f; }, [](float t, float) { return t; });
    g.bead(set({0, -.80f, 0}), .23f, 1, {22, 14}, {6, 4});
}

// Two valves, half open, with a pearl.
void growPermission(Grower& g)
{
    valves(g, .36f);
    g.part = kLamp;
    g.bead({0, .02f, .10f}, .27f, 1, {24, 16}, {7, 5});
}

// The same, shut, with a band around them.
void growDenied(Grower& g)
{
    valves(g, 0);
    g.part = kBone;
    g.skin({12, 60}, {3, 12}, [](float u, float v) {
        const float a = kTau * u, b = kTau * v, tall = .165f + .02f * std::sin(5 * b), k = std::cos(a), r = .075f;
        const V3    p{std::sin(b) * (.72f + r * k), .02f + tall * std::sin(a) + .06f * std::sin(b), std::cos(b) * (.80f + r * k)};
        return p;
    }, [](float u, float) { return .8f * bell(std::fabs(std::sin(kTau * u)) - .95f, .1f); });
    g.ball({18, 12}, {4, 3}, {0, .02f, .84f}, {.20f, .25f, .12f}, kSmooth, [](V3 d) { return .5f * step(.6f, 1.f, d.z); });
}

// A cut stump.
void growInterrupt(Grower& g)
{
    const auto set = [](V3 p) {
        // The cut looks up, to the viewer and a little to the left.
        const float cut = .52f - .62f * p.z + .20f * p.x;
        // Its roots reach down unevenly.
        const float r = std::hypot(p.x, p.z), toes = p.y < -.7f ? .16f * std::cos(5 * std::atan2(p.x, p.z) + .6f) * step(.5f, 1.f, r) : 0.f;
        return V3{p.x, p.y > .5f ? cut + (p.y - 1) : p.y - toes, p.z};
    };
    g.turned({64, 50}, {10, 6}, [](float v) {
        static constexpr P2 kSide[] = {{.0f, -.90f}, {.90f, -.92f}, {.70f, -.76f}, {.58f, -.60f}, {.55f, -.30f}, {.56f, -.05f}};
        if (v < .55f)
            return through(kSide, v / .55f);
        if (v < .68f)
            return P2{.56f + .06f * step(.55f, .68f, v), 1.f};
        const float r = 1 - (v - .68f) / .32f;
        return P2{.60f * r, 1.f + .05f * bell(r - .92f, .07f) - .05f * (1 - r)};
    }, [](float a, float v) { return 1 + (.24f * std::cos(5 * a + .6f) - .06f) * std::pow(1 - std::min(v / .55f, 1.f), 1.3f) + .05f * std::cos(9 * a) * (1 - step(.6f, .7f, v)); }, set,
             [](float, float v) {
                 const float r = v < .68f ? 2.f : 1 - (v - .68f) / .32f;
                 return .95f * bell(r - .94f, .06f) + (r < 1 ? .75f * std::pow(.5f + .5f * std::cos(kTau * 3.2f * r), 5.f) : 0.f);
             });
}

// A burst husk.
void growError(Grower& g)
{
    // What is left of it, with a hollow that still glows.
    g.ball({30, 20}, {7, 4}, {0, -.05f, -.12f}, {.50f, .50f, .40f}, [](V3 d) { return 1 - .75f * step(.35f, .95f, d.z) + .05f * lump(d, 7); },
           [](V3 d) { return step(.55f, .95f, d.z); });
    static constexpr float kAngle[] = {.10f, .95f, 1.75f, 2.65f, 3.50f, 4.40f, 5.45f}, kLong[] = {1.08f, .80f, 1.06f, .86f, 1.02f, .74f, 1.04f};
    for (std::size_t k = 0; k < std::size(kAngle); ++k) {
        const float a = kAngle[k], l = kLong[k];
        g.limb({18, 22}, {2, 3}, [&](float t) {
            const float r = .30f + (l - .30f) * std::pow(t, .85f);
            return pol(a + .22f * t * t * (k % 2 ? 1.f : -1.f), r, .02f + .42f * std::sin(2.3f * t) - .30f * t * t);
        }, [&](float t, float u) {
            const float torn = 1 + .20f * std::sin(19 * t + num(static_cast<int>(k)) * 2 + (std::cos(u) > 0 ? 1.5f : 0.f)) * step(.1f, .4f, t);
            return .27f * std::pow(1 - t, .75f) * torn + .012f;
        }, [](float t, float u) { return .55f * bell(std::fabs(std::cos(u)) - 1, .06f) + .8f * step(.8f, 1.f, t) + .5f * (1 - step(0.f, .25f, t)); }, .16f, pol(a, .35f, 1));
    }
}

// Pressed discs.
void growCompaction(Grower& g)
{
    static constexpr float kWide[] = {.80f, 1.02f, .92f, .66f}, kAside[] = {.05f, -.04f, .07f, -.03f};
    for (int k = 0; k < 4; ++k) {
        const auto i = static_cast<std::size_t>(k);
        const V3   c{kAside[i], -.68f + .45f * num(k), 0};
        g.turned({52, 18}, {10, 3}, [&](float v) {
            const float a = kPi * (v - .5f), s = std::sin(a);
            return P2{kWide[i] * (.55f * std::cos(a) + .45f * std::sqrt(std::max(0.f, std::cos(a)))), .235f * s * (1 - .25f * s * s)};
        }, [&](float a, float v) { return 1 + (.035f * std::cos(7 * a + num(k) * 2) + .03f * std::sin(3 * a + num(k))) * std::sin(kPi * v); },
                 [&](V3 p) { return lean(p + c, .22f + .05f * num(k % 2)); },
                 [](float, float v) { return .85f * bell(v - .5f, .075f); });
    }
    g.part = kLamp;
    g.turned({30, 6}, {0, 0}, [](float v) { return P2{.52f, -.70f + 1.35f * v}; }, [](float, float) { return 1.f; }, [](V3 p) { return lean(p, .24f); }, [](float, float) { return .8f; });
}

// A piece of a double helix. node.hlsli turns it around the axis y.
void growModel(Grower& g)
{
    g.warp = .012f;
    const auto at = [](float s, float t) { const float a = 1.3f * kTau * t + s; return V3{.55f * std::cos(a), -1.f + 2 * t, .55f * std::sin(a)}; };
    for (const float s : {0.f, kPi * .86f})
        g.limb({14, 60}, {3, 12}, [&](float t) { return at(s, t); }, [](float t, float) { return .145f * ends(t, .04f, .04f) * (1 + .10f * std::cos(70 * t)); },
               [](float t, float) { return .45f * bell(t, .06f) + .45f * bell(t - 1, .06f); });
    g.part = kLamp;
    for (int k = 0; k < 7; ++k) {
        const float t = .08f + .14f * num(k);
        g.limb({9, 14}, {1, 1}, [&](float x) { return mix(at(0, t), at(kPi * .86f, t), x); }, [](float x, float) { return .05f + .055f * bell(x - .5f, .16f); },
               [](float x, float) { return .35f + .65f * bell(x - .5f, .2f); }, 1, {.1f, 1, 0});
    }
}

// Three lobes.
void growMode(Grower& g)
{
    for (int k = 0; k < 3; ++k) {
        const V3 d = pol(kTau * num(k) / 3, 1);
        g.ball({36, 24}, {7, 5}, d * .50f, {.50f, .50f, .44f}, [&](V3 q) {
            const float away = q.x * d.x + q.y * d.y;
            return 1 - .20f * step(.86f, 1.f, q.z * .92f + away * .38f) + .10f * std::max(0.f, away) - .04f * std::cos(8 * q.x + 6 * q.y);
        }, [&](V3 q) { return bell(q.z * .92f + (q.x * d.x + q.y * d.y) * .38f - 1, .10f); }, {0, 0, 1});
    }
    g.part = kLamp;
    g.bead({0, 0, .34f}, .15f, 1, {18, 12}, {5, 3});
}

// A barbed claw.
void growHook(Grower& g)
{
    static constexpr P2 kClaw[] = {{-.42f, -.98f}, {-.60f, -.52f}, {-.56f, .05f}, {-.22f, .56f}, {.30f, .68f}, {.72f, .36f}, {.86f, -.22f}};
    const auto line = [](float t) { return way(kClaw, t); };
    const auto thick = [](float t) { return .33f * std::pow(std::max(0.f, 1 - t), .75f) + .05f * bell(t, .1f) + .008f; };
    g.limb({30, 48}, {6, 9}, line, [&](float t, float a) { return thick(t) * (1 + .05f * std::cos(40 * t) * (1 - step(.3f, .6f, t))) * (1 + .10f * bell(std::cos(a) - 1, .2f)) * ends(t, .16f, 0); },
           [](float t, float) { return step(.50f, 1.f, t); }, .85f);
    g.part = kBone;
    for (int k = 0; k < 5; ++k) {
        const float t = .16f + .145f * num(k);
        const V3    o = line(t), d = norm(line(t + .01f) - line(t - .01f)), out{-d.y, d.x, 0};
        const float l = .34f - .035f * num(k);
        g.limb({9, 10}, {1, 1}, [&](float s) { return o + out * (thick(t) * .75f + l * s) - d * (.26f * s * s); }, [&](float s, float) { return (g.fine ? .095f : .11f) * (1 - s) + .006f; },
               [](float s, float) { return .9f * step(.3f, 1.f, s); });
    }
}

// A block of gills.
void growContext(Grower& g)
{
    const auto set = [](V3 p) { return yaw(lean(p, .12f), -.50f); };
    for (int k = 0; k < 6; ++k) {
        const float x = -.90f + .36f * num(k), tall = .90f - .05f * std::fabs(num(k) - 2.4f);
        g.limb({24, 24}, {4, 3}, [&](float t) { return set({x + .05f * std::sin(5 * t + num(k)), -.90f + (tall + .88f) * t, 0}); },
               [&](float t, float a) {
                   const float q = std::pow(std::max(0.f, 1 - std::pow(std::fabs(2 * t - 1), 6.f)), .3f);
                   return .066f * q * (1 + .10f * std::sin(20 * t + num(k)) * step(.2f, 1.f, std::sin(a)));
               }, [](float t, float a) { return bell(std::sin(a) - 1, .16f) + .15f * step(.9f, 1.f, t); }, 7.0f, set({0, 0, 1}));
    }
    g.limb({16, 20}, {4, 2}, [&](float t) { return set({-1.02f + 2.04f * t, -.84f, -.05f}); }, [](float t, float) { return .17f * ends(t, .1f, .1f); }, kDark, 1.7f, set({0, 0, 1}));
}

// A leaf with a bite out of it.
void growFileChange(Grower& g)
{
    static constexpr P2 kRib[] = {{-.20f, -.70f}, {-.10f, -.30f}, {0, .10f}, {.10f, .55f}, {.26f, 1.04f}};
    const auto rib  = [](float t) { return way(kRib, t); };
    const auto wide = [](float t) { return .80f * std::pow(std::max(0.f, std::sin(kPi * std::pow(std::clamp(t, 0.f, 1.f), .72f))), .75f) + .01f; };
    const auto bite = [](float t) { return step(.36f, .42f, t) * (1 - step(.82f, .87f, t)); };
    const auto edge = [&](float t, bool right) {
        const float w = wide(t) * (1 + .03f * std::sin(26 * t));
        if (!right)
            return w;
        const float left = .13f + .13f * std::fabs(std::sin(kPi * (t - .40f) / .145f));
        return w + (std::min(w, left) - w) * bite(t);
    };
    g.skin({30, 60}, {4, 12}, [&](float u, float v) {
        const float x = 2 * u - 1, w = edge(v, x > 0);
        const V3    d = norm(rib(std::min(1.f, v + .02f)) - rib(std::max(0.f, v - .02f)));
        const float vein = .022f * std::cos(24 * v - 9 * std::fabs(x) * w);
        return rib(v) + V3{d.y, -d.x, 0} * (x * w) + V3{0, 0, .30f * sqr(x * w) / .5f - .10f + .16f * std::sin(3 * v) + vein * std::fabs(x)};
    }, [&](float u, float v) {
        const float x = 2 * u - 1;
        return (x > 0 ? bite(v) * bell(x - 1, .22f) : 0.f) + .45f * std::pow(.5f + .5f * std::cos(24 * v - 9 * std::fabs(x) * edge(v, x > 0)), 8.f);
    });
    g.limb({12, 36}, {1, 4}, [&](float t) { return t < .22f ? mix(V3{-.36f, -1.06f, 0}, rib(0), t / .22f) + V3{0, 0, -.04f} : rib((t - .22f) / .78f) + V3{0, 0, .02f + .10f * std::sin(3 * (t - .22f) / .78f)}; },
           [](float t, float) { return .075f * (1 - .75f * t); }, [](float t, float) { return .5f * step(.2f, .4f, t); });
}

// A holdfast with three feet.
void growPlace(Grower& g)
{
    static constexpr P2 kLeg[] = {{0, .34f}, {.34f, .30f}, {.62f, -.02f}, {.70f, -.46f}, {.78f, -.84f}};
    for (const float a : {-1.f, 0.f, 1.f}) {
        const auto leg = [&](float t) { const P2 p = through(kLeg, t); return a == 0 ? V3{-.04f * t, p.y - .10f * t, p.x * .85f} : V3{a * p.x, p.y, -.10f * t}; };
        g.limb({20, 30}, {4, 4}, leg, [](float t, float b) { return (.21f - .09f * t) * (1 + .05f * std::cos(4 * b + 5 * t)); }, [](float t, float) { return .35f * bell(t - .55f, .12f); }, 1, a == 0 ? V3{1, 0, 0} : V3{0, 0, 1});
        g.ball({26, 14}, {6, 2}, leg(1) + V3{0, -.05f, 0}, {.27f, .13f, .24f}, [](V3 d) { return 1 + .06f * std::cos(7 * std::atan2(d.x, d.z)) * (1 - d.y * d.y); }, [](V3 d) { return .9f * bell(d.y + .25f, .25f); });
    }
    g.limb({22, 22}, {5, 3}, [](float t) { return V3{.04f * std::sin(4 * t), .16f + .84f * t, 0}; }, [](float t, float) { return (.25f - .12f * std::sin(kPi * t * .72f) + .11f * step(.6f, .9f, t)) * ends(t, .12f, .14f); }, kDark);
    g.part = kLamp;
    g.bead({.0f, .97f, .06f}, .13f, 1, {16, 10}, {4, 3});
}

// A sand dollar.
void growConfig(Grower& g)
{
    const auto petal = [](float a, float r) {
        const float d = std::remainder(a, kTau / 5) * r, w = .13f * std::sqrt(std::max(0.f, 1 - sqr((r - .46f) / .30f)));
        return w > 0 ? step(w + .02f, w - .03f, std::fabs(d)) * (.55f + .45f * step(w - .08f, w - .02f, std::fabs(d))) : 0.f;
    };
    const auto rim = [](float a) { return .99f - .19f * std::pow(.5f + .5f * std::cos(5 * a + kPi), 14.f) + .02f * std::cos(5 * a); };
    // The front from the middle to the rim, and the back.
    g.skin({100, 39}, {20, 3}, [&](float u, float v) {
        const float a = kTau * u, r = v < .72f ? v / .72f : 1 - .9f * (v - .72f) / .28f, back = v < .72f ? 0.f : 1.f;
        const float edge = std::sqrt(std::max(0.f, 1 - std::pow(r, 5.f)));
        const float z = back > 0 ? -.10f * edge : (.16f + .10f * (1 - r * r)) * edge + (g.fine ? .045f * petal(a, r) : 0.f);
        return lean(pol(a, r * rim(a), z), .16f);
    }, [&](float u, float v) {
        const float r = v / .72f;
        return v < .72f ? petal(kTau * u, r) + bell(r, .10f) + .35f * bell(r - .97f, .03f) : 0.f;
    });
}

// A round mouth with teeth.
void growElicit(Grower& g)
{
    g.skin({64, 26}, {16, 4}, [&](float u, float v) {
        const float a = kTau * u, b = kTau * v, r = .235f * (1 + .08f * std::cos(9 * a) + .04f * std::sin(4 * a));
        return pol(a, .75f + r * std::cos(b), 1.05f * r * std::sin(b));
    }, [](float, float v) { return .8f * bell(std::remainder(kTau * v - 2.35f, kTau), .30f); });
    g.part = kThroat;
    g.skin({30, 10}, {8, 1}, [](float u, float v) { return pol(kTau * u, .66f * (1 - v), -.05f - .45f * std::sqrt(v)); }, [](float, float v) { return step(.45f, 1.f, v); });
    g.part = kBone;
    const int n = 9;
    for (int k = 0; k < n; ++k) {
        const float a = kTau * (num(k) + .5f) / n, l = k % 2 ? .36f : .44f;
        g.limb({12, 12}, {1, 1}, [&](float t) { return pol(a + .10f * t, .70f - (l + .07f) * t, .04f + .05f * std::sin(2.6f * t)); }, [&](float t, float) { return .165f * (1 - t) + .005f; },
               [](float t, float) { return .25f * step(.6f, 1.f, t); });
    }
}

// A lump with three knobs.
void growOther(Grower& g)
{
    g.ball({44, 28}, {8, 5}, {0, -.12f, 0}, {.70f, .62f, .58f}, [](V3 d) { return 1 + .13f * lump(d, 3.3f) + .025f * lump(d, 11); },
           [](V3 d) { return .5f * bell(lump(d, 5), .10f); });
    static constexpr float kAngle[] = {-.80f, .42f, 1.65f}, kLong[] = {1.02f, .98f, .98f};
    for (std::size_t k = 0; k < 3; ++k) {
        const V3 d = pol(kAngle[k], 1, .15f), c{0, -.12f, 0};
        g.limb({14, 10}, {3, 1}, [&](float t) { return c + d * (.45f + (kLong[k] - .55f) * t); }, [](float t, float) { return .17f - .05f * std::sin(kPi * t); }, kDark);
        g.ball({20, 14}, {5, 4}, c + d * kLong[k], {.21f, .21f, .21f}, [](V3 q) { return 1 + .05f * lump(q, 5); }, [&](V3 q) { return step(.55f, 1.f, matter::dot(q, norm(d + V3{0, 0, .6f}))); });
    }
}

} // namespace cx::wet::symbiont
