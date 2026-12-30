#include "draw/core.h"
#include "draw/motion.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBg_orrery.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <utility>
#include <vector>

// Orrery: every session is a dial in ice white. Around its edge lies the last
// hour with now at the top, a tick for each call, and the newest calls run in
// their own words around the inner rings. Panels stand beside it on leaders.
//
// What is read lies in the picture plane. Behind it each dial has a movement: two
// tilted rings and two wheels, which run in steps while the session works and
// stand still when it does not. bg_orrery.hlsl draws the room.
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
constexpr float kOuter = 1.09f;   // nothing that is read reaches further
constexpr float kPress = .82f;    // where all rings meet while the context is compacted

constexpr float kSmall     = 13;   // the smallest text, in look units
constexpr int   kMostRings = 5;

constexpr std::size_t kMostDials = 40;   // that the background has room for
constexpr std::size_t kDialAt    = 8;    // as in the shader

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

// Clockwise from the top, as on a clock, and the direction in which that runs.
V3 clockwise(float a) { return {std::sin(a), -std::cos(a), 0}; }
V3 onward(float a) { return {std::cos(a), std::sin(a), 0}; }
float angleOf(V3 d) { return std::atan2(d.x, -d.y); }

// ------------------------------------------------------------------- places

// The camera goes around a circle, at the same speed all the time. See camera().
constexpr float kCircle = 48;
Sway swayFor(float view) { return {0, 0, 0, kCircle * view, kCircle * view, 4 * view}; }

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

struct Way {
    V3 a, b;
};

bool crosses(const Way& p, const Way& q)
{
    const auto side = [](V3 a, V3 b, V3 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); };
    return side(p.a, p.b, q.a) * side(p.a, p.b, q.b) < 0 && side(q.a, q.b, p.a) * side(q.a, q.b, p.b) < 0;
}

bool runsThrough(const Way& w, const Box& b)
{
    float       t0 = 0, t1 = 1;
    const float o[2] = {w.a.x - b.x, w.a.y - b.y}, d[2] = {w.b.x - w.a.x, w.b.y - w.a.y};
    const float h[2] = {b.hw, b.hh};
    for (int k = 0; k < 2; ++k) {
        if (std::fabs(d[k]) < 1e-3f) {
            if (std::fabs(o[k]) > h[k])
                return false;
            continue;
        }
        const float u = (-h[k] - o[k]) / d[k], v = (h[k] - o[k]) / d[k];
        t0 = std::max(t0, std::min(u, v));
        t1 = std::min(t1, std::max(u, v));
    }
    return t0 < t1;
}

// Once everything has a place: moves panels, or lets two of them change places,
// until the leaders are short and run neither through others nor across them.
class Tidy {
public:
    Tidy(std::vector<Box>& b, std::size_t dials, const Room& room) : b_(b), n_(dials), room_(room)
    {
        for (std::size_t i = 0; i < b.size(); ++i)
            ways_.push_back(i < n_ ? Way{} : wayOf(b[i]));
    }

    void run()
    {
        for (int round = 0; round < 4; ++round) {
            std::vector<std::pair<float, std::size_t>> order;
            for (std::size_t i = n_; i < b_.size(); ++i)
                if (const float c = cost(i, b_[i]); c > kFine)
                    order.push_back({-c, i});
            std::sort(order.begin(), order.end());
            bool moved = false;
            for (const auto& [c, i] : order)
                moved |= move(i) || swap(i);
            if (!moved)
                break;
        }
    }

private:
    static constexpr float kFine = 45, kStep = 27, kGain = 12;

    Way wayOf(const Box& q) const
    {
        const Box&  o    = b_[static_cast<std::size_t>(q.owner)];
        const float side = q.x < o.x ? 1.f : -1.f;
        const V3    to{q.x + side * q.hw, std::clamp(o.y, q.y - q.hh + 10, std::max(q.y - q.hh + 10, q.y + q.hh - 10)), 0};
        const V3    at{o.x, o.y, 0};
        return {at + norm(to - at) * (o.hw * .95f), to};
    }
    bool free(std::size_t i, const Box& q, std::size_t but) const
    {
        if (std::fabs(q.x) + q.hw + room_.margin > room_.W / 2 || q.y - q.hh < -room_.H / 2 + room_.top ||
            q.y + q.hh + room_.margin > room_.H / 2)
            return false;
        for (std::size_t k = 0; k < b_.size(); ++k)
            if (k != i && k != but && std::fabs(b_[k].x - q.x) < b_[k].hw + q.hw + room_.gap &&
                std::fabs(b_[k].y - q.y) < b_[k].hh + q.hh + room_.gap)
                return false;
        return true;
    }
    float cost(std::size_t i, const Box& q) const
    {
        const Way   w = wayOf(q);
        const float l = len(w.b - w.a);
        float       c = l + std::max(0.f, l - 90) * 1.5f;
        for (std::size_t k = 0; k < b_.size(); ++k) {
            if (k == i || static_cast<int>(k) == q.owner)
                continue;
            if (runsThrough(w, b_[k]))
                c += k < n_ ? 260.f : 130.f;
            if (k >= n_ && crosses(w, ways_[k]))
                c += 110;
        }
        return c;
    }
    bool move(std::size_t i)
    {
        const Box&  o    = b_[static_cast<std::size_t>(b_[i].owner)];
        const float X    = o.hw + 2 * b_[i].hw + 330, Y = o.hh + 2 * b_[i].hh + 240;
        float       best = cost(i, b_[i]) - kGain;
        Box         q = b_[i], to = q;
        bool        found = false;
        for (float y = o.y - Y; y <= o.y + Y; y += kStep)
            for (float x = o.x - X; x <= o.x + X; x += kStep) {
                q.x = x;
                q.y = y;
                if (!free(i, q, i))
                    continue;
                if (const float c = cost(i, q); c < best) {
                    best  = c;
                    to    = q;
                    found = true;
                }
            }
        if (found) {
            b_[i]    = to;
            ways_[i] = wayOf(to);
        }
        return found;
    }
    bool swap(std::size_t i)
    {
        const float mine = cost(i, b_[i]);
        for (std::size_t k = n_; k < b_.size(); ++k) {
            if (k == i || b_[k].owner == b_[i].owner)
                continue;
            Box p = b_[i], q = b_[k];
            std::swap(p.x, q.x);
            std::swap(p.y, q.y);
            // Both in their new places, and not on each other.
            if (!free(i, p, k) || !free(k, q, i) ||
                (std::fabs(p.x - q.x) < p.hw + q.hw + room_.gap && std::fabs(p.y - q.y) < p.hh + q.hh + room_.gap))
                continue;
            if (cost(i, p) + cost(k, q) > mine + cost(k, b_[k]) - kGain)
                continue;
            b_[i]    = p;
            b_[k]    = q;
            ways_[i] = wayOf(p);
            ways_[k] = wayOf(q);
            return true;
        }
        return false;
    }

    std::vector<Box>& b_;
    std::size_t       n_;
    const Room&       room_;
    std::vector<Way>  ways_;
};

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
    room.top    = (task.streamH() + 10 * task.ui) / K + (kCircle + 10) * view;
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
            Tidy(b, n, room).run();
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

// ---------------------------------------------------------------- clockwork

// A step of a wheel: it jumps, goes a little too far and stops hard.
float snap(float seconds, float takes = .11f) { return over(seconds / takes, 2.2f); }

// How many steps have been made at `t`, one every `every` seconds. It starts over
// after `wrap` of them, which has to be whole turns of what it moves.
float steps(double t, double every, double wrap = 3600, float takes = .11f)
{
    const double x = t / every, n = std::floor(x);
    return static_cast<float>(n - wrap * std::floor(n / wrap)) +
           snap(static_cast<float>((x - n) * every), takes);
}

// The rings of a dial from the outside in, which come and go one after the other.
enum { kContext, kHourRing, kBandRing, kCoreRing, kRings };
constexpr std::array<float, kRings> kLockAt{.70f, 1.00f, 1.30f, 1.60f};   // seconds
constexpr std::array<float, kRings> kFreeAt{.50f, .80f, 1.10f, 1.40f};

constexpr float kFolded = .35f;   // seconds until the panels of what goes are shut
constexpr float kArrive = 1.05f;  // seconds a subagent is on its way, there and back

struct Dial {
    const Session* s = nullptr;
    int            index = 0;
    V3             p;
    float          r     = 0;
    float          there = 0;   // its presence
    // How much it is in each state. They add up to 1, also while one turns into
    // the other.
    float work = 0, need = 0, wait = 0, idle = 0;
    float turned = 1;   // how far that change is
    float bright = 1;
    float share  = 1;   // of light for each of its calls

    // Where it stands in its own story. Ages in seconds, below 0 for what has not
    // happened.
    float since = 1e6f;   // the last change of state
    float born = -1, gone = -1, needs = -1, wake = -1, compact = -1, rest = -1;
    float bornRoom = 1, goneRoom = 1, needsRoom = 1, wakeRoom = 1, compactRoom = 1, restRoom = 1;
    bool  freed = false;   // it woke from waiting for the user

    float card = 1;    // its panels and leaders
    float name = 1;    // its words
    float glass = 1;   // the disc behind them
    float fold = 0;    // the rings slid into each other
    float gimbal = 1;  // how far the movement has swung out
    std::array<float, kRings> have{1, 1, 1, 1};
    std::array<float, kRings> lit{};      // light that runs through the rings

    float jerk = 0;    // of the ring of the hour, in radians
    float hub  = 0;    // of the circle with the name, a share of its size
    float hand = 0;    // the hand strikes
    float gold = 0;
    float beat = 0;    // of red
    float spin = 0;    // whole turns that the movement makes on top
    float aim = 0, align = 0;   // a message leaves this way
    float flash = 0;   // light into the haze
};

V3 rim(const Dial& d, V3 to) { return d.p + norm(to - d.p) * (d.r * kKnob); }

float roomOr(const Beat* b) { return b ? b->room : 1.f; }

