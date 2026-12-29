#include "draw/core.h"
#include "draw/motion.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBg_cerebrum.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <optional>

// Cerebrum: one holographic brain above a projector. Every session owns a region of
// its cortex, and its terminal stands at the side on a leader line.
// bg_cerebrum.hlsl draws the brain, the projector and the room. This file decides who
// owns what, and turns every event into light.
namespace cx::wet {
namespace {

constexpr Col kGold{1.0f, .58f, .14f};
constexpr Col kAlarm{1.0f, .035f, .03f};
constexpr Col kMint{.62f, 1.0f, .72f};
constexpr Col kPhosphor{.05f, 1.0f, .30f};
constexpr Col kProse{.55f, .80f, .60f};
constexpr Col kQuiet{.20f, .36f, .24f};

constexpr float kWide = 2940, kHigh = 1848;   // the picture that pixels below are for
constexpr float kDist = 2600;
constexpr float kTilt = .30f;    // of the two columns towards the brain
constexpr float kCard = 58;      // height of a session's name above its terminal
constexpr float kEdge = 66;      // from the columns to the edge of the picture, pixels
constexpr float kFloor = 58;     // from the floor to the bottom of the picture, pixels
constexpr float kSway  = 48;     // of the camera, pixels
constexpr float kNear = 1.09f;   // the near side of the brain is this much larger
constexpr float kLag  = .16f;    // seconds that a spark runs along a leader line

constexpr std::size_t kMostRegions = 16, kMostRipples = 40;
constexpr int kRegionAt = 8, kShareAt = 72, kDashAt = 76, kRippleAt = 80;   // as in the shader

float sq(float x) { return x * x; }

// ------------------------------------------------------------ shape of the brain

float smin(float a, float b, float k)
{
    const float h = sat(.5f + .5f * (b - a) / k);
    return b + (a - b) * h - k * h * (1 - h);
}

float ellipsoid(V3 p, V3 r)
{
    const float a = len({p.x / r.x, p.y / r.y, p.z / r.z});
    const float b = len({p.x / (r.x * r.x), p.y / (r.y * r.y), p.z / (r.z * r.z)});
    return a * (a - 1) / std::max(b, 1e-4f);
}

// Cortex and cerebellum, as in the shader. The stem belongs to nobody.
float shape(V3 p)
{
    const V3 q{p.x, p.y, std::fabs(p.z)};
    float    c = ellipsoid(q - V3{-.42f, -.13f, .19f}, {.54f, .50f, .29f});
    c          = smin(c, ellipsoid(q - V3{.10f, -.20f, .20f}, {.63f, .51f, .32f}), .20f);
    c          = smin(c, ellipsoid(q - V3{.58f, .02f, .17f}, {.39f, .37f, .26f}), .20f);
    V3 m       = q - V3{-.07f, .31f, .27f};
    m.y += .20f * m.x;
    c = smin(c, ellipsoid(m, {.52f, .195f, .23f}), .022f);
    return std::min(c, ellipsoid(q - V3{.56f, .47f, .15f}, {.31f, .19f, .25f}));
}

// A place on the surface, and which way it faces.
struct Spot {
    V3 p{0, 0, -.3f}, n{0, 0, -1};
};

// The side of the brain that faces the viewer at rest, as a table: finding a point on
// it from the formula takes too long for every call in every frame.
class Relief {
public:
    Relief()
    {
        outline_.resize(kW * kH);
        spots_.resize(kW * kH);
        for (int j = 0; j < kH; ++j)
            for (int i = 0; i < kW; ++i) {
                const float x = xOf(i), y = yOf(j);
                float       d = 1e9f;
                for (float z = 0; z < .5f; z += .06f)
                    d = std::min(d, shape({x, y, z}));
                outline_[at(i, j)] = d;
                if (d < 0)
                    spots_[at(i, j)] = lift(x, y);
            }
    }

    // To the outline as seen from the side, negative inside.
    float outline(float x, float y) const
    {
        const float u = std::clamp(x / kStep + kW / 2, 0.f, kW - 1.01f);
        const float v = std::clamp(y / kStep + kH / 2, 0.f, kH - 1.01f);
        const int   i = static_cast<int>(u), j = static_cast<int>(v);
        const float a = u - static_cast<float>(i), b = v - static_cast<float>(j);
        return (outline_[at(i, j)] * (1 - a) + outline_[at(i + 1, j)] * a) * (1 - b) +
               (outline_[at(i, j + 1)] * (1 - a) + outline_[at(i + 1, j + 1)] * a) * b;
    }

    // The surface at (x, y), nothing outside of the outline.
    std::optional<Spot> spot(float x, float y) const
    {
        const float u = x / kStep + kW / 2, v = y / kStep + kH / 2;
        if (u < 0 || v < 0 || u >= kW - 1 || v >= kH - 1)
            return {};
        const int   i = static_cast<int>(u), j = static_cast<int>(v);
        const float a = u - static_cast<float>(i), b = v - static_cast<float>(j);
        V3          n{0, 0, 0};
        float       z = 0, sum = 0;
        for (int k = 0; k < 4; ++k) {
            const auto& s = spots_[at(i + (k & 1), j + (k >> 1))];
            if (!s)
                continue;
            const float w = ((k & 1) ? a : 1 - a) * ((k >> 1) ? b : 1 - b);
            z += s->p.z * w;
            n = n + s->n * w;
            sum += w;
        }
        if (sum < .2f)
            return {};
        return Spot{{x, y, z / sum}, norm(n)};
    }

private:
    static constexpr int   kW = 150, kH = 130;
    static constexpr float kStep = .02f;

    static float       xOf(int i) { return static_cast<float>(i - kW / 2) * kStep; }
    static float       yOf(int j) { return static_cast<float>(j - kH / 2) * kStep; }
    static std::size_t at(int i, int j) { return static_cast<std::size_t>(j * kW + i); }

    static std::optional<Spot> lift(float x, float y)
    {
        float z = -1.1f;
        for (int k = 0; k < 64 && z < .3f; ++k) {
            const float d = shape({x, y, z});
            if (d < .003f) {
                const V3    p{x, y, z};
                const float e = .012f;
                return Spot{p, norm({shape(p + V3{e, 0, 0}) - shape(p - V3{e, 0, 0}),
                                     shape(p + V3{0, e, 0}) - shape(p - V3{0, e, 0}),
                                     shape(p + V3{0, 0, e}) - shape(p - V3{0, 0, e})})};
            }
            z += d * .9f;
        }
        return {};
    }

