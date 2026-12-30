#include "looks/symbiont/forms_grow.h"

#include <array>

// The bodies of calls.
namespace cx::wet::symbiont {
namespace {

constexpr auto kSmooth = [](V3) { return 1.f; };
constexpr auto kEven   = [](float, float) { return 1.f; };
constexpr auto kDark   = [](float, float) { return 0.f; };

float num(int i) { return static_cast<float>(i); }

// A coil that opens, `size` times as large around `c`.
void shell(Grower& g, float size, V3 c)
{
    constexpr float kTurns = 2.6f, kMore = 2.15f, kEnd = 2.05f;   // the mouth looks down on the right
    const auto coil = [=](float t) {
        const float left = kTurns * (1 - t);
        const float R    = .67f * std::pow(kMore, -left);
        const V3    p    = pol(kEnd - kTau * left, R, .55f * (1 - R / .67f));
        return c + (p + V3{-.10f, -.04f, -.1f}) * size;
    };
    const auto thick = [=](float t, float a) {
        const float left = kTurns * (1 - t);
        const float ribs = 1 + .075f * std::cos(kTau * 11 * left) * step(.1f, .5f, t);
        const float lip  = 1 + .30f * step(.95f, 1.f, t);
        return size * .67f * .41f * std::pow(kMore, -left) * ribs * lip * (1 + .05f * std::cos(2 * a)) * ends(t, .04f, 0);
    };
    g.limb({22, 120}, {4, 16}, coil, thick, [](float t, float) { return .55f * step(.93f, 1.f, t) + .35f * (1 - step(.0f, .3f, t)); });
    // Its foot looks out of the mouth.
    g.part         = kLamp;
    const V3 mouth = coil(1), back = coil(.97f), d = norm(mouth - back);
    g.ball({18, 12}, {4, 3}, mouth + d * (.03f * size), V3{.27f, .27f, .27f} * size, kSmooth, [](V3) { return .9f; });
    g.part = kFlesh;
}

} // namespace

// A cup with a lens in it.
void growRead(Grower& g)
{
    static constexpr P2 kCup[] = {{0, -1.02f}, {.24f, -1.f}, {.27f, -.88f}, {.30f, -.74f}, {.62f, -.55f}, {.86f, -.18f},
                                  {.95f, .18f}, {1.02f, .30f}, {.93f, .33f}, {.80f, .12f}, {.62f, -.18f}, {.30f, -.36f}, {0, -.40f}};
    const auto set = [](V3 p) { return lean(p, .50f) + V3{0, .06f, 0}; };
    g.turned({56, 34}, {9, 6}, [](float v) { return through(kCup, v); },
             [](float a, float v) { return 1 + .07f * bell(v - .6f, .16f) * std::cos(7 * a) + .03f * std::cos(3 * a); }, set,
             [](float, float v) { return .75f * bell(v - .62f, .05f); });
    g.part = kLamp;
    g.ball({30, 20}, {7, 5}, set({0, .16f, 0}), {.58f, .54f, .58f}, kSmooth, [](V3 d) { return .55f + .45f * step(-.2f, .9f, d.z * .8f + d.y * .3f); });
}

// A pod that has been opened and sewn up again.
void growEdit(Grower& g)
{
    static constexpr P2 kSpine[] = {{-.62f, -.86f}, {-.40f, -.42f}, {-.02f, .02f}, {.36f, .42f}, {.66f, .88f}};
    const auto spine = [](float t) { return way(kSpine, t); };
    const auto body  = [](float t) { return .47f * std::pow(std::max(0.f, std::sin(kPi * std::clamp(t, 0.f, 1.f))), .72f); };
    const auto open  = [](float t) { return step(.10f, .30f, t) * (1 - step(.70f, .90f, t)); };
    g.limb({52, 40}, {7, 6}, spine, [&](float t, float a) {
        const float d = std::remainder(a - kTau / 4 - .12f * std::sin(9 * t), kTau);
        return body(t) * (1 - open(t) * (.42f * bell(d, .22f) - .15f * bell(std::fabs(d) - .5f, .2f)) + .03f * std::cos(5 * a + 6 * t));
    }, [&](float t, float a) { return open(t) * bell(std::remainder(a - kTau / 4 - .12f * std::sin(9 * t), kTau), .27f); });

    // The threads reach out on both sides, so that they are seen at any size.
    g.part  = kBone;
    const V3 along = norm(spine(.55f) - spine(.45f)), side{along.y, -along.x, 0};
    for (int k = 0; k < 6; ++k) {
        const float t = .20f + .12f * num(k), r = body(t) * 1.10f, skew = k % 2 ? .10f : -.10f;
        const V3    c = spine(t);
        g.limb({7, 18}, {1, 2}, [&](float s) {
            const float a = kPi * (s * 1.16f - .08f), out = 1 + .55f * std::pow(std::fabs(2 * s - 1), 6.f);
            return c + side * (-std::cos(a) * r * out) + V3{0, 0, std::sin(a) * r * (g.fine ? .93f : 0.f)} + along * (skew * (s - .5f) * 2);
        }, [&](float s, float) { return (g.fine ? .046f : .06f) * (1 - .9f * std::pow(std::fabs(2 * s - 1), 5.f)); },
               [](float, float) { return .1f; });
    }
}

// A drop that has just been drawn out: its tip is fresh.
void growWrite(Grower& g)
{
    static constexpr P2 kSpine[] = {{-.05f, -1.f}, {-.08f, -.55f}, {-.06f, -.05f}, {-.10f, .42f}, {.10f, .80f}, {.42f, .80f}};
    static constexpr P2 kThick[] = {{0, 0}, {.52f, 0}, {.66f, 0}, {.62f, 0}, {.42f, 0}, {.25f, 0}, {.16f, 0}, {.11f, 0}, {.09f, 0}};
    g.limb({36, 44}, {8, 9}, [](float t) { return way(kSpine, t); },
           [](float t, float a) { return through(kThick, t).x * (1 + .055f * std::cos(4 * a + 9 * t) * (1 - t)); },
           [](float t, float) { return step(.62f, .95f, t); });
    g.part = kLamp;
    g.bead({.45f, .74f, 0}, .21f, 1, {20, 14}, {6, 4});
}

// A radiolarian.
void growSearch(Grower& g)
{
    const auto holes = [](V3 d) { return .5f + .5f * std::cos(11 * d.x + 2 * d.y) * std::cos(11 * d.y - 2 * d.z) * std::cos(9 * d.z); };
    g.ball({40, 26}, {8, 5}, {}, {.47f, .47f, .47f}, [&](V3 d) { return 1 - .13f * step(.5f, .8f, holes(d)); },
           [&](V3 d) { return .95f * step(.55f, .85f, holes(d)); });
    g.part  = kBone;
    g.along = true;
    const int around = g.fine ? 13 : 11;
    for (int k = 0; k < around + (g.fine ? 7 : 0); ++k) {
        const bool  rim = k < around;
        const float a   = rim ? kTau * num(k) / num(around) + .13f * std::sin(num(k) * 5.f) : kTau * num(k - around) / 7 + .2f;
        const float z   = rim ? .22f * std::sin(num(k) * 2.4f) : .72f;
        const V3    d   = norm(pol(a, 1, z / .7f));
        const float l   = rim ? 1.04f + .10f * std::sin(num(k) * 7.1f) : .95f;
        const V3    b   = pol(a + kTau / 4, .09f * std::sin(num(k) * 3.7f));
        g.limb({6, 12}, {1, 2}, [&](float t) { return d * (.40f + (l - .40f) * t) + b * (t * t); },
               [&](float t, float) { return (.062f * (1 - .62f * t) + .042f * bell(t - .90f, .07f)) * (g.fine ? ends(t, 0, .10f) : 1.f); },
               [](float t, float) { return step(.45f, 1.f, t); });
    }
}

void growShell(Grower& g) { shell(g, 1.f, {}); }

// The same shell in a ring that turns.
void growBackground(Grower& g)
{
    shell(g, .72f, {.03f, .02f, 0});
    g.part = kBone;
    const auto knots = [](float t) { return std::pow(.5f + .5f * std::cos(kTau * 7 * t), 6.f); };
    g.skin({9, 112}, {2, 24}, [&](float u, float v) {
        const float a = kTau * u, r = .048f + .062f * knots(v);
        const V3    p = pol(kTau * v, .95f + r * std::cos(a), r * std::sin(a));
        return p;
    }, [&](float, float v) { return .10f + .9f * knots(v); });
}

// An eye on a stalk. Row 0 of the eyeball looks at the viewer.
void growMonitor(Grower& g)
{
    static constexpr P2 kStalk[] = {{.10f, -1.02f}, {.02f, -.82f}, {-.12f, -.55f}, {-.10f, -.28f}, {0, -.02f}, {0, .2f}};
    g.limb({18, 26}, {4, 4}, [](float t) { return way(kStalk, t); },
           [](float t, float a) { return (.15f + .22f * bell(t, .16f) * (1 + .4f * std::cos(3 * a)) + .10f * step(.7f, 1.f, t)) * (1 + .07f * std::cos(60 * t)) * ends(t, .09f, 0); }, kDark);
    const V3 eye{0, .40f, 0};
    // Lids: a bowl around the ball, open in front.
    g.skin({44, 16}, {9, 3}, [&](float u, float v) {
        const float a = kTau * u, open = .98f + .13f * std::cos(2 * a), b = open + (kPi - open) * v;
        const float r = .61f + .05f * bell(v, .12f);
        return eye + pol(a, r * std::sin(b), r * std::cos(b));
    }, [](float, float v) { return .45f * bell(v, .08f); });
    g.part  = kLamp;
    g.along = true;
    g.ball({32, 24}, {6, 4}, eye, {.55f, .55f, .55f}, [](V3 d) { return 1 + .07f * bell(1 - d.z, .12f); },
           [](V3 d) { return d.z > .35f ? 1.f : .0f; }, {0, 0, -1});
    g.part = kBone;
    for (int k = 0; k < 5; ++k) {
        const float a = -.95f + .475f * num(k);
        g.limb({5, 6}, {0, 0}, [&](float t) { return eye + pol(a * (1 + .12f * t), .58f + .22f * t, .22f + .1f * t); },
               [](float t, float) { return .048f * (1 - .8f * t); }, [](float t, float) { return t; });
    }
}

// A round net with spokes.
void growWeb(Grower& g)
{
    constexpr int   kSpokes = 8;
    constexpr float kOff    = .2f;
    const auto      dome    = [](V3 p) { return V3{p.x, p.y, .30f * (1 - p.x * p.x - p.y * p.y)}; };
    const auto      reach   = [](float a) { return 1 + .06f * std::sin(3 * a + 1); };
    for (const float R : {.94f, .66f, .39f})
        g.skin({7, 96}, {R > .6f ? 1 : 0, 16}, [&](float u, float v) {
            const float a = kTau * v, sag = sqr(std::sin((a - kOff) * kSpokes / 2)), r = R * reach(a) * (1 - .17f * sag);
            const float w = (R > .9f ? .052f : .042f) * (1.35f - .5f * sag), b = kTau * u;
            return g.fine ? dome(pol(a, r + w * std::cos(b))) + V3{0, 0, w * std::sin(b)} : dome(pol(a, r + 1.5f * w * (2 * u - 1)));
        }, [&](float, float v) { return .12f + .88f * std::pow(sqr(std::cos((kTau * v - kOff) * kSpokes / 2)), 10.f); });
    g.part = kBone;
    for (int k = 0; k < kSpokes; ++k) {
        const float a = kOff + kTau * num(k) / kSpokes, l = 1.05f * reach(a);
        g.limb({6, 12}, {1, 1}, [&](float t) { return dome(pol(a, .1f + (l - .1f) * t)); },
               [&](float t, float) { return (g.fine ? .055f : .06f) * (1.15f - .4f * t) + .03f * bell(t - .93f, .06f); },
               [](float t, float) { return .25f + .5f * step(.8f, 1.f, t); });
    }
    g.part = kLamp;
    g.ball({18, 10}, {6, 3}, {0, 0, .30f}, {.20f, .20f, .13f}, kSmooth, [](V3) { return 1.f; });
}

// A capsid: facets and pegs.
void growMcp(Grower& g)
{
    std::array<V3, 12> at{};
    constexpr float    kGold = 1.618034f;
    for (int k = 0; k < 12; ++k) {
        const float a = k & 1 ? 1.f : -1.f, b = k & 2 ? kGold : -kGold;
        const V3    p = k < 4 ? V3{0, a, b} : k < 8 ? V3{a, b, 0} : V3{b, 0, a};
        at[static_cast<std::size_t>(k)] = lean(roll(norm(p), .18f), .30f);
    }
    constexpr float kR = .74f;
    for (std::size_t a = 0; a < 12; ++a)
        for (std::size_t b = a + 1; b < 12; ++b)
            for (std::size_t c = b + 1; c < 12; ++c) {
                if (matter::dot(at[a], at[b]) < .4f || matter::dot(at[b], at[c]) < .4f || matter::dot(at[a], at[c]) < .4f)
                    continue;
                const V3 p[3] = {at[a] * kR, at[b] * kR, at[c] * kR}, m = (p[0] + p[1] + p[2]) * (1 / 3.f);
                if (!g.fine) {
                    g.facet(p[0], p[1], p[2], .1f, .1f, .1f);
                    continue;
                }
                // Each facet is a shallow dish in a raised frame.
                V3 q[3], w[3];
                for (int k = 0; k < 3; ++k) {
                    q[k] = mix(p[k], m, .26f) * 1.015f;
                    w[k] = mix(p[k], m, .40f) * .93f;
                }
                for (int k = 0; k < 3; ++k) {
                    const int n = (k + 1) % 3;
                    g.facet(p[k], p[n], q[n], .05f, .05f, .05f);
                    g.facet(p[k], q[n], q[k], .05f, .05f, .05f);
                    g.facet(q[k], q[n], w[n], .1f, .1f, .8f);
                    g.facet(q[k], w[n], w[k], .1f, .8f, .8f);
                    g.facet(w[k], w[n], m * 1.0f, .55f, .55f, .15f);
                }
            }
    g.part  = kBone;
    g.along = true;
    for (const V3& d : at)
        g.limb({10, 12}, {d.z < -.5f ? 0 : 1, 2}, [&](float t) { return d * (.66f + .38f * t); },
               [&](float t, float) { return g.fine ? (.065f + .075f * step(.55f, .75f, t)) * ends(t, 0, .22f) : .07f + .06f * t; },
               [](float t, float) { return step(.5f, .7f, t); }, 1, std::fabs(d.z) > .9f ? V3{0, 1, 0} : V3{0, 0, 1});
}

// A coiled fern.
void growSkill(Grower& g)
{
    constexpr float kBent = .36f, kTurns = 1.75f, kR = .56f;
    const V3        c{.12f, .30f, 0};
    static constexpr P2 kStem[] = {{.22f, -1.f}, {-.06f, -.78f}, {-.32f, -.40f}, {-.43f, 0.f}, {-.44f, .30f}};
    const auto line = [&](float t) {
        if (t < kBent)
            return way(kStem, t / kBent);
        const float s = (t - kBent) / (1 - kBent), a = s * kTurns * kTau;
        return c + pol(-kTau / 4 + a, kR * std::exp(-.155f * a), .12f * s);
    };
    g.limb({16, 80}, {3, 20}, line, [](float t, float) { return (.145f - .085f * t) * (1 + .5f * bell(t - 1, .05f)) * ends(t, .05f, .02f); },
           [](float t, float a) { return step(.55f, 1.f, t) * .9f + .2f * bell(std::sin(a) - 1, .3f); });
    g.along = true;
    const int n = g.fine ? 19 : 9;
    for (int k = 0; k < n; ++k) {
        const float t = .14f + .56f * num(k) / num(n - 1);
        const V3    o = line(t), d = norm(line(t + .01f) - line(t - .01f)), out{-d.y, d.x, 0};
        const float l = .31f * (1 - .45f * sqr(num(k) / num(n - 1)));
        g.limb({8, 8}, {1, 1}, [&](float s) { return o + out * (.06f + l * s) + d * (.16f * s * s) + V3{0, 0, .05f * s}; },
               [&](float s, float) { return .062f * (g.fine ? std::sin(kPi * std::clamp(.12f + .88f * s, 0.f, 1.f)) + .15f : 1.2f - s); },
               [](float s, float) { return .7f * step(.3f, 1.f, s); }, .4f);
    }
}

// An egg with a window, and what grows in it.
void growSpawn(Grower& g)
{
    const auto egg = [](V3 d, float r) { return V3{d.x * (.80f - .10f * d.y) * r, d.y * .98f * r, d.z * .74f * r}; };
    // Out over the shell, around the rim of the window and back inside.
    g.skin({48, 34}, {10, 6}, [&](float u, float v) {
        const float a = kTau * u, w = 1 - v, b = .82f + .05f * std::cos(3 * a), in = step(.42f, .56f, w);
        const float s = w < .5f ? kPi - (kPi - b) * (w / .5f) : b + (kPi - b) * ((w - .5f) / .5f);
        return egg(pol(a, std::sin(s), std::cos(s)), 1 - .13f * in + .03f * bell(w - .5f, .06f));
    }, [](float, float v) { return .85f * bell(v - .5f, .05f) + .10f * (v < .5f ? 1.f : 0.f); });
    g.part = kLamp;
    // Curled, head on top.
    const auto back = [](float t) {
        const float a = -.55f + 4.0f * t;
        return V3{.02f, .0f, .28f} + pol(a, .29f - .05f * t, .05f * std::sin(5 * t));
    };
    g.limb({18, 30}, {5, 6}, back, [](float t, float) { return (.235f - .20f * std::pow(t, .55f) + .055f * bell(t - .42f, .16f)) * ends(t, .16f, .04f); },
           [](float t, float) { return .75f + .25f * bell(t, .3f); });
    g.part = kThroat;
    g.bead(back(.07f) + V3{.03f, .02f, .17f}, .055f, 0, {10, 6}, {0, 0});
}

// A dart with a long tail.
void growSend(Grower& g)
{
    const V3 d = pol(.80f, 1), side{d.y, -d.x, 0};
    static constexpr P2 kHead[] = {{.06f, 0}, {.24f, 0}, {.36f, 0}, {.40f, 0}, {.36f, 0}, {.26f, 0}, {.13f, 0}, {0, 0}};
    g.limb({28, 26}, {5, 4}, [&](float t) { return d * (.0f + 1.08f * t); },
           [](float t, float a) { return through(kHead, t).x * (1 + .12f * bell(std::sin(a) - 1, .15f)); },
           [](float t, float) { return .25f * bell(t - .45f, .2f) + step(.70f, 1.f, t); }, .8f);
    for (const float s : {-1.f, 1.f})
        g.limb({12, 16}, {1, 2}, [&](float t) { return d * (.62f - .82f * t) + side * (s * (.12f + .50f * std::pow(t, .8f))) + V3{0, 0, -.06f * t}; },
               [&](float t, float) { return (g.fine ? .22f : .19f) * std::pow(1 - t, .8f) * ends(t, .05f, 0) + .004f; }, [](float t, float) { return .8f * step(.4f, 1.f, t); }, .35f);
    g.along = true;
    g.part  = kBone;
    g.limb({10, 40}, {1, 6}, [&](float t) { return d * (.12f - 1.24f * t) + side * (.13f * std::sin(9.f * t) * (.3f + t)); },
           [&](float t, float) { return (g.fine ? .13f : .13f) * (1 - .66f * t) + .045f * bell(t - .97f, .04f); },
           [](float t, float) { return .15f + .85f * step(.8f, 1.f, t); });
}

// An open pod with a row of peas.
void growTasks(Grower& g)
{
    static constexpr P2 kKeel[] = {{-1.04f, .52f}, {-.84f, .08f}, {-.45f, -.20f}, {0, -.30f}, {.45f, -.20f}, {.84f, .08f}, {1.04f, .52f}};
    const auto keel = [](float t) { return way(kKeel, t); };
    const auto wide = [](float t) { return .46f * std::pow(std::max(0.f, std::sin(kPi * std::clamp(t, 0.f, 1.f))), .62f) + .025f; };
    // From lip to lip below the peas, and back on the inside.
    g.skin({40, 36}, {6, 7}, [&](float u, float v) {
        const float w = u < 0 ? -u : u > 1 ? 2 - u : u, in = step(.46f, .54f, w), s = w < .5f ? w * 2 : 2 - w * 2;
        const float a = (s - .5f) * kTau * .66f, r = wide(v) * (1 - .15f * in) * (1 + .05f * std::cos(12 * v * kPi));
        const V3    d = norm(keel(std::min(1.f, v + .02f)) - keel(std::max(0.f, v - .02f))), down{d.y, -d.x, 0};
        const V3    below = norm(down * .80f + V3{0, 0, -.60f}), across = norm(matter::cross(d, below));
        return keel(v) + below * (r * std::cos(a)) + across * (r * std::sin(a));
    }, [](float u, float) { return .7f * bell(u - .5f, .045f) + .7f * bell(u, .04f) + .7f * bell(u - 1, .04f); });
    g.part = kLamp;
    for (int k = 0; k < 5; ++k) {
        const float t = .18f + .16f * num(k), r = .235f - .035f * std::fabs(num(k) - 2);
        g.bead(keel(t) + V3{0, .10f, .13f}, r, .75f, {20, 14}, {4, 3});
    }
}

namespace {

void branch(Grower& g, V3 from, float angle, float length, float thick, int depth, float seed)
{
    const V3 to   = from + pol(angle, length, .16f * std::sin(seed * 9));
    const V3 bent = pol(angle + kTau / 4, .10f * length * std::sin(seed * 5));
    const bool tip = depth == 0;
    g.limb({12, 12}, {1, tip ? 2 : 1}, [&](float t) { return mix(from, to, t) + bent * std::sin(kPi * t); },
           [&](float t, float a) { return thick * (1 - .22f * t) * (1 + .06f * std::cos(3 * a + 9 * t)) * (tip ? (1 + .45f * bell(t - .86f, .2f)) * (g.fine ? ends(t, 0, .14f) : 1.f) : 1.f); },
           [&](float t, float) { return tip ? step(.35f, .95f, t) : 0.f; });
    if (tip)
        return;
    const float turn = .50f - .045f * (3 - static_cast<float>(depth));
    branch(g, to, angle - turn * (1 + .22f * std::sin(seed * 7)), length * .80f, thick * .78f, depth - 1, seed + .37f);
    branch(g, to, angle + turn * (1 + .22f * std::cos(seed * 11)), length * .76f, thick * .78f, depth - 1, seed + .71f);
}

} // namespace

// Branching coral.
void growPlan(Grower& g)
{
    branch(g, {0, -1.f, 0}, .04f, .66f, .185f, 3, .3f);
    g.ball({18, 10}, {0, 0}, {0, -.98f, 0}, {.30f, .14f, .26f}, [](V3 d) { return 1 + .1f * std::cos(6 * d.x + 4 * d.z); }, [](V3) { return 0.f; });
}

// A crook with a bead below it.
void growQuestion(Grower& g)
{
    const V3   c{-.02f, .40f, 0};
    const auto crook = [&](float t) {
        const float a = -1.95f + 5.3f * std::min(t / .80f, 1.f), s = std::max(0.f, (t - .80f) / .20f);
        const V3    p = c + pol(a, .43f);
        return p + V3{.10f * s * (1 - s) - .0f * s, -.36f * s, 0} + V3{.09f * s, 0, 0};
    };
    g.limb({22, 56}, {4, 12}, crook, [](float t, float a) {
        return (.185f - .05f * t + .06f * bell(t, .12f)) * (1 + .05f * std::cos(46 * t) * step(.1f, .3f, t)) * (1 + .03f * std::cos(3 * a)) * ends(t, .07f, .06f);
    }, [](float t, float) { return .85f * (1 - step(.02f, .16f, t)); });
    g.part = kLamp;
    g.bead({.10f, -.77f, 0}, .25f, 1, {24, 16}, {7, 4});
}

// A waisted chrysalis.
void growWakeup(Grower& g)
{
    static constexpr P2 kHusk[] = {{0, -1.05f}, {.10f, -.98f}, {.34f, -.80f}, {.55f, -.56f}, {.56f, -.30f}, {.32f, -.08f}, {.17f, .06f},
                                   {.30f, .20f}, {.55f, .38f}, {.60f, .58f}, {.44f, .78f}, {.16f, .92f}, {0, 1.02f}};
    const auto set = [](V3 p) { return roll(lean(p, .1f), .10f); };
    g.turned({40, 64}, {8, 10}, [](float v) { return through(kHusk, v); },
             [](float a, float v) { return 1 + (v < .45f ? .07f * std::cos(kTau * 13 * v) : 0.f) + (v > .55f ? .06f * std::cos(5 * a) : 0.f); }, set,
             [](float a, float v) { return bell(v - .5f, .055f) + .75f * bell(std::remainder(a, kTau), .10f) * step(.58f, .66f, v) * (1 - step(.84f, .92f, v)); });
    g.part = kBone;
    for (const float s : {-1.f, 1.f})
        g.limb({9, 10}, {1, 1}, [&](float t) { return set({s * (.42f + .36f * t), .66f + .34f * t * t, 0}); }, [](float t, float) { return .10f * (1 - .85f * t); },
               [](float t, float) { return .8f * t; });
}

// A ribbed capsule.
void growTool(Grower& g)
{
    const auto set = [](V3 p) { return roll(lean(p, .18f), -.62f); };
    const auto rib = [](float v) { return std::pow(.5f + .5f * std::cos(kTau * 5.f * (v - .5f) / .72f), .7f); };
    g.turned({40, 72}, {8, 12}, [&](float v) {
        const float y = -1.02f + 2.04f * v, k = std::sqrt(std::max(0.f, 1 - std::pow(std::fabs(y) / 1.02f, 3.2f)));
        const float mid = step(.13f, .2f, v) * (1 - step(.8f, .87f, v));
        return P2{k * (.50f + mid * (.13f * rib(v) - .05f)), y};
    }, [](float a, float) { return 1 + .025f * std::cos(3 * a + 1); }, set,
             [&](float, float v) { return step(.13f, .2f, v) * (1 - step(.8f, .87f, v)) * std::pow(1 - rib(v), 2.f) * .95f; });
    g.part = kLamp;
    g.bead(set({0, 1.0f, 0}), .13f, 1, {14, 9}, {0, 0});
}

} // namespace cx::wet::symbiont