Dial dialOf(const Frame& f, int index, const Place& p, const std::vector<Beat>& all)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(index)];
    Dial           d;
    d.s      = &s;
    d.index  = index;
    d.p      = {p.x, p.y, 0};
    d.r      = p.v[0];
    d.share  = crowdLight(s.calls.size());
    d.since  = static_cast<float>(std::min<std::int64_t>(sinceSeen(f.scene, s.stateMs, f.now), 1'000'000'000)) / 1000;
    d.turned = ease(d.since / .9f);

    const auto add = [&](State q, float w) {
        (q == State::Working    ? d.work
         : q == State::NeedsYou ? d.need
         : q == State::Awaiting ? d.wait
                                : d.idle) += w;
    };
    add(s.before, 1 - d.turned);
    add(s.state, d.turned);

    const auto turn = [&](EventKind k) { return newest(all, k, index); };
    if (s.state == State::NeedsYou) {
        const Beat* b = turn(EventKind::SessionWaits);
        d.needs       = b ? b->age : d.since < 2 ? 0 : 1e6f;
        d.needsRoom   = roomOr(b);
        if (d.needs >= .9f) {
            const float a = d.needs - .9f;
            // Two strokes, then a slow pulse.
            d.beat = (hit(a, .03f, 3.4f) + .85f * hit(a - .62f, .03f, 3.4f)) * d.needsRoom;
            if (a > 1.9f)
                d.beat += .32f * hit(static_cast<float>(std::fmod(d.needs > 1e5f ? f.t : a - 1.9, 2.5)), .12f, 1.8f);
        }
    } else if (s.state == State::Working && d.since < 6) {
        const Beat* b = turn(EventKind::SessionWakes);
        d.wake        = b ? b->age : -1;
        d.wakeRoom    = roomOr(b);
        d.freed       = s.before == State::NeedsYou;
    } else if (s.state != State::Working && d.since < 6) {
        const Beat* b = turn(EventKind::SessionRests);
        d.rest        = b ? b->age : -1;
        d.restRoom    = roomOr(b);
    }

    if (const Beat* b = turn(EventKind::SessionAppears); b && b->age < 5) {
        const float a = d.born = b->age;
        d.bornRoom    = b->room;
        for (std::size_t k = 0; k < kRings; ++k) {
            d.have[k] = a >= kLockAt[k] ? 1.f : 0.f;
            d.lit[k] += (.8f * hit(a - kLockAt[k], .02f, 7) +
                         // The last strike runs back out through all of them.
                         1.3f * hit(a - 1.6f - .06f * static_cast<float>(kRings - 1 - k), .03f, 3.2f)) * b->room;
        }
        d.card   = sat((a - 2.0f) / .4f);
        d.name   = sat((a - 1.62f) / .3f);
        d.glass  = ease((a - .6f) / 1.f);
        d.gimbal = over((a - 1.6f) / .9f, 1.2f);
        d.flash += hit(a - 1.6f, .04f, 2.6f) * b->room;
        d.hub += .10f * ringing(a - 1.6f, 6, 4) * b->room;
    }
    if (s.life.goneMs && f.now >= s.life.goneMs) {
        const Beat* b = turn(EventKind::SessionEnds);
        const float a = d.gone = b ? b->age : std::max(0.f, static_cast<float>(f.now - s.life.goneMs) / 1000);
        d.goneRoom    = roomOr(b);
        for (std::size_t k = 0; k < kRings; ++k) {
            d.have[k] = a < kFreeAt[k] ? 1.f : 0.f;
            // Each one flares once more in the moment it comes loose.
            d.lit[k] += .7f * hit(a - kFreeAt[k] + .10f, .08f, 5) * d.goneRoom;
        }
        d.card   = 1 - sat(a / kFolded);
        d.name   = 1 - sat((a - .05f) / .35f);
        d.glass  = 1 - ease((a - .3f) / 1.3f);
        d.gimbal = 1 + .10f * ringing(a, 2.3f, .6f);
        d.flash += .8f * hit(a - 1.4f, .03f, 5) * d.goneRoom;
        // It loses its rhythm.
        d.jerk += .10f * std::sin(a * 17) * sat(a * 3) * (a < 1.1f ? 1.f : 0.f);
    }
    if (const Beat* b = turn(EventKind::SessionCompacts); b && b->age < 6) {
        const float a = d.compact = b->age;
        d.compactRoom = b->room;
        d.fold        = a < 1.55f ? in3(a / .75f) : 1 - over((a - 1.55f) / .55f, 2.4f);
        for (float& l : d.lit)
            l += (.55f * hit(a - .75f, .03f, 3) + .5f * hit(a - 1.55f, .03f, 4)) * b->room;
        d.jerk += .010f * std::sin(a * 71) * sat(d.fold) * (a < 1.55f ? 1.f : 0.f);
        d.flash += .5f * hit(a - .75f, .03f, 5) * b->room;
    }
    if (d.wake >= 0) {
        d.spin -= 2 * (1 - out3(d.wake / 1.5f));
        for (std::size_t k = 0; k < kRings; ++k)
            d.lit[k] += .6f * hit(d.wake - .05f * static_cast<float>(k), .03f, 4) * d.wakeRoom;
        d.flash += .4f * hit(d.wake, .03f, 5) * d.wakeRoom;
    }

    d.there = std::max({d.have[0], d.have[1], d.have[2], d.have[3]});
    d.bright = (.5f + .5f * d.work) * (1 - .22f * d.idle * breathe(f.t, 7, static_cast<float>(index) * 1.9f));
    return d;
}

struct Rail {
    V3 top, bottom;
};

// The leader from a dial to one of its panels.
struct Leader {
    V3 from, to;
    V3 at(float t) const { return mix(from, to, t); }
};

// The way of a message: it leaves the rim along it, like something slung off, and is
// caught by the rim of the other one from the side it comes along.
Curve pathOf(const Dial& a, const Dial& b, Key key)
{
    const V3    d    = norm(b.p - a.p);
    const float side = hashOf(key) & 1 ? -1.f : 1.f;
    const V3    n{-d.y * side, d.x * side, 0};
    const V3    from = norm(n + d * .35f), to = norm(n * -1.f - d * .35f);
    const V3    p = a.p + from * (a.r * kKnob), q = b.p + to * (b.r * kKnob);
    const V3    out = norm(d - n * .10f), in = norm(d - n * .10f);
    const float reach = len(q - p) * .42f;
    return {p, p + out * reach, q - in * reach, q};
}

// The words for a state it had until just now, without a time: that one has
// started anew.
Text formerly(State q)
{
    Session s;
    s.state = q;
    return stateLine(s, 0, false);
}

using Newest = std::vector<const Call*>;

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

struct Material {
    Col   frame;
    float bright = 1;
};

Col inkOf(Tone t)
{
    return t == Tone::Command ? kIce : t == Tone::Quiet ? kSteel * .85f : kIce * .45f;
}

// ------------------------------------------------------------------ drawing

// Everything one frame needs again and again.
class Picture {
public:
    explicit Picture(Frame& f) : f_(f), g_(f.g), s_(f.scene), v_(f.W / kWide) {}
    void draw();

private:
    // A panel, and when it came and went.
    struct Board {
        Drawable d;
        float    born = 1e6f, gone = -1;
        float    room = 1;
        float    kick = 0;
        V3       drift;
    };

    void camera();
    void moods();
    void calls();
    void messages();
    void room();
    void air();
    void motes();

    void movement(const Dial& d);
    void dial(const Dial& d, const Newest& calls);
    void hour(const Dial& d);
    void callWords(const Dial& d, const Newest& calls);
    void restingWords(const Dial& d);
    void core(const Dial& d);
    void red(const Dial& d);

    void appears(const Dial& d);
    void ends(const Dial& d);
    void compacts(const Dial& d);
    void wakes(const Dial& d);
    void rests(const Dial& d);
    void strikes(const Beat& b);
    void flight(const Flight& q);

    void leader(const Board& b);
    void knob(const Board& b);
    void body(const Board& b);
    void board(const Board& b);
    void terminal(const Board& b, const Material& m);

    Material materialOf(const Board& b) const;
    Rail     railOf(const Board& b) const;
    Leader   leaderOf(const Board& b) const;
    float    turnOf(const Dial& d, double every, double phase) const;
    void     bow(V3 c, V3 ux, V3 uy, float r, float a0, float a1, float w, Col col, float k0, float k1);
    void     bow(const Dial& d, float r, float a0, float a1, float w, Col col, float k0, float k1)
    {
        bow(d.p, kX, kY, d.r * r, a0, a1, w, col, k0, k1);
    }
    void sparks(V3 at, V3 velocity, float outward, int count, float age, float life, Col hot, Key seed);
    void shed(const Dial& d, float r, float outwards, float along, int count, float age, float life, Col hot, Key seed,
              float from = 0, float to = kTau);
    void shard(const Dial& d, float r, int j, float far, Key seed, float w, Col c);
    void spark(V3 p, float r, Col c)
    {
        g_.glow(p, r * 4.5f, c * .30f, 2.7f);
        g_.glow(p, r, c * 1.7f, 1.6f);
    }
    float ringOf(const Dial& d, std::size_t k) const;

    Dial&       dialAt(int i) { return dials_[static_cast<std::size_t>(i)]; }
    const Dial& dialAt(int i) const { return dials_[static_cast<std::size_t>(i)]; }
    float       age(std::int64_t ms) const
    {
        return static_cast<float>(std::min<std::int64_t>(sinceSeen(s_, ms, f_.now), 1'000'000'000)) / 1000;
    }

    Frame&       f_;
    Canvas&      g_;
    const Scene& s_;
    float        v_;   // units for a pixel of a picture 2940 wide
    float        landing_ = 0;
    std::vector<Beat>  beats_;
    std::vector<Dial>  dials_;
    std::vector<Board> boards_;
};

// Part of a circle that gets brighter from one end to the other.
void Picture::bow(V3 c, V3 ux, V3 uy, float r, float a0, float a1, float w, Col col, float k0, float k1)
{
    const int  n  = std::clamp(static_cast<int>(std::ceil(std::fabs(a1 - a0) / .13f)), 1, 48);
    const auto at = [&](float a) { return c + ux * (r * std::sin(a)) - uy * (r * std::cos(a)); };
    V3         p  = at(a0);
    for (int i = 1; i <= n; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(n), b = u - 1 / static_cast<float>(n);
        const V3    q = at(a0 + (a1 - a0) * u);
        g_.line(p, q, w, w, col, k0 + (k1 - k0) * b, k0 + (k1 - k0) * u);
        p = q;
    }
}

void Picture::sparks(V3 at, V3 velocity, float outward, int count, float age, float life, Col hot, Key seed)
{
    Emitter e;
    e.at       = at;
    e.ball     = 4;
    e.velocity = velocity;
    e.outward  = outward;
    e.drag     = 3;
    e.gravity  = {0, 240, 0};
    e.count    = count;
    e.life     = life;
    e.vary     = .6f;
    e.age      = age;
    e.size     = 2.1f;
    e.sizeEnd  = .7f;
    e.stretch  = .055f;
    e.color    = hot;
    e.colorEnd = hot * .3f;
    e.seed     = seed;
    g_.emit(e);
}

// Throws `count` grains off a ring of radius `r`, or off a part of it: outwards and
// along it, in units per second. In short pieces that together follow the circle.
void Picture::shed(const Dial& d, float r, float outwards, float along, int count, float age, float life, Col hot,
                   Key seed, float from, float to)
{
    if (age < 0 || age > life)
        return;
    const int   n    = std::max(1, static_cast<int>(std::ceil(std::fabs(to - from) / .3f)));
    const float half = (to - from) / static_cast<float>(n) / 2;
    for (int k = 0; k < n; ++k) {
        const float at = from + half * static_cast<float>(2 * k + 1);
        Emitter     e;
        e.at       = d.p + clockwise(at) * (r * (.5f + .5f * std::cos(half)));
        e.spreadX  = onward(at) * (r * std::sin(half));
        e.spreadY  = clockwise(at) * std::min(r * .03f, 5.f);
        e.velocity = clockwise(at) * outwards + onward(at) * along;
        e.outward  = .35f * std::hypot(outwards, along);
        e.drag     = 2.6f;
        e.gravity  = {0, 90, 0};
        e.wander   = 18;
        e.count    = std::max(1, count / n);
        e.life     = life;
        e.vary     = .7f;
        e.age      = age;
        e.size     = 2.1f;
        e.sizeEnd  = .8f;
        e.stretch  = .045f;
        e.twinkle  = .3f;
        e.color    = hot;
        e.colorEnd = hot * .3f;
        e.seed     = seed * 31 + static_cast<Key>(k);
        g_.emit(e);
    }
}

// Where ring `k` is now, as a share of the radius.
float Picture::ringOf(const Dial& d, std::size_t k) const
{
    const float home = k == kContext ? .985f + 6 / d.r : k == kHourRing ? kHour : kHour - kBand;
    const float with = k == kContext ? kPress + .055f : k == kHourRing ? kPress + .030f : kPress - .050f;
    return home + (with - home) * d.fold;
}

// A third of a ring that has come loose. `far` is 0 in its place, and further away it
// has turned around its own axis and drifted out and forward or back.
void Picture::shard(const Dial& d, float r, int j, float far, Key seed, float w, Col c)
{
    const auto  k   = static_cast<Key>(j);
    const float mid = static_cast<float>(j) * kTau / 3 + h01(seed + 1) * kTau + far * (h01(seed + k * 5) - .3f);
    const float tilt = far * (1.5f + 1.3f * h01(seed + k * 3 + 2)) * (h01(seed + k * 7) < .5f ? -1.f : 1.f);
    const V3    way = clockwise(mid), side = onward(mid);
    const V3    across = side * std::cos(tilt) + V3{0, 0, std::sin(tilt)};
    const V3    c0  = d.p + way * (far * (150 + .75f * d.r)) + V3{0, 0, far * (520 * h01(seed + k * 11) - 240)};
    constexpr int kParts = 11;
    V3            last;
    for (int i = 0; i <= kParts; ++i) {
        const float b = (static_cast<float>(i) / kParts - .5f) * kTau / 3;
        const V3    q = c0 + (way * std::cos(b) + across * std::sin(b)) * r;
        if (i)
            g_.line(last, q, w, w, c);
        last = q;
    }
}

// -------------------------------------------------------- the state of things

void Picture::camera()
{
    Style&      st   = f_.style;
    const float view = f_.layout.W / kWide;
    const auto  a    = static_cast<float>(std::fmod(f_.t / 25.0, 1.0)) * kTau;
    st            = {};
    st.dist       = kDist * view;
    st.camX       = kCircle * view * std::sin(a);
    st.camY       = kCircle * view * std::cos(a);
    st.fogLen     = 2200 * view;
    st.blur       = .0009f / view;
    st.dof        = .0055f;
    st.dofMost    = 26 * view;
    st.bloom      = .24f;
    st.aberration = .0015f;
    st.vignette   = .8f;
    st.shafts     = .16f;
    st.shaftLength = .5f;
}

void Picture::moods()
{
    beats_ = beats(s_, f_.now);
    dials_.resize(s_.sessions.size());
    for (std::size_t i = 0; i < dials_.size(); ++i)
        if (const Place* p = f_.layout.session(s_.sessions[i].key))
            dials_[i] = dialOf(f_, static_cast<int>(i), *p, beats_);

    for (Drawable& d : drawables(f_)) {
        const Dial& c = dialAt(d.session);
        if (!c.s)
            continue;
        Board       b;
        const auto  i    = static_cast<std::size_t>(d.index);
        const bool  agent = d.kind == PanelKind::Agent;
        const Life& life = agent                         ? s_.agents[i].life
                           : d.kind == PanelKind::Work     ? s_.work[i].life
                           : d.kind == PanelKind::Tasks    ? s_.tasks[i].life
                                                           : c.s->life;
        b.gone = life.goneMs && f_.now >= life.goneMs ? static_cast<float>(f_.now - life.goneMs) / 1000 : -1;
        b.born = age(life.bornMs);
        if (agent) {
            const Beat* came = newest(beats_, EventKind::AgentBorn, d.session, d.place->key);
            const Beat* left = newest(beats_, EventKind::AgentFinishes, d.session, d.place->key);
            b.born           = came ? came->age : 1e6f;
            b.room           = roomOr(left ? left : came);
            d.presence       = sat((b.born - kArrive) / .35f);
        } else if (d.kind == PanelKind::Terminal) {
            d.presence = 1;
        } else {
            d.presence = sat((b.born - .06f) / .30f);
        }
        if (b.gone >= 0 && d.kind != PanelKind::Terminal)
            d.presence *= 1 - sat(b.gone / kFolded);
        d.presence *= c.card;
        b.d          = d;
        const auto k = static_cast<double>(h01(d.place->key + 3) * kTau);
        b.drift      = V3{static_cast<float>(std::sin(f_.t * .43 + k)), static_cast<float>(std::sin(f_.t * .61 + k * 2)), 0} * .7f;
        boards_.push_back(b);
    }
}

// What calls and results do to a dial.
void Picture::calls()
{
    for (const Beat& b : beats_) {
        Dial& d = dialAt(b.session);
        if (!d.s)
            continue;
        const float loud = b.room * b.flash;
        if (b.kind == EventKind::CallStarts) {
            const float mine = b.agent < 0 ? 1.f : .5f;
            d.hand += hit(b.age, .025f, 9) * mine * b.room;
            d.gold += hit(b.age, .03f, 5) * mine * loud;
            if (b.flash == 1)
                d.jerk += .050f * ringing(b.age, 4.5f, 4.2f) * mine * b.room;
            for (Board& q : boards_)
                if (q.d.kind == PanelKind::Agent && q.d.index == b.agent)
                    q.kick = std::max(q.kick, hit(b.age, .03f, 6) * b.room);
        } else if (b.kind == EventKind::ResultArrives) {
            d.lit[kCoreRing] += .35f * hit(b.age - .42f, .04f, 6) * loud;
        } else if (b.kind == EventKind::AgentFinishes) {
            // It is back in the hub, which rings.
            const float a = b.age - kArrive;
            d.hub += .11f * ringing(a, 5, 3.2f) * b.room;
            for (std::size_t k = 0; k < kRings; ++k)
                d.lit[k] += 1.0f * hit(a - .07f * static_cast<float>(kRings - 1 - k), .03f, 5) * b.room;
        } else if (b.kind == EventKind::AgentBorn) {
            d.hub -= .07f * ringing(b.age, 5, 5) * b.room;
            d.lit[kCoreRing] += .8f * hit(b.age, .03f, 6) * b.room;
        }
    }
}

void Picture::messages()
{
    std::int64_t jolted = 0;
    for (const Flight& q : flightsOf(f_)) {
        const Message& m = s_.messages[static_cast<std::size_t>(q.index)];
        // The picture jolts for a landing, and not again for ten seconds.
        const bool jolts = m.seenMs != 0 && !m.past && (jolted == 0 || m.seenMs - jolted >= 10'000);
        if (jolts)
            jolted = m.seenMs;
        Dial &from = dialAt(q.from), &to = dialAt(q.to);
        if (!q.flies || !from.s || !to.s)
            continue;
        const FlightTime t    = flightTime(q.age);
        const float      room = roomOf(beats_, m.key);
        const Curve      c    = pathOf(from, to, m.key);

        // The sender winds up against the way it will let go, and spins on after that.
        const float held = t.launch < 0 ? ease(t.charge) : 1 - sat(t.launch / .35f);
        if (held > from.align) {
            from.align = held;
            from.aim   = angleOf(c.a - from.p);
        }
        from.spin += t.launch < 0 ? -.45f * t.charge * t.charge : -.45f + 1.45f * out3(t.launch / 1.4f);
        from.lit[kContext] += (.35f * t.charge * t.charge * (t.launch < 0 ? 1.f : 0.f) + .5f * hit(t.launch, .02f, 5)) * room;
        from.jerk -= .05f * ringing(t.launch, 3.5f, 4) * room;
        if (t.landed < 0)
            continue;
        to.spin += 2 * out3(t.landed / 2.2f);
        to.jerk += .11f * ringing(t.landed, 2.8f, 2.0f) * room;
        to.hub += .05f * ringing(t.landed - .1f, 5, 4) * room;
        for (std::size_t k = 0; k < kRings; ++k)
            to.lit[k] += .75f * hit(t.landed - .055f * static_cast<float>(k), .03f, 3.6f) * room;
        to.flash += .8f * hit(t.landed, .03f, 4) * room;
        if (!jolts)
            continue;
        landing_ = std::max(landing_, hit(t.landed, .02f, 9) * room);
        const float view = f_.layout.W / kWide;
        f_.style.roll += .0014f * ringing(t.landed, 5, 6) * room;
        if (t.landed < .085f)
            f_.style.aberration += .006f * room;
        f_.style.camZ += 5 * view * ringing(t.landed, 4, 6) * room;
    }
}

// The background and its lights.
void Picture::room()
{
    const float K    = f_.layout.scale;
    float*      user = f_.style.user;
    const auto  put  = [&](std::size_t row, float a, float b, float c, float d) {
        float* u = user + 4 * row;
        u[0] = a, u[1] = b, u[2] = c, u[3] = d;
    };

    float       there = 0, lit = 0;
    std::size_t n     = 0;
    for (const Dial& d : dials_)
        if (d.s)
            lit += d.glass * (.4f + .6f * d.work);
    // Many dials share the haze, or it would turn to milk.
    const float dim = std::min(1.f, std::pow(2.f / std::max(lit, .1f), .6f));
    // One turn of the shafts in 105 s. They are the same again after ten turns.
    const auto turn = static_cast<float>(std::fmod(f_.t / 105, 10.0)) * kTau;
    for (const Dial& d : dials_) {
        if (!d.s)
            continue;
        const float on  = d.glass;
        there           = std::min(1.f, there + on);
        const Col   c   = mix(kIce, kRed, d.need);
        const float red = d.need * (.4f + .9f * d.beat);
        const AtLevel level(g_, f_.level(d.index));
        g_.light(d.p * K, d.r * 1.8f * K,
                 c * (((.007f + .014f * d.work) * dim + .020f * d.flash + .012f * red) * on) +
                     kGold * (.010f * std::min(d.gold, 1.f)));
        if (n == kMostDials)
            continue;
        const float open = ((.014f + .032f * d.work) * dim + .05f * d.flash + .035f * red) * on * (1 - .5f * sat(d.fold));
        put(kDialAt + 2 * n, d.p.x * K, d.p.y * K, d.r * K, open * f_.inBackground(f_.level(d.index)));
        put(kDialAt + 2 * n + 1, c.r, c.g, c.b, d.index % 2 ? -turn : turn);
        ++n;
    }
    put(0, static_cast<float>(n), f_.layout.W / kWide, landing_, 1 - there);
    // One cog at a time, like something heavy. Whole turns of the wheel and its arms.
    const auto wheel = [&](double every, double cogs) {
        return steps(f_.t, every, cogs, .5f) * kTau / static_cast<float>(cogs);
    };
    put(1, wheel(1.9, 34), -wheel(2.7, 42), wheel(1.3, 22), 0);

    // The haze is lit by the sessions. As they leave, a cold light of its own
    // takes over, without the warm part: with nobody there nothing may look red.
    const float empty = 1 - there;
    f_.style.haze0 = mix(Col{.0042f, .0056f, .0082f}, Col{.0096f, .0132f, .0190f}, empty);
    f_.style.haze1 = mix(Col{.0050f, .0036f, .0040f}, Col{.0046f, .0070f, .0108f}, empty);
}

// Ice dust behind the dials, in the light that they throw.
void Picture::air()
{
    Emitter e;
    e.at       = V3{0, 0, 620} * v_;
    e.spreadX  = kX * (1950 * v_);
    e.spreadY  = kY * (1250 * v_);
    e.depth    = 520 * v_;
    e.count    = 2600;
    e.life     = 24;
    e.velocity = V3{-46, 15, -12} * v_;
    e.wander   = 40 * v_;
    e.size = e.sizeEnd = 2.0f * v_;
    e.color = e.colorEnd = Col{.80f, .90f, 1.f} * 5.f;
    e.lit     = true;
    e.twinkle = .6f;
    e.seed    = 11;
    g_.emit(e);
}

// Dust between the eye and the dials: a few large ones out of focus, more small ones.
void Picture::motes()
{
    const auto mote = [&](int count, float z, float depth, float size, float bright, V3 way, float life, Key seed) {
        const float k = (kDist + z) / kDist;
        Emitter     e;
        e.at       = {0, 0, z * v_};
        e.spreadX  = kX * (1700 * k * v_);
        e.spreadY  = kY * (1100 * k * v_);
        e.depth    = depth * v_;
        e.count    = count;
        e.life     = life;
        e.velocity = way * v_;
        e.wander   = 44 * v_;
        e.size = e.sizeEnd = size * v_;
        e.color = e.colorEnd = Col{.34f, .46f, .64f} * bright;
        e.twinkle = .7f;
        e.seed    = seed;
        g_.emit(e);
    };
    mote(12, -1350, 250, 22, .035f, {-76, 20, 0}, 19, 41);
    mote(60, -900, 260, 6, .16f, {-100, 30, 0}, 14, 42);
    mote(300, -420, 300, 1.9f, .75f, {-84, 26, 0}, 11, 43);
}

// ------------------------------------------------------------- the movement

// How many steps a wheel of this dial has made. It only runs while the session works.
float Picture::turnOf(const Dial& d, double every, double phase) const
{
    if (d.work >= 1 || d.s->state == State::Working)
        return steps(f_.t + phase, every);
    if (d.since > 1e5f)
        return std::floor(h01(d.s->key + 4) * 60);
    // It finishes the step it was in, and after its work runs down in three more.
    const double x = (f_.t - static_cast<double>(d.since) + phase) / every, n = std::floor(x);
    float        t = static_cast<float>(n - 3600 * std::floor(n / 3600)) + 1;
    if (d.s->state != State::NeedsYou)
        t += .8f * snap(d.since - .35f) + .5f * snap(d.since - .95f) + .25f * snap(d.since - 1.9f);
    return t;
}

// What is behind the glass: two wheels that show beside it and two tilted rings
// around it. A message aligns the rings, a compaction folds them flat.
void Picture::movement(const Dial& d)
{
    const float on = (d.born >= 0 ? sat((d.born - 1.6f) / .25f) : 1.f) * (d.gone >= 0 ? 1 - sat((d.gone - .3f) / .5f) : 1.f);
    if (on <= .003f)
        return;
    const Session& s    = *d.s;
    const float    base = (.30f + .70f * d.work) * d.bright * on;
    const Col      c    = mix(kSteel, kIce, .25f);

    for (int k = 0; k < 2; ++k) {
        const float a    = h01(s.key + 21) * kTau + (k ? 2.5f : 0);
        const float R    = d.r * (k ? .34f : .46f);
        const float cogs = k ? 20.f : 28.f;
        const V3    p    = d.p + clockwise(a) * (d.r * (k ? .98f : .92f) * d.gimbal) + V3{0, 0, 230.f + 90 * static_cast<float>(k)};
        const float turn = (k ? -1.4f : 1.f) * (turnOf(d, 1.15, h01(s.key) * 3) + d.spin * cogs + d.jerk * 8) * kTau / cogs;
        const Col   q    = c * (.42f * base + .5f * d.lit[kContext]);
        g_.arc(p, kX, kY, R, R * .045f, 0, kTau, q);
        g_.arc(p, clockwise(turn + kPi / 2), onward(turn + kPi / 2), R * 1.085f, R * .042f, 0, kTau, q, cogs, .5f);
        g_.arc(p, kX, kY, R * .28f, R * .03f, 0, kTau, q);
        for (int j = 0; j < 5; ++j) {
            const V3 u = clockwise(turn + static_cast<float>(j) * kTau / 5);
            g_.line(p + u * (R * .28f), p + u * (R * .96f), R * .07f, R * .05f, q);
        }
    }

    // The tilted rings. Straight on they would lie on the rim, so a fold or a birth
    // brings them there.
    const float open = std::max(0.f, d.gimbal) * (1 - sat(d.fold));
    for (int k = 0; k < 2; ++k) {
        const float way  = k ? -1.f : 1.f;
        const float slow = static_cast<float>(std::fmod(f_.t * (k ? .031 : .043), 1.0)) * kTau;
        const float free = h01(s.key + 31 + static_cast<Key>(k)) * kTau + way * slow;
        float       lead = std::remainder(d.aim + kPi / 2 - free, kPi);
        const float axis = free + lead * d.align;
        const float tilt = (k ? 1.02f : 1.22f) * open + .05f * d.jerk * 10;
        const float r    = d.r * (1.05f + (k ? .30f : .16f) * open - .22f * sat(d.fold));
        const V3    ux{std::cos(axis), std::sin(axis), 0};
        const V3    uy{-std::sin(axis) * std::cos(tilt), std::cos(axis) * std::cos(tilt), std::sin(tilt)};
        const float turn = way * (turnOf(d, k ? 1.7 : 1.15, h01(s.key + 5) * 3) * kTau / 40 + d.spin * kTau);
        const float light = .55f * base + .9f * d.lit[kContext] + .4f * d.align;
        const Col   ink   = mix(c, kRed * .8f, d.need * (k ? 0.f : 1.f)) * light;
        g_.arc(d.p, ux, uy, r, 1.0f, 0, kTau, ink);
        g_.arc(d.p, ux, uy, r * .965f, .6f, 0, kTau, ink * .6f);
        for (const float a : {0.f, kPi})
            bow(d.p, ux, uy, r * .983f, turn + a, turn + a + .85f, 5.5f, ink * 1.4f, .5f, 1);
    }
}

// ------------------------------------------------------------------- a dial

// Its last hour around the clock, now at the top. A tick is one call.
void Picture::hour(const Dial& d)
{
    const float hr   = d.r * ringOf(d, kHourRing), br = d.bright;
    const float deep = hr - d.r * ringOf(d, kBandRing);
    const float rise = d.fold > 0 ? sat(d.fold) : 0;
    if (d.have[kHourRing] > 0)
        g_.arc(d.p, kX, kY, hr, .7f + .6f * std::min(d.lit[kHourRing], 1.f), 0, kTau, kIce * (.35f * br + .9f * d.lit[kHourRing]));
    if (d.have[kBandRing] > 0)
        g_.arc(d.p, kX, kY, hr - deep, .5f + .6f * std::min(d.lit[kBandRing], 1.f), 0, kTau, kIce * (.2f * br + .8f * d.lit[kBandRing]));
    if (d.have[kHourRing] > 0)
        for (int m = 1; m < 12; ++m) {
            const V3 u = clockwise(m * kTau / 12 + d.jerk);
            g_.line(d.p + u * (hr + 2), d.p + u * (hr + 7 + 5 * std::min(d.beat, 1.f)), 1.2f, 1.2f,
                    mix(kIce, kRed, d.need) * (.5f * br + .8f * d.beat));
        }

    // A new session is given its hour from now backwards, and one that ends loses it
    // from the oldest on.
    const float from = d.born >= 0 ? out3((d.born - 1.65f) / .7f) : 1;
    const float to   = d.gone >= 0 ? 1 - ease((d.gone - .15f) / 1.f) : 1;

    // Calls within the same few seconds fall on the same pixels. They share a
    // tick that is brighter, which also bounds how many there are.
    constexpr std::int64_t kSame = 4000, kHourMs = 3'600'000;
    const auto&            all   = d.s->calls;
    for (std::size_t i = 0; i < all.size();) {
        const std::int64_t h    = all[i];
        int                same = 0;
        while (i < all.size() && all[i] / kSame == h / kSame && all[i] <= f_.now) {
            ++same;
            ++i;
        }
        if (same == 0)
            break;   // still to come, and so are the ones after it
        const float back = (f_.now - h) / static_cast<float>(kHourMs);
        if (back >= 1 || back > from || back > to)
            continue;
        const float seen  = age(h);
        const float grown = out3(seen / .09f);
        const float fresh = std::exp(-seen / .9f);
        const float light = ((.25f + 1.1f * std::pow(1 - back, 5.f)) *
                                 std::min(1 + .25f * (same - 1), 1.75f) * br * d.share *
                                 (1 + 1.5f * rise + .4f * std::min(d.lit[kHourRing], 1.f)) +
                             .8f * fresh) *
                            std::min(1.f, (1 - back) * 60);
        // Pressed together the ticks tremble against each other, so the band shows of
        // what it is made.
        const float loose = rise > 0 ? .006f * rise * std::sin(static_cast<float>(i) * 2.4f + static_cast<float>(f_.t) * 31) : 0;
        const V3    u     = clockwise(-back * kTau + d.jerk + loose);
        g_.line(d.p + u * (hr - 3 - (deep * .92f - 3) * grown), d.p + u * (hr - 3), 1.5f, 1.5f,
                mix(kIce, kGold, fresh) * light, .5f, 1);
    }

    // The hand at now. It strikes inwards.
    if (d.have[kHourRing] > 0) {
        const float push = 15 * std::min(d.hand, 1.3f) + 24 * std::min(d.beat, 1.2f);
        const Col   ink  = mix(mix(kIce, kGold, sat(d.gold)), kRed, d.need);
        const float in   = hr - deep - d.r * .03f;
        g_.line(d.p + kY * -(in - push), d.p + kY * -(hr + std::min(22.f, d.r * .16f) - push), 2.4f + 1.6f * sat(d.hand), 2.4f,
                ink * (1.6f + .5f * sat(d.hand)));
    }
}

// What it says while it does not work, around the top.
void Picture::restingWords(const Dial& d)
{
    const Session& s    = *d.s;
    const float    size = wordSize(d.r), r = d.r * kWords;
    const auto     say  = [&](const Text& t, State q, float light) {
        if (light <= .004f)
            return;
        const Col   c = q == State::NeedsYou ? kRed * 1.1f : kIce * .55f;
        const float w = std::min(g_.width(Font::Mono, size, t) / r, kTau * .97f);
        g_.ringText(Font::Mono, size, d.p, r, -w / 2, -w / 2 + kTau * .97f, c * light, t);
    };
    const float on = d.name * (1 - .8f * sat(d.fold));
    if (d.turned < .5f) {
        if (s.before != State::Working)
            say(formerly(s.before), s.before, on * (1 - 2 * d.turned));
    } else if (s.state != State::Working) {
        const bool asks = s.state == State::NeedsYou && !s.attention.empty();
        say(asks ? s.attention : stateLine(s, f_.now, false), s.state, on * (2 * d.turned - 1));
    }
}

// Its newest calls in their own words. A new one comes in from outside, starts
// at the top and pushes the others one ring inwards. The rings turn against each
// other, in steps.
void Picture::callWords(const Dial& d, const Newest& calls)
{
    if (d.work <= .01f || calls.empty() || d.name <= .01f)
        return;
    const float size  = wordSize(d.r), step = ringStep(d.r);
    const int   rings = ringsOf(d.r);
    const float slide = 1 - out3(age(calls[0]->atMs) / .30f);
    const float on    = d.work * d.bright * d.name * (1 - .75f * sat(d.fold));
    const float catchUp = d.wake >= 0 ? 1.5f * (1 - out3(d.wake / 1.4f)) : 0;

    for (int k = 0; k <= rings && k < static_cast<int>(calls.size()); ++k) {
        const Call& c  = *calls[static_cast<std::size_t>(k)];
        const float at = k - slide;
        // Whole on its rings, gone one ring outside and one further inside.
        const float in = std::clamp(at + 1, 0.f, 1.f) * std::clamp(rings - at, 0.f, 1.f);
        const float light = in * on * std::clamp((3'600'000 - (f_.now - c.atMs)) / 60'000.f, 0.f, 1.f);
        if (light <= .004f)
            continue;
        const float older = std::clamp(at, 0.f, 1.f);
        const float dir   = hashOf(static_cast<std::uint64_t>(c.atMs)) & 1 ? -1.f : 1.f;
        const float moved = steps(static_cast<double>(f_.now - c.atMs) / 1000, 1.25) - 1;
        const float a     = std::fmod(dir * (.0625f * moved - catchUp), kTau) + d.jerk * (k % 2 ? -.9f : .7f);
        const float r     = d.r * kWords - at * step;
        const float end = g_.ringText(Font::Mono, size, d.p, r, a, a + kTau * .96f,
                                      kGold * ((1.1f - .5f * older) * light), c.tool);
        g_.ringText(Font::Mono, size, d.p, r, end + size * 1.2f / r, a + kTau * .96f,
                    kIce * ((.75f - .40f * older) * light), c.text);
    }
}

// The circle in the middle with the name in it.
void Picture::core(const Dial& d)
{
    const Session& s    = *d.s;
    const float    rest = coreAtRest(d.r), awake = coreAwake(d.r);
    const float    ir   = (rest + (awake - rest) * d.work) * (1 + d.hub) * (1 - d.fold) + d.r * (kPress - .075f) * d.fold;
    const float    more = d.lit[kCoreRing];

    // Closed while it works or needs you, open while it rests.
    const float closed = d.work + d.need, open = d.wait + d.idle;
    if (d.have[kCoreRing] > 0) {
        if (closed > 0)
            g_.arc(d.p, kX, kY, ir, .8f + .8f * d.work + .7f * std::min(more, 1.f), 0, kTau, kIce * ((d.bright + .9f * more) * closed));
        if (open > 0) {
            const float a = .09f * static_cast<float>(std::fmod(f_.t, 69.8131701));
            g_.arc(d.p, clockwise(a + kPi / 2), onward(a + kPi / 2), ir, .8f, 0, kTau, kIce * ((d.bright + .9f * more) * open), 48, .5f);
        }
        if (d.need > 0)
            g_.arc(d.p, kX, kY, ir - 7, 1.6f + .8f * d.beat, 0, kTau, kRed * (d.need * (1 + .5f * d.beat)));
    }
    if (d.name <= .01f)
        return;

    // The name keeps its size and its lines while the circle changes, and no front
    // moves it.
    const float room  = std::min(rest, awake);
    const float size  = std::clamp(room * .22f, 14.5f, 30.f);
    const float wide  = room * 1.5f;
    const auto  lines = wrap(LetterWidths(g_, s.name), Font::Head, size, s.name, wide, room < 52 ? 2 : 3);
    const float high  = size * 1.06f;
    const float n     = static_cast<float>(lines.size());
    const Col   ink   = mix(kIce * (1.3f * std::max(d.bright, .52f)), kRed * 1.1f, d.need) * d.name;
    g_.still = true;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const float w = std::min(wide, g_.width(Font::Head, size, lines[i]));
        const float y = size * .35f + high * (i - (n - 1) / 2);
        g_.text(Font::Head, size, d.p + V3{-w / 2, y, 0}, kX, kY, ink, lines[i], wide + .5f);
    }
    const auto small = [&](const Text& t, float y, float light) {
        const float w = g_.width(Font::Mono, kSmall, t);
        g_.text(Font::Mono, kSmall, d.p + V3{-w / 2, y, 0}, kX, kY, kIce * light, t);
    };
    small(contextText(s), -high * n / 2 - 5, .6f * d.bright * d.name);
    if (d.work > .01f)
        small(formerly(State::Working), high * n / 2 + 14, .6f * d.bright * d.work * d.name);
    g_.still = false;
}

// Waiting for the user. The red closes from the top down both sides, then two
// strokes as of a tower clock go through the spokes, and a slow hand sweeps.
void Picture::red(const Dial& d)
{
    if (d.need <= 0 || d.gone > .5f)
        return;
    const float run = d.needs >= 0 ? out3((d.needs - .08f) / .75f) * kPi : 0;
    const float w   = 1.4f + 1.5f * std::min(d.beat, 1.f);
    const Col   ink = kRed * (1 + .6f * d.beat);
    if (run > 0) {
        for (const float r : {1.06f, 1.085f})
            g_.arc(d.p, kX, kY, d.r * r, w, run >= kPi - .01f ? 0 : -run, run >= kPi - .01f ? kTau : run, ink);
        if (run < kPi - .02f)
            for (const float side : {-1.f, 1.f})
                spark(d.p + clockwise(side * run) * (d.r * 1.072f), 6, kRed * (1.3f * d.needsRoom));
    }
    if (d.needs < .9f)
        return;
    const float a    = d.needs - .9f;
    const float in   = d.r * (kWords + .05f), out = d.r * 1.05f;
    // A stroke is light that runs down the spokes from the rim.
    if (d.beat > .02f && a < 2)
        for (int k = 0; k < 12; ++k) {
            const V3 u = clockwise(static_cast<float>(k) * kTau / 12);
            g_.line(d.p + u * in, d.p + u * out, 1.2f, 3.2f, kRed, .1f * d.beat, 1.1f * d.beat);
        }
    if (a < 1.5f)
        return;
    const float turn = static_cast<float>(std::fmod(d.needs > 1e5f ? f_.t / 7.5 : (a - 1.5) / 7.5, 1.0)) * kTau;
    const float on   = d.need * sat((a - 1.5f) / .5f);
    for (int k = 0; k < 16; ++k) {
        const V3    u = clockwise(turn - static_cast<float>(k) * .045f);
        const float l = 1 - static_cast<float>(k) / 16;
        g_.line(d.p + u * in, d.p + u * (d.r * .92f), 2 + .02f * d.r, 2 + .045f * d.r, kRed, .10f * l * l * on, .26f * l * l * on);
    }
}

void Picture::dial(const Dial& d, const Newest& calls)
{
    const Session& s = *d.s;
    const float    r = d.r;

    // A disc of dark glass: links and messages of others pass behind its words.
    // It ends at the ring of the hour, or it would show as a dark rim in the haze.
    constexpr float kHalf = kHour / 2;
    if (d.glass > .003f) {
        g_.arc(d.p, kX, kY, r * kHalf, r * kHalf, 0, kTau, Col{0, 0, 0, .96f * d.glass});
        g_.glow(d.p, r * 1.5f, mix(kIce, kRed, .5f * d.need) * ((.016f + .026f * d.work + .05f * std::min(d.flash, 1.f)) * d.glass), 2);
    }

    g_.busy = s.state == State::Working && d.gone < 0;
    hour(d);
    callWords(d, calls);
    restingWords(d);
    core(d);
    g_.busy = false;

    if (d.have[kContext] > 0) {
        const float at = r * ringOf(d, kContext);
        g_.arc(d.p, kX, kY, at, 1, 0, kTau, kIce * (.10f * d.bright + .8f * d.lit[kContext]));
        if (s.context >= 0) {
            const float warn = ease((s.context - .78f) / .04f);
            g_.arc(d.p, kX, kY, at, r * .018f + 1, 0, kTau * std::min(1.f, s.context),
                   mix(kIce, kGold, warn) * (.42f * d.bright + .25f * std::min(d.lit[kContext], 1.f)));
        }
    }
    red(d);
    if (d.wait > 0 && d.gone < 0) {
        // Its turn is over, its work is not: the outer ring is in pieces and turns.
        const float a = static_cast<float>(std::fmod(f_.t * .1, static_cast<double>(kTau)));
        g_.arc(d.p, V3{std::cos(a), std::sin(a), 0}, V3{-std::sin(a), std::cos(a), 0}, r * 1.075f,
               1.5f, 0, kTau, kIce * (.6f * d.wait), 24, .62f);
    }

    if (!s.life.goneMs)
        g_.claim(d.p, kX, kY, r * .98f, r * .98f);
}

// ------------------------------------------------------------- the big moments

// Pieces of rings come in out of the dark and lock from the outside in.
void Picture::appears(const Dial& d)
{
    const float a = d.born, room = d.bornRoom;
    const Key   key = d.s->key;
    if (a < 0)
        return;
    constexpr float kComes = .75f;
    for (std::size_t k = 0; k < kRings; ++k) {
        const float u = (a - kLockAt[k] + kComes) / kComes;
        const float r = k == kCoreRing ? coreAwake(d.r) : d.r * ringOf(d, k);
        if (u > 0 && u < 1)
            for (int j = 0; j < 3; ++j) {
                // Two earlier moments of the same piece show how fast it comes.
                for (int g = 0; g < 3; ++g) {
                    const float v = std::max(0.f, u - .055f * static_cast<float>(g));
                    shard(d, r, j, 1 - v * v, key + k * 40, k == kContext ? 7.f : 3.4f,
                          kIce * (sat(u * 3) * (.45f + .55f * u) * (g ? .20f / static_cast<float>(g) : .95f)));
                }
            }
        const float x = a - kLockAt[k];
        if (x < 0 || x > 1)
            continue;
        // It locks at its three joints.
        for (int j = 0; j < 3; ++j) {
            const float at = (static_cast<float>(j) + .5f) * kTau / 3 + h01(key + k * 40 + 1) * kTau;
            const V3    p  = d.p + clockwise(at) * r;
            sparks(p, clockwise(at) * 170.f, 210, static_cast<int>(26 * room), x, .7f, kIce * 1.3f, key + k * 9 + static_cast<Key>(j));
            if (x < .08f)
                g_.glow(p, 11, kIce * (1.6f * room * hit(x, .02f, 26)), 1.6f);
        }
    }
    const float x = a - 1.6f;
    if (x < 0)
        return;
    g_.shock({d.p, x, 13 * room, 1500, 140, 1.8f});
    // The hub starts the movement: light leaves it along the spokes.
    if (x < .7f) {
        const float in = coreAwake(d.r), head = in + (d.r * 1.5f - in) * out3(x / .45f), tail = in + (d.r * 1.5f - in) * out3((x - .12f) / .5f);
        for (int k = 0; k < 12; ++k) {
            const V3 u = clockwise(static_cast<float>(k) * kTau / 12);
            g_.line(d.p + u * tail, d.p + u * head, 1, 3, kIce, .1f, 1.1f * room * (1 - x / .7f));
        }
    }
    shed(d, d.r, 380, 300, static_cast<int>(420 * room), x, 1.6f, kIce * 1.2f, key + 70);
}

// The rings come loose one after the other and drift away as splinters.
void Picture::ends(const Dial& d)
{
    const float a = d.gone, room = d.goneRoom;
    const Key   key = d.s->key;
    if (a < 0)
        return;
    const float still = coreAtRest(d.r) + (coreAwake(d.r) - coreAtRest(d.r)) * d.work;
    for (std::size_t k = 0; k < kRings; ++k) {
        const float x = a - kFreeAt[k];
        if (x < 0)
            continue;
        const float r     = k == kCoreRing ? still : d.r * ringOf(d, k);
        const float light = std::exp(-x * 1.25f) * (1 - sat((a - 3.2f) / .7f));
        const float far   = .85f * (1 - std::exp(-x * 1.1f)) + .10f * x;
        const Col   ink   = mix(kIce, kSteel, sat(x / 1.5f)) * (1.1f * light);
        for (int j = 0; j < 3; ++j)
            shard(d, r, j, far, key + 300 + k * 40, k == kContext ? 6.f : 3.f, ink);
        // Splinters off the whole of it at once.
        shed(d, r, 95, k % 2 ? -70.f : 70.f, 170, x, 2.5f, kIce * .85f, key + 500 + k * 13);
    }
    // The hub goes last.
    if (const float x = a - 1.4f; x >= 0) {
        g_.shock({d.p, x, 11 * room, 1200, 120, 2.2f});
        if (x < .09f)
            g_.glow(d.p, 20, kIce * (1.6f * room * hit(x, .02f, 26)), 1.6f);
        shed(d, still, 420, 160, static_cast<int>(260 * room), x, 1.5f, kIce * 1.2f, key + 600);
        // Twelve cracks where its spokes were.
        for (int k = 0; k < 12 && x < .5f; ++k) {
            const V3    u    = clockwise(static_cast<float>(k) * kTau / 12 + .3f * (h01(key + static_cast<Key>(k)) - .5f));
            const float head = d.r * (.12f + (.7f + .5f * h01(key + 20 + static_cast<Key>(k))) * out3(x / .3f));
            g_.line(d.p + u * (head * sat(x / .5f)), d.p + u * head, .6f, 2, kIce, .1f, 1.1f * room * (1 - x / .5f));
        }
    } else if (a > .5f) {
        const float grow = ease((a - .5f) / .9f);
        g_.glow(d.p, 30 - 12 * grow, kIce * (.7f * grow * room), 2);
    }
}

// All rings press into one band of ticks, which strains and springs open again.
void Picture::compacts(const Dial& d)
{
    const float a = d.compact, room = d.compactRoom;
    if (a < 0 || a > 3.5f)
        return;
    const float held = sat(d.fold) * (a < 1.55f ? 1.f : 0.f);
    if (held > .02f)
        for (int k = 0; k < 4; ++k) {
            // Light creeps along inside of the band, in both directions.
            const float at = (k % 2 ? -1.f : 1.f) * a * (3.4f + static_cast<float>(k)) + static_cast<float>(k) * 1.7f;
            bow(d, kPress - .044f + .022f * static_cast<float>(k), at, at + (k % 2 ? -1.5f : 1.5f), 4, kIce, 0, 1.1f * held * room);
        }
    if (a >= .75f) {
        g_.shock({d.p, a - .75f, 7 * room, 800, 110, 3});
        shed(d, d.r * (kPress + .03f), 170, 40, static_cast<int>(160 * room), a - .75f, .7f, kIce, d.s->key + 700);
    }
    if (a >= 1.55f) {
        g_.shock({d.p, a - 1.55f, 9 * room, 1000, 130, 2.4f});
        shed(d, d.r * .96f, 170, 420, static_cast<int>(320 * room), a - 1.55f, 1.2f, kIce * 1.1f, d.s->key + 720);
    }
}

// The movement is let go: light runs once around the clock and all rings catch up. The
// red, if there was any, bursts into pieces.
void Picture::wakes(const Dial& d)
{
    const float a = d.wake, room = d.wakeRoom;
    if (a < 0 || a > 2.4f)
        return;
    const float u = out3(a / .85f), light = (1 - sat((a - .55f) / .5f)) * room;
    if (light > 0) {
        const float head = u * kTau, tail = std::max(0.f, head - 2.2f * (1 - .7f * u));
        bow(d, kHour, tail, head, 5, kIce, 0, 1.25f * light);
        bow(d, kHour - kBand, tail, head, 3, kIce, 0, .7f * light);
        spark(d.p + clockwise(head) * (d.r * kHour), 7, kIce * light);
    }
    g_.shock({d.p + kY * (-d.r * kHour), a, 8 * room, 1200, 100, 3});
    // Grains fly off along the way that the light comes by.
    for (int k = 0; k < 8; ++k) {
        const float at = static_cast<float>(k) * kTau / 8;
        shed(d, d.r * (kHour + .03f), 90, 330, static_cast<int>((44 - 4 * k) * room), a - .85f * (1 - std::cbrt(1 - (static_cast<float>(k) + .5f) / 8)), .8f,
             kIce * 1.2f, d.s->key + 800 + static_cast<Key>(k), at, at + kTau / 8);
    }
    if (!d.freed)
        return;
    for (int j = 0; j < 3; ++j)
        shard(d, d.r * 1.07f, j, .9f * out3(a / 1.6f), d.s->key + 810, 4, mix(kRed, kIce, sat(a / .8f)) * (1.2f * std::exp(-a * 2.2f)));
    shed(d, d.r * 1.07f, 300, 60, static_cast<int>(240 * room), a, 1.3f, kRed * 1.4f, d.s->key + 820);
}

// The movement runs down: a light falls back around the clock in three shorter and
// shorter steps, and goes out.
void Picture::rests(const Dial& d)
{
    const float a = d.rest;
    if (a < 0 || a > 3.2f)
        return;
    const float at    = -(2.0f * out3((a - .0f) / .28f) + 1.2f * out3((a - .35f) / .28f) + .7f * out3((a - .95f) / .28f) + .35f * out3((a - 1.9f) / .28f));
    const float knock = hit(a, .03f, 5) + .8f * hit(a - .35f, .03f, 6) + .6f * hit(a - .95f, .03f, 6) + .45f * hit(a - 1.9f, .03f, 5);
    const float light = (.35f * (1 - sat((a - 1.9f) / 1.2f)) + .65f * knock) * d.restRoom;
    bow(d, kHour - kBand / 2, at + .9f, at, d.r * kBand * .5f, kIce, 0, .34f * light);
    const V3 u = clockwise(at);
    g_.line(d.p + u * (d.r * (kHour - kBand)), d.p + u * (d.r * kHour), 3, 3, kIce * (1.1f * light));
}

// The hand strikes the tick at the top. Light runs down both sides of the ring, and
// sparks are torn off along it. A subagent's call comes in over its leader first.
void Picture::strikes(const Beat& b)
{
    const Dial& d = dialAt(b.session);
    if (!d.s || d.have[kHourRing] <= 0 || b.age > 1.6f)
        return;
    const AtLevel level(g_, callLevel(f_, b.session, b.age));
    const float  loud = b.room * std::min(1.f, .35f + .65f * b.flash);
    const Board* by   = nullptr;
    for (const Board& q : boards_)
        if (b.agent >= 0 && q.d.kind == PanelKind::Agent && q.d.index == b.agent && q.d.presence > .5f)
            by = &q;

    if (b.kind == EventKind::ResultArrives) {
        // A glint winds inwards to the hub.
        const float u = b.age / .46f;
        if (u < 1) {
            constexpr int kParts = 12;
            const auto    at     = [&](float x) {
                const float r = d.r * (kHour - .03f) + (coreAwake(d.r) - d.r * (kHour - .03f)) * in3(x);
                return d.p + clockwise(x * 4.4f) * r;
            };
            const float head = ease(u), tail = std::max(0.f, head - .24f);
            for (int k = 0; k < kParts; ++k) {
                const float x0 = tail + (head - tail) * static_cast<float>(k) / kParts, x1 = tail + (head - tail) * static_cast<float>(k + 1) / kParts;
                g_.line(at(x0), at(x1), 3, 3, kIce, .9f * loud * static_cast<float>(k) / kParts, .9f * loud * static_cast<float>(k + 1) / kParts);
            }
            spark(at(head), 5, kIce * (.7f * loud));
        }
        return;
    }

    float a = b.age;
    if (by) {
        // From the small body home to the dial.
        constexpr float kRun = .20f;
        const Leader    l    = leaderOf(*by);
        const float     u    = a / kRun;
        if (u < 1) {
            const float head = 1 - ease(u);
            g_.line(l.at(std::min(1.f, head + .45f)), l.at(head), 1, 5, kIce * (1.3f * loud), 0, 1);
            spark(l.at(head), 7, kIce * loud);
            return;
        }
        a -= kRun;
        const float at = angleOf(l.from - d.p), run = .75f * out3(a / .4f), light = loud * (1 - sat(a / .5f));
        if (light > 0)
            for (const float side : {-1.f, 1.f})
                bow(d, kKnob - .02f, at + side * std::max(0.f, run - .4f), at + side * run, 4, mix(kIce, kGold, .5f), 0, light);
        sparks(l.from, norm(l.from - d.p) * 160.f, 130, static_cast<int>(16 * loud), a, .5f, mix(kIce, kGold, .5f), b.subject + 3);
        return;
    }
    if (!b.front)
        return;
    const V3    top   = d.p + kY * (-d.r * kHour);
    const float run   = 1.9f * out3(a / .5f), light = loud * (1 - sat((a - .05f) / .6f));
    if (light > 0)
        for (const float side : {-1.f, 1.f}) {
            const float tail = std::max(0.f, run - .75f);
            bow(d, kHour, side * tail, side * run, 5, kGold, 0, 1.35f * light);
            bow(d, kHour - kBand * .5f, side * tail, side * run, d.r * kBand * .7f, kGold, 0, .16f * light);
        }
    if (a < .09f)
        g_.glow(top, 12, Col{1, .86f, .62f} * (1.7f * loud * hit(a, .02f, 26)), 1.6f);
    g_.shock({top, a, 5 * loud, 900, 60, 5, true});
    for (const float side : {-1.f, 1.f})
        sparks(top, {side * 330, -150, 0}, 110, static_cast<int>(26 * loud), a, .7f, Col{1, .72f, .34f} * 1.3f, b.subject + (side > 0 ? 1u : 2u));
}

// What a message does on the rims it leaves and reaches. The core draws the way
// between them.
void Picture::flight(const Flight& q)
{
    const Dial &from = dialAt(q.from), &to = dialAt(q.to);
    if (!q.flies || !from.s || !to.s)
        return;
    const AtLevel    level(g_, 1);
    const Message&   m    = s_.messages[static_cast<std::size_t>(q.index)];
    const FlightTime t    = flightTime(q.age);
    const float      room = roomOf(beats_, m.key);
    const Curve      c    = pathOf(from, to, m.key);
    const Col        hot  = mix(kGold, kIce, .35f);
    if (t.launch < .25f && from.have[kContext] > 0) {
        // The light of the whole ring is drawn to where it will leave.
        const float at = angleOf(c.a - from.p), u = t.charge * t.charge;
        const float light = room * (t.launch < 0 ? .25f + .9f * u : 1 - t.launch / .25f);
        const float open = kPi * (1 - u), wide = .25f + .9f * (1 - u);
        for (const float side : {-1.f, 1.f})
            bow(from, kKnob, at + side * std::min(kPi, open + wide), at + side * open, 5 + 3 * u, hot, 0, light);
    }
    if (t.landed < 0 || t.landed > 2.4f || to.gone > .4f)
        return;

    // Caught: it races on around the rim, gets slower and wears off in sparks.
    const V3    in   = norm(c.d - c.c), out = norm(c.d - to.p);
    const float way  = out.x * in.y - out.y * in.x < 0 ? -1.f : 1.f;
    const float at   = angleOf(out), x = t.landed;
    const auto  run  = [&](float s) { return 8.2f * (1 - std::exp(-std::max(0.f, s) * 1.9f)); };
    const float head = at + way * run(x), tail = at + way * std::max(0.f, run(x) - 2.3f * std::exp(-x * .8f));
    const float light = room * std::exp(-x * 1.5f) * (1 - sat((x - 1.9f) / .5f));
    bow(to, kKnob, tail, head, 7, hot, 0, 1.4f * light);
    bow(to, kHour - kBand * .5f, tail, head, to.r * kBand * .8f, hot, 0, .26f * light);
    spark(to.p + clockwise(head) * (to.r * kKnob), 6, hot * (light * sat(x / .12f)));
    for (int k = 0; k < 7; ++k) {
        const float s = .02f + .11f * static_cast<float>(k);
        const float p = at + way * run(s);
        const float w = .45f * std::max(.3f, run(s + .055f) - run(s - .055f));
        shed(to, to.r * kKnob, 140, way * 520, static_cast<int>((62 - 6 * k) * room), x - s, 1.f, hot * 1.4f,
             m.key + 30 + static_cast<Key>(k), p - w, p + w);
    }
}

// ------------------------------------------------------------------- panels

Material Picture::materialOf(const Board& b) const
{
    switch (b.d.kind) {
    case PanelKind::Agent:
        return {kIce, s_.agents[static_cast<std::size_t>(b.d.index)].running ? 1.f : .4f};
    case PanelKind::Work: return {kGold, 1};
    case PanelKind::Terminal: return {kSteel * 1.6f, .5f + .5f * dialAt(b.d.session).work};
    case PanelKind::Tasks: break;
    }
    return {kSteel * 1.6f, 1};
}

// The upright line at the side of a panel, as long as the panel is open.
Rail Picture::railOf(const Board& b) const
{
    const Place& p = *b.d.place;
    const float  x = p.x + p.v[0] * (p.w / 2 + 7), y = p.y - p.h / 2;
    return {V3{x, y, 0} + b.drift, V3{x, y + kSize.head + (p.h - kSize.head) * ease(b.d.presence), 0} + b.drift};
}

Leader Picture::leaderOf(const Board& b) const
{
    const Dial& c = dialAt(b.d.session);
    // Where it is once the panel is open, or it would swing while that opens.
    Board whole      = b;
    whole.d.presence = 1;
    const Rail  r    = railOf(whole);
    const float y    = std::clamp(c.p.y, r.top.y + 10, std::max(r.top.y + 10, r.bottom.y - 10));
    const V3    to{r.top.x, y, 0};
    return {rim(c, to), to};
}

void Picture::leader(const Board& b)
{
    const float br = materialOf(b).bright * b.d.presence;
    if (br <= .003f)
        return;
    const AtLevel level(g_, b.d.level);
    const Leader l = leaderOf(b);
    const Col    c = materialOf(b).frame * (.55f * br * (1 + b.kick));
    // A long one steps back in its middle, so that where two cross it stays quiet.
    const float dim = std::clamp(110 / std::max(len(l.to - l.from), 1.f), .28f, 1.f);
    const float end = ease(b.d.presence);
    g_.line(l.from, l.at(.5f * end), 1.1f, 1.1f, c, 1, dim);
    g_.line(l.at(.5f * end), l.at(end), 1.1f, 1.1f, c, dim, 1);
}

// The end of a leader on its dial, above the dial's own rings.
void Picture::knob(const Board& b)
{
    const AtLevel  level(g_, b.d.level);
    const Material m = materialOf(b);
    if (b.d.presence > .003f)
        g_.arc(leaderOf(b).from, kX, kY, 5, 1.3f, 0, kTau, m.frame * (m.bright * b.d.presence));
}

// A subagent is a small ring of its own. It leaves the hub on a widening orbit and
// locks at the end of its leader, and goes back on one that decays.
void Picture::body(const Board& b)
{
    if (b.d.kind != PanelKind::Agent)
        return;
    const Dial& c = dialAt(b.d.session);
    if (c.card <= 0)
        return;
    const Leader l    = leaderOf(b);
    const float  br   = materialOf(b).bright * c.card;
    const Key    key  = b.d.place->key;
    const V3     off  = l.to - c.p;
    const float  goal = angleOf(off), D = len(off), dir = hashOf(key) & 1 ? -1.f : 1.f;
    const auto   at   = [&](float u) {
        const float r = coreAwake(c.r) * .9f + (D - coreAwake(c.r) * .9f) * u;
        return c.p + clockwise(goal - dir * (1 - u) * 5.6f) * r + V3{0, 0, -90 * std::sin(u * kPi)};
    };
    const bool  comes = b.born < kArrive, goes = b.gone >= kFolded * .8f;
    const float home  = (b.gone - kFolded * .8f) / (kArrive - kFolded * .8f);
    // On its way, and just after, it is lit even when its session is quiet.
    const AtLevel level(g_, std::max(b.d.level, callLevel(f_, -1, goes ? b.gone : b.born)));
    if (goes && home >= 1) {
        const float x = b.gone - kArrive;
        g_.shock({c.p, x, 7 * b.room, 900, 90, 3});
        shed(c, coreAwake(c.r), 170, -dir * 230, static_cast<int>(130 * b.room), x, .8f, kIce * 1.2f, key + 60);
        return;
    }
    if (comes || goes) {
        const float u    = comes ? ease(b.born / kArrive) : 1 - in3(home);
        const float back = comes ? std::max(0.f, ease((b.born - .20f) / kArrive)) : 1 - in3(home - .18f);
        const float lit  = std::max(b.room, .5f);
        constexpr int kParts = 22;
        for (int k = 0; k < kParts; ++k) {
            const float x0 = static_cast<float>(k) / kParts, x1 = static_cast<float>(k + 1) / kParts;
            g_.line(at(back + (u - back) * x0), at(back + (u - back) * x1), .5f + 3 * x0, .5f + 3 * x1, kIce, .9f * lit * x0 * x0, .9f * lit * x1 * x1);
        }
        const V3 p = at(u);
        g_.arc(p, kX, kY, 10, 2, 0, kTau, kIce * (1.5f * lit));
        g_.glow(p, 34, kIce * (.6f * lit));
        Emitter e;
        e.at       = p;
        e.ball     = 6;
        e.outward  = 30;
        e.wander   = 20;
        e.count    = 50;
        e.life     = .5f;
        e.size     = 1.8f;
        e.color    = kIce * lit;
        e.colorEnd = kSteel;
        e.seed     = key + 50;
        g_.emit(e);
        return;
    }
    g_.arc(l.to, kX, kY, 9, 1.6f + .8f * b.kick, 0, kTau, kIce * (1.2f * br));
    g_.glow(l.to, 22 + 8 * b.kick, kIce * ((.55f + .4f * b.kick) * br));
    if (const float x = b.born - kArrive; x < 1.2f) {
        // It locks: the light runs along the edge of the panel that opens there.
        g_.shock({l.to, x, 8 * b.room, 1100, 80, 3.4f});
        if (x < .09f)
            g_.glow(l.to, 14, kIce * (1.8f * b.room * hit(x, .02f, 26)), 1.6f);
        const V3 in = off * (1 / std::max(D, 1.f));
        sparks(l.to, onward(goal) * (dir * 300.f) + in * 120.f, 170, static_cast<int>(90 * b.room), x, 1.f, kIce * 1.3f, key + 55);
        const float  h  = b.d.place->h, run = out3(x / .35f), light = b.room * (1 - sat(x / .6f));
        const Rail   r  = railOf(b);
        const V3     up{r.top.x, l.to.y + (r.top.y - l.to.y) * run, 0}, down{r.top.x, l.to.y + (r.top.y + h - l.to.y) * run, 0};
        g_.line(l.to, up, 2, 5, kIce, .2f * light, 1.3f * light);
        g_.line(l.to, down, 2, 5, kIce, .2f * light, 1.3f * light);
    }
}

// A terminal: rows alone, or its title alone when it is folded. Which of them
// follows from its height, so that one turns into the other while it glides.
void Picture::terminal(const Board& b, const Material& m)
{
    const Drawable& d    = b.d;
    const Session&  s    = s_.sessions[static_cast<std::size_t>(d.session)];
    const Place&    p    = *d.place;
    const float     br   = m.bright * d.presence;
    const float     h    = kSize.head + (p.h - kSize.head) * ease(d.presence);
    const V3        tl   = V3{p.x - p.w / 2, p.y - p.h / 2, 0} + b.drift;
    const bool      here = s.life.goneMs == 0 && d.presence >= .5f;
    const float     last = s.rows.empty() ? 1e6f : age(s.rows.back().atMs);
    const float     kick = hit(last, .02f, 7);

    g_.busy = here && s.state == State::Working;
    if (here)
        g_.claim({p.x, p.y, 0}, kX, kY, p.w / 2, p.h / 2);
    g_.rect(tl + V3{p.w / 2, h / 2, 0}, kX, kY, p.w / 2, h / 2, 2, 1 + .7f * kick, m.frame * (.55f * br * (1 + .7f * kick)),
            kFill * (1 + kick), .985f * d.presence);

    const float open = std::clamp((p.h - kSize.head) / 14, 0.f, 1.f);
    if (open < 1)
        g_.text(Font::Mono, kSmall, tl + V3{10, 20, 0}, kX, kY, kIce * (.5f * br * (1 - open)),
                s.activity.empty() ? s.prompt : s.activity, p.w - 20);
    if (open > 0) {
        const int   have  = static_cast<int>(s.rows.size());
        const int   n     = std::min(have, static_cast<int>((h - kTerminalPad) / kSize.line + .01f));
        const float slide = have > n ? 1 - out3(last / .16f) : 0;
        for (int i = 0; i < n; ++i) {
            const Row&  r     = s.rows[static_cast<std::size_t>(have - n + i)];
            const float newer = .5f + .5f * (i + 1) / n, a = age(r.atMs);
            // The first one would slide in over the frame.
            const float in = i == 0 ? 1 - slide : 1;
            g_.text(Font::Mono, kSize.text, tl + V3{8, 19 + (i + slide) * kSize.line, 0}, kX, kY,
                    inkOf(r.tone) * (br * open * newer * in * (1 + .5f * std::exp(-a * 3.2f))), r.text, p.w - 16,
                    a / std::clamp(static_cast<float>(r.text.str().size()) / 260.f, .10f, .40f));
        }
    }
    g_.busy = false;
}

void Picture::board(const Board& b)
{
    const Drawable& d = b.d;
    if (d.presence <= .004f)
        return;
    const AtLevel  level(g_, d.level);
    const Material m = materialOf(b);
    const Rail     r = railOf(b);
    g_.line(r.top, r.bottom, 2, 2, m.frame * (.7f * m.bright * d.presence * (1 + b.kick)));
    if (d.kind == PanelKind::Terminal) {
        terminal(b, m);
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
    panel(f_, d, V3{d.place->x, d.place->y, 0} + b.drift, kX, kY, i);
}

// ------------------------------------------------------------------- all of it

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

void Picture::draw()
{
    camera();
    moods();
    calls();
    messages();
    room();
    air();

    for (const Dial& d : dials_)
        if (d.s) {
            const AtLevel level(g_, f_.level(d.index));
            movement(d);
        }
    conflicts(f_, kSteel * .7f, [&](int a, int b) {
        const V3 p = rim(dialAt(a), dialAt(b).p), q = rim(dialAt(b), dialAt(a).p);
        return Curve{p, mix(p, q, 1 / 3.f), mix(p, q, 2 / 3.f), q};
    });
    for (const Board& b : boards_)
        leader(b);

    FlightInk ink;
    ink.hot        = mix(kGold, kIce, .25f) * 1.45f;
    ink.cold       = kGold * .7f;
    ink.link       = kGold * .06f;
    ink.width      = 3;
    ink.clearStart = 40;
    ink.front      = 15;
    flights(f_, ink, [&](const Flight& m) {
        return pathOf(dialAt(m.from), dialAt(m.to), s_.messages[static_cast<std::size_t>(m.index)].key);
    });

    const std::vector<Newest> newest = newestCalls(f_);
    for (std::size_t i = 0; i < dials_.size(); ++i) {
        const Dial& d = dials_[i];
        if (!d.s)
            continue;
        const AtLevel level(g_, f_.level(d.index));
        dial(d, newest[i]);
        appears(d);
        ends(d);
        compacts(d);
        wakes(d);
        rests(d);
        // A front for each of the two strokes.
        if (d.needs >= .9f && d.needs < 4)
            for (int k = 0; k < 2; ++k)
                g_.shock({d.p + kY * (-d.r), d.needs - .9f - .62f * static_cast<float>(k), (12 - 3 * static_cast<float>(k)) * d.needsRoom, 1300, 130, 2});
    }
    for (const Beat& b : beats_)
        if (b.kind == EventKind::CallStarts || b.kind == EventKind::ResultArrives)
            strikes(b);
    for (const Flight& q : flightsOf(f_))
        flight(q);
    for (const Board& b : boards_)
        knob(b);
    motes();
    for (const Board& b : boards_)
        board(b);
    for (const Board& b : boards_)
        body(b);

    stream(f_, kGold * 1.1f, kIce * .65f);
}

void draw(Frame& f) { Picture(f).draw(); }

} // namespace

const Look kOrrery{"orrery", L"Orrery", kSize, layout, draw, kBg_orrery};

} // namespace cx::wet