    std::vector<float>               outline_;
    std::vector<std::optional<Spot>> spots_;
};

const Relief& relief()
{
    static const Relief r;
    return r;
}

// --------------------------------------------------------------------- regions

struct Seed {
    float x = 0, y = 0, R = 0;
};

// Which region owns a place, -1 for nobody. The shader decides in the same way.
int ownerOf(const std::vector<Seed>& r, float x, float y)
{
    const float wx = x + .028f * std::sin(y * 13) + .012f * std::sin(y * 31);
    const float wy = y + .028f * std::sin(x * 13 + 2) + .012f * std::sin(x * 31);
    float       best = 0;
    int         own  = -1;
    for (std::size_t i = 0; i < r.size(); ++i) {
        const float e = sq(wx - r[i].x) + sq(wy - r[i].y) - sq(r[i].R);
        if (e < best) {
            best = e;
            own  = static_cast<int>(i);
        }
    }
    return own;
}

// Sizes from the number of calls, then pushed apart until they fill the cortex.
std::vector<Seed> seeds(const std::vector<std::size_t>& calls)
{
    const std::size_t        n = calls.size();
    std::vector<Seed>        r(n);
    std::vector<std::size_t> o(n);
    std::iota(o.begin(), o.end(), std::size_t{0});
    std::stable_sort(o.begin(), o.end(), [&](auto a, auto b) { return calls[a] > calls[b]; });

    const auto  weight = [&](std::size_t i) { return 60 + static_cast<float>(calls[i]); };
    const auto  few    = static_cast<float>(n);
    float       sum    = 0;
    for (std::size_t i = 0; i < n; ++i)
        sum += weight(i);
    const float all = n < 3 ? .20f * few : std::min(.52f, .10f * few);
    for (std::size_t k = 0; k < n; ++k) {
        Seed&       q = r[o[k]];
        const float a = static_cast<float>(k) * 2.39996f + 2.7f;
        const float d = n < 3 ? .5f : std::sqrt((static_cast<float>(k) + .4f) / few) * .75f;
        q.R = std::clamp(std::sqrt(all * weight(o[k]) / sum), n > 10 ? .12f : .15f, .37f);
        q.x = d * std::cos(a);
        q.y = -.08f + .5f * d * std::sin(a);
    }
    if (n == 1)
        r[0].x = -.12f, r[0].y = -.16f;
    if (n == 2) {
        r[o[0]].x = -.42f, r[o[0]].y = -.10f;
        r[o[1]].x = .45f, r[o[1]].y = -.12f;
    }

    const Relief& brain = relief();
    for (int pass = 0; pass < 500; ++pass) {
        for (std::size_t i = 0; i < n; ++i)
            for (std::size_t j = i + 1; j < n; ++j) {
                Seed &      a = r[i], &b = r[j];
                const float dx = b.x - a.x, dy = b.y - a.y, d = std::sqrt(dx * dx + dy * dy) + 1e-4f;
                const float in = (a.R + b.R) * .97f - d;
                if (in <= 0)
                    continue;
                a.x -= dx * in * .25f / d;
                a.y -= dy * in * .25f / d;
                b.x += dx * in * .25f / d;
                b.y += dy * in * .25f / d;
            }
        for (Seed& q : r) {
            const float d = brain.outline(q.x, q.y) + q.R * .72f;
            if (d <= 0)
                continue;
            const float e  = .02f;
            const float gx = brain.outline(q.x + e, q.y) - brain.outline(q.x - e, q.y);
            const float gy = brain.outline(q.x, q.y + e) - brain.outline(q.x, q.y - e);
            const float l  = std::sqrt(gx * gx + gy * gy) + 1e-5f;
            q.x -= gx / l * d * .5f;
            q.y -= gy / l * d * .5f;
        }
    }
    return r;
}

// ---------------------------------------------------------------------- places
//
// The x and y of a Place are the middle of the thing itself at its depth z. The values
// of its own: for a session its region (x, y, R), size and height of the brain in
// pixels, and the side of its card. For a terminal the side.

enum { kX0, kY0, kR0, kBrain, kBrainY, kSide };

struct Card {
    float side = 1;   // 1 left, -1 right
    float top = 0, x = 0, z = 0, terminal = 0;
};

struct Rect {
    float x = 0, y = 0, hw = 0, hh = 0;
};

// Left edge of the columns to the middle of a card, in units.
float cardX(float side, float W, float w, float edge) { return side * (-W / 2 + edge + w / 2 * std::cos(kTilt)); }

// Two columns, each region on the side it is nearer to, from the top to the bottom as
// they lie on the brain.
bool columns(std::vector<Card>& c, const std::vector<Seed>& r, float W, float w, float edge,
             float topLeft, float topRight, float bottom, float middle)
{
    const std::size_t        n = c.size();
    std::vector<std::size_t> o(n);
    std::iota(o.begin(), o.end(), std::size_t{0});
    std::stable_sort(o.begin(), o.end(), [&](auto a, auto b) { return r[a].x < r[b].x; });

    const auto height = [&](std::size_t i) { return kCard + c[i].terminal; };
    float      sum    = 0;
    for (std::size_t i = 0; i < n; ++i)
        sum += height(i);
    const float share = (bottom - topLeft) / (bottom - topLeft + bottom - topRight);

    std::array<std::vector<std::size_t>, 2> side;
    float                                   before = 0;
    for (const std::size_t i : o) {
        bool left = n == 1 || before + height(i) * .5f < sum * share;
        if (n == 2)
            left = side[0].empty();
        before += height(i);
        side[left ? 0 : 1].push_back(i);
    }

    constexpr float kGap = 24;
    for (int s = 0; s < 2; ++s) {
        auto& v = side[static_cast<std::size_t>(s)];
        if (v.empty())
            continue;
        std::stable_sort(v.begin(), v.end(), [&](auto a, auto b) { return r[a].y < r[b].y; });
        float need = 0;
        for (const std::size_t i : v)
            need += height(i);
        const float top  = s ? topRight : topLeft;
        const float gaps = static_cast<float>(v.size() - 1);
        const float room = bottom - top - need;
        if (room < gaps * kGap)
            return false;
        const float g   = gaps > 0 ? std::min(room / gaps, gaps > 1 ? 400.f : 160.f) : 0;
        const float all = need + g * gaps;
        float       y   = gaps > 1 ? top + (bottom - top - all) / 2
                                   : std::clamp(middle - all / 2, top, std::max(top, bottom - all));
        for (const std::size_t i : v) {
            c[i].side = s ? -1.f : 1.f;
            c[i].top  = y;
            c[i].x    = cardX(c[i].side, W, w, edge);
            c[i].z    = w / 2 * std::sin(kTilt);
            y += height(i) + g;
        }
    }
    return true;
}

bool layout(LayoutTask& task, Layout& out)
{
    const std::size_t n    = task.sessions.size();
    const float       view = task.W / kWide, unit = std::min(view, task.H / kHigh);
    float             area = 1;
    for (const Wanted& w : task.wanted)
        area += (w.w + 30) * (w.h + 30);
    area += static_cast<float>(n) * kCard * task.size.terminalW;
    out.scale = task.previous ? task.previous->scale : task.fitScale(area, .8f, 1.12f);

    const float K = out.scale, W = task.W / K, H = task.H / K, w = task.size.terminalW;
    const float edge = kEdge * view / K, bottom = H / 2 - (kSway + 14) * view / K;
    const float topLeft  = -H / 2 + (task.streamH() + 10 * task.ui + kSway * view) / K;
    // Beside the stream, when the column is narrow enough for that.
    const float inner    = W / 2 - edge - w * std::cos(kTilt);
    // The inner edge lies further back, so it is seen nearer to the middle, and the
    // camera sways.
    const float dist     = kDist * view / K, sway = kSway * view / K;
    const float seen     = inner * dist / (dist + w * std::sin(kTilt)) - sway;
    const float topRight = seen > W / 4 + 20 * view / K ? -H / 2 + (kSway + 14) * view / K : topLeft;

    const auto session = [&](std::size_t i) -> const Session& {
        return task.scene.sessions[static_cast<std::size_t>(task.sessions[i])];
    };
    const auto at = [&](int s) {
        return static_cast<std::size_t>(std::find(task.sessions.begin(), task.sessions.end(), s) -
                                        task.sessions.begin());
    };

    std::vector<Seed> r(n);
    std::vector<Card> cards(n);
    for (const Wanted& q : task.wanted)
        if (q.kind == PanelKind::Terminal)
            cards[at(q.session)].terminal = q.h;

    // Pixels. The brain hangs below the stream, and gets smaller when the panels around
    // it need the room.
    const auto brainY = [&](float S) { return -task.H / 2 + task.streamH() + 49 * unit + .80f * S; };
    float      fixedS = 0;
    if (task.previous) {
        for (std::size_t i = 0; i < n; ++i) {
            const Place& p = *task.previous->session(session(i).key);
            r[i]           = {p.v[kX0], p.v[kY0], p.v[kR0]};
            cards[i].side  = p.v[kSide];
            cards[i].top   = p.y - (kCard - 6) / 2;
            cards[i].x     = p.x;
            cards[i].z     = p.z;
            fixedS         = p.v[kBrain];
        }
        // A terminal that grew may now stand on the next card.
        for (const Card& a : cards) {
            const float end = a.top + kCard + a.terminal;
            if (end > bottom + .5f)
                return false;
            for (const Card& b : cards)
                if (&a != &b && a.side * b.side > 0 && b.top > a.top && end + 12 > b.top)
                    return false;
        }
    } else {
        std::vector<std::size_t> calls(n);
        for (std::size_t i = 0; i < n; ++i)
            calls[i] = session(i).calls.size();
        r = seeds(calls);
        if (n > 0 && !columns(cards, r, W, w, edge, topLeft, topRight, bottom,
                              brainY(760 * unit) / K))
            return false;
    }

    std::vector<Rect> taken;
    for (const Card& c : cards) {
        const float outer = std::fabs(c.x) + w / 2 * std::cos(kTilt);
        const float back  = dist / (dist + w * std::sin(kTilt)), end = c.top + kCard + c.terminal;
        const float y0    = std::min(c.top, c.top * back), y1 = std::max(end, end * back);
        taken.push_back({(c.x < 0 ? -1.f : 1.f) * (outer + seen) / 2, (y0 + y1) / 2,
                         (outer - seen) / 2, (y1 - y0) / 2});
    }

    // The other panels around the brain, each as near to its region as it gets. What
    // had a place keeps it.
    constexpr float kGapX = 18, kGapY = 16, kStepX = 22, kStepY = 18;
    const auto      free = [&](const std::vector<Rect>& all, const Rect& q) {
        return std::none_of(all.begin(), all.end(), [&](const Rect& a) {
            return std::fabs(a.x - q.x) < a.hw + q.hw + kGapX && std::fabs(a.y - q.y) < a.hh + q.hh + kGapY;
        });
    };
    const Relief&     brain = relief();
    std::vector<Rect> places(task.wanted.size());
    // The tall ones first: they fit into few gaps.
    std::vector<std::size_t> order(places.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](auto a, auto b) { return task.wanted[a].h > task.wanted[b].h; });
    const auto       placed = [&](float S, bool mayCover) {
        const float V = S * kNear / K, cy = brainY(S) / K;
        std::vector<Rect> all = taken;
        std::vector<char> has(places.size(), 0);
        for (std::size_t j = 0; j < places.size(); ++j) {
            const Wanted& q = task.wanted[j];
            const Place*  p = q.kind == PanelKind::Terminal ? nullptr : task.kept(q);
            if (!p)
                continue;
            places[j] = {p->x, p->y, q.w / 2, q.h / 2};
            has[j]    = 1;
            if (!free(all, places[j]))
                return false;
            all.push_back(places[j]);
        }
        for (const std::size_t j : order) {
            const Wanted& q = task.wanted[j];
            if (has[j]|| q.kind == PanelKind::Terminal)
                continue;
            const Seed& a  = r[at(q.session)];
            const float ax = a.x * V, ay = cy + a.y * V, hw = q.w / 2, hh = q.h / 2;
            const float x1 = W / 2 - edge - hw;
            float       best = 1e30f;
            for (float y = topLeft + hh; y <= bottom - hh; y += kStepY)
                for (float x = -x1; x <= x1; x += kStepX) {
                    // The projector stays free.
                    if (std::fabs(x) < hw + 190 * unit / K && y + hh > H / 2 - 190 * unit / K)
                        continue;
                    const float gx = std::max(0.f, std::fabs(x - ax) - hw);
                    const float gy = std::max(0.f, std::fabs(y - ay) - hh);
                    float       d  = gx * gx + gy * gy;
                    if (d >= best || !free(all, {x, y, hw, hh}))
                        continue;
                    float deep = 1;
                    for (int k = 0; k < 15; ++k)
                        deep = std::min(deep, brain.outline((x + (static_cast<float>(k % 5) / 2 - 1) * hw) / V,
                                                            (y + static_cast<float>(k / 5 - 1) * hh - cy) / V));
                    if (deep < .012f) {
                        if (!mayCover)
                            continue;
                        d += 4e6f * (.1f - deep);   // rather far away than on the brain
                    }
                    if (d < best) {
                        best      = d;
                        places[j] = {x, y, hw, hh};
                    }
                }
            if (best > 1e29f)
                return false;
            all.push_back(places[j]);
        }
        return true;
    };

