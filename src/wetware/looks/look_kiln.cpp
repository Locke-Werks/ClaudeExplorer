#include "draw/kit.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBg_kiln.h"
#include "kGlass_kiln.h"
#include "kSolid_kiln.h"
#include "kVsShadow_kiln.h"
#include "kVsSolid_kiln.h"

// Old macros of windows.h.
#undef near
#undef far
#undef small

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <string>
#include <vector>

// Kiln: a potter's bench in low window light. Each session is a pot on its wheel, with a
// slate beside it. The wall of the pot is the last hour, a ridge for each minute, the
// newest at the rim. The glaze has run down as far as the context is used, a call sends a
// wet ring down the wall, subagents are cups in front of the wheel, and a pot that glows
// from inside waits for the user.
//
// Lengths are those of a picture 2940 wide. `size` 1 is a pot of 336 on the screen: things
// further back are made larger, so that a row has one size wherever it stands.
namespace cx::wet {
namespace {

constexpr float kDist = 4200, kPitch = .30f, kBench = 560;
constexpr float kPotH = 336, kWheelR = 176, kGap = 148;   // axis to the edge of the slate
constexpr int   kMostPots = 24, kMostCups = 8;

const Col kChalk{.72f, .68f, .60f, 1};
const Col kDim{.33f, .315f, .29f, 1};
const Col kCommand{.80f, .62f, .32f, 1};
const Col kAmber{1.f, .50f, .07f, 1};
const Col kHot{1.f, .285f, .205f, 1};   // of words: a purer red is too dark to read

// Dimmed words keep this much light, so that they can still be read. None gets brighter
// than it is without dimming.
Col legible(const Canvas& g, Col c)
{
    const float has = .2126f * c.r + .7152f * c.g + .0722f * c.b, least = std::min(has, .135f);
    const float by  = has > 0 && g.level > .01f ? std::max(least / (has * g.level), 1.f) : 1.f;
    return {c.r * by, c.g * by, c.b * by, c.a};
}

// ------------------------------------------------------------------- camera

struct Cam {
    float yaw = 0, pitch = kPitch;
    V3    at;
};

// It goes round a point in the middle of the bench.
Cam camAt(double t)
{
    constexpr float kPivot = 900;
    const float     turn = .034f * wave(t, 34), nod = .007f * wave(t, 34, 1.3f);
    return {turn, kPitch + nod,
            {kPivot * std::sin(turn), -kPivot * nod, kPivot * (1 - std::cos(turn)) + 26 * wave(t, 34, 2.2f)}};
}

// The place in the picture, and in z how large a unit is there.
V3 seen(const Cam& c, V3 p)
{
    p              = p - c.at;
    const float cy = std::cos(c.yaw), sy = std::sin(c.yaw);
    p              = {p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
    const float cp = std::cos(c.pitch), sp = std::sin(c.pitch);
    p              = {p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp};
    const float k  = kDist / std::max(kDist + p.z, 60.f);
    return {p.x * k, p.y * k, k};
}

// The other way round: what is seen at (x, y), `depth` behind the picture plane.
V3 placeAt(const Cam& c, float x, float y, float depth)
{
    const float k  = (kDist + depth) / kDist;
    V3          p  = {x * k, y * k, depth};
    const float cp = std::cos(c.pitch), sp = std::sin(c.pitch);
    p              = {p.x, p.y * cp + p.z * sp, -p.y * sp + p.z * cp};
    const float cy = std::cos(c.yaw), sy = std::sin(c.yaw);
    return V3{p.x * cy - p.z * sy, p.y, p.x * sy + p.z * cy} + c.at;
}

// Where on the bench something stands that is seen at height y when the camera rests.
float benchZ(float y)
{
    const float cp = std::cos(kPitch), sp = std::sin(kPitch);
    return (kDist * kBench * cp - y * (kDist + kBench * sp)) / (y * cp + kDist * sp);
}
float benchDepth(float y) { return kBench * std::sin(kPitch) + benchZ(y) * std::cos(kPitch); }

// ------------------------------------------------------------------- layout

// Place::v of a session.
enum Slot { kSize, kAside, kSlateW, kSlateH, kFont, kAisle };

struct Spot {
    float x, y, size, side, w, h, font, aisle;
};

float unitOf(float W, float H)
{
    // Upright pictures get a smaller share of the width, or everything would be tiny.
    return std::max(std::min(W / 2940, H / 1500), std::min(W / 1500, H / 2900));
}

std::vector<int> rowsOf(int n, bool upright)
{
    // From the front to the back.
    if (upright) {
        std::vector<int> r(static_cast<std::size_t>((n + 1) / 2), 2);
        if (n % 2)
            r.back() = 1;
        return r;
    }
    switch (n) {
    case 3: return {2, 1};
    case 4: return {2, 2};
    case 5: return {3, 2};
    case 6: return {3, 3};
    case 7: return {3, 2, 2};
    case 8: return {3, 3, 2};
    case 9: return {3, 3, 3};
    case 10: return {3, 4, 3};
    case 11: return {4, 4, 3};
    case 12: return {4, 4, 4};
    case 13: return {3, 4, 3, 3};
    case 14: return {4, 3, 4, 3};
    default: break;
    }
    std::vector<int> r(4, n / 4);
    for (int i = 0; i < n % 4; ++i)
        ++r[static_cast<std::size_t>(i)];
    return r;
}

std::vector<Spot> spots(int n, float W, float H, float top, float least)
{
    std::vector<Spot> out;
    const float       left = -W / 2 + .085f * W, right = W / 2 - 96;
    const float       q = std::min({1.f, (H - top) / 1612, W / 2600});
    if (n <= 0)
        return out;
    if (n == 1) {
        const float s = 2.1f * q, f = std::max(1.6f * q, least);
        out.push_back({-.14f * W, H / 2 - 125 * s, s, 1, std::min(880 * q, right + .14f * W - kGap * s), 440 * q, f, 400});
        return out;
    }
    if (n == 2 && W > H) {
        out.push_back({-.146f * W, H / 2 - 262 * q, 1.95f * q, 1, 760 * q, 400 * q, std::max(1.55f * q, least), 260});
        out.push_back({.37f * W, -20, 1.6f * q, -1, 590 * q, 270 * q, std::max(1.3f * q, least), 260});
        return out;
    }

    const std::vector<int> rows  = rowsOf(n, W < H);
    const int              deep  = static_cast<int>(rows.size());
    const int              broad = *std::max_element(rows.begin(), rows.end());
    const float            cell  = (right - left) / static_cast<float>(broad);
    const float            font  = std::max(n <= 4 ? 1.25f : n <= 6 ? 1.12f : n <= 9 ? 1.f : .95f, least);
    const float            slim  = std::min(400 * font, cell * .60f);

    // The largest pots at which each row stands free of the one before it. In units of
    // their size: 414 from the wheel to the rim as seen, 455 from row to row.
    float s = 1.5f, back = 0, front = 0;
    for (; s > .3f; s -= .01f) {
        back  = std::max(-190.f, -H / 2 + top + 14 + 414 * s);
        front = H / 2 - 182 * s;
        if (front - back >= 455 * s * static_cast<float>(deep - 1) && (kWheelR + kGap) * s + slim + 24 <= cell)
            break;
    }
    const float step = deep > 1 ? std::min((front - back) / static_cast<float>(deep - 1), 640 * s) : 0;
    back             = front - step * static_cast<float>(deep - 1);
    const float hang = 40 * s;   // of the slate below the middle of the wheel
    const float most = std::min(back + hang + H / 2 - top - 16, deep > 1 ? step * .70f : 1e6f);
    const float h    = std::min(most, 268 * font);

    for (int r = 0; r < deep; ++r) {
        const int   m    = rows[static_cast<std::size_t>(r)];
        const float side = r % 2 ? -1.f : 1.f;
        const float c = (right - left) / static_cast<float>(m), w = std::min(c - (kWheelR + kGap) * s - 24, 476 * font);
        const float all = (kWheelR + kGap) * s + w;
        for (int i = 0; i < m; ++i) {
            const float x0 = left + c * static_cast<float>(i) + (c - all) / 2;
            out.push_back({side > 0 ? x0 + kWheelR * s : x0 + all - kWheelR * s, front - step * static_cast<float>(r), s, side,
                           w, h, font, deep > 1 ? step - h : 300});
        }
    }
    return out;
}

bool layout(LayoutTask& task, Layout& out)
{
    // It follows from the number of sessions alone, so a panel that comes moves nothing.
    out.scale     = unitOf(task.W, task.H);
    const float k = 1 / out.scale;
    // Letters of a terminal are 15 times the font of the slate, and 14 pixels at least.
    const float least = 14.05f * std::max(task.ui, 1.f) * k / 15;
    const int   n     = static_cast<int>(task.sessions.size());
    const auto  all   = spots(std::min(n, kMostPots), task.W * k, task.H * k, task.streamH() * k, least);

    // With nine, neighbours in the list do not stand side by side.
    constexpr std::array<int, 9> kMixed{1, 5, 6, 3, 2, 8, 0, 4, 7};
    for (int i = 0; i < n; ++i) {
        const Session& s = task.scene.sessions[static_cast<std::size_t>(task.sessions[static_cast<std::size_t>(i)])];
        Place          p;
        p.key = s.key;
        if (i < static_cast<int>(all.size())) {
            const Spot& a = all[static_cast<std::size_t>(n == 9 ? kMixed[static_cast<std::size_t>(i)] : i)];
            p.x  = a.x;
            p.y  = a.y;
            p.z  = benchZ(a.y);
            p.hw = kWheelR * a.size;
            p.hh = kPotH / 2 * a.size;
            p.w  = a.w;
            p.h  = a.h;
            p.v  = {a.size, a.side * (kGap * a.size + a.w / 2), a.w, a.h, a.font, a.aisle};
        }
        // While one leaves there are fewer of them already, and its place is still taken.
        if (const Place* was = task.previous ? task.previous->session(s.key) : nullptr)
            p = *was;
        out.sessions.push_back(p);
    }
    for (const Wanted& w : task.wanted) {
        Place p = placeFor(w);
        if (const Place* at = out.session(task.scene.sessions[static_cast<std::size_t>(w.session)].key)) {
            p.x = at->x;
            p.y = at->y;
            p.z = at->z;
        }
        out.panels.push_back(p);
    }
    return true;
}

// ------------------------------------------------------------------- pots

// What is written on a slate.
struct Words {
    std::vector<Text> name, state, asks;
    Text              file, with;    // that another session changes too, and its name
    int               sharers = 0;   // sessions that change a file of this one
    int               rows    = 0;   // of the terminal
    bool              shared = false, agents = false;   // whether there is room for these
};

struct Pot {
    const Session* s     = nullptr;
    int            index = 0;
    float          x = 0, y = 0;   // of the wheel in the picture at rest
    float          size = 1, side = 1, aside = 0, slateW = 0, slateH = 0, font = 1, aisle = 0;
    float          here = 1;       // comes and goes
    V3             floor, foot;    // on the bench, on the wheel
    float          k = 1, u = 1;   // units for one pixel at rest there, and times size
    float          heat = 0, spin = 0, ring = -1, ringOn = 0, press = 0, shade = 0, raw = 0;
    float          rimR = 0;
    V3             slate;          // its middle
    Axes           lean;
    float          slateK = 1, slateMost = 0;   // how high the slate can get
    std::vector<int> agents;
    Words            words;

    V3 rim() const { return foot - kY * (kPotH * u); }
};

struct Kiln {
    Frame&            f;
    Solids&           s;
    float             unit;
    std::vector<Beat> beats;
    std::vector<Pot>  pots;

    float seconds(std::int64_t at) const { return static_cast<float>(f.now - at) / 1000; }
    void  lamp(V3 p, float r, Col c) const { f.g.light(p * unit, r * unit, c); }
    float eventAge(EventKind k, Key subject) const
    {
        float age = 1e6f;
        for (const Event& e : f.scene.events)
            if (e.kind == k && e.subject == subject)
                age = seconds(e.seenMs ? e.seenMs : e.atMs);
        return age;
    }
};

// Radians per second of the wheel in a state.
float paceIn(State s)
{
    return s == State::Working ? 1.25f : s == State::Awaiting ? .32f : s == State::NeedsYou ? .10f : 0.f;
}

// How far the wheel has turned. In each state it is the clock times the pace. A change
// leaves a difference of at least two radians that runs out at just the rate that joins
// the two paces without a jolt.
float turnOf(const Kiln& c, const Session& q)
{
    const double pace = paceIn(q.state);
    double       a    = pace * c.f.t;
    if (q.stateMs != 0 && q.stateMs <= c.f.now && q.before != q.state) {
        const double since = c.seconds(q.stateMs), was = paceIn(q.before), dv = was - pace;
        if (std::fabs(dv) > 1e-3 && since < 60) {
            const double at   = c.f.t - since, sign = dv > 0 ? -1 : 1;
            double       gap  = std::fmod(sign * (was - pace) * at - 2, static_cast<double>(kTau));
            gap               = 2 + (gap < 0 ? gap + kTau : gap);
            a += sign * gap * std::exp(-std::fabs(dv) * since / gap);
        }
    }
    // A call pushes the wheel. It gains on the clock and loses it again.
    double push = 0;
    for (auto at = q.calls.rbegin(); at != q.calls.rend() && *at > c.f.now - 24'000; ++at)
        if (const float age = c.seconds(*at); age > 0)
            push += 1.6 * age * std::exp(-age * .6);
    a += push / (1 + push / 5);
    return static_cast<float>(std::fmod(a, static_cast<double>(kTau))) + h01(q.key) * 6;
}

// A value that belongs to a state, on its way from the one before.
template <class F> float eased(const Kiln& c, const Session& q, float seconds, F of)
{
    if (q.stateMs == 0 || q.stateMs > c.f.now)
        return of(q.state);
    return lerp(of(q.before), of(q.state), ease(c.seconds(q.stateMs) / seconds));
}

// Sizes on a slate, times its font.
constexpr float kPad = 17, kName = 26, kSmall = 18, kAsk = 19.5f, kMono = 15, kFoot = 16;
constexpr float kNameLine = 28, kStateLine = 23, kAskLine = 23, kRowLine = 20, kFootLine = 22, kSpace = 9;
constexpr float kShare = 58;   // for the share of the context at the right

// Chooses the words for a slate of at most p.slateH, and makes it lower when there is
// less to say.
void compose(const Kiln& c, Pot& p)
{
    const Session& s  = *p.s;
    const Metrics& mt = c.f.g.metrics();
    const float    f = p.font, in = p.slateW - 2 * kPad * f, most = p.slateH / f;
    const float    share = s.context >= 0 ? kShare * f : 0;
    Words&         w     = p.words;
    std::vector<int> others;
    for (const Conflict& q : c.f.scene.conflicts) {
        if (!q.sameFile || (q.a != p.index && q.b != p.index))
            continue;
        const int      o     = q.a == p.index ? q.b : q.a;
        const Session& other = c.f.scene.sessions[static_cast<std::size_t>(o)];
        if (other.life.goneMs != 0 || std::find(others.begin(), others.end(), o) != others.end())
            continue;
        if (others.empty()) {
            w.file = q.name;
            w.with = other.name;
        }
        others.push_back(o);
    }
    w.sharers = static_cast<int>(others.size());

    // What must be there takes its room first, the terminal gets the rest.
    const int two = most > 190 ? 2 : 1;
    w.name        = wrap(mt, Font::GillSemi, kName * f, s.name, in, most > 215 ? 2 : 1);
    Text       state   = stateLine(s, c.f.now, s.state != State::Awaiting);
    // On a low slate rather without the tokens than with a number that is cut.
    if (two == 1 && c.f.g.width(Font::Gill, kSmall * f, state) > in - share)
        state = stateLine(s, c.f.now, false);
    w.state = wrap(mt, Font::Gill, kSmall * f, state, in - share, two);
    if (s.state == State::NeedsYou) {
        // The question matters most: rows, files and subagents give way to it, and on the
        // lowest slates the state does too, which the glow of the pot tells as well.
        const auto fits = [&] {
            return static_cast<int>((most - kPad * 1.05f - kNameLine * static_cast<float>(w.name.size()) -
                                     kStateLine * static_cast<float>(w.state.size())) / kAskLine);
        };
        w.asks = wrap(mt, Font::Gill, kAsk * f, s.attention, in, 4);
        if (std::min(static_cast<int>(w.asks.size()), 2) > fits())
            w.state.clear();
        w.asks = wrap(mt, Font::Gill, kAsk * f, s.attention, in, std::clamp(fits(), 1, 4));
    }
    float left = most - kPad * 1.05f - kSpace - kNameLine * static_cast<float>(w.name.size()) -
                 kStateLine * static_cast<float>(w.state.size()) - kAskLine * static_cast<float>(w.asks.size());
    w.shared = w.sharers > 0 && left > kFootLine;
    left -= w.shared ? kFootLine : 0;
    w.agents = !p.agents.empty() && left > kFootLine;
    left -= w.agents ? kFootLine : 0;
    const int fit = std::max(static_cast<int>(left / kRowLine), 0), have = static_cast<int>(s.rows.size());
    w.rows        = std::min(fit, have);
    if (have < fit) {
        // The newest row makes room for itself.
        const std::int64_t at = have ? s.rows.back().atMs : 0;
        const float        in1 = at ? ease(c.seconds(at) / .3f) : 1.f;
        const float        rows = have ? static_cast<float>(have) - 1 + in1 : 0;
        p.slateH -= std::max(left - kRowLine * rows - (have ? 0 : kSpace), 0.f) * f;
    }
}

void place(Kiln& c)
{
    const Scene& s = c.f.scene;
    for (std::size_t i = 0; i < s.sessions.size(); ++i) {
        const Session& q  = s.sessions[i];
        const Place*   at = c.f.layout.session(q.key);
        if (!at || at->v[kSize] <= 0)
            continue;
        Pot p;
        p.s      = &q;
        p.index  = static_cast<int>(i);
        p.here   = presence(q.life, c.f.now);
        p.x      = at->x;
        p.y      = at->y;
        p.size   = at->v[kSize];
        p.aside  = at->v[kAside];
        p.side   = p.aside < 0 ? -1.f : 1.f;
        p.slateW = at->v[kSlateW];
        p.slateH = p.slateMost = at->v[kSlateH];
        p.font   = at->v[kFont];
        p.aisle  = at->v[kAisle];
        if (p.here < .02f)
            continue;

        const Cam rest;
        p.floor       = {0, kBench, benchZ(p.y)};
        p.k           = 1 / seen(rest, p.floor).z;
        p.floor.x     = p.x * p.k;
        p.u           = p.k * p.size * p.here;
        p.foot        = p.floor - kY * (50 * p.u);

        const float w = sinceWait(c.f, p.index);
        p.heat  = eased(c, q, 1.1f, [&](State a) {
            return a == State::NeedsYou ? .86f + .14f * breathe(c.f.t, 2.6f, h01(q.key) * 6) : 0.f;
        });
        if (q.state == State::NeedsYou)
            p.heat += .7f * hit(w - .5f, .35f, 1.6f);
        p.shade = eased(c, q, 1.4f, [](State a) { return a == State::Idle || a == State::NeedsYou ? 1.f : 0.f; });
        p.raw   = eased(c, q, 1.6f, [](State a) { return a == State::Awaiting ? 1.f : 0.f; });
        p.spin  = turnOf(c, q);

        for (const Beat& b : c.beats) {
            if (b.session != p.index)
                continue;
            const bool  lands = b.kind == EventKind::MessageLands;
            const float len   = lands ? 2.f : 1.9f;
            if (!lands && b.kind != EventKind::CallStarts)
                continue;
            const float on = (lands ? 1.2f : 1.f) * b.room * b.flash * hit(b.age, .06f, .5f) * (1 - in3(b.age / len));
            if (b.age < len && on >= p.ringOn) {
                p.ring   = out3(b.age / len * .9f) * 1.02f;
                p.ringOn = on;
            }
            if (!lands)
                p.press = std::max(p.press, hit(b.age, .06f, 3.2f) * b.room);
        }

        for (const int a : agentsOf(s, p.index))
            if (presence(s.agents[static_cast<std::size_t>(a)].life, c.f.now) > .02f)
                p.agents.push_back(a);
        compose(c, p);

        // The slate stands on the bench before the edge of the wheel, leaning back.
        const float z = p.floor.z - 110 * p.k * std::max(.8f, p.size);
        p.slateK      = 1 / seen(rest, {0, kBench - 120 * p.k, z}).z;
        p.lean        = Axes{}.turned(kX, -.24f).turned(kY, -.05f * p.side);
        const V3 foot{(p.x + p.aside) * p.slateK, kBench - 3, z};
        p.slateK *= p.here;
        p.slate = foot - p.lean.y * ((p.slateH / 2 + 5) * p.slateK);
        c.pots.push_back(std::move(p));
    }
}

// Has to match bend() in surface.hlsl. The wall over the last hour, and how it moves.
int pushPot(Kiln& c, Pot& p)
{
    // Calls go into bins of half a minute, each shared between two so that nothing jumps,
    // and are then spread out over the minutes around them.
    constexpr int kBins = 128, kWide = 12, kNear = 4;
    static const auto kBell = [] {
        std::array<std::array<float, kWide + 1>, 2> b{};
        for (int i = 0; i <= kWide; ++i) {
            const float m = static_cast<float>(i) / 2;
            b[0][static_cast<std::size_t>(i)] = std::exp(-.5f * m * m / (1.9f * 1.9f)) / (1.9f * 2.5066f);
            b[1][static_cast<std::size_t>(i)] = std::exp(-.5f * m * m / (.55f * .55f)) / (.55f * 2.5066f);
        }
        return b;
    }();
    std::array<float, kBins> bins{};
    for (const std::int64_t at : p.s->calls) {
        const float age = c.seconds(at);
        if (age < 0 || age >= 3600)
            continue;
        const float x = age / 30, u = x - std::floor(x), by = ease(age / 1.2f) * sat((3600 - age) / 60);
        const auto  i = static_cast<std::size_t>(x);
        bins[i] += by * (1 - u);
        bins[i + 1] += by * u;
    }
    std::array<float, kBins> wall{};
    std::array<float, 64>    ridge{};
    for (int j = 0; j < kBins; ++j) {
        std::array<float, 2> sum{};
        for (int d = -kWide; d <= kWide; ++d)
            if (const int i = j + d; i >= 0 && i < kBins) {
                const auto m = static_cast<std::size_t>(std::abs(d));
                sum[0] += bins[static_cast<std::size_t>(i)] * kBell[0][m];
                if (std::abs(d) <= kNear)
                    sum[1] += bins[static_cast<std::size_t>(i)] * kBell[1][m];
            }
        const float v = std::min(static_cast<float>(j) / 120, 1.f), narrow = sat((v - .86f) / .14f);
        const float near = 1 - std::exp(-sum[1] / 9);
        wall[static_cast<std::size_t>(j)] = (70 + 80 * (1 - std::exp(-sum[0] / 7)) + 16 * near) * (1 - .22f * narrow * narrow);
        if (j % 2 == 0)
            ridge[static_cast<std::size_t>(j / 2)] = near;
    }
    p.rimR = wall[0];

    std::array<Vec4, 50> d{};
    d[0] = {p.s->context, p.ring, p.ringOn, static_cast<float>(c.f.now % 60'000) / 60'000.f};
    d[1] = {p.press, p.spin, p.raw, p.heat};
    const auto pack = [](const auto& from, Vec4* to) {
        for (std::size_t i = 0; i < from.size(); i += 4)
            to[i / 4] = {from[i], from[i + 1], from[i + 2], from[i + 3]};
    };
    pack(wall, &d[2]);
    pack(ridge, &d[34]);
    return c.s.push(d);
}

void potMesh(Form& f, int around)
{
    constexpr int kRows = 184, kInner = 14;
    for (int j = 0; j <= kRows + kInner + 1; ++j)
        for (int i = 0; i <= around; ++i) {
            SolidVertex x;
            x.u = static_cast<float>(i) / static_cast<float>(around);
            x.v = j > kRows ? 1.001f + .62f * static_cast<float>(j - kRows - 1) / kInner : static_cast<float>(j) / kRows;
            x.p = {std::cos(x.u * kTau), x.v, std::sin(x.u * kTau)};
            x.n = {x.p.x, 0, x.p.z};
            f.vertices.push_back(x);
        }
    f.weave(0, around + 1, kRows + 1);
    f.weave(static_cast<std::uint32_t>((kRows + 1) * (around + 1)), around + 1, kInner + 1);
    // Over the lip, from the wall to the inside.
    const auto n = static_cast<std::uint32_t>(around + 1), in = n * (kRows + 1);
    for (std::uint32_t i = 0; i + 1 < n; ++i)
        for (const std::uint32_t k : {i, i + 1, in + i, in + i, i + 1, in + i + 1})
            f.indices.push_back(k);
}

void drawPot(Kiln& c, Pot& p, Col glaze, float seed)
{
    const int around = p.size > .85f ? 64 : 48;
    Mat       m;
    m.color = {glaze.r, glaze.g, glaze.b, seed};
    m.kind  = 1;
    m.p[0]  = static_cast<float>(pushPot(c, p));
    m.soft  = .1f;
    c.s.mesh(c.s.keep(0x6b696c6e, static_cast<std::uint64_t>(around), [&](Form& f) { potMesh(f, around); }), p.foot,
             Axes{}.turned(kY, -p.spin), {p.u, p.u, p.u}, m, true);

    // The lip.
    if (p.raw < .95f) {
        const float hot = sat(p.heat * 3);
        c.s.torus(p.rim() + kY * (1.5f * p.u), Axes{}, (p.rimR - 3.5f) * p.u, 4.2f * p.u * (1 - p.raw),
                  {.color = mix(p.s->context > 0 ? glaze : Col{.42f, .33f, .23f, 1}, Col{.55f, .010f, .005f, 1}, hot),
                   .rough = lerp(.2f, .7f, hot),
                   .emit  = p.heat * 3.4f});
    }
}

void drawWheel(Kiln& c, V3 floor, float u, float spin, float seed)
{
    c.s.cylinder(floor - kY * (10 * u), Axes{}, 150 * u, 10 * u, 5 * u,
                 {.color = {.055f, .05f, .045f, 1}, .rough = .5f, .metal = .3f}, true);
    c.s.cylinder(floor - kY * (26 * u), Axes{}, 60 * u, 12 * u, 3 * u,
                 {.color = {.09f, .085f, .08f, 1}, .rough = .4f, .metal = 1, .shadow = false});
    Mat m{.color = {.36f, .34f, .31f, 1}, .rough = .35f, .metal = 1, .kind = 4};
    m.p[0] = seed * 17;
    m.p[1] = 1 / u;
    c.s.cylinder(floor - kY * (43 * u), Axes{}.turned(kY, -spin), kWheelR * u, 7 * u, 3 * u, m, true);
}

void drawCups(Kiln& c, const Pot& p, Col glaze)
{
    const MeshPtr cup = c.s.keep(0x637570, 1, [](Form& f) {
        // From the rim down to the foot, and the inside from the lip down.
        f.lathe({}, Axes{}, 32, 14, [](float v) { return 1.12f - .42f * std::pow(v, 2.2f); }, [](float v) { return v - 1; });
        const std::size_t outside = f.vertices.size();
        f.lathe({}, Axes{}, 32, 10, [](float v) { return v < .1f ? 1.12f - 1.6f * v : .96f * std::sqrt(1 - (v - .1f) / .9f); },
                [](float v) { return v < .1f ? -1 - .03f * std::sin(v * 10 * kPi) : -1 + .84f * std::pow((v - .1f) / .9f, .7f); });
        for (std::size_t i = 0; i < f.vertices.size(); ++i)
            f.vertices[i].v = i < outside ? f.vertices[i].v * .7f : .7f + f.vertices[i].v * .3f;
    });
    const std::size_t n = std::min<std::size_t>(p.agents.size(), kMostCups);
    const float       u = p.u * (n > 4 ? .88f : 1);
    for (std::size_t i = 0; i < n; ++i) {
        const Agent& g    = c.f.scene.agents[static_cast<std::size_t>(p.agents[i])];
        const AtLevel lit(c.f.g, agentLevel(c.f, p.agents[i]));
        // In one or two rows that bend around the wheel, clear of both slates.
        const auto  row = static_cast<float>(i / 4), col = static_cast<float>(i % 4);
        const float x = 66 - 70 * col - 33 * row, z = 188 + 66 * row + 34 * std::cos(x / 95);
        const float came = presence(g.life, c.f.now);
        const float r = 25 * u * came, h = 50 * u * came;
        const float turn = static_cast<float>(std::fmod(c.f.t * (1.6 + .4 * h01(g.key)), static_cast<double>(kTau))) + h01(g.key) * 6;
        const float done = g.running ? 0 : ease(c.eventAge(EventKind::AgentFinishes, g.key) / .7f);

        V3   at = p.floor + V3{x * u * p.side, 0, -z * u};
        Axes ax = Axes{}.turned(kY, -(g.running ? turn : 1.f));
        if (g.failed) {
            ax = ax.turned(kZ, 1.5f * done);
            at = at - kY * (r * done);
        } else {
            ax = ax.turned(kX, kPi * done);
            at = at - kY * (h * done + 14 * u * std::sin(kPi * done));
        }
        if (done < 1) {
            const float d = (1 - done) * came;
            c.s.cylinder(p.floor + V3{x * u * p.side, -3 * u, -z * u}, Axes{}, 33 * u * d, 3 * u * d, 1.5f * u * d,
                         {.color = {.2f, .19f, .17f, 1}, .rough = .4f, .metal = 1, .shadow = false});
            at = at - kY * (6 * u * d);
        }
        Mat m{.color = glaze, .rough = .3f, .kind = 6};
        m.p[0] = h01(g.key);
        m.p[1] = done;
        c.s.mesh(cup, at, ax, {r, h, r}, m);
    }
}

// ------------------------------------------------------------------- slates

// Letters are laid out on a flat page and then moved into the scene, so that they are cut
// at the size at which they are seen.
struct Page {
    std::size_t from;
    V3          o, ux, uy;
};
void intoScene(Canvas& g, const Page& p)
{
    const float unit = g.scale();
    for (std::size_t i = p.from; i < g.inst.size(); ++i) {
        Inst& q = g.inst[i];
        q.o     = p.o * unit + p.ux * q.o.x + p.uy * q.o.y;
        q.u     = p.ux * q.u.x + p.uy * q.u.y;
        q.v     = p.ux * q.v.x + p.uy * q.v.y;
    }
}

void slateBody(Kiln& c, const Pot& p)
{
    const float k = p.slateK, w = p.slateW, h = p.slateH;
    // So dark that the shadows on it do not disturb the writing.
    Mat m{.color = {.0105f, .0115f, .013f, 1}, .rough = .92f, .kind = 5};
    m.p[0] = h01(p.s->key) * 40;
    c.s.box(p.slate, p.lean, w / 2 * k, h / 2 * k, 6 * k, 5 * k, m, true);
    Mat wood{.color = {.20f, .135f, .08f, 1}, .rough = .6f, .kind = 8};
    wood.p[0]     = m.p[0];
    const V3 foot = p.slate + p.lean.y * ((h / 2 + 5) * k);
    c.s.box(foot - p.lean.y * (3 * k) - p.lean.z * (3 * k), p.lean, (w / 2 + 6) * k, 6 * k, 15 * k, 3 * k, wood);
}

// The kinds of its subagents, as many as fit, and how many more there are.
void agentTypes(Kiln& c, const Pot& p, V3 at, float size, float w, Col ink)
{
    const float gap = 13 * p.font, tail = 34 * p.font;
    float       x = 0;
    std::size_t n = 0;
    for (; n < p.agents.size() && n < kMostCups; ++n) {
        const Text& type = c.f.scene.agents[static_cast<std::size_t>(p.agents[n])].type;
        const float room = w - x - (n + 1 < p.agents.size() ? tail : 0);
        if (n > 0 && c.f.g.width(Font::Gill, size, type) > room)
            break;
        x += c.f.g.text(Font::Gill, size, at + kX * x, kX, kY, ink, type, room) + gap;
    }
    if (const auto rest = static_cast<int>(p.agents.size() - n); rest > 0)
        c.f.g.text(Font::GillSemi, size, at + kX * x, kX, kY, ink, moreText(rest));
}

void drawSlate(Kiln& c, const Pot& p)
{
    Canvas&        g = c.f.g;
    const Session& s = *p.s;
    const Words&   words = p.words;
    const float    f = p.font, w = p.slateW, h = p.slateH, pad = kPad * f, in = w - 2 * pad;
    const bool     waits = s.state == State::NeedsYou, idle = s.state == State::Idle, awaits = s.state == State::Awaiting;
    const float    small = kSmall * f, line = kRowLine * f, share = s.context >= 0 ? kShare * f : 0;

    const std::size_t from = g.inst.size();
    g.busy                 = s.state == State::Working;
    // Takes dust and most of the shadows off the writing.
    g.rect({0, 0, 0}, kX, kY, w / 2 - 5, h / 2 - 5, 4, 0, {.0065f, .0070f, .0078f, 0}, 1, .93f);

    const float quiet = idle ? .68f : awaits ? .8f : 1;
    const float x     = -w / 2 + pad;
    float       y     = -h / 2 + pad * .55f;
    {
        const AtLevel lit(g, c.f.level(p.index));
        for (const Text& t : words.name) {
            y += kNameLine * f;
            g.text(Font::GillSemi, kName * f, {x, y - 6.2f * f, 0}, kX, kY,
                   waits ? Col{.95f, .88f, .80f, 1} : legible(g, kChalk * quiet), t, in);
        }
        const Col tone = waits ? kHot : legible(g, kChalk * (.72f * quiet));
        for (std::size_t i = 0; i < words.state.size(); ++i) {
            y += kStateLine * f;
            g.text(Font::Gill, small, {x, y - 5 * f, 0}, kX, kY, tone, words.state[i], in - share);
            if (i == 0 && share > 0) {
                const Text pc = percentText(s.context);
                g.text(Font::GillSemi, small, {-x - g.width(Font::GillSemi, small, pc), y - 5 * f, 0}, kX, kY,
                       legible(g, s.context > .8f ? kAmber : kChalk * (.8f * quiet)), pc);
            }
        }
        for (const Text& t : words.asks) {
            y += kAskLine * f;
            g.text(Font::Gill, kAsk * f, {x, y - 4 * f, 0}, kX, kY, kHot, t, in);
        }
    }
    {
        const AtLevel lit(g, c.f.panelLevel(p.index));
        y += kSpace * f;
        terminal(c.f, s.rows, {x, y + line * .72f, 0}, kX, kY, in, kMono * f, line, words.rows,
                 {legible(g, kCommand * (.9f * quiet)), legible(g, kChalk * (.86f * quiet)),
                  legible(g, kDim * (1.25f * quiet))});
        // From below, since the slate may still be growing for a new row.
        y = h / 2 - pad * .5f - kFootLine * f * static_cast<float>(int{words.shared} + int{words.agents});
        const float size = kFoot * f, gap = 6 * f;
        if (words.shared) {
            y += kFootLine * f;
            const Col   ink  = legible(g, kAmber * (.72f * quiet));
            const float rest = words.sharers > 1 ? g.width(Font::GillSemi, size, moreText(words.sharers - 1)) + gap : 0;
            float       at   = x + g.text(Font::Gill, size, {x, y - 5 * f, 0}, kX, kY, ink, words.file, in * .42f) + gap;
            at += g.text(Font::Gill, size, {at, y - 5 * f, 0}, kX, kY, ink, label(Label::AlsoChangedBy)) + gap;
            at += g.text(Font::Gill, size, {at, y - 5 * f, 0}, kX, kY, ink, words.with, x + in - at - rest) + gap;
            if (words.sharers > 1)
                g.text(Font::GillSemi, size, {at, y - 5 * f, 0}, kX, kY, ink, moreText(words.sharers - 1));
        }
        if (words.agents) {
            y += kFootLine * f;
            agentTypes(c, p, {x, y - 5 * f, 0}, size, in, legible(g, {.34f, .43f, .40f, 1}));
        }
    }
    g.busy = false;
    intoScene(g, {from, p.slate - p.lean.z * (8 * p.slateK), p.lean.x * p.slateK, p.lean.y * p.slateK});
    g.claim(p.slate - p.lean.z * (8 * p.slateK), p.lean.x, p.lean.y, w / 2 * p.slateK, h / 2 * p.slateK);
}

// ------------------------------------------------------------------- the room

struct Window {
    V3 centre, sun, ax, ay;
};

// Bars, walls around the opening and leaves outside, all beyond the picture: only their
// shadows are seen.
Window drawWindow(Kiln& c)
{
    Window w;
    w.centre = {260, kBench, 700};
    w.sun    = norm({.80f, -.47f, -.37f});
    const V3 up{0, -1, 0};
    w.ay = norm(up - w.sun * dot(up, w.sun));
    w.ax = norm(cross(w.ay, w.sun));
    const Mat   black{.color = {.01f, .01f, .01f, 1}, .rough = 1};
    const Axes  a{w.ax, w.ay, w.sun};
    const V3    o    = w.centre + w.sun * 3300;
    const float left = 700, right = -1000, far = 2900;
    const auto  slab = [&](float x0, float x1, float y0, float y1) {
        c.s.box(o + w.ax * ((x0 + x1) / 2) + w.ay * ((y0 + y1) / 2), a, std::fabs(x1 - x0) / 2, std::fabs(y1 - y0) / 2, 8,
                2, black);
    };
    slab(-4200, 4200, left, left + 2600);
    slab(-4200, 4200, right - 1200, right);
    slab(-4200, -far, right, left);
    slab(far, 4200, right, left);
    for (int i = 1; i < 6; ++i) {
        const float x = lerp(-far, far, static_cast<float>(i) / 6);
        slab(x - 28, x + 28, right, left);
    }
    for (int i = 1; i < 3; ++i) {
        const float y = lerp(right, left, static_cast<float>(i) / 3);
        slab(-far, far, y - 22, y + 22);
    }
    // A branch in the wind.
    const V3 l = w.centre + w.sun * 2500;
    for (int i = 0; i < 110; ++i) {
        const auto  id = static_cast<std::uint64_t>(i) + 77;
        const float t = h01(id * 3), s = h01(id * 5) - .5f;
        const float sway = 26 * wave(c.f.t, 5.2f, t * 3) + 12 * wave(c.f.t, 2.3f, s * 9);
        const float x = -1500 + 2300 * t + sway, y = 620 - 520 * t * t + 420 * s + sway * .5f;
        const Axes  b    = a.turned(w.sun, .39f * wave(c.f.t, 3.1f, t * 20) + t * 9).turned(w.ax, .5f + s);
        const V3    at   = l + w.ax * x + w.ay * y;
        const float size = 40 + 32 * h01(id * 7), slim = size * .24f;
        c.s.box(at, b, slim, size * .72f, slim, slim, black);
        c.s.box(at, b, slim * .55f, size, slim * .55f, slim * .55f, black);
        c.s.rod(at + b.y * size, at + b.y * (size * 1.8f) + w.ay * 30, 3, 1, black);
    }
    // What rests, and what glows by itself, stands in the shadow of a shutter. It opens in
    // place: one that slides in would darken the pot beside it. Nearer to the pot it would
    // hang into the picture.
    for (const Pot& p : c.pots)
        if (p.shade > .01f)
            c.s.box(p.foot - kY * (kPotH * p.u * .55f) + w.sun * 3900, a, 235 * p.u * p.shade, 330 * p.u, 6, 2, black);
    return w;
}

void drawAir(Kiln& c, const Window& w)
{
    // Beams through the panes, behind the slates, so that nothing veils the words.
    for (int i = 0; i < 5; ++i) {
        const float x   = lerp(-1640, 1640, static_cast<float>(i) / 4);
        const V3    end = w.centre + V3{300, 0, 2900} + w.ax * (x * .45f) + w.ay * 60 - w.sun * 900;
        const V3    mid = end + w.sun * 1500, top = end + w.sun * 3400;
        const float on = .014f * (.8f + .2f * wave(c.f.t, 9, static_cast<float>(i) * 2));
        const Col   k{1.f * on, .70f * on, .40f * on, 0};
        for (const float side : {-1.f, 1.f}) {
            const V3 v = w.ay * (side * 560);
            c.f.g.quad(end, mid - end, v, k, 0, 1, 0, 0, 0);
            c.f.g.quad(mid, top - mid, v, k, 1, .8f, 0, 0, 0);
        }
    }
    Emitter e;
    e.at       = {250, 80, 700};
    e.spreadX  = {1500, 0, 0};
    e.spreadY  = {0, 520, 0};
    e.depth    = 1500;
    e.velocity = {-9, -5, 0};
    e.wander   = 26;
    e.count    = 520;
    e.life     = 9;
    e.size     = 1.9f;
    e.sizeEnd  = 1.4f;
    e.color    = {.62f, .44f, .26f, 0};
    e.colorEnd = {.4f, .3f, .2f, 0};
    e.twinkle  = .6f;
    e.seed     = 11;
    c.f.g.emit(e);
}

void drawHeat(Kiln& c, const Pot& p)
{
    const float u = p.u, heat = p.heat;
    // A weak cool light from the room, so that raw clay can be told from the dark.
    if (p.raw > .01f)
        c.lamp(p.foot + V3{-330 * u, -330 * u, -330 * u}, 520 * u, Col{.50f, .56f, .66f, 0} * p.raw);
    if (heat < .01f)
        return;
    c.lamp(p.rim() + V3{0, -10 * u, -30 * u}, 300 * u, {1.5f * heat, .045f * heat, .02f * heat, 0});
    c.lamp(p.foot + V3{-40 * u, -30 * u, -170 * u}, 210 * u, {1.1f * heat, .03f * heat, .015f * heat, 0});
    c.f.g.glow(p.rim() - kY * (4 * u), 215 * u, {.22f * heat, .012f * heat, .005f * heat, 0}, 2.2f);
    Emitter e;
    e.at       = p.rim();
    e.spreadX  = {60 * u, 0, 0};
    e.spreadY  = {0, 6, 0};
    e.depth    = 40 * u;
    e.velocity = {0, -44 * u, 0};
    e.wander   = 34 * u;
    e.count    = 34;
    e.life     = 2.6f;
    e.size     = 2.2f * u;
    e.sizeEnd  = .6f * u;
    e.stretch  = .05f;
    e.color    = {2.2f * heat, .12f * heat, .04f * heat, 0};
    e.colorEnd = {.5f * heat, .01f * heat, .004f * heat, 0};
    e.seed     = p.s->key;
    c.f.g.emit(e);
}

// ------------------------------------------------------------------- messages

const Pot* potOf(const Kiln& c, int session)
{
    for (const Pot& p : c.pots)
        if (p.index == session)
            return &p;
    return nullptr;
}

// The slates as they are seen by `cam`, and `hw`, `hh` more on each side.
std::vector<Block> slatesFrom(const Kiln& c, const Cam& cam, float hw, float hh)
{
    std::vector<Block> out;
    for (const Pot& p : c.pots) {
        // As high as they can get, or the way would change with a new row.
        const float h  = p.slateMost;
        const V3    at = p.slate - p.lean.y * ((h - p.slateH) / 2 * p.slateK);
        float       x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (const float a : {-1.f, 1.f})
            for (const float b : {-1.f, 1.f}) {
                const V3 q = seen(cam, p.lean.at(at, a * p.slateW / 2 * p.slateK, b * h / 2 * p.slateK, 0));
                x0 = std::min(x0, q.x), x1 = std::max(x1, q.x);
                y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
            }
        out.push_back({(x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2 + hw, (y1 - y0) / 2 + hh});
    }
    return out;
}

// The words of a message on a tile before the pot of the receiver.
struct Tile {
    std::vector<Text> words;
    float             w = 0, h = 0, size = 0, line = 0, pad = 0;
};

Tile tileOf(const Kiln& c, const Message& m, const Pot& to)
{
    const float f = to.font;
    Tile        t{{}, std::min(350 * f, 272 * to.size), 0, 19 * f, 23.5f * f, 15 * f};
    const int   most = std::max(2, static_cast<int>((300 * to.size - 24 * f) / t.line));
    t.words          = wrap(c.f.g.metrics(), Font::GillSemi, t.size, m.words, t.w - 2 * t.pad, std::min(most, 6));
    t.h              = t.line * static_cast<float>(t.words.size()) + 22 * f;
    return t;
}

// Where it rests, as `cam` sees it.
V3 restOf(const Cam& cam, const Pot& to, float w)
{
    const V3 b = seen(cam, to.foot);
    // Nearer than the slate, so that it moves before it when the camera turns.
    return {b.x + to.side * (108 * to.size - w / 2), b.y - 186 * to.size, 0};
}

// It is as small as the aisles between the slates need while it flies, and grows before
// the pot of the receiver. `before` are those that came earlier and may still hang there.
void drawMessage(Kiln& c, const Flying& q, float until, const std::vector<const Message*>& before)
{
    const Pot* const from = potOf(c, q.q.from);
    const Pot* const to   = potOf(c, q.q.to);
    if (!from || !to)
        return;
    const float   down = q.time.landed;
    const float   gone = sat((down - until) / .9f);
    const float   up   = q.time.launch < 0 ? q.time.charge : 1;
    const float   grown = ease(up) * (1 - in3(gone)) * std::min(from->here, to->here);
    if (grown < .02f)
        return;
    const AtLevel lit(c.f.g, flightLevel(c.f, q.q));

    const Tile  tile = tileOf(c, *q.m, *to);
    const auto& words = tile.words;
    const float f = to->font, w = tile.w, h = tile.h, size = tile.size, line = tile.line, pad = tile.pad;

    float slim = std::min(from->size, to->size), aisle = std::min(from->aisle, to->aisle);
    for (const Pot& p : c.pots) {
        slim  = std::min(slim, p.size);
        aisle = std::min(aisle, p.aisle);
    }
    const float small = std::clamp(std::min(262 * slim / w, (aisle - 48) / h), .25f, 1.f);

    // As the camera stood when it left, or the way would change while it flies.
    const Cam  cam    = camAt(c.f.t - static_cast<double>(q.q.age) / 1000);
    const V3   a = seen(cam, from->foot), end = restOf(cam, *to, w);
    V3         start{a.x + from->side * (128 * from->size - w * small / 2), a.y - 190 * from->size, 0};
    const auto blocks = slatesFrom(c, cam, w * small / 2, h * small / 2);
    // Beyond the edges of the picture there is no way either.
    const float edgeX = c.f.W / 2 - w * small / 2 - 10, edgeY = c.f.H / 2 - h * small / 2 - 10;
    auto        avoid = blocks;
    for (const float side : {-1.f, 1.f}) {
        avoid.push_back({side * (edgeX + 1000), 0, 1000, 9000});
        avoid.push_back({0, side * (edgeY + 1000), 9000, 1000});
    }
    for (const Message* m : before) {
        const Pot* const there = potOf(c, m->to);
        if (!there || there == to)
            continue;
        const Tile  o = tileOf(c, *m, *there);
        const V3    r = restOf(cam, *there, o.w);
        const Block b{r.x, r.y, (o.w + w * small) / 2 + 8, (o.h + h * small) / 2 + 8};
        avoid.push_back(b);
        if (there != from)
            continue;
        // An answer leaves from beside the tile that it answers, where no slate is.
        const float x = std::clamp(b.x - from->side * (b.hw + 12), -edgeX + 12, edgeX - 12);
        for (const V3 s : {V3{start.x, b.y - b.hh - 12, 0}, V3{x, b.y, 0}, V3{start.x, b.y + b.hh + 12, 0}})
            if (std::none_of(avoid.begin(), avoid.end(), [&](const Block& q) {
                    return std::fabs(s.x - q.x) < q.hw + 6 && std::fabs(s.y - q.y) < q.hh + 6;
                })) {
                start = s;
                break;
            }
    }
    const Way  way    = wayAround(avoid, start, end, 14, 90);
    const auto at     = [&](float u) {
        const V3 s = way.at(u);
        // Nearer than all that stands on the bench at that height of the picture.
        const float d = benchDepth(std::min(s.y + 620 * slim, 1600.f));
        return std::pair{placeAt(cam, s.x, s.y, d), (kDist + d) / kDist};
    };
    const float u          = q.time.head;
    const auto [mid, deep] = at(u);
    const float open       = ease((u - .90f) / .10f);
    const float k          = deep * grown * lerp(small, 1, open);
    const float tumble     = std::sin(u * kPi);
    const float knock      = down >= 0 ? ringing(down, 3.2f, 3.4f) : 0;
    const Axes  x          = Axes{}
                       .turned(kX, -.28f + .06f * tumble + .07f * knock)
                       .turned(kY, .06f * tumble)
                       .turned(kZ, -.025f * tumble + .02f * knock);

    // A pale tile with a dark glazed field for the words.
    c.s.box(mid, x, w / 2 * k, h / 2 * k, 8 * k, 7 * k,
            {.color = {.66f, .60f, .49f, 1}, .rough = .5f, .emit = .5f, .kind = 7}, true);
    c.s.box(mid - x.z * (7 * k), x, (w / 2 - 6) * k, (h / 2 - 6) * k, 3 * k, 2 * k,
            {.color = {.014f, .030f, .034f, 1}, .rough = .5f}, true);
    const float shine = grown * (down < 0 ? 1 : 1 - ease(down / 1.5f));
    if (shine > .01f)
        c.lamp(mid - x.z * (120 * k), 220 * k, Col{.9f, .66f, .38f, 0} * shine);

    const std::size_t first = c.f.g.inst.size();
    // Takes the lamp's light off the writing.
    c.f.g.rect({0, 0, 0}, kX, kY, w / 2 - 9, h / 2 - 9, 3, 0, {.008f, .014f, .016f, 0}, 1, .88f);
    for (std::size_t i = 0; i < words.size(); ++i)
        c.f.g.text(Font::GillSemi, size, {-w / 2 + pad, -h / 2 + 11 * f + line * (static_cast<float>(i) + .76f), 0}, kX, kY,
                   {.95f, .88f, .74f, 1}, words[i], w - 2 * pad);
    intoScene(c.f.g, {first, mid - x.z * (12 * k), x.x * k, x.y * k});
    c.f.g.claim(mid - x.z * (12 * k), x.x, x.y, w / 2 * k, h / 2 * k);

    // Drops of wet slip that follow it, never in front of its words.
    if (q.time.launch < 0 || down > .5f)
        return;
    const V3 s0 = seen(cam, mid);
    for (int i = 0; i < 18; ++i) {
        const auto  id   = q.m->key + static_cast<Key>(i) * 131;
        const float lag  = (90 + 17 * static_cast<float>(i)) / std::max(way.length, 400.f);
        const float late = std::max(down, 0.f);
        if (u - lag <= .02f)
            continue;
        const auto [p, z] = at(u - lag);
        const V3 d  = p + V3{(h01(id) - .5f) * 60, (h01(id * 3) - .5f) * 44 + 90 * lag + 200 * late * late, h01(id * 7) * 40} * z;
        const V3 s1 = seen(cam, d);
        if (std::fabs(s0.x - s1.x) < w * k / deep / 2 + 14 && std::fabs(s0.y - s1.y) < h * k / deep / 2 + 14)
            continue;
        const float r = (11 - .45f * static_cast<float>(i)) * z * (1 - 2 * late);
        // Only over wood and clay.
        if (std::any_of(blocks.begin(), blocks.end(), [&](const Block& o) {
                return std::fabs(s1.x - o.x) < o.hw - w * small / 2 + 14 && std::fabs(s1.y - o.y) < o.hh - h * small / 2 + 14;
            }))
            continue;
        c.s.ball(d, r, {.color = {.62f, .55f, .44f, 1}, .rough = .12f, .shadow = false});
    }
}

void drawMessages(Kiln& c)
{
    constexpr float        kStays = 5.2f, kGoes = 6.4f;
    constexpr std::int64_t kApart = 9500;   // longer than one takes from its start to its end
    // Those that are over still count for the ways of those that left soon after them.
    const std::vector<Flying> all = flying(c.f, kGoes + static_cast<float>(kApart) / 1000);
    for (const Flying& q : all) {
        if (q.time.landed > kGoes)
            continue;
        // One that comes later to the same pot takes the place.
        float                       until = kStays;
        std::vector<const Message*> before;
        for (const Flying& o : all) {
            if (o.q.to == q.q.to && o.q.age < q.q.age)
                until = std::min(until, static_cast<float>(q.q.age - o.q.age) / 1000 - 1.1f);
            if (o.q.age > q.q.age && o.q.age - q.q.age < kApart)
                before.push_back(o.m);
        }
        drawMessage(c, q, until, before);
    }
}

// ------------------------------------------------------------------- the picture

void light(Kiln& c)
{
    c.f.style.vignette   = .55f;
    c.f.style.bloom      = .11f;
    c.f.style.aberration = 0;
    c.f.style.fogLen     = 1e7f;
    c.f.style.blur       = 0;

    Studio& l    = c.s.studio;
    l.sun        = {.80f, -.47f, -.37f};
    l.sunColor   = {4.6f, 3.45f, 2.25f};
    l.sunSize    = 2.4f;
    l.sky        = {.075f, .086f, .112f};
    l.ground     = {.040f, .027f, .017f};
    l.centre     = {400, 100, 1300};
    l.radius     = 3400;
    l.aoRadius   = 90;
    l.box[0]     = {norm({.80f, -.50f, -.40f}), .34f, {5.0f, 3.7f, 2.4f, 0}, .06f};
    l.box[1]     = {norm({-.8f, -.35f, -.3f}), .30f, {.10f, .13f, .19f, 0}, .3f};
    l.fog        = {.020f, .015f, .011f};
    l.fogStart   = 2400;
    l.fogLen     = 5200;
}

Col glazeOf(const Session& s)
{
    static constexpr std::array<unsigned, 8> kGlaze{0x7ea48c, 0x8a5a48, 0xc6bda8, 0x5d7c86,
                                                    0x2d5390, 0xb9a98c, 0x2f7f80, 0x5a6640};
    return s.context > .8f ? Col{.62f, .33f, .045f, 1} : hex(kGlaze[hashOf(s.key) % kGlaze.size()]);
}

void draw(Frame& f)
{
    Kiln      c{f, solids(f), f.g.scale(), beats(f.scene, f.now), {}};
    const Cam cam = camAt(f.t);
    camera(f, kDist, cam.at, cam.yaw, cam.pitch);
    light(c);
    place(c);

    c.s.box({0, kBench + 60, 900}, Axes{}, 4200, 60, 2350, 8, {.color = {.1f, .07f, .05f, 1}, .rough = .5f, .kind = 2}, true);
    c.s.box({0, -900, 3560}, Axes{}, 5200, 2600, 30, 4, {.color = {.115f, .094f, .074f, 1}, .rough = .9f, .kind = 3}, true);
    const Window window = drawWindow(c);
    drawAir(c, window);

    // Without a session one wheel stands in the light and rests.
    float empty = 1;
    for (const Pot& p : c.pots)
        empty = std::min(empty, 1 - p.here);
    if (empty > .02f) {
        const V3    at{0, kBench, benchZ(.21f * f.H)};
        const float k = 1 / seen(Cam{}, at).z;
        drawWheel(c, at + kX * (.13f * f.W * k), 1.7f * k * empty, 0, .37f);
    }

    for (Pot& p : c.pots) {
        const AtLevel lit(f.g, f.level(p.index));
        const float   seed  = h01(p.s->key);
        const Col     glaze = glazeOf(*p.s);
        drawWheel(c, p.floor, p.u, p.spin, seed);
        drawPot(c, p, glaze, seed);
        drawHeat(c, p);
        slateBody(c, p);
        drawCups(c, p, glaze);
    }
    for (const Pot& p : c.pots) {
        const AtLevel lit(f.g, f.level(p.index));
        drawSlate(c, p);
    }
    drawMessages(c);

    // Those that found no pot are counted.
    int more = 0;
    for (const Session& s : f.scene.sessions)
        if (const Place* p = f.layout.session(s.key); p && !s.life.goneMs && p->v[kSize] <= 0)
            ++more;
    if (more > 0) {
        const float       size = 26, w = f.g.width(Font::GillSemi, size, moreText(more));
        const std::size_t from = f.g.inst.size();
        f.g.text(Font::GillSemi, size, {f.W / 2 - 30 - w, f.H / 2 - 24, 0}, kX, kY, kChalk, moreText(more));
        f.g.pin(from);
        f.g.overlay(from);
    }
    stream(f, {.85f, .58f, .26f, 1}, {.70f, .64f, .55f, 1});
}

} // namespace

const Look kKiln{"kiln",
                 L"Kiln",
                 {},
                 layout,
                 draw,
                 kBg_kiln,
                 {.solid = kSolid_kiln, .glass = kGlass_kiln, .vsSolid = kVsSolid_kiln, .vsShadow = kVsShadow_kiln}};

} // namespace cx::wet
