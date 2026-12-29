#include "draw/core.h"
#include "looks/looks.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>
#include <vector>

// Orrery: every session is a dial in ice white. Around its edge lies the last
// hour with now at the top, a tick for each call, and the newest calls run in
// their own words around the inner rings. Panels stand beside it on leaders.
//
// All of it lies in the picture plane. The camera only drifts, it has no tilt.
namespace cx::wet {
namespace {

constexpr Col kIce{.70f, .84f, 1.0f};
constexpr Col kSteel{.22f, .34f, .52f};
constexpr Col kGold{1.0f, .58f, .20f};

// Distances are for a picture 2940 pixels wide and grow with it.
constexpr float kWide = 2940;
constexpr float kDist = 2600;

constexpr PanelSize kSize{420, 330, 300, 320, 14, 18.5f, 34, 9, 4, 5, 4, 10};
constexpr float     kFill = .02f;   // how bright the inside of a panel is

// ------------------------------------------------------ the parts of a dial

// Shares of its radius.
constexpr float kHour  = .93f;    // the ring of the hour
constexpr float kBand  = .13f;    // how deep its ticks reach
constexpr float kWords = .71f;    // baseline of the outermost ring of words
constexpr float kKnob  = 1.04f;   // where leaders start
constexpr float kOuter = 1.09f;   // nothing reaches further

constexpr float kSmall     = 13;   // the smallest text, in look units
constexpr int   kMostRings = 5;

float wordSize(float R) { return std::clamp(R * .055f, kSmall, 15.5f); }
float ringStep(float R) { return wordSize(R) * 1.55f; }

// As many rings of words as leave the name enough room.
int ringsOf(float R)
{
    const float left = R * kWords - 60;
    return std::clamp(static_cast<int>(left / ringStep(R)), 1, kMostRings);
}

// The radius of the circle with the name, while it works and while it rests. At
// rest only one ring remains, which says what it waits for.
float coreAwake(float R) { return R * kWords - (ringsOf(R) - .3f) * ringStep(R); }
float coreAtRest(float R)
{
    return std::min(R * kWords - .7f * ringStep(R), std::max(R * .46f, 66.f));
}

// Clockwise from the top, as on a clock.
V3 clockwise(float a) { return {std::sin(a), -std::cos(a), 0}; }

// ------------------------------------------------------------------- places

// What the camera may do later. The drift of today stays inside.
Sway swayFor(float view) { return {.032f, .014f, 0, 70 * view, 16 * view, 26 * view}; }

float radiusOf(const Session& s)
{
    const float r = std::min(95 + 10.5f * std::sqrt(static_cast<float>(s.calls.size())), 290.f);
    return s.state == State::Working ? std::max(r, 128.f) : std::max(r * .8f, 112.f);
}

// A terminal has no title of its own: the rings of its dial say what it does.
// Folded it is only that title.
constexpr float kTerminalPad = 12;

float heightOf(const Wanted& w)
{
    if (w.folded || w.kind != PanelKind::Terminal)
        return w.folded ? kSize.head : kSize.head + w.rows * kSize.line;
    return kTerminalPad + std::max(w.rows, 2) * kSize.line;
}

// Once everything has a place: brings panels that were pushed far away back to
// the free place nearest to their dial, the furthest first.
void bringHome(std::vector<Box>& b, std::size_t dials, const Room& room)
{
    const auto away = [&](const Box& q) {
        const Box& o = b[static_cast<std::size_t>(q.owner)];
        return std::hypot(std::max(std::fabs(q.x - o.x) - q.hw, 0.f),
                          std::max(std::fabs(q.y - o.y) - q.hh, 0.f)) -
               o.hw;
    };
    for (Box& q : b)
        q.fixed = true;
    std::vector<std::size_t> order(b.size() - dials);
    std::iota(order.begin(), order.end(), dials);
    for (int round = 0; round < 3; ++round) {
        std::stable_sort(order.begin(), order.end(), [&](std::size_t x, std::size_t y) {
            return away(b[x]) > away(b[y]);
        });
        bool moved = false;
        for (const std::size_t i : order) {
            const Box before = b[i];
            if (away(before) < 60)
                break;
            // From the side it stood on, so that not all end up on the same one.
            const Box& o = b[static_cast<std::size_t>(before.owner)];
            const V3   u = norm(V3{before.x - o.x, before.y - o.y, 0});
            b[i].x       = o.x + u.x * o.hw;
            b[i].y       = o.y + u.y * o.hh;
            b[i].fixed   = false;
            const bool found = pack(b, room) == 0;
            b[i].fixed       = true;
            if (found && away(b[i]) < away(before) - 10)
                moved = true;
            else
                b[i] = before;
        }
        if (!moved)
            break;
    }
}

bool layout(LayoutTask& task, Layout& out)
{
    const std::size_t n = task.sessions.size();
    if (n == 0) {
        out.scale = task.fitScale(1, .5f, 1.25f);
        return true;
    }

    const auto at = [&](int session) {
        return static_cast<std::size_t>(
            std::find(task.sessions.begin(), task.sessions.end(), session) -
            task.sessions.begin());
    };
    const auto session = [&](std::size_t i) -> const Session& {
        return task.scene.sessions[static_cast<std::size_t>(task.sessions[i])];
    };

    std::vector<float> R(n), load(n);
    float              dials = 0;
    for (std::size_t i = 0; i < n; ++i) {
        R[i] = radiusOf(session(i));
        dials += 4.6f * R[i] * R[i];
    }

    // Many sessions on a small monitor: the dials give way before the panels do.
    const float least = 13 * task.ui / kSize.text;
    const float space = task.W * std::max(task.H - task.streamH(), 1.f) / (least * least);
    const float less  = std::clamp(std::sqrt(.34f * space / dials), .5f, 1.f);
    for (std::size_t i = 0; i < n; ++i) {
        R[i]    = std::max(R[i] * less, std::min(R[i], 88.f));
        load[i] = 4.6f * R[i] * R[i];
    }
    for (Wanted& w : task.wanted) {
        w.h = heightOf(w);
        load[at(w.session)] += (w.w + 30) * (w.h + 26);
    }
    const float area = std::accumulate(load.begin(), load.end(), 0.f);

    out.scale = task.previous ? task.previous->scale
                              : task.fitScale(area, n < 3 ? .34f : .54f, 1.25f);
    const float K    = out.scale;
    const float view = task.W / kWide / K;
    const float D    = kDist * view;
    const Sway  sway = swayFor(view);
    Room        room;
    room.W      = task.W / K;
    room.H      = task.H / K;
    room.top    = (task.streamH() + 10 * task.ui) / K + 46 * view;
    room.margin = 12 + edgeSway(room, D, sway);

    // Dials first, apart from each other.
    std::vector<Box> b(n);
    if (task.previous) {
        for (std::size_t i = 0; i < n; ++i) {
            const Place* p = task.previous->session(session(i).key);
            R[i]           = p->v[0];
            b[i].x         = p->x;
            b[i].y         = p->y;
        }
    } else {
        b = territories(load, room);
    }
    for (std::size_t i = 0; i < n; ++i) {
        b[i].pull = 0;
        reach(b[i], 2 * R[i] * kOuter + 6, 2 * R[i] * kOuter + 6, 0, D, room.W / 2, sway);
    }
    if (!task.previous)
        relax(b, 300, room);
    for (Box& q : b)
        q.fixed = true;

    // Panels around them, on a spiral that starts somewhere else for each dial.
    std::vector<int> count(n, 0);
    for (const Wanted& w : task.wanted) {
        const std::size_t s = at(w.session);
        const int         k = count[s]++;
        Box               q;
        if (const Place* p = task.kept(w)) {
            q.x     = p->x;
            q.y     = p->y;
            q.fixed = true;
        } else {
            const float a = k * 2.39996f + h01(session(s).key) * kTau;
            const float r = R[s] + 170;
            q.x           = b[s].x + r * std::cos(a) * 1.3f;
            q.y           = b[s].y + r * std::sin(a);
        }
        // With room for the rail at its side.
        reach(q, w.w + 20, w.h, 0, D, room.W / 2, sway);
        q.ax    = b[s].x;
        q.ay    = b[s].y;
        q.pull  = .005f;
        q.owner = static_cast<int>(s);
        b.push_back(q);
    }

    int homeless = 0;
    if (task.previous) {
        homeless = pack(b, room);
    } else {
        relax(b, 900, room);
        homeless = spread(b, n < 3, room);
        if (homeless == 0)
            bringHome(b, n, room);
    }

    for (std::size_t i = 0; i < n; ++i) {
        Place p;
        p.key  = session(i).key;
        p.x    = b[i].x;
        p.y    = b[i].y;
        p.hw   = b[i].hw;
        p.hh   = b[i].hh;
        p.v[0] = R[i];
        out.sessions.push_back(p);
    }
    for (std::size_t j = 0; j < task.wanted.size(); ++j) {
        const Box& q = b[n + j];
        Place      p = placeFor(task.wanted[j]);
        p.x          = q.x;
        p.y          = q.y;
        p.hw         = q.hw;
        p.hh         = q.hh;
        // The side of its rail, the one towards the dial. In the place, so that
        // it glides along when the panel changes sides.
        p.v[0] = q.x < b[static_cast<std::size_t>(q.owner)].x ? 1.f : -1.f;
        out.panels.push_back(p);
    }
    return homeless == 0;
}

// ------------------------------------------------------------------ anchors

struct Dial {
    const Session* s = nullptr;
    V3             p;
    float          r     = 0;
    float          there = 0;   // its presence
    // How much it is in each state. They add up to 1, also while one turns into
    // the other.
    float work = 0, need = 0, wait = 0, idle = 0;
    float turned = 1;   // how far that change is
    float bright = 1;
};

// Where things leave a dial or land on it, on the side towards `to`.
V3 rim(const Dial& d, V3 to) { return d.p + norm(to - d.p) * (d.r * kKnob); }

struct Rail {
    V3 top, bottom;
};
// The upright line at the side of a panel, as long as the panel is open.
Rail railOf(const Drawable& d)
{
    const Place& p = *d.place;
    const float  x = p.x + p.v[0] * (p.w / 2 + 7);
    const float  y = p.y - p.h / 2;
    return {{x, y, 0}, {x, y + kSize.head + (p.h - kSize.head) * ease(d.presence), 0}};
}

// The leader from a dial to one of its panels.
struct Leader {
    V3 from, to;
    V3 at(float t) const { return mix(from, to, t); }
};
Leader leaderOf(const Dial& c, const Drawable& d)
{
    const Rail  r = railOf(d);
    const float y = std::clamp(c.p.y, r.top.y + 10, std::max(r.top.y + 10, r.bottom.y - 10));
    const V3    to{r.top.x, y, 0};
    return {rim(c, to), to};
}

// The way of a message from rim to rim, bent to the side its key says.
Curve pathOf(const Dial& a, const Dial& b, Key key)
{
    const V3    d    = norm(b.p - a.p);
    const float side = hashOf(key) & 1 ? -1.f : 1.f;
    const float bend = side * (.45f + .3f * h01(key * 7 + 1));
    const V3    n{-d.y * bend, d.x * bend, 0};

    // It leaves and lands square to the rim, however close the two dials are.
    const V3    out = norm(d + n), in = norm(d * -1.f + n);
    const V3    p = rim(a, a.p + out), q = rim(b, b.p + in);
    const float reach = len(q - p) * .36f;
    return {p, p + out * reach, q + in * reach, q};
}

// ------------------------------------------------------------------- a dial

Dial dialOf(const Frame& f, const Session& s, const Place& p)
{
    Dial d;
    d.s      = &s;
    d.p      = {p.x, p.y, 0};
    d.there  = presence(s.life, f.now);
    d.r      = p.v[0] * (.86f + .14f * d.there);
    d.turned = ease(sinceSeen(f.scene, s.stateMs, f.now) / 900.f);

    const auto add = [&](State q, float w) {
        (q == State::Working    ? d.work
         : q == State::NeedsYou ? d.need
         : q == State::Awaiting ? d.wait
                                : d.idle) += w;
    };
    add(s.before, 1 - d.turned);
    add(s.state, d.turned);
    d.bright = (.5f + .5f * d.work) * d.there;
    return d;
}

// Its last hour around the clock, now at the top. A tick is one call.
void hour(Frame& f, const Dial& d)
{
    Canvas&     g  = f.g;
    const float hr = d.r * kHour;
    const float br = d.bright;
    g.arc(d.p, kX, kY, hr, .7f, 0, kTau, kIce * (.35f * br));
    g.arc(d.p, kX, kY, hr - d.r * kBand, .5f, 0, kTau, kIce * (.2f * br));
    for (int m = 1; m < 12; ++m) {
        const V3 u = clockwise(m * kTau / 12);
        g.line(d.p + u * (hr + 2), d.p + u * (hr + 7), 1.2f, 1.2f, kIce * (.5f * br));
    }

    // Calls within the same few seconds fall on the same pixels. They share a
    // tick that is brighter, which also bounds how many there are.
    constexpr std::int64_t kSame = 4000, kHourMs = 3'600'000;
    const auto&            calls = d.s->calls;
    for (std::size_t i = 0; i < calls.size();) {
        const std::int64_t h    = calls[i];
        int                same = 0;
        while (i < calls.size() && calls[i] / kSame == h / kSame && calls[i] <= f.now) {
            ++same;
            ++i;
        }
        if (same == 0)
            break;   // still to come, and so are the ones after it
        const float age = (f.now - h) / static_cast<float>(kHourMs);
        if (age >= 1)
            continue;
        const float grown = ease(sinceSeen(f.scene, h, f.now) / 350.f);
        const float light = (.25f + 1.1f * std::pow(1 - age, 5.f)) *
                            std::min(1 + .25f * (same - 1), 1.75f) *
                            std::min(1.f, (1 - age) * 60);
        const V3 u = clockwise(-age * kTau);
        g.line(d.p + u * (hr - 3 - (d.r * .12f - 3) * grown), d.p + u * (hr - 3), 1.5f, 1.5f,
               kIce * (light * br), .5f, 1);
    }
    g.line(d.p + clockwise(0) * (hr - d.r * .16f),
           d.p + clockwise(0) * (hr + std::min(22.f, d.r * .16f)), 2.4f, 2.4f,
           kIce * (1.8f * d.there));
}

// The words for a state it had until just now, without a time: that one has
// started anew.
Text formerly(State q)
{
    Session s;
    s.state = q;
    return stateLine(s, 0, false);
}

// What it says while it does not work, around the top.
void restingWords(Frame& f, const Dial& d)
{
    const Session& s    = *d.s;
    const float    size = wordSize(d.r), r = d.r * kWords;
    const auto     say  = [&](const Text& t, State q, float light) {
        const Col   c = q == State::NeedsYou ? kRed * 1.1f : kIce * .55f;
        const float w = std::min(f.g.width(Font::Mono, size, t) / r, kTau * .97f);
        f.g.ringText(Font::Mono, size, d.p, r, -w / 2, -w / 2 + kTau * .97f, c * light, t);
    };
    if (d.turned < .5f) {
        if (s.before != State::Working)
            say(formerly(s.before), s.before, d.there * (1 - 2 * d.turned));
    } else if (s.state != State::Working) {
        const bool asks = s.state == State::NeedsYou && !s.attention.empty();
        say(asks ? s.attention : stateLine(s, f.now, false), s.state,
            d.there * (2 * d.turned - 1));
    }
}

using Newest = std::vector<const Call*>;

// Its newest calls in their own words. A new one comes in from outside, starts
// at the top and pushes the others one ring inwards.
void callWords(Frame& f, const Dial& d, const Newest& calls)
{
    if (d.work <= .01f || calls.empty())
        return;
    const float size  = wordSize(d.r), step = ringStep(d.r);
    const int   rings = ringsOf(d.r);
    const float slide = 1 - ease(sinceSeen(f.scene, calls[0]->atMs, f.now) / 450.f);

    for (int k = 0; k <= rings && k < static_cast<int>(calls.size()); ++k) {
        const Call& c  = *calls[static_cast<std::size_t>(k)];
        const float at = k - slide;
        // Whole on its rings, gone one ring outside and one further inside.
        const float in = std::clamp(at + 1, 0.f, 1.f) * std::clamp(rings - at, 0.f, 1.f);
        const float light =
            in * d.work * d.bright * std::clamp((3'600'000 - (f.now - c.atMs)) / 60'000.f, 0.f, 1.f);
        if (light <= .004f)
            continue;
        const float older = std::clamp(at, 0.f, 1.f);
        const float dir   = hashOf(static_cast<std::uint64_t>(c.atMs)) & 1 ? -1.f : 1.f;
        const float a =
            dir * static_cast<float>(std::fmod((f.now - c.atMs) * .00005, static_cast<double>(kTau)));
        const float r   = d.r * kWords - at * step;
        const float end = f.g.ringText(Font::Mono, size, d.p, r, a, a + kTau * .96f,
                                       kGold * ((1.1f - .5f * older) * light), c.tool);
        f.g.ringText(Font::Mono, size, d.p, r, end + size * 1.2f / r, a + kTau * .96f,
                     kIce * ((.75f - .40f * older) * light), c.text);
    }
}

// How wide the letters of one text are, for wrap(). The canvas does not hand out
// its metrics, but it says the width of each letter that it is about to draw.
class LetterWidths : public Metrics {
public:
    LetterWidths(Canvas& g, const Text& t)
    {
        constexpr float   kEm = 100;
        std::vector<char32_t> letters;
        Canvas::forEach(t.str(), [&](char32_t c) { letters.push_back(c); });
        std::size_t i = 0;
        g.pathText(Font::Head, kEm, {}, t, [&](float, float wide, Canvas::Pen&) {
            all_.push_back({letters[i++], wide / kEm});
            return false;
        });
    }
    float advance(Font, char32_t c) const override
    {
        for (const auto& [letter, wide] : all_)
            if (letter == c)
                return wide;
        return .6f;
    }

private:
    std::vector<std::pair<char32_t, float>> all_;
};

// The circle in the middle with the name in it.
void core(Frame& f, const Dial& d)
{
    Canvas&        g    = f.g;
    const Session& s    = *d.s;
    const float    rest = coreAtRest(d.r), awake = coreAwake(d.r);
    const float    ir   = rest + (awake - rest) * d.work;

    // Closed while it works or needs you, open while it rests.
    const float closed = d.work + d.need, open = d.wait + d.idle;
    if (closed > 0)
        g.arc(d.p, kX, kY, ir, .8f + .8f * d.work, 0, kTau, kIce * (d.bright * closed));
    if (open > 0)
        g.arc(d.p, kX, kY, ir, .8f, 0, kTau, kIce * (d.bright * open), 48, .5f);
    if (d.need > 0)
        g.arc(d.p, kX, kY, ir - 7, 1.6f, 0, kTau, kRed * (d.need * d.there));

    // The name keeps its size and its lines while the circle changes.
    const float room  = std::min(rest, awake);
    const float size  = std::clamp(room * .22f, 14.5f, 30.f);
    const float wide  = room * 1.5f;
    const auto  lines = wrap(LetterWidths(g, s.name), Font::Head, size, s.name, wide, room < 52 ? 2 : 3);
    const float high  = size * 1.06f;
    const float n     = static_cast<float>(lines.size());
    const Col   ink   = mix(kIce * (1.3f * d.bright), kRed * (1.1f * d.there), d.need);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const float w = std::min(wide, g.width(Font::Head, size, lines[i]));
        const float y = size * .35f + high * (i - (n - 1) / 2);
        g.text(Font::Head, size, d.p + V3{-w / 2, y, 0}, kX, kY, ink, lines[i], wide + .5f);
    }
    const auto small = [&](const Text& t, float y, float light) {
        const float w = g.width(Font::Mono, kSmall, t);
        g.text(Font::Mono, kSmall, d.p + V3{-w / 2, y, 0}, kX, kY, kIce * light, t);
    };
    small(contextText(s), -high * n / 2 - 5, .6f * d.bright);
    if (d.work > .01f)
        small(formerly(State::Working), high * n / 2 + 14, .6f * d.bright * d.work);
}

void dial(Frame& f, const Dial& d, const Newest& calls)
{
    Canvas&        g = f.g;
    const Session& s = *d.s;
    const float    r = d.r;

    // A disc of dark glass: links and messages of others pass behind its words.
    // It ends at the ring of the hour, or it would show as a dark rim in the haze.
    constexpr float kHalf = kHour / 2;
    g.arc(d.p, kX, kY, r * kHalf, r * kHalf, 0, kTau, Col{0, 0, 0, .97f * d.there});
    g.glow(d.p, r * 1.5f, mix(kIce, kRed, .5f * d.need) * ((.02f + .03f * d.work) * d.there), 2);

    g.busy = s.state == State::Working;
    hour(f, d);
    callWords(f, d, calls);
    restingWords(f, d);
    core(f, d);
    g.busy = false;

    if (s.context >= 0) {
        const float warn = ease((s.context - .78f) / .04f);
        g.arc(d.p, kX, kY, r * .985f + 6, r * .018f + 1, 0, kTau * std::min(1.f, s.context),
              mix(kIce, kGold, warn) * (.42f * d.bright));
    }
    if (d.need > 0) {
        g.arc(d.p, kX, kY, r * 1.06f, 1.4f, 0, kTau, kRed * (d.need * d.there));
        g.arc(d.p, kX, kY, r * 1.085f, 1.4f, 0, kTau, kRed * (d.need * d.there));
    }
    if (d.wait > 0) {
        // Its turn is over, its work is not: the outer ring is in pieces and turns.
        const float a = static_cast<float>(std::fmod(f.t * .1, static_cast<double>(kTau)));
        g.arc(d.p, V3{std::cos(a), std::sin(a), 0}, V3{-std::sin(a), std::cos(a), 0}, r * 1.075f,
              1.5f, 0, kTau, kIce * (.6f * d.wait * d.there), 24, .62f);
    }

    if (!s.life.goneMs)
        g.claim(d.p, kX, kY, r * .98f, r * .98f);
}

// The answer of a dial to a new call: a ring that runs outward.
void callPulse(Frame& f, const Dial& d)
{
    const std::int64_t age = sinceSeen(f.scene, d.s->lastCallMs, f.now);
    if (age >= 900)
        return;
    const float u = age / 900.f;
    f.g.arc(d.p, kX, kY, d.r * (.25f + .72f * ease(u)), 2 * (1 - u) + .4f, 0, kTau,
            kIce * (1.1f * (1 - u) * (1 - u) * d.there));
}

// ------------------------------------------------------------------- panels

struct Material {
    Col   frame;
    float bright = 1;
};

Material materialOf(const Frame& f, const Drawable& d, const Dial& c)
{
    switch (d.kind) {
    case PanelKind::Agent:
        return {kIce, f.scene.agents[static_cast<std::size_t>(d.index)].running ? 1.f : .4f};
    case PanelKind::Work: return {kGold, 1};
    case PanelKind::Terminal: return {kSteel * 1.6f, .5f + .5f * c.work};
    case PanelKind::Tasks: break;
    }
    return {kSteel * 1.6f, 1};
}

void leader(Frame& f, const Dial& c, const Drawable& d)
{
    Canvas&      g  = f.g;
    const Material  m  = materialOf(f, d, c);
    const float  br = m.bright * d.presence;
    const Leader l  = leaderOf(c, d);
    g.line(l.from, l.at(ease(d.presence)), 1.1f, 1.1f, m.frame * (.5f * br));
    if (d.kind != PanelKind::Agent)
        return;

    // A subagent is a small body of its own, and its calls run home from it.
    g.arc(l.to, kX, kY, 9, 1.6f, 0, kTau, kIce * (1.2f * br));
    g.glow(l.to, 22, kIce * (.7f * br));
    const Agent&       a   = f.scene.agents[static_cast<std::size_t>(d.index)];
    const std::int64_t age = sinceSeen(f.scene, a.lastCallMs, f.now);
    if (age < 1500) {
        const float u = 1 - ease(age / 1500.f);
        g.line(l.at(std::min(1.f, u + .3f)), l.at(u), .5f, 4, kIce * (1.6f * d.presence), 0, 1);
        g.glow(l.at(u), 26, kIce * d.presence, 3);
    }
}

// The end of a leader on its dial, above the dial's own rings.
void knob(Frame& f, const Dial& c, const Drawable& d)
{
    const Material m = materialOf(f, d, c);
    f.g.arc(leaderOf(c, d).from, kX, kY, 5, 1.3f, 0, kTau, m.frame * (m.bright * d.presence));
}

Col inkOf(Tone t)
{
    return t == Tone::Command ? kIce : t == Tone::Quiet ? kSteel * .85f : kIce * .45f;
}

// A terminal: rows alone, or its title alone when it is folded. Which of them
// follows from its height, so that one turns into the other while it glides.
void terminal(Frame& f, const Drawable& d, const Material& m)
{
    Canvas&        g    = f.g;
    const Session& s    = f.scene.sessions[static_cast<std::size_t>(d.session)];
    const Place&   p    = *d.place;
    const float    br   = m.bright * d.presence;
    const float    h    = kSize.head + (p.h - kSize.head) * ease(d.presence);
    const V3       tl{p.x - p.w / 2, p.y - p.h / 2, 0};
    const bool     here = s.life.goneMs == 0 && d.presence >= .5f;

    g.busy = here && s.state == State::Working;
    if (here)
        g.claim({p.x, p.y, 0}, kX, kY, p.w / 2, p.h / 2);
    g.rect(tl + V3{p.w / 2, h / 2, 0}, kX, kY, p.w / 2, h / 2, 2, 1, m.frame * (.55f * br), kFill,
           .985f * d.presence);

    const float open = std::clamp((p.h - kSize.head) / 14, 0.f, 1.f);
    if (open < 1)
        g.text(Font::Mono, kSmall, tl + V3{10, 20, 0}, kX, kY, kIce * (.5f * br * (1 - open)),
               s.activity.empty() ? s.prompt : s.activity, p.w - 20);
    if (open > 0) {
        const int have  = static_cast<int>(s.rows.size());
        const int n     = std::min(have, static_cast<int>((h - kTerminalPad) / kSize.line + .01f));
        for (int i = 0; i < n; ++i) {
            const Row&  r     = s.rows[static_cast<std::size_t>(have - n + i)];
            const float newer = .5f + .5f * (i + 1) / n;
            g.text(Font::Mono, kSize.text, tl + V3{8, 19 + i * kSize.line, 0}, kX, kY,
                   inkOf(r.tone) * (br * open * newer), r.text, p.w - 16);
        }
    }
    g.busy = false;
}

void board(Frame& f, const Dial& c, const Drawable& d)
{
    const Material m  = materialOf(f, d, c);
    const Rail  r  = railOf(d);
    f.g.line(r.top, r.bottom, 2, 2, m.frame * (.7f * m.bright * d.presence));
    if (d.kind == PanelKind::Terminal) {
        terminal(f, d, m);
        return;
    }
    PanelInk i;
    i.frame   = m.frame;
    i.command = d.kind == PanelKind::Tasks ? kGold * 1.2f : kIce;
    i.prose   = kIce * .5f;
    i.quiet   = kSteel * .85f;
    i.fill    = kFill;
    i.radius  = 2;
    i.border  = 1;
    i.header  = 0;
    i.bright  = m.bright;
    panel(f, d, {d.place->x, d.place->y, 0}, kX, kY, i);
}

// ----------------------------------------------------- atmosphere and camera

void atmosphere(Frame& f)
{
    Style& st     = f.style;
    st            = {};
    st.dist       = kDist * f.layout.W / kWide;
    st.yaw        = .030f * static_cast<float>(std::sin(f.t * .04));
    st.pitch      = .014f * static_cast<float>(std::sin(f.t * .033 + 2));
    st.fogLen     = 2200 * f.layout.W / kWide;
    st.blur       = .0009f * kWide / f.layout.W;

    // The haze is lit by the sessions. As they leave, a cold light of its own
    // takes over, without the warm part: with nobody there nothing may look red.
    float there = 0;
    for (const Session& s : f.scene.sessions)
        there += presence(s.life, f.now);
    const float empty = 1 - std::min(there, 1.f);
    st.haze0          = mix(Col{.0030f, .0036f, .0046f}, Col{.0056f, .0080f, .0118f}, empty);
    st.haze1          = mix(Col{.0055f, .0010f, .0012f}, Col{.0036f, .0056f, .0088f}, empty);
    st.bloom      = .24f;
    st.aberration = .0015f;
    st.vignette   = .8f;
}

// ------------------------------------------------------------------ drawing

// The newest calls of each session, newest first: one more than there are rings.
std::vector<Newest> newestCalls(const Frame& f)
{
    std::vector<Newest> out(f.scene.sessions.size());
    for (std::size_t i = f.scene.calls.size(); i-- > 0;) {
        const Call& c = f.scene.calls[i];
        if (c.session < 0 || c.atMs > f.now)
            continue;
        Newest& n = out[static_cast<std::size_t>(c.session)];
        if (n.size() <= kMostRings)
            n.push_back(&c);
    }
    return out;
}

void draw(Frame& f)
{
    atmosphere(f);

    std::vector<Dial> dials(f.scene.sessions.size());
    for (std::size_t i = 0; i < dials.size(); ++i) {
        const Session& s = f.scene.sessions[i];
        const Place*   p = f.layout.session(s.key);
        if (!p)
            continue;
        dials[i]      = dialOf(f, s, *p);
        const Dial& d = dials[i];
        f.g.lights.push_back({d.p * f.layout.scale, d.r * 1.8f * f.layout.scale,
                              kIce * ((.006f + .014f * d.work) * d.there)});
    }
    const auto dialAt = [&](int i) -> const Dial& { return dials[static_cast<std::size_t>(i)]; };

    std::vector<Drawable> panels = drawables(f);
    std::erase_if(panels, [&](const Drawable& d) { return !dialAt(d.session).s; });

    conflicts(f, kSteel * .7f, [&](int a, int b) {
        const V3 p = rim(dialAt(a), dialAt(b).p), q = rim(dialAt(b), dialAt(a).p);
        return Curve{p, mix(p, q, 1 / 3.f), mix(p, q, 2 / 3.f), q};
    });
    for (const Drawable& d : panels)
        leader(f, dialAt(d.session), d);

    FlightInk ink;
    ink.hot        = mix(kGold, kIce, .35f) * 2.6f;
    ink.cold       = kGold * .7f;
    ink.link       = kGold * .06f;
    ink.width      = 3;
    ink.clearStart = 40;
    flights(f, ink, [&](const Flight& m) {
        return pathOf(dialAt(m.from), dialAt(m.to),
                      f.scene.messages[static_cast<std::size_t>(m.index)].key);
    });

    const std::vector<Newest> calls = newestCalls(f);
    for (std::size_t i = 0; i < dials.size(); ++i) {
        if (!dials[i].s)
            continue;
        dial(f, dials[i], calls[i]);
        callPulse(f, dials[i]);
    }
    for (const Drawable& d : panels)
        knob(f, dialAt(d.session), d);
    for (const Drawable& d : panels)
        board(f, dialAt(d.session), d);

    stream(f, kGold * 1.1f, kIce * .65f);
}

} // namespace

const Look kOrrery{"orrery", L"Orrery", kSize, layout, draw, {}};

} // namespace cx::wet