    float S  = fixedS;
    bool  ok = false;
    if (task.previous) {
        ok = placed(S, true);
    } else {
        for (float s = 760; s > 430 && !ok; s -= 80)
            ok = placed(S = s * unit, false);
        ok = ok || placed(S = 440 * unit, true);
    }
    if (!ok)
        return false;

    out.extra = {S, brainY(S)};
    for (std::size_t i = 0; i < n; ++i) {
        Place p;
        p.key        = session(i).key;
        p.x          = cards[i].x;
        p.y          = cards[i].top + (kCard - 6) / 2;
        p.z          = cards[i].z;
        p.w          = w;
        p.h          = kCard;
        p.hw         = w / 2 * std::cos(kTilt);
        p.hh         = kCard / 2;
        p.v[kX0]     = r[i].x;
        p.v[kY0]     = r[i].y;
        p.v[kR0]     = r[i].R;
        p.v[kBrain]  = S;
        p.v[kBrainY] = brainY(S);
        p.v[kSide]   = cards[i].side;
        out.sessions.push_back(p);
    }
    for (std::size_t j = 0; j < places.size(); ++j) {
        Place p = placeFor(task.wanted[j]);
        if (p.kind == PanelKind::Terminal) {
            const Card& c = cards[at(task.wanted[j].session)];
            p.x           = c.x;
            p.y           = c.top + kCard + c.terminal / 2;
            p.z           = c.z;
            p.hw          = w / 2 * std::cos(kTilt);
            p.v[kSide]    = c.side;
        } else {
            p.x  = places[j].x;
            p.y  = places[j].y;
            p.hw = places[j].hw;
        }
        p.hh = p.h / 2;
        out.panels.push_back(p);
    }
    return true;
}

// ----------------------------------------------------------------------- moods

// Where a session stands in its own story right now. Ages in seconds, below 0 for what
// has not happened.
struct Mood {
    float energy = 1;
    float born = 1e6f, gone = -1, needs = -1, wake = -1, compact = -1;
    float red = 0, green = 0, tint = 0, beat = 0, stutter = 1;
    float charge = 0, flash = 0;
    float front = 3, head = 0, drawn = 1.1f, crumble = 0;   // how far light fills the region
    float lead = 1, card = 1;                               // the leader line and the card
    float dashed = 0;
    float bornRoom = 1, goneRoom = 1, needsRoom = 1, wakeRoom = 1, compactRoom = 1;
};

float ageOr(const Beat* b, float other) { return b ? b->age : other; }
float roomOr(const Beat* b) { return b ? b->room : 1.f; }

Mood moodOf(const Frame& f, int i, const std::vector<Beat>& all)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(i)];
    Mood           m;

    const auto level = [](State q) {
        return q == State::Working ? 1.f : q == State::NeedsYou ? .85f : q == State::Awaiting ? .46f : .34f;
    };
    const float since = static_cast<float>(std::min<std::int64_t>(
                            sinceSeen(f.scene, s.stateMs, f.now), 1'000'000'000)) / 1000;
    const float to = level(s.state), from = level(s.before);
    const float v    = to + (from - to) * std::exp(-since / (to > from ? .12f : .7f));
    const float calm = sat((.7f - v) / .3f);
    m.energy = v * (1 - calm * .45f * breathe(f.t, 6.5f, static_cast<float>(i) * 1.7f));
    m.dashed = s.state == State::Awaiting ? 1.f : 0.f;

    // Waiting for the user, and the way out of it. A turn that has to wait for another
    // big moment of the session has not begun yet.
    const Beat* waits = newest(all, EventKind::SessionWaits, i);
    const Beat* wakes = newest(all, EventKind::SessionWakes, i);
    if (s.state == State::NeedsYou) {
        m.needs     = waits ? waits->age : since < 2 ? -1 : 1e6f;
        m.needsRoom = roomOr(waits);
    } else if (s.before == State::NeedsYou && since < 4) {
        m.needs    = 1e6f;
        m.wake     = ageOr(wakes, s.state == State::Working && since < 1 ? 0 : since);
        m.wakeRoom = roomOr(wakes);
    }
    if (m.needs >= 0 && m.wake < 3) {
        if (m.needs < .38f)
            m.stutter = .35f + .45f * std::fabs(ringing(m.needs, 1.3f, 1));   // it stops short
        m.red = sat((m.needs - .30f) / .85f);
        if (m.red >= 1)
            m.red = 1.2f;
        if (m.wake >= 0)
            m.green = .02f + 1.9f * out3(m.wake / 1.5f);
        m.tint = sat((m.needs - .9f) / .3f) * (1 - sat((m.wake - .25f) / .35f));
    } else {
        m.needs = -1;
    }
    if (m.needs >= 1.2f) {
        const float a = m.needs - 1.2f;
        m.beat        = (hit(a, .03f, 3.2f) * 1.5f + hit(a - .62f, .03f, 3.2f) * 1.2f) * m.needsRoom;
        if (a > 1.7f) {
            const auto slow = static_cast<float>(std::fmod(m.needs > 1e5f ? f.t : a - 1.7, 2.6));
            m.beat += .55f * hit(slow, .10f, 1.9f);
        }
        if (m.wake >= 0)
            m.beat *= 1 - sat(m.wake / .2f);
    }

    if (const Beat* b = newest(all, EventKind::SessionAppears, i); b && b->age < 4) {
        const float a = m.born = b->age;
        m.bornRoom    = b->room;
        m.front       = a < .22f ? 0 : 1.75f * std::pow(sat((a - .22f) / 1.25f), 1.25f);
        if (a > 1.5f)
            m.front = 3;
        m.head  = a < 1.5f ? 1.6f * b->room : 0;
        m.drawn = 1.1f * ease((a - 1.10f) / .55f);
        m.lead  = out3((a - 1.62f) / .38f);
        m.card  = sat((a - 1.95f) / .5f);
        m.flash += 1.5f * hit(a - 1.62f, .04f, 2.4f) * b->room;
    }
    if (s.life.goneMs) {
        const Beat* b = newest(all, EventKind::SessionEnds, i);
        const float a = m.gone = std::max(0.f, static_cast<float>(f.now - s.life.goneMs) / 1000);
        m.goneRoom    = roomOr(b);
        m.card        = 1 - sat(a / .38f);
        m.lead        = 1 - in3((a - .25f) / .45f);
        m.front = a < .25f ? 3 : 1.75f * (1 - std::pow(sat((a - .25f) / 1.35f), .75f)) - (a > 1.6f ? 1 : 0);
        m.head    = a > .2f && a < 1.65f ? 2 * m.goneRoom : 0;
        m.crumble = sat((a - .55f) / 1.5f) * 1.02f;
    }
    if (const Beat* b = newest(all, EventKind::SessionCompacts, i); b && b->age < 6) {
        m.compact     = b->age;
        m.compactRoom = b->room;
        m.flash += hit(b->age - .75f, .04f, 4) * b->room;
        m.charge = 1.1f * ease(b->age / .6f) * (1 - ease((b->age - 1.45f) / .35f)) * b->room;
    }
    return m;
}

// --------------------------------------------------------------------- drawing

// From a region to its card, with one bend.
struct Lead {
    V3    a, m, b;
    float l0 = 0, l1 = 0;

    float bend() const { return l0 / std::max(l0 + l1, 1.f); }
    V3    at(float u) const
    {
        const float q = sat(u) * (l0 + l1);
        return q < l0 ? mix(a, m, q / std::max(l0, 1.f)) : mix(m, b, (q - l0) / std::max(l1, 1.f));
    }
};

// Everything one frame needs again and again.
class Picture {
public:
    explicit Picture(Frame& f) : f_(f), g_(f.g), s_(f.scene) {}
    void draw();

private:
    struct Region {
        const Session* s     = nullptr;   // null without a place
        const Place*   place = nullptr;
        Mood           m;
        Spot           home;
        V3             anchor;
        Col            own, now;      // its color, and with the red of waiting
        float          share   = 1;   // of light that each of its calls may add
        float          gold    = 0;   // a call that leaves its card
        float          struck  = 0;   // a message that reaches its card
        float          whip    = 0;
        std::size_t    slot    = 0;   // in the shader
        Lead           lead;
    };
    struct Hit {
        const Beat* b = nullptr;
        Spot        spot;
        std::size_t region = 0;
    };

    void  camera();
    void  moods();
    void  messages();
    void  calls();
    void  constants();
    void  air();
    void  points();
    void  leads();
    void  threads();
    void  hits();
    void  anchors();
    void  birth(const Region& r);
    void  end(const Region& r);
    void  compaction(const Region& r);
    void  beam(const Region& r);
    void  words(const Flight& q);
    void  cards();
    void  panels();
    void  motes();

    V3 turned(V3 p) const
    {
        const V3 q{p.x * cy_ + p.z * sy_, p.y, -p.x * sy_ + p.z * cy_};
        return {q.x, q.y * cp_ - q.z * sp_, q.y * sp_ + q.z * cp_};
    }
    V3 turnedBack(V3 v) const
    {
        v = {v.x, v.y * cp_ + v.z * sp_, v.z * cp_ - v.y * sp_};
        return {v.x * cy_ - v.z * sy_, v.y, v.x * sy_ + v.z * cy_};
    }
    V3    at(V3 p) const { return c_ + turned(p) * S_; }
    float seen(V3 n) const { return ease((.10f - turned(n).z) / .35f); }

    Region& regionOf(int session) { return r_[static_cast<std::size_t>(session)]; }
    Spot    inRegion(const Region& r, Key k) const;
    V3      rim(const Region& r, float turn) const;
    Curve   path(const Flight& q);
    Curve   threadOf(const Drawable& d);
    void    ripple(V3 p, const Region& r, int kind, float age);
    void    spark(V3 p, float r, Col c);
    void    run(const Lead& l, float u0, float u1, float w, Col c, float k0, float k1);
    void    pulse(const Lead& l, float u, Col c, float k, bool back);
    float   bornAge(const Life& l) const
    {
        return static_cast<float>(std::min<std::int64_t>(sinceSeen(s_, l.bornMs, f_.now), 1'000'000'000)) / 1000;
    }
    float goneAge(const Life& l) const
    {
        return l.goneMs ? std::max(0.f, static_cast<float>(f_.now - l.goneMs) / 1000) : -1;
    }
    void light(V3 p, float r, Col c)
    {
        const float K = f_.layout.scale;
        g_.lights.push_back({p * K, r * K, c});
    }

    Frame&       f_;
    Canvas&      g_;
    const Scene& s_;

    std::vector<Beat>     beats_;
    std::vector<Region>   r_;       // by session
    std::vector<Seed>     seeds_;   // by slot
    std::vector<Drawable> panels_;
    std::vector<Hit>      hits_;

    V3    c_;                 // middle of the brain, units
    float S_ = 1, unit_ = 1, floor_ = 0, u_ = 1;   // u_: units for a pixel of the usual picture
    float cy_ = 1, sy_ = 0, cp_ = 1, sp_ = 0, yaw_ = 0, pitch_ = 0;
    float glow_ = 1, slow_ = 0, hush_ = 0, tear_ = 0, tearSeed_ = 0;
    std::size_t ripples_ = 0;
    std::array<std::array<float, 4>, 2> bolts_{}, waves_{{{0, 0, 0, -1}, {0, 0, 0, -1}}};
};

// A place of its own for a call, in its region.
Spot Picture::inRegion(const Region& r, Key k) const
{
    const Seed& q = seeds_[r.slot];
    for (std::uint64_t j = 0; j < 14; ++j) {
        const float a = h01(k + j * 3) * kTau, d = q.R * .94f * std::sqrt(h01(k + j * 3 + 1));
        const float x = q.x + d * std::cos(a), y = q.y + d * std::sin(a);
        if (ownerOf(seeds_, x, y) != static_cast<int>(r.slot))
            continue;
        if (const auto s = relief().spot(x, y))
            return *s;
    }
    return r.home;
}

// A point of the border, clockwise from the top, `turn` from 0 to 1.
V3 Picture::rim(const Region& r, float turn) const
{
    const Seed& q  = seeds_[r.slot];
    const float dx = std::sin(turn * kTau), dy = -std::cos(turn * kTau);
    V3          p  = r.home.p;
    for (float d = .03f; d < q.R * 1.3f; d += .015f) {
        const float x = q.x + d * dx, y = q.y + d * dy;
        const auto  s = relief().spot(x, y);
        if (!s || ownerOf(seeds_, x, y) != static_cast<int>(r.slot))
            break;
        p = s->p;
    }
    return at(p);
}

void Picture::ripple(V3 p, const Region& r, int kind, float age)
{
    if (ripples_ == kMostRipples || r.slot >= kMostRegions)
        return;
    float* u = f_.style.user + 4 * (static_cast<std::size_t>(kRippleAt) + ripples_++);
    u[0]     = p.x;
    u[1]     = p.y;
    u[2]     = static_cast<float>(r.slot) + 32.f * static_cast<float>(kind);
    u[3]     = age;
}

// A small light with a halo: what travels.
void Picture::spark(V3 p, float r, Col c)
{
    g_.glow(p, r * 5, c * .28f, 2.7f);
    g_.glow(p, r, c * 1.9f, 1.5f);
}

void Picture::camera()
{
    Style&      st   = f_.style;
    const float view = f_.layout.W / kWide, K = f_.layout.scale;
    const auto  wave = [&](double seconds, double phase = 0) {
        return static_cast<float>(std::sin(f_.t * kTau / seconds + phase));
    };
    st                = {};
    st.dist           = kDist * view;
    st.fogLen         = 7000 * view;
    st.blur           = .0003f / view;
    st.focus          = -260 * view;
    st.dof            = .0062f;
    st.dofMost        = 30 * view;
    st.aberration     = .0022f;
    st.vignette       = .50f;
    st.fullBackground = true;
    st.scan           = .05f;
    // Once around a circle in 25 s, always equally fast, so that the picture never stands
    // still. Without turning, or the panels at the edges would need much more room.
    st.camX  = kSway * view * wave(25);
    st.camY  = kSway * view * wave(25, kPi / 2);
    st.shafts      = .42f;
    st.shaftLength = .62f;

    slow_    = breathe(f_.t, 7.3f);
    glow_    = .90f + .20f * slow_;
    st.bloom = .20f + .05f * slow_;

    unit_ = std::min(view, f_.layout.H / kHigh);
    u_    = unit_ / K;

    float S = f_.layout.extra.size() > 1 ? f_.layout.extra[0] : 700 * unit_;
    float y = f_.layout.extra.size() > 1 ? f_.layout.extra[1] : 0;
    for (const Session& s : s_.sessions)
        if (const Place* p = f_.layout.session(s.key); p && !s.life.goneMs) {
            S = p->v[kBrain];
            y = p->v[kBrainY];
            break;
        }
    S_     = S / K;
    c_     = {0, y / K, 0};
    floor_ = (f_.layout.H / 2 - kFloor * unit_) / K;

    // The brain turns about 30 degrees each way, in two swings, and nods a quarter behind.
    yaw_   = .06f + .40f * wave(41) + .14f * wave(15.7);
    pitch_ = -.09f + .07f * wave(41, kPi / 2) + .03f * wave(15.7, kPi / 2);
    cy_ = std::cos(yaw_), sy_ = std::sin(yaw_), cp_ = std::cos(pitch_), sp_ = std::sin(pitch_);
}

void Picture::moods()
{
    beats_ = beats(s_, f_.now);
    r_.resize(s_.sessions.size());
    for (std::size_t i = 0; i < r_.size(); ++i) {
        const Session& s = s_.sessions[i];
        const Place*   p = f_.layout.session(s.key);
        if (!p || seeds_.size() == kMostRegions)
            continue;
        Region& r = r_[i];
        r.s       = &s;
        r.place   = p;
        r.slot    = seeds_.size();
        seeds_.push_back({p->v[kX0], p->v[kY0], p->v[kR0]});
        if (const auto h = relief().spot(p->v[kX0], p->v[kY0]))
            r.home = *h;
        else
            r.home.p = {p->v[kX0], p->v[kY0], -.3f};
        r.anchor = at(r.home.p + r.home.n * .012f);
        r.m      = moodOf(f_, static_cast<int>(i), beats_);
        r.share  = crowdLight(s.calls.size());

        const float u = h01(s.key + 9);
        constexpr Col a{.42f, 1.0f, .10f}, b{.04f, 1.0f, .26f}, c{.30f, 1.0f, .48f};
        r.own = u < .5f ? mix(a, b, u * 2) : mix(b, c, u * 2 - 1);
        r.now = mix(r.own, kAlarm, r.m.tint);
    }
}

// Through the inside of the brain.
Curve Picture::path(const Flight& q)
{
    const Key key = s_.messages[static_cast<std::size_t>(q.index)].key;
    const V3  a = regionOf(q.from).anchor, b = regionOf(q.to).anchor;
    const V3  core = at({.05f + .45f * (h01(key) - .5f), -.06f + .30f * (h01(key + 3) - .5f), .16f});
    return {a, mix(a, core, 1.15f), mix(b, core, 1.15f), b};
}

// What messages do to the brain itself.
void Picture::messages()
{
    std::size_t  bolt = 0, wave = 0;
    std::int64_t torn = 0;
    for (const Flight& q : flightsOf(f_)) {
        const Message& m = s_.messages[static_cast<std::size_t>(q.index)];
        // The picture tears for a landing, and not again for ten seconds.
        const bool tears = m.seenMs != 0 && (torn == 0 || m.seenMs - torn >= 10'000);
        if (tears)
            torn = m.seenMs;
        if (!q.flies || !regionOf(q.from).s || !regionOf(q.to).s)
            continue;
        const FlightTime t    = flightTime(q.age);
        const float      room = roomOf(beats_, m.key);
        Region &         from = regionOf(q.from), &to = regionOf(q.to);

        if (t.launch < .12f)
            from.m.charge = std::max(from.m.charge, room * (t.launch < 0 ? .15f + .95f * t.charge : 1 - t.launch / .12f));
        from.m.flash += .7f * hit(t.launch, .03f, 5) * room;
        // The rest of the brain holds its breath while a thought crosses.
        const float a = static_cast<float>(q.age) / 1000;
        hush_ = std::max(hush_, sat((a - .35f) / .45f) * (1 - sat((t.landed - .02f) / .3f)));

        if (t.launch > 0 && t.landed < .15f && bolt < bolts_.size()) {
            const V3 p = turnedBack((path(q).at(t.head) - c_) * (1 / S_));
            bolts_[bolt++] = {p.x, p.y, p.z, 1.6f * room * sat(t.launch * 4) * (1 - sat(t.landed / .15f))};
        }
        if (t.landed < 0)
            continue;
        if (wave < waves_.size() && room > .3f)
            waves_[wave++] = {to.home.p.x, to.home.p.y, to.home.p.z, t.landed};
        if (to.m.gone < 0)
            to.m.flash += .6f * hit(t.landed, .03f, 5) * room;
        to.struck += hit(t.landed - .22f, .03f, 4) * room;
        if (tears && t.landed < .085f) {
            tear_     = 1 - .4f * t.landed / .085f;
            tearSeed_ = std::floor(t.landed / .03f) + static_cast<float>(m.key % 97);
        }
    }
}

void Picture::calls()
{
    // The youngest first: they get the ripples when there are too many.
    for (auto b = beats_.rbegin(); b != beats_.rend(); ++b) {
        if (b->kind != EventKind::CallStarts && b->kind != EventKind::ResultArrives)
            continue;
        Region& r = regionOf(b->session);
        if (!r.s || r.m.front < 2)
            continue;
        std::int64_t made = b->atMs;
        if (b->kind == EventKind::ResultArrives) {
            const Beat* call = newest(beats_, EventKind::CallStarts, b->session, b->subject);
            made             = call ? call->atMs : 0;
        }
        const Spot spot = made ? inRegion(r, r.s->key ^ (static_cast<std::uint64_t>(made) * 2654435761u)) : r.home;
        if (b->kind == EventKind::ResultArrives) {
            if (b->age < .7f)
                ripple(spot.p, r, 1, b->age);
            if (b->age < .7f)
                hits_.push_back({&*b, spot, static_cast<std::size_t>(b->session)});
            continue;
        }
        if (b->age < kLag + 1.9f)
            hits_.push_back({&*b, spot, static_cast<std::size_t>(b->session)});
        if (b->age >= kLag && b->age < kLag + 1.9f)
            ripple(spot.p, r, b->agent < 0 ? 0 : 3, b->age - kLag);
        if (b->agent < 0) {
            r.gold = std::max(r.gold, hit(b->age, .02f, 9) * b->room);
            if (b->flash == 1)
                r.whip += ringing(b->age - .02f, 9, 9) * b->room;
        }
    }
    for (const Beat& b : beats_)
        if (b.kind == EventKind::AgentFinishes && b.age > .95f && b.age < 3.5f && regionOf(b.session).s)
            ripple(inRegion(regionOf(b.session), b.subject).p, regionOf(b.session), 2, b.age - .95f);
}

void Picture::constants()
{
    const float K    = f_.layout.scale;
    float*      user = f_.style.user;
    const auto  put  = [&](int row, float a, float b, float c, float d) {
        float* u = user + 4 * row;
        u[0] = a, u[1] = b, u[2] = c, u[3] = d;
    };
    put(0, c_.x * K, c_.y * K, c_.z * K, S_ * K);
    put(1, yaw_, pitch_, tear_, tearSeed_);
    put(2, floor_ * K, glow_ * (1 - .40f * hush_), static_cast<float>(seeds_.size()), static_cast<float>(ripples_));
    const auto u = static_cast<float>(std::fmod(f_.t / 9.5, 1.0));
    put(3, -1.05f + 2.1f * u, .75f * ease(u * 8) * ease((1 - u) * 8), f_.layout.W / kWide, .9f + .25f * slow_);
    for (int i = 0; i < 2; ++i) {
        const auto& b = bolts_[static_cast<std::size_t>(i)];
        const auto& w = waves_[static_cast<std::size_t>(i)];
        put(4 + i, b[0], b[1], b[2], b[3]);
        put(6 + i, w[0], w[1], w[2], w[3]);
    }
    for (const Region& r : r_) {
        if (!r.s)
            continue;
        const Seed& q   = seeds_[r.slot];
        const Mood& m   = r.m;
        const int   row = kRegionAt + 4 * static_cast<int>(r.slot);
        put(row, q.x, q.y, q.R, sat(r.s->context));
        put(row + 1, r.own.r, r.own.g, r.own.b, m.energy * m.stutter);
        put(row + 2, m.front, m.head, m.drawn, m.crumble);
        put(row + 3, m.red, m.green, m.charge, m.flash + .55f * m.beat);
        user[static_cast<std::size_t>(4 * kShareAt) + r.slot] = r.share;
        user[static_cast<std::size_t>(4 * kDashAt) + r.slot]  = m.dashed;
    }
    f_.style.aberration += .010f * tear_;
}

// Light for haze, dust and shafts, and the dust itself.
void Picture::air()
{
    float work = 0;
    for (const Region& r : r_)
        if (r.s && r.m.front > 0)
            work += r.m.energy;
    light({c_.x, floor_ - S_ * .30f, 0}, 330 * u_, kPhosphor * (.085f * glow_));
    light(c_, S_ * .95f, kPhosphor * (.020f * (1 + .10f * work)));
    for (const Region& r : r_)
        if (r.s && r.m.front > .3f && g_.lights.size() < 10)
            light(r.anchor - V3{0, 0, 90 * u_}, 300 * u_,
                  mix(r.now, kMint, .1f) * (.030f * r.m.energy * r.m.stutter + .035f * r.m.flash + .08f * r.m.beat));

    Emitter e;
    e.at      = V3{0, 0, 900} * u_;
    e.spreadX = kX * (2100 * u_);
    e.spreadY = kY * (1200 * u_);
    e.depth   = 1100 * u_;
    e.count   = 3600;
    e.life    = 26;
    e.velocity = V3{34, 21, -20} * u_;
    e.wander   = 46 * u_;
    e.size = e.sizeEnd = 1.7f * u_;
    e.color = e.colorEnd = Col{.55f, 1, .65f} * .8f;
    e.lit     = true;
    e.twinkle = .4f;
    e.seed    = 11;
    g_.emit(e);

    e          = {};
    e.at       = {c_.x, floor_ - S_ * .50f, 0};
    e.spreadX  = kX * (S_ * .55f);
    e.spreadY  = kY * (S_ * .52f);
    e.depth    = S_ * .5f;
    e.count    = 1700;
    e.life     = 9;
    e.velocity = kY * (40 * u_);
    e.wander   = 26 * u_;
    e.size     = 1.9f * u_;
    e.sizeEnd  = 1.5f * u_;
    e.color = e.colorEnd = Col{.6f, 1, .7f} * 1.6f;
    e.lit     = true;
    e.twinkle = .6f;
    e.seed    = 23;
    g_.emit(e);
}

// One point of light for every call of the last hour.
void Picture::points()
{
    for (const Region& r : r_) {
        if (!r.s || r.m.front <= 0)
            continue;
        const Mood& m = r.m;
        const float R = seeds_[r.slot].R, few = std::min(1.f, 7.f / static_cast<float>(std::max<std::size_t>(r.s->calls.size(), 1)));
        for (const std::int64_t h : r.s->calls) {
            const std::int64_t age = f_.now - h;
            if (age < 0 || age > 3'600'000)
                continue;
            const Key  k    = r.s->key ^ (static_cast<std::uint64_t>(h) * 2654435761u);
            const Spot s    = inRegion(r, k);
            const float vis = seen(s.n);
            const float far = len(s.p - r.home.p) / std::max(R, .01f);
            if (vis < .02f || (m.front < 2.5f && far * 1.2f > m.front))
                continue;

            V3    b   = s.p;
            float dim = m.energy * m.stutter;
            if (m.compact >= 0 && m.compact < 3.4f) {
                // Together into one, held, then set down again from the middle outward.
                // Gathered in one place they weigh as much as a few.
                const float c = m.compact, lag = .22f * h01(k + 7), in = in3((c - lag) / (.75f - lag));
                const float back = over((c - 1.55f - far * .55f) / .6f, 1.1f);
                const float u    = c < 1.55f ? in : in * (1 - back);
                b                = mix(b, r.home.p, u);
                dim *= (1 + 2.2f * in * (1 - sat((c - 1.2f) / 1.5f))) * (1 + (few - 1) * u * u);
            }
            if (m.gone >= 0) {
                const float u = in3((m.gone - .2f) / 1.3f);
                b             = mix(b, r.home.p, u);
                dim *= 1 + (few - 1) * u * u;
            }
            const float a = static_cast<float>(age) / 3'600'000, sec = static_cast<float>(age) / 1000;
            const float young = std::exp(-sec / 22), fresh = std::exp(-sec / .4f);
            // Its light comes with the spark that brings it.
            const float seenAge = static_cast<float>(std::min<std::int64_t>(sinceSeen(s_, h, f_.now), 100'000)) / 1000;
            const float there   = sat((seenAge - kLag) / .05f);
            const V3    p = at(b + s.n * .006f);
            const Col   c = mix(mix(mix(r.own, kMint, .55f), kGold, std::max(young * .7f, fresh)),
                                Col{1, .50f, .40f}, m.tint);
            const float light = (.25f + .7f * sq(1 - a) + .8f * young) * dim * vis * r.share * .8f * there;
            g_.glow(p, (5.5f + 4 * young) * u_, c * light, 1.6f);
            if (young > .15f)
                g_.glow(p, 20 * u_, c * (.16f * r.share * young * dim * vis * there), 2.5f);
        }
    }
}

void Picture::run(const Lead& l, float u0, float u1, float w, Col c, float k0, float k1)
{
    if (u1 <= u0)
        return;
    const float um = l.bend();
    const auto  k  = [&](float u) { return k0 + (k1 - k0) * sat((u - u0) / (u1 - u0)); };
    if (u0 < um)
        g_.line(l.at(u0), l.at(std::min(u1, um)), w, w, c, k(u0), k(std::min(u1, um)));
    if (u1 > um)
        g_.line(l.at(std::max(u0, um)), l.at(u1), w, w, c, k(std::max(u0, um)), k(u1));
}

// `back` runs from the card to the region.
void Picture::pulse(const Lead& l, float u, Col c, float k, bool back)
{
    if (u <= 0 || u >= 1 || k <= 0)
        return;
    constexpr float kTail = .30f;
    const float     h     = back ? 1 - u : u;
    if (back)
        run(l, h, std::min(1.f, h + kTail), 5 * u_, c * k, 1, 0);
    else
        run(l, std::max(0.f, h - kTail), h, 5 * u_, c * k, 0, 1);
    spark(l.at(h), 9 * u_, c * k);
}

void Picture::leads()
{
    for (Region& r : r_) {
        if (!r.s)
            continue;
        const Mood& m    = r.m;
        const Place& p   = *r.place;
        const float tilt = kTilt * p.v[kSide], in = p.v[kSide] * p.w / 2;
        const V3    b    = V3{p.x, p.y, p.z} + V3{std::cos(tilt), 0, std::sin(tilt)} * in;
        const V3    a    = r.anchor;
        const float dx = a.x - b.x, dy = std::fabs(a.y - b.y) * .75f;
        const V3    e{b.x + (dx > 0 ? 1.f : -1.f) * std::max(std::fabs(dx) - dy, std::fabs(dx) * .2f),
                   b.y + 9 * u_ * r.whip, b.z};
        r.lead = {a, e, b, len(e - a), len(b - e)};
        if (m.lead <= 0)
            continue;
        const float k = (.26f + .34f * m.energy) * m.stutter + .4f * m.flash;
        run(r.lead, 0, m.lead, (1.8f + 1.4f * m.tint) * u_, r.now, k, k);
        if (m.lead < 1)
            spark(r.lead.at(m.lead), 12 * u_, kMint * (m.gone >= 0 ? m.goneRoom : m.bornRoom));
        else
            g_.glow(b, 10 * u_, r.now * k, 1.5f);
        if (m.wake >= 0 && m.wake < .8f)
            pulse(r.lead, m.wake / .5f, kMint, 1.4f * m.wakeRoom, false);
        if (m.needs >= 1.2f && m.wake < 0 && m.needs < 1.8f)
            pulse(r.lead, (m.needs - 1.2f) / .4f, kAlarm, 1.6f * m.needsRoom, false);
    }
}

// From its root in the cortex to a panel, or from the panel of the subagent it belongs
// to.
Curve Picture::threadOf(const Drawable& d)
{
    const Region& r = regionOf(d.session);
    const Place&  p = *d.place;
    const V3      q{p.x, p.y, p.z};

    const Place* parent = nullptr;
    if (d.agent >= 0) {
        const Agent& a = s_.agents[static_cast<std::size_t>(d.agent)];
        parent         = a.life.goneMs ? nullptr : f_.layout.panel(a.key);
    }
    const auto edgeOf = [](const Place& box, V3 middle, V3 to) {
        const float dx = to.x - middle.x, dy = to.y - middle.y;
        const float k  = std::min({1.f, box.w / 2 / std::max(std::fabs(dx), 1.f),
                                  box.h / 2 / std::max(std::fabs(dy), 1.f)});
        return V3{middle.x + dx * k, middle.y + dy * k, middle.z};
    };
    if (parent) {
        const V3 o{parent->x, parent->y, parent->z}, a = edgeOf(*parent, o, q), b = edgeOf(p, q, o);
        return {a, mix(a, b, .33f), mix(a, b, .67f), b};
    }

    // The root is the nearest of a few places that belong to its key.
    Spot  root = r.home;
    float best = 1e9f;
    for (std::uint64_t k = 0; k < 7; ++k) {
        const Spot  s = inRegion(r, p.key + k * 101);
        const V3    o = c_ + s.p * (S_ * kNear);
        const float d2 = std::hypot(o.x - q.x, o.y - q.y) + (len(s.p - r.home.p) < .07f ? 500 : 0);
        if (d2 < best) {
            best = d2;
            root = s;
        }
    }
    const V3 b = at(root.p), a = edgeOf(p, q, b);
    return {b, at(root.p + root.n * .16f), mix(a, b, .35f), a};
}

void Picture::threads()
{
    for (Drawable& d : panels_) {
        if (d.kind == PanelKind::Terminal)
            continue;
        const bool   agent = d.kind == PanelKind::Agent;
        const auto   i     = static_cast<std::size_t>(d.index);
        const Life&  life  = agent ? s_.agents[i].life : d.kind == PanelKind::Work ? s_.work[i].life : s_.tasks[i].life;
        const Beat*  came  = agent ? newest(beats_, EventKind::AgentBorn, d.session, d.place->key) : nullptr;
        const Beat*  left  = agent ? newest(beats_, EventKind::AgentFinishes, d.session, d.place->key) : nullptr;
        const float  b     = came ? came->age : bornAge(life), e = goneAge(life);
        const float  owner = regionOf(d.session).m.card;

        // Its panel opens when the light arrives, and is shut before it goes back.
        d.presence = agent ? sat((b - .90f) / .42f) : sat((b - .12f) / .34f);
        if (e >= 0)
            d.presence *= 1 - sat(e / .32f);
        d.presence *= owner;
        if (e > (agent ? 1.f : .5f))
            continue;

        const Curve c    = threadOf(d);
        const Col   col  = agent ? kMint : d.kind == PanelKind::Work ? kGold : kProse;
        const float rise = agent ? ease((b - .22f) / .68f) : out3(b / .25f);
        const float sink = e < 0 ? 0 : agent ? in3((e - .32f) / .63f) : sat(e / .5f);
        const float end  = rise * (1 - sink);
        const float vis  = owner * (d.kind == PanelKind::Tasks ? .35f : .7f);
        if (end > .01f)
            stroke(g_, c, 16, 1.6f * u_, 1.6f * u_, col * vis, .42f, .5f, 0, end);
        if (end > .05f)
            g_.glow(c.a, 9 * u_, col * (.7f * vis), 1.5f);
        if (!agent)
            continue;

        const float room = roomOr(left ? left : came) * owner;
        Emitter     q;
        q.along    = true;
        q.curve    = c;
        q.width    = 9 * u_;
        q.outward  = 36 * u_;
        q.wander   = 14 * u_;
        q.life     = .7f;
        q.size     = 2 * u_;
        q.sizeEnd  = .8f * u_;
        q.color    = kMint * (1.2f * room);
        q.colorEnd = kPhosphor * (.4f * room);
        q.seed     = d.place->key + 5;
        if (e < 0 && b > .1f && b < .95f) {
            // A piece of light lifts off the region.
            spark(c.at(rise), 9 * u_, kMint * room);
            light(c.at(rise), 260 * u_, kMint * (.05f * room));
            q.count = static_cast<int>(150 * room);
            q.from  = std::max(0.f, rise - .35f);
            q.to    = rise;
            g_.emit(q);
        }
        if (e < 0 && b >= .90f && b < 2.4f) {
            // It bursts into the panel: grains fly off along the edges, not in a circle.
            const float x = b - .90f;
            const V3    p{d.place->x, d.place->y, d.place->z};
            g_.shock({p, x, 7 * room, 1300, 90, 3});
            for (const float side : {-1.f, 1.f}) {
                Emitter o;
                o.at       = p + kY * (side * d.place->h / 2);
                o.spreadX  = kX * (d.place->w / 2);
                o.velocity = kY * (side * 210 * u_);
                o.outward  = 90 * u_;
                o.drag     = 3;
                o.gravity  = kY * (140 * u_);
                o.count    = static_cast<int>(90 * room);
                o.life     = 1.1f;
                o.age      = x;
                o.size     = 2.3f * u_;
                o.sizeEnd  = .8f * u_;
                o.stretch  = .03f;
                o.color    = kMint * (1.5f * room);
                o.colorEnd = kPhosphor * .3f;
                o.seed     = d.place->key + (side > 0 ? 7 : 8);
                g_.emit(o);
            }
        }
        if (e > .26f && e < .95f) {
            // And comes home with its result.
            spark(c.at(1 - sink), 10 * u_, kMint * room);
            light(c.at(1 - sink), 280 * u_, kMint * (.05f * room));
            q.count = static_cast<int>(150 * room);
            q.from  = 1 - sink;
            q.to    = std::min(1.f, 1 - sink + .3f);
            g_.emit(q);
        }
    }
}

// The strikes of calls: a spark comes down the line, grains fly off where it hits.
void Picture::hits()
{
    std::vector<Shock> fronts;
    for (const Hit& h : hits_) {
        const Beat&   b    = *h.b;
        const Region& r    = r_[h.region];
        const float   loud = b.room * (b.agent < 0 ? 1.f : .72f);
        const float   vis  = .25f + .75f * seen(h.spot.n);

        const Drawable* from = nullptr;
        for (const Drawable& d : panels_)
            if (d.kind == PanelKind::Agent && b.agent >= 0 && d.index == b.agent)
                from = &d;

        if (b.kind == EventKind::ResultArrives) {
            const float u = b.age / .4f;
            if (from)
                spark(threadOf(*from).at(sat(u)), 6 * u_, kMint * (.6f * loud * (1 - sat(u - .9f) * 10)));
            else if (r.m.lead >= 1)
                pulse(r.lead, u, kMint, .7f * loud, false);
            continue;
        }
        if (b.age < kLag) {
            const float u = b.age / kLag;
            if (from) {
                const Curve c = threadOf(*from);
                stroke(g_, c, 10, 5 * u_, .5f * u_, kGold * (.9f * loud), 1, 0, 1 - u, std::min(1.f, 1.4f - u));
                spark(c.at(1 - u), 8 * u_, kGold * loud);
            } else if (r.m.lead >= 1) {
                pulse(r.lead, std::max(u, .01f), kGold, loud, true);
            }
            continue;
        }

        const float a = b.age - kLag;
        const V3    p = at(h.spot.p), n = turned(h.spot.n);
        if (b.front && a < .75f)
            fronts.push_back({p, a, 6 * loud, 1000, 60, 5, true});
        if (a < .09f)
            g_.glow(p, 9 * u_, Col{1, .93f, .78f} * (2.2f * vis * loud * hit(a, .02f, 24)), 1.4f);
        Emitter e;
        e.at       = p + n * (6 * u_);
        e.ball     = 5 * u_;
        e.velocity = (n * 260 + V3{0, -90, 0}) * u_;
        e.outward  = 330 * loud * u_;
        e.drag     = 3.4f;
        e.gravity  = kY * (420 * u_);
        e.count    = static_cast<int>(44 * loud);
        e.life     = .6f;
        e.vary     = .6f;
        e.age      = a;
        e.size     = 1.7f * u_;
        e.sizeEnd  = .6f * u_;
        e.stretch  = .085f;
        e.color    = Col{1, .78f, .38f} * (1.3f * vis);
        e.colorEnd = kGold * (.5f * vis);
        e.seed     = b.subject;
        g_.emit(e);
    }
    for (const Shock& s : fronts)
        g_.shock(s);
}

// ------------------------------------------------------------- the big moments

void Picture::birth(const Region& r)
{
    const float a = r.m.born, room = r.m.bornRoom;
    const V3    p = r.anchor;
    Emitter     q;
    q.seed = r.s->key + 1;
    if (a < 1.2f) {
        // A spark hits a dark place.
        g_.shock({p, a, 6 * room, 900, 80, 3});
        if (a < .1f)
            g_.glow(p, 14 * u_, kMint * (2.2f * room * hit(a, .03f, 20)), 1.6f);
        q.at       = p;
        q.ball     = 8 * u_;
        q.outward  = 420 * u_;
        q.drag     = 3;
        q.gravity  = kY * (160 * u_);
        q.count    = static_cast<int>(130 * room);
        q.life     = .9f;
        q.age      = a;
        q.size     = 2.2f * u_;
        q.stretch  = .03f;
        q.color    = kMint * 1.7f;
        q.colorEnd = kPhosphor * .4f;
        g_.emit(q);
    }

    // Two points close the border from both sides.
    if (const float u = ease((a - 1.10f) / .55f); u > 0 && u < 1) {
        spark(rim(r, u / 2), 9 * u_, kMint * room);
        spark(rim(r, 1 - u / 2), 9 * u_, kMint * room);
    }

    // The region ignites: its whole border throws off grains.
    const float x = a - 1.62f;
    if (x < 0)
        return;
    g_.shock({p, x, 14 * room, 1500, 150, 1.7f});
    V3 last = rim(r, 0);
    for (int k = 1; k <= 10; ++k) {
        const V3 next = rim(r, static_cast<float>(k) / 10);
        Emitter  e;
        e.at       = (last + next) * .5f;
        e.spreadX  = (next - last) * .5f;
        e.ball     = 5 * u_;
        e.velocity = norm(e.at - p) * (260 * u_);
        e.outward  = 70 * u_;
        e.wander   = 30 * u_;
        e.drag     = 2.5f;
        e.count    = static_cast<int>(45 * room);
        e.life     = 1.5f;
        e.age      = x;
        e.size     = 2.4f * u_;
        e.sizeEnd  = .8f * u_;
        e.stretch  = .02f;
        e.color    = kMint * 1.5f;
        e.colorEnd = r.own * .3f;
        e.seed     = r.s->key + static_cast<Key>(k) + 2;
        g_.emit(e);
        last = next;
    }
}

void Picture::end(const Region& r)
{
    const float a = r.m.gone, x = a - 1.58f, room = r.m.goneRoom;
    const V3    p = r.anchor;
    if (x < 0) {
        const float grow = sat((a - .3f) / 1.25f);
        g_.glow(p, (18 + 16 * grow) * u_, mix(r.now, kMint, grow) * (.9f * grow * room), 2);
    } else {
        // The last point goes out.
        g_.shock({p, x, 11 * room, 1300, 120, 2});
        if (x < .1f)
            g_.glow(p, 20 * u_, kMint * (2 * room * hit(x, .02f, 26)), 1.6f);
    }
    if (a < .55f)
        return;

    // The border crumbles into grains that fall into the cone.
    V3 last = rim(r, 0);
    for (int k = 1; k <= 10; ++k) {
        const V3 next = rim(r, static_cast<float>(k) / 10);
        Emitter  e;
        e.at       = (last + next) * .5f;
        e.spreadX  = (next - last) * .5f;
        e.ball     = 6 * u_;
        e.outward  = 34 * u_;
        e.gravity  = kY * (330 * u_);
        e.target   = {c_.x, floor_, 0};
        e.pull     = .35f;
        e.wander   = 18 * u_;
        e.drag     = .4f;
        e.count    = 110;
        e.life     = 2.4f;
        e.vary     = .45f;
        e.age      = a - .55f;
        e.stagger  = 1.2f;
        e.size     = 2.8f * u_;
        e.sizeEnd  = 1.2f * u_;
        e.stretch  = .02f;
        e.color    = mix(r.own, kMint, .5f) * 1.5f;
        e.colorEnd = kPhosphor * .5f;
        e.seed     = r.s->key + static_cast<Key>(k) + 20;
        g_.emit(e);
        last = next;
    }
}

void Picture::compaction(const Region& r)
{
    const float a = r.m.compact, room = r.m.compactRoom;
    const V3    p = r.anchor;
    // Held in one point, trembling.
    const float held = in3(a / .75f) * (1 - sat((a - 1.5f) / .3f));
    g_.glow(p + V3{std::sin(a * 90), std::cos(a * 77), 0} * (2 * held * u_), (12 + 14 * held) * u_,
            kMint * (1.1f * held * room), 1.8f);
    if (a >= .75f)
        g_.shock({p, a - .75f, 9 * room, 1000, 120, 2.4f});
    if (a >= 1.55f)
        g_.shock({p, a - 1.55f, 7 * room, 520, 170, 1.7f});
    // Three slow waves through the folds.
    for (int k = 0; k < 3; ++k)
        if (const float x = a - 1.55f - .34f * static_cast<float>(k); x >= 0 && x < 2.4f)
            ripple(r.home.p, r, 2, x);
}

// Into the ceiling while a session waits for the user. It breaks when that is over.
void Picture::beam(const Region& r)
{
    const Mood& m = r.m;
    const float a = m.needs - 1.2f, w = m.wake;
    const V3    p   = r.anchor;
    const float top = -f_.H / 2 - 120 * u_, high = p.y - top;
    if (w >= 0) {
        for (int j = 0; j < 9; ++j) {
            const auto  k    = static_cast<std::uint64_t>(j);
            const float side = h01(k * 7 + 1) - .5f, u = sat(w / (.45f + .5f * h01(k * 3)));
            const V3    q    = p - kY * (high * (static_cast<float>(j) / 9 + .04f)) + V3{side * 260 * out3(u), 90 * u * u, 0} * u_;
            const V3    d    = norm(V3{side * 1.4f * u, -1, 0}) * (high / 9 * .86f * (1 - .5f * u));
            g_.line(q, q + d, 4 * u_, 4 * u_, mix(Col{1, .35f, .28f}, kMint, sat(u * 1.5f)), 1.2f * (1 - u), .5f * (1 - u));
        }
        g_.shock({p, w, 10 * m.wakeRoom, 1300, 130, 2.2f});
        return;
    }
    const V3    e = p - kY * (high * out3(a / .10f));
    const float k = .38f + .55f * std::min(m.beat, 1.5f);
    g_.line(p, e, 26 * u_, 120 * u_, kAlarm, .18f * k, .09f * k);
    g_.line(p, e, 8 * u_, 24 * u_, kAlarm, .70f * k, .42f * k);
    g_.line(p, e, 2.4f * u_, 4 * u_, Col{1, .22f, .18f}, 1.7f * k, k);
    light(p - kY * (high * .45f), 520 * u_, kAlarm * (.045f * k));
    light(p - kY * (high * .90f), 420 * u_, kAlarm * (.050f * k));
    for (int j = 0; j < 2; ++j)
        g_.shock({p, a - .62f * static_cast<float>(j), (13 - 3 * static_cast<float>(j)) * m.needsRoom, 1500, 140, 1.9f});
    if (a < .1f)
        return;
    Emitter q;
    q.at       = p - kY * (high * .5f);
    q.spreadY  = kY * (high * .5f);
    q.spreadX  = kX * (16 * u_);
    q.depth    = 16 * u_;
    q.velocity = kY * (-130 * u_);
    q.count    = 220;
    q.life     = 1.6f;
    q.wander   = 10 * u_;
    q.size     = 2 * u_;
    q.color    = kAlarm;
    q.colorEnd = kAlarm * .3f;
    q.seed     = r.s->key + 90;
    g_.emit(q);
}

void Picture::anchors()
{
    for (const Region& r : r_) {
        if (!r.s)
            continue;
        const Mood& m = r.m;
        if (m.born < 4)
            birth(r);
        if (m.gone >= 0)
            end(r);
        if (m.needs >= 1.2f && m.wake < 1.4f)
            beam(r);
        const float pop = m.lead * (.35f + .65f * seen(r.home.n));
        if (pop <= 0)
            continue;
        // The arc is the share of its context in use, as on the card.
        const V3 p = r.anchor;
        g_.glow(p, 30 * u_, {0, 0, 0, .70f * pop}, .6f);
        g_.arc(p, kX, kY, 19 * u_, u_, 0, kTau, r.now * (.5f * pop), m.dashed > 0 ? 14.f : 0.f);
        if (r.s->context > 0)
            g_.arc(p, kX, kY, 19 * u_, 2.8f * u_, 0, kTau * std::min(1.f, r.s->context),
                   mix(kMint * .62f, Col{.8f, .34f, .30f}, m.tint) * (pop * (.5f + .5f * m.energy)));
        g_.glow(p, 9 * u_, r.now * (.9f * pop * m.energy), 1.4f);
    }
}

// The words of a message: a ribbon behind the head of the bolt that sways as the bolt
// swayed. Dark behind each letter, or the brain would swallow them.
void Picture::words(const Flight& q)
{
    const Message&   m = s_.messages[static_cast<std::size_t>(q.index)];
    const FlightTime t = flightTime(q.age);
    if (t.launch <= .03f || t.landed > .2f)
        return;
    constexpr float kSize = 22, kMost = 620;
    const Curve     c     = path(q);
    const V3        head  = c.at(t.head);
    const bool      right = c.d.x >= c.a.x;
    const float     w     = std::min(kMost, g_.width(Font::Mono, kSize, m.words));
    const float     fade  = 1 - sat(t.landed / .2f), out = w * ease(t.launch / .33f);
    const float     lift  = (q.index % 2 ? 58.f : -34.f) * u_;   // two at once: one above its bolt, one below
    const auto      y     = [&](float behind) {
        return head.y + .55f * (c.at(std::max(0.f, t.head - behind / 1500)).y - head.y) + lift;
    };
    // The start of the text stays inside the picture between the columns.
    const float edge = f_.W / 2 - 660;
    const float x0   = std::clamp(right ? head.x - 26 - w : head.x + 26, -edge, std::max(-edge, edge - w));
    const auto  pass = [&](V3 off, Col col, bool shade) {
        g_.pathText(Font::Mono, kSize, col, m.words, [&](float pen, float adv, Canvas::Pen& p) {
            if (pen + adv > w)
                return false;
            const float x = x0 + pen, behind = std::max(0.f, right ? head.x - x : x - head.x);
            if (behind > out + 60)
                return false;
            const float slope = (y(behind + 14) - y(std::max(0.f, behind - 14))) / 28 * (right ? -1.f : 1.f);
            p.ux    = norm({1, slope, 0});
            p.uy    = {-p.ux.y, p.ux.x, 0};
            p.o     = V3{x, y(behind), head.z - 60 * u_} + off;
            p.light = shade ? 1 : .45f + .55f * (1 - sat(behind / (w + 60)));
            return true;
        });
    };
    pass({2, 2, 0}, {0, 0, 0, .9f * fade}, true);
    pass({-1, -1, 0}, {0, 0, 0, .8f * fade}, true);
    pass({}, Col{.70f, 1.0f, .78f, .8f * fade} * fade, false);
}

// Dust between the eye and the brain: few large and quick, many fine and slow.
void Picture::motes()
{
    const auto mote = [&](int count, float z, float depth, float size, float bright, V3 way, float life,
                          float wander, Key seed) {
        const float k = (kDist + z) / kDist;
        Emitter     e;
        e.at       = {0, 0, z * u_};
        e.spreadX  = kX * (1600 * k * u_);
        e.spreadY  = kY * (1050 * k * u_);
        e.depth    = depth * u_;
        e.count    = count;
        e.life     = life;
        e.velocity = way * u_;
        e.wander   = wander * u_;
        e.size     = size * u_;
        e.sizeEnd  = size * 1.15f * u_;
        e.color    = Col{.12f, .55f, .24f} * (bright * glow_);
        e.colorEnd = Col{.22f, .55f, .16f} * (bright * glow_);
        e.twinkle  = .8f;
        e.seed     = seed;
        g_.emit(e);
    };
    mote(9, -1750, 260, 34, .020f, {-48, 14, 0}, 23, 70, 41);
    mote(26, -1450, 300, 13, .045f, {-50, 22, 0}, 19, 60, 42);
    mote(70, -1050, 260, 5, .10f, {-46, 25, 0}, 15, 54, 44);
    mote(240, -640, 260, 1.7f, .55f, {-34, 30, -6}, 9, 60, 43);
    mote(500, -300, 300, .9f, 1.1f, {-20, 13, 0}, 12, 40, 45);
}

// -------------------------------------------------------------- cards and panels

void Picture::cards()
{
    for (const Region& r : r_) {
        if (!r.s || r.m.card <= .001f)
            continue;
        const Session& s = *r.s;
        const Mood&    m = r.m;
        const Place&   p = *r.place;
        const float    side = p.v[kSide], w = p.w, hh = kCard / 2 - 3, pr = m.card, open = out3(pr * 1.6f);
        const float    gold = std::min(1.f, r.gold), struck = std::min(1.f, r.struck);
        const float    shake = m.needs >= 1.2f ? 9 * ringing(m.needs - 1.2f, 7, 5) * m.needsRoom : 0;
        const V3       ux{std::cos(kTilt * side), 0, std::sin(kTilt * side)}, uy = kY;
        const V3       mid = V3{p.x, p.y, p.z} +
                       V3{-side * (5 * gold + 13 * struck + shake), 0, 30 * gold + 70 * struck} * u_;
        const V3       o      = mid - ux * (w / 2) - uy * hh;
        const float    bright = (.52f + .55f * m.energy) * m.stutter * pr + .35f * gold + .5f * struck;

        g_.rect(mid, ux, uy, w / 2 * open, hh, 3, 0, r.now,
                (.035f + .065f * m.tint + .06f * struck + .06f * std::min(1.f, m.beat) * m.tint) * pr, .90f * pr);
        if (pr > .5f && !s.life.goneMs)
            g_.claim({p.x, p.y, p.z}, ux, uy, w / 2, hh);
        g_.rect(mid + ux * (side * (w / 2 - 2)), ux, uy, 2 + 2 * gold, hh * open, 0, 0, r.now,
                std::min(.9f, .55f * bright + .5f * struck), 0);

        const float ink = sat((pr - .4f) / .6f);
        const V3    dial = o + ux * 28.f + uy * 26.f;
        g_.arc(dial, ux, uy, 16, 1, 0, kTau, r.now * (.35f * ink), m.dashed > 0 ? 14.f : 0.f);
        if (s.context > 0)
            g_.arc(dial, ux, uy, 16, 3, 0, kTau * std::min(1.f, s.context),
                   mix(kMint * .62f, Col{.8f, .32f, .28f}, m.tint) * (ink * std::min(1.f, bright)));

        g_.busy  = s.state == State::Working && !s.life.goneMs;
        g_.still = true;
        g_.text(Font::Head, 24, o + ux * 56.f + uy * 24.f, ux, uy,
                mix(mix(kMint, r.now, .25f), Col{1.f, .80f, .74f}, m.tint) * (ink * std::clamp(.25f + .7f * bright, .62f, .92f)),
                s.name, w - 68);
        const bool asks = s.state == State::NeedsYou && !s.attention.empty();
        g_.text(Font::Mono, 14.5f, o + ux * 56.f + uy * 44.f, ux, uy,
                mix(kProse, Col{1, .42f, .36f}, m.tint) * (ink * std::clamp(.3f + .6f * bright, .55f, 1.f)),
                asks ? s.attention : stateLine(s, f_.now), w - 68);
        g_.still = false;
        g_.busy  = false;
    }
}

void Picture::panels()
{
    PanelInk rest;
    rest.prose  = kProse;
    rest.quiet  = kQuiet;
    rest.radius = 3;
    rest.fill   = .035f;
    rest.occ    = .95f;
    for (Drawable& d : panels_) {
        const Region& r   = regionOf(d.session);
        const Mood&   m   = r.m;
        PanelInk      ink = rest;
        if (d.kind == PanelKind::Terminal) {
            const float side = d.place->v[kSide];
            const float bright = (.52f + .55f * m.energy) * m.stutter + .3f * r.gold + .3f * r.struck;
            ink.frame   = r.now;
            ink.command = mix(r.now, ink.prose, m.tint * .8f);
            ink.bright  = std::min(1.f, .22f + .62f * bright);
            d.presence  = sat((m.card - .15f) / .85f);
            const V3 ux{std::cos(kTilt * side), 0, std::sin(kTilt * side)};
            panel(f_, d, {d.place->x, d.place->y, d.place->z}, ux, kY, ink);
            continue;
        }
        const bool agent = d.kind == PanelKind::Agent;
        float      kick  = 0;
        if (agent)
            for (const Hit& h : hits_)
                if (h.b->agent == d.index && h.b->kind == EventKind::CallStarts)
                    kick = std::max(kick, hit(h.b->age, .02f, 9) * h.b->room);
        ink.frame   = agent ? Col{.30f, .85f, .48f} : d.kind == PanelKind::Work ? kGold : kProse * .8f;
        ink.command = agent ? kMint : d.kind == PanelKind::Work ? kGold : kMint;
        ink.bright  = (agent && !s_.agents[static_cast<std::size_t>(d.index)].running ? .4f : .68f) + .25f * kick;
        if (d.kind == PanelKind::Work)
            ink.prose = {.80f, .72f, .52f};
        const auto sway = static_cast<float>(std::sin(f_.t * .7 + h01(d.place->key) * kTau));
        panel(f_, d, V3{d.place->x, d.place->y + 1.5f * sway, d.place->z + 26 * kick}, kX, kY, ink);
    }
}

void Picture::draw()
{
    camera();
    moods();
    panels_ = drawables(f_);
    std::erase_if(panels_, [&](const Drawable& d) { return !regionOf(d.session).s; });

    messages();
    calls();
    for (const Region& r : r_)
        if (r.s && r.m.compact >= 0 && r.m.compact < 5)
            compaction(r);
    constants();
    air();
    points();
    leads();
    threads();
    hits();
    anchors();

    conflicts(f_, kMint * .16f, [&](int a, int b) {
        const V3 p = regionOf(a).anchor, q = regionOf(b).anchor;
        const V3 up{0, -120 * u_, -120 * u_};
        return Curve{p, mix(p, q, .3f) + up, mix(p, q, .7f) + up, q};
    });

    FlightInk ink;
    ink.hot        = {.42f, .80f, .48f};
    ink.cold       = {.20f, .70f, .32f};
    ink.link       = Col{.20f, .70f, .32f} * .07f;
    ink.width      = 4.0f * u_;
    ink.clearStart = 1e9f;   // its words ride on a ribbon of their own
    ink.front      = 15;
    flights(f_, ink, [&](const Flight& q) { return path(q); });
    for (const Flight& q : flightsOf(f_))
        if (q.flies && regionOf(q.from).s && regionOf(q.to).s)
            words(q);

    motes();
    cards();
    panels();

    // Letters never get as bright as white, or they would bloom.
    constexpr float kMost = .78f;
    for (Inst& q : g_.inst)
        if (q.type == static_cast<float>(Shape::Glyph))
            if (const float m = std::max({q.col.r, q.col.g, q.col.b}); m > kMost)
                q.col = q.col * (kMost / m);
    stream(f_, kGold * .75f, {.38f, .72f, .46f});
}

void draw(Frame& f) { Picture(f).draw(); }

} // namespace

const Look kCerebrum{"cerebrum", L"Cerebrum", {.terminalW = 480}, layout, draw, kBg_cerebrum};

} // namespace cx::wet
