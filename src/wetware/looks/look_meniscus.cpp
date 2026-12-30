#include "draw/kit.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBake_meniscus.h"
#include "kBg_meniscus.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// Meniscus: every session is a drop of black ferrofluid in a shallow mould of a pale plate,
// seen from above. The calls of its last hour stand up in it as spikes, the newest in the
// middle, and its subagents are small drops that touch it. Liquid and plate are ray marched
// in meniscus/bg.hlsl. Here are the places, the heights, and the words printed on the plate.
namespace cx::wet {
namespace {

constexpr float kWide = 2940, kHigh = 1848;   // the picture that all lengths are made for
constexpr float kDist = 2600, kPitch = .985f;
constexpr float kText = 14.6f;                // smallest letters, in pixels at 100 percent
constexpr float kGap  = 45;                   // from a drop to words, on either side
constexpr float kLampX = 1.15f, kLampY = 1.21f;   // the light on words, against half their size
constexpr float kLampR = .87f;                // the light on a drop, against its mould
constexpr float kLift  = .25f;                // how much brighter than without dimming it is in a lamp
constexpr float kShadeX = 1.6f, kShadeY = 1.8f;   // a shade, against the words
constexpr float kDeeper = .80f;               // see deeper()
constexpr float kTurns  = .04f;               // part of a line that is between two inks, see print()
constexpr float kBrim = 1.09f;               // how far a full one stands over its mould

// The smallest panels there are: the words of a session count as its terminal, and the look
// finds room for them by itself.
constexpr PanelSize kSize{400, 60, 60, 60, 14.6f, 19.5f, 30, 7, 7, 1, 1, 1};

// ------------------------------------------------------------------- places

// What Place::v holds for a session.
enum { kR, kName, kRow, kLines, kWordsX, kWordsW, kCellW, kCellH };

// The still camera: the place at height `up` over the plate that is seen at this point of
// the picture, and how large a unit is there.
struct Ground {
    V3    p;
    float k = 1;
};
Ground groundAt(float sx, float sy, float up = 0)
{
    const float cp = std::cos(kPitch), sn = std::sin(kPitch);
    const auto  back = [&](V3 q) { return V3{q.x, q.y * cp + q.z * sn, -q.y * sn + q.z * cp}; };
    const V3    eye = back({0, 0, -kDist}), d = back({sx, sy, kDist});
    const float t = (-up - eye.y) / d.y;
    return {eye + d * t, 1 / t};
}

// Where the plate ends at the back, in the still picture. The stream of calls is above it.
float backEdge(float H, float stream) { return -H / 2 + stream + 66; }

float lineOf(float row) { return row * 1.335f; }
float stateSize(float row) { return row * 1.16f; }
int   namesFor(float lines) { return lines > 1.5f ? 2 : 1; }
float highOf(float name, float row, float lines)
{
    return static_cast<float>(namesFor(lines)) * name * 1.06f + stateSize(row) * 1.45f + lines * lineOf(row);
}

struct Grid {
    int cols = 1, rows = 1;
};
Grid gridFor(int n, float W, float H)
{
    Grid  best;
    float most = 0;
    // Among many the words get narrow first.
    const float shape = n > 9 ? 1.85f : 1.6f;
    for (int rows = 1; rows <= n; ++rows) {
        const int   cols = (n + rows - 1) / rows;
        const float s    = std::min(W / static_cast<float>(cols) / shape, H / static_cast<float>(rows));
        if (s > most) {
            most = s;
            best = {cols, rows};
        }
    }
    return best;
}

bool placeSessions(LayoutTask& task, Layout& out)
{
    const int n = static_cast<int>(task.sessions.size());
    if (n == 0)
        return true;
    const float W = out.W / out.scale, H = out.H / out.scale;
    const float x0 = -W / 2 + 380, x1 = W / 2 - 112;
    const float y0 = backEdge(H, task.streamH() / out.scale) + 34, y1 = H / 2 - 66;
    const Grid  grid = gridFor(n, x1 - x0, y1 - y0);
    const float least = kText * task.ui / out.scale * task.floor;
    const float ch    = (y1 - y0) / static_cast<float>(grid.rows);
    const float full  = (x1 - x0) / static_cast<float>(grid.cols);
    bool        fits  = true;

    std::size_t i = 0;
    for (int r = 0; r < grid.rows; ++r) {
        const float down  = static_cast<float>(r) / static_cast<float>(std::max(grid.rows - 1, 1));
        const float front = grid.rows == 1 ? 1 : lerp(.94f, 1.05f, down);
        // The rows at the back have fewer: they are narrower there.
        const int   more = n % grid.rows;
        const int   cols = n / grid.rows + (r >= grid.rows - more ? 1 : 0);
        const float cw   = (x1 - x0) / static_cast<float>(std::max(cols, 1));
        for (int c = 0; c < cols; ++c, ++i) {
            const Session& s    = task.scene.sessions[static_cast<std::size_t>(task.sessions[i])];
            const float    row  = std::max(n <= 2 ? 17.f : kText, least);
            const float    wish = std::min(.48f * full, 30 * row);
            Place          p;
            p.key       = s.key;
            p.v[kRow]   = row;
            p.v[kR]     = std::min({(full - wish - 2 * kGap) / (1 + kBrim), .37f * ch, 400.f}) * front;
            // What fits beside it in the narrowest row decides about the size of all names.
            const float beside = cw - (1 + kBrim) * p.v[kR] - 2 * kGap;
            p.v[kWordsX] = kBrim * p.v[kR] + kGap;
            p.v[kWordsW] = std::min(beside, 34 * row);
            p.v[kName]   = std::max(std::clamp((beside - cw + full) * .068f, 21.f, 38.f), row * 1.3f);
            p.v[kCellW]  = cw;
            p.v[kCellH]  = ch;

            // As many rows as there is room for, up to a number that still looks calm.
            const float room  = ch - 74;
            float       lines = n <= 2 ? 7.f : 5.f;
            while (lines > 0 && highOf(p.v[kName], row, lines) > room)
                --lines;
            p.v[kLines] = lines;
            fits = fits && highOf(p.v[kName], row, lines) <= room && p.v[kWordsW] > 11 * row && p.v[kR] > 26;

            const float used = (1 + kBrim) * p.v[kR] + 2 * kGap + p.v[kWordsW];
            const float loose = std::max(cw - used, 0.f);
            // One row alone would hang on a line.
            const float swing = grid.rows == 1 && cols > 1 ? (c % 2 ? -.075f : .075f) * ch : (h01(s.key) - .5f) * 12;
            p.x  = x0 + cw * static_cast<float>(c) + loose * .5f + kGap + p.v[kR];
            p.y  = y0 + ch * (static_cast<float>(r) + .5f) + swing;
            p.hw = p.v[kR];
            p.hh = p.v[kR] * std::sin(kPitch);
            p.w  = 2 * p.hw;
            p.h  = 2 * p.hh;
            out.sessions.push_back(p);
        }
    }
    return fits;
}

// The angle of a small drop at its large one, from the right and towards the viewer. Words
// are at the right and those of the neighbour at the left, so all of them are in front, and
// more than six also behind. From slot 12 on a second ring.
float slotAngle(int slot)
{
    static constexpr std::array<float, 6> kTurn{.18f, -.20f, .56f, -.58f, .92f, -.94f};
    const int in = slot % 12;
    return (in < 6 ? kPi / 2 : -kPi / 2) + kTurn[static_cast<std::size_t>(in % 6)];
}

bool layout(LayoutTask& task, Layout& out)
{
    // One size of things for all numbers of sessions. What changes is how many units a session
    // gets.
    out.scale = std::min(task.W / kWide, task.H / kHigh);
    bool fits = true;
    if (task.previous) {
        for (const int i : task.sessions)
            if (const Place* p = task.previous->session(task.scene.sessions[static_cast<std::size_t>(i)].key))
                out.sessions.push_back(*p);
    } else {
        fits = placeSessions(task, out);
    }
    task.atFloor = !fits;

    // Which slots are taken, by session.
    std::vector<std::vector<char>> taken(task.scene.sessions.size());
    if (task.previous)
        for (const Agent& a : task.scene.agents)
            if (const Place* p = task.previous->panel(a.key)) {
                auto&      t = taken[static_cast<std::size_t>(a.session)];
                const auto k = static_cast<std::size_t>(p->v[1] + .5f);
                if (t.size() <= k)
                    t.resize(k + 1);
                t[k] = 1;
            }

    for (const Wanted& w : task.wanted) {
        const Place* s = out.session(task.scene.sessions[static_cast<std::size_t>(w.session)].key);
        if (!s)
            continue;
        const Place* was = task.previous ? task.previous->panel(w.key) : nullptr;
        Place        p   = placeFor(w);
        if (was) {
            p      = *was;
            p.rows = std::max(p.rows, w.rows);
        } else if (w.kind == PanelKind::Agent) {
            auto&       t = taken[static_cast<std::size_t>(w.session)];
            std::size_t k = 0;
            while (k < t.size() && t[k])
                ++k;
            if (k == t.size())
                t.push_back(0);
            t[k]    = 1;
            p.v[0]  = slotAngle(static_cast<int>(k));
            p.v[1]  = static_cast<float>(k);
            p.x     = s->x + std::cos(p.v[0]) * s->v[kR] * 1.1f;
            p.y     = s->y + std::sin(p.v[0]) * s->v[kR] * 1.1f * std::sin(kPitch);
        } else {
            p.x = s->x + s->v[kWordsX] + s->v[kWordsW] / 2;
            p.y = s->y;
        }
        out.panels.push_back(p);
    }
    return fits;
}

// ------------------------------------------------------------------- drawing

float since(std::int64_t at, std::int64_t now) { return at == 0 ? 1e5f : static_cast<float>(now - at) / 1000; }

// Calls in each minute, newest first, shared between neighbours so that nothing jumps.
std::array<float, 60> hourOf(const Session& s, std::int64_t now)
{
    std::array<float, 60> n{};
    for (const std::int64_t at : s.calls) {
        if (at > now)
            continue;
        const float sec = since(at, now), grow = sat(sec / .4f), a = std::max(sec / 60 - .5f, 0.f);
        if (a >= 60)
            continue;
        const auto  k = static_cast<std::size_t>(a);
        const float f = a - static_cast<float>(k);
        if (k < 60)
            n[k] += (1 - f) * grow;
        if (k + 1 < 60)
            n[k + 1] += f * grow;
    }
    return n;
}

struct Small {
    float x = 0, z = 0, r = 0, h = 0;
};

class Picture1 {
public:
    explicit Picture1(Frame& f)
        : f_(f), s_(solids(f)), t_(static_cast<float>(f.t)), beats_(beats(f.scene, f.now)), flying_(flying(f, 4))
    {
        std::erase_if(flying_, [&](const Flying& m) { return !placeOf(m.q.from) || !placeOf(m.q.to); });
    }

    void draw()
    {
        const float H = f_.H, W = f_.W;
        Style&      k = f_.style;
        // It goes around slowly on a closed path.
        camera(f_, kDist, {22 * wave(f_.t, 32, 2.0f), 0, 0}, .050f * wave(f_.t, 32, .3f),
               kPitch + .018f * wave(f_.t, 32, 1.3f), .004f * wave(f_.t, 32, 2.6f));
        k.fullBackground = true;
        k.vignette       = .22f;
        k.bloom          = .022f;   // more would put a veil of the plate over the ink

        const float  back = backEdge(H, LayoutTask::kStreamH * f_.layout.ui / f_.g.scale());
        const Ground edge = groundAt(0, back);

        std::vector<int> here;
        for (std::size_t i = 0; i < f_.scene.sessions.size(); ++i)
            if (placeOf(static_cast<int>(i)) && since(f_.scene.sessions[i].life.goneMs, f_.now) * goes(i) < kSinks)
                here.push_back(static_cast<int>(i));

        const auto n     = here.size();
        const int  tiles = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<float>(n)))));
        // About the same number of texels for one drop as for many.
        const int tile = std::clamp(2048 / tiles, 128, 1280);

        std::vector<Vec4> head(3 + n * 8), tail;
        const auto        base = static_cast<float>(head.size());
        for (std::size_t j = 0; j < n; ++j)
            drop(here[j], &head[3 + j * 8], tail, base);
        const float air = base + static_cast<float>(tail.size());
        const int   m   = inTheAir(tail);
        head[0] = {static_cast<float>(n), static_cast<float>(tiles), static_cast<float>(tile), static_cast<float>(m)};
        head[1] = {-W / 2 + 270, edge.p.z, W / 2, air};
        head[2] = {f_.levels.empty() ? 0.f : 1.f, f_.inBackground(inLamp()), back, deeper()};
        s_.push(head);
        s_.push(tail);
        if (n > 0)
            s_.bakes[0] = {tiles * tile, tiles * tile, 0, false};

        for (const int i : here)
            words(i);
        stream(f_, {.86f, .84f, .78f, 0}, {.60f, .60f, .58f, 0});
    }

private:
    static constexpr float kSinks = 1.6f;   // seconds until a drop that leaves is gone

    float goes(std::size_t i) const { return f_.scene.sessions[i].life.goneMs ? 1.f : 0.f; }

    const Place* placeOf(int session) const
    {
        return f_.layout.session(f_.scene.sessions[static_cast<std::size_t>(session)].key);
    }

    // From 0 to 1 as it comes and back as it goes: liquid is slower than words.
    float there(const Life& l) const
    {
        float a = l.bornMs == 0 ? 1.f : ease(since(l.bornMs, f_.now) / 1.3f);
        if (l.goneMs != 0)
            a *= 1 - ease(since(l.goneMs, f_.now) / kSinks);
        return a;
    }

    void drop(int i, Vec4* out, std::vector<Vec4>& tail, float base)
    {
        const Session& s    = f_.scene.sessions[static_cast<std::size_t>(i)];
        const Place&   p    = *placeOf(i);
        const Ground   g    = groundAt(p.x, p.y);
        const float    R    = p.v[kR] / g.k, unit = R / 170;
        const float    life = there(s.life);
        const float    q    = s.context;
        const float    full = q < 0 ? .86f : q <= .8f ? .66f + .32f * q / .8f : 1.02f + (std::min(q, 1.f) - .8f) * .75f;
        const float    fill = R * full * std::sqrt(life);
        const float turn = smooth(0, 1.4f, since(s.stateMs, f_.now));
        const auto  calm = [](State x) {
            return x == State::Idle ? 0.f : x == State::Awaiting ? .52f : x == State::NeedsYou ? .80f : 1.f;
        };
        const float level = lerp(calm(s.before), calm(s.state), turn) * life;

        float into = 99, from = 99, charge = 0;
        for (const Flying& m : flying_) {
            if (m.q.to == i && m.time.landed >= 0)
                into = std::min(into, m.time.landed);
            if (m.q.from == i) {
                if (m.time.launch >= 0)
                    from = std::min(from, m.time.launch);
                else
                    charge = std::max(charge, m.time.charge);
            }
        }

        const float at = base + static_cast<float>(tail.size());
        float       top = spikes(s, i, level, unit, into, from, charge, tail);

        // Subagents: small drops that touch it.
        std::vector<Small> small;
        for (const int a : agentsOf(f_.scene, i))
            if (const Place* o = f_.layout.panel(f_.scene.agents[static_cast<std::size_t>(a)].key))
                small.push_back(agent(f_.scene.agents[static_cast<std::size_t>(a)], *o, g.p, fill, unit, level));
        const float wet = fill * (1 + .035f * ringing(into, 1.6f, 1.5f) - .05f * hit(from, .1f, 1.4f));

        // What its tile has to show: the liquid, and around it as far as it glows and shades.
        const float wide = std::clamp(unit, .55f, 1.25f), rim = 66 * wide + 4;
        const float r1   = wet * 1.055f;
        float       x0 = g.p.x - r1, x1 = g.p.x + r1, z0 = g.p.z - r1, z1 = g.p.z + r1;
        for (const Small& a : small) {
            x0 = std::min(x0, a.x - a.r), x1 = std::max(x1, a.x + a.r);
            z0 = std::min(z0, a.z - a.r), z1 = std::max(z1, a.z + a.r);
            top = std::max(top, a.h);
        }
        x0 -= rim, x1 += rim, z0 -= rim, z1 += rim;

        const float deep = lerp(s.before == State::Idle ? 11.f : 17.f, s.state == State::Idle ? 11.f : 17.f, turn)
                         * unit * std::max(life, .05f);
        const float open  = s.state == State::Awaiting ? turn : s.before == State::Awaiting ? 1 - turn : 0.f;
        // Two lamps over it while something is dimmed, one for the words and one for the drop. One
        // for both would have to be so large that it lights the plate between the rows as well.
        const float above = (f_.level(i) - f_.quiet) / std::max(1 - f_.quiet, .01f);
        const float lamp  = f_.levels.empty() ? 0.f : sat(above) * life;
        const float half  = p.v[kWordsW] / 2;
        const float rows  = tallOf(s, p) / 2;
        // Where the rows are far apart its edge is softer.
        const float spare = std::max(p.v[kCellH] / 2 - rows, 0.f);
        const Vec4  pool{p.x + p.v[kWordsX] + half, p.y, half * kLampX, rows * kLampY + .1f * spare};
        const Vec4  body{p.x, p.y, kBrim * p.v[kR] * kLampR, kBrim * p.hh * kLampR};
        // Without a lamp it has a shade over its words that keeps the light of the neighbours off
        // them. It ends over the drops at both sides, where nothing is to be read.
        const Vec4 cap{p.x + p.v[kWordsX] + half * .9f, p.y, half * kShadeX, rows * kShadeY + 20};
        lamps_.push_back({pool, body, cap, lamp, life - lamp});

        out[0] = {g.p.x, g.p.z, R, wet};
        out[1] = {deep, red(s, i) * life, open, smooth(.785f, .815f, q)};
        out[2] = {at, at + 15, static_cast<float>(small.size()), h01(s.key)};
        out[3] = {x0, z0, x1 - x0, z1 - z0};
        // Spikes of neighbours add up a little.
        out[4] = {top * 1.25f + deep * 1.25f + 2, lamp, wide, life};
        out[5] = pool;
        out[6] = cap;
        out[7] = body;
        for (const Small& a : small)
            tail.push_back({a.x, a.z, a.r, a.h});
    }

    // How high the words of a session are, with the lines that its name needs.
    float tallOf(const Session& s, const Place& p) const
    {
        const int  most  = namesFor(p.v[kLines]);
        const auto names = wrap(f_.g.metrics(), Font::SansSemi, p.v[kName], s.name, p.v[kWordsW], most);
        return highOf(p.v[kName], p.v[kRow], p.v[kLines])
             + (static_cast<float>(names.size()) - static_cast<float>(most)) * p.v[kName] * 1.06f;
    }

    // How bright the plate is at a point of it, 1 without dimming: pools() in bg.hlsl.
    float lightAt(V3 p) const
    {
        if (f_.levels.empty())
            return 1;
        const float k = kDist / (kDist + p.z * std::cos(kPitch));
        const float x = p.x * k, y = -p.z * std::sin(kPitch) * k;
        const auto  r2 = [&](const Vec4& e) {
            const float qx = (x - e.x) / e.z, qy = (y - e.y) / e.w;
            return qx * qx + qy * qy;
        };
        float dark = 1, open = 1;
        for (const Lamp& l : lamps_) {
            const float a = r2(l.pool), b = r2(l.body);
            dark *= (1 - l.much * std::exp(-.2f * a * a)) * (1 - l.much * std::exp(-.2f * b * b));
            open *= 1 - l.shade * std::exp(-std::pow(r2(l.cap), 2.5f));
        }
        return lerp(f_.quiet * (1 - deeper()), inLamp(), (1 - dark) * open);
    }

    // How much darker than the rest of the dimmed picture the plate is away from the lamps. It is
    // the palest thing in the picture, and light words have to stand out from it.
    float deeper() const { return kDeeper * (1 - f_.quiet); }
    // The light in the middle of a lamp. What is more than 1 makes up for its soft edge.
    float inLamp() const { return 1 + kLift * (1 - f_.quiet); }

    // Which ink the words of a session need, 1 for the dark one and 0 for the light one, and one
    // for all of them. In between is only while the light changes, see print().
    float inkOn(const Place& p) const
    {
        if (f_.levels.empty())
            return 1;
        const float tall = highOf(p.v[kName], p.v[kRow], p.v[kLines]);
        float       low = 1, high = 0;
        for (int k = 0; k < 15; ++k) {
            const float x = p.x + p.v[kWordsX] + p.v[kWordsW] * static_cast<float>(k % 5) / 4;
            const float m = lightAt(groundAt(x, p.y + tall * (static_cast<float>(k / 5) / 2 - .5f)).p);
            low = std::min(low, m), high = std::max(high, m);
        }
        // Contrast is a ratio, with .05 added to both sides. The lit plate has about .27.
        const float ground = std::sqrt((.27f * low + .05f) * (.27f * high + .05f));
        return smooth(.122f, .152f, ground);
    }

    float red(const Session& s, int i) const
    {
        if (s.state != State::NeedsYou)
            return 0;
        const float wait = sinceWait(f_, i);
        const float beat = std::pow(.5f + .5f * std::sin(t_ * kTau / 2.8f + static_cast<float>(i) * .7f), 1.6f);
        return over(wait / .8f, 1.1f) * (.62f + .50f * beat) + (wait < 60 ? .8f * hit(wait, .1f, 2.f) : 0.f);
    }

    // The heights of the sixty spikes. Returns the highest.
    float spikes(const Session& s, int i, float level, float unit, float into, float from, float charge,
                 std::vector<Vec4>& tail) const
    {
        std::vector<Beat> calls;
        for (const Beat& e : beats_)
            if (e.session == i && e.age <= 4 && e.kind == EventKind::CallStarts)
                calls.push_back(e);

        const auto            hour = hourOf(s, f_.now);
        std::array<float, 60> h{};
        float                 top = 0;
        for (std::size_t k = 0; k < 60; ++k) {
            const float x = static_cast<float>(k), r = std::sqrt((x + .5f) / 60);   // 0 to 1 from the middle
            float       a = (7.f + 74 * (1 - std::exp(-hour[k] / 5.f))) * level;
            a *= 1 + .07f * std::sin(t_ * 1.3f + x * 1.9f + static_cast<float>(i)) + .05f * std::sin(t_ * .62f - r * 5);
            for (const Beat& e : calls) {
                const float front = e.age * .95f - r, much = e.room * e.flash * level;   // the wave runs outward
                a += much * 36 * std::exp(-front * front * 90) * std::exp(-e.age);
                a += much * 13 * std::exp(-e.age * 1.7f) * std::sin((e.age * 3.1f - r * 2.2f) * kTau)
                   * sat(front + .1f);
                if (k == 0)
                    a += much * 58 * hit(e.age, .06f, 2.6f);
            }
            if (into < 5) {
                const float front = into * .8f - r;
                a += 46 * std::exp(-front * front * 60) * std::exp(-into * .8f)
                   + 10 * std::sin((into * 2.4f - r * 2) * kTau) * std::exp(-into * 1.3f) * sat(front + .1f);
            }
            if (from < 5)
                a *= 1 - .55f * std::exp(-from * 2.f) * (1 - r);
            // It rises in the middle before a drop leaves.
            a += charge * charge * 60 * std::exp(-r * r * 26);
            h[k] = std::clamp(a, 0.f, 128.f) * unit;
            top  = std::max(top, h[k]);
        }
        for (std::size_t k = 0; k < 60; k += 4)
            tail.push_back({h[k], h[k + 1], h[k + 2], h[k + 3]});
        return top;
    }

    // It stretches out of the large drop when it is born and runs back into it at the end.
    Small agent(const Agent& g, const Place& o, V3 middle, float fill, float unit, float level) const
    {
        const float born  = g.life.bornMs == 0 ? 1.f : over(since(g.life.bornMs, f_.now) / 1.1f, 1.2f);
        const float left  = g.life.goneMs == 0 ? 1.f : 1 - ease(since(g.life.goneMs, f_.now) / .9f);
        const float out   = born * left;
        const float phase = 6 * h01(g.key + 2);
        const float a     = o.v[0] + .03f * std::sin(t_ * .5f + phase);
        const float r     = (g.running ? 23.f + 4 * h01(g.key) : 16.f) * unit;
        const float swing = std::sin(t_ * (.55f + .25f * h01(g.key + 1)) + phase);
        const float ring  = std::floor(o.v[1] / 12 + .01f) * 46;
        const float apart = ring + (g.running ? 19.f + 6 * swing : 32.f + 2 * swing);
        const float off   = fill + apart * unit * out - r * (1 - out);
        const float call  = hit(since(g.lastCallMs, f_.now), .08f, 1.4f);
        const float high  = g.running ? 30 + 6 * std::sin(t_ * 1.7f + phase) + 26 * call : 2.f;
        return {middle.x + std::cos(a) * off, middle.z - std::sin(a) * off, r * std::clamp(out, .05f, 1.1f),
                high * (g.running ? level : 1) * unit * std::min(out, 1.f)};
    }

    // ------------------------------------------------------------------- messages

    // Where words may be, at rest. It does not depend on what is written now, so that a drop on
    // its way never changes its mind.
    std::vector<Block> written() const
    {
        std::vector<Block> out;
        for (const Place& p : f_.layout.sessions)
            out.push_back({p.x + p.v[kWordsX] + p.v[kWordsW] / 2, p.y, p.v[kWordsW] / 2,
                           highOf(p.v[kName], p.v[kRow], p.v[kLines]) / 2});
        const float top = LayoutTask::kStreamH * f_.layout.ui / f_.g.scale();
        out.push_back({0, -f_.H / 2 + top / 2, f_.W, top / 2});
        return out;
    }

    int inTheAir(std::vector<Vec4>& tail) const
    {
        std::vector<Block> blocks;
        int                n = 0;
        for (const Flying& m : flying_) {
            if (m.time.launch < 0 || m.time.landed >= 0)
                continue;
            if (blocks.empty())
                blocks = written();
            const Place &a = *placeOf(m.q.from), &b = *placeOf(m.q.to);
            const Way    way = wayAround(blocks, {a.x, a.y, 0}, {b.x, b.y, 0}, 30, 130);
            const float  top = std::min(150.f, way.length * .22f);
            // On the way in the picture that crosses no words, lifted off the plate along the
            // line of sight.
            const auto at = [&](float x) {
                x = sat(x);
                const V3 s = way.at(x);
                V3       p = groundAt(s.x, s.y, 50 * (1 - x) + 26 * x + top * 4 * x * (1 - x)).p;
                p.y        = -p.y;
                return p;
            };
            const float x = m.time.head, big = std::clamp(.18f * std::min(a.v[kR], b.v[kR]), 17.f, 32.f);
            const float step = std::min(.02f, 24 / std::max(way.length, 1.f));
            const V3    dir  = norm(at(x + step) - at(x - step));
            // The small ones follow at the same distance on long ways and short ones.
            constexpr std::array<float, 4> kBehind{0, 46, 82, 114}, kPart{1, .46f, .30f, .20f};
            std::array<Vec4, 4>            ball;
            V3                             low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
            for (std::size_t k = 0; k < 4; ++k) {
                const float u = x - kBehind[k] * big / 31 / std::max(way.length, 1.f);
                const V3    p = at(u);
                ball[k] = {p.x, p.y, p.z,
                           u <= .01f ? 0.f : big * kPart[k] * (1 + .06f * std::sin(t_ * 21 + static_cast<float>(k)))};
                low  = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            const V3 mid = (low + high) * .5f;
            tail.insert(tail.end(), ball.begin(), ball.end());
            tail.push_back({dir.x, dir.y, dir.z,
                            1.18f + .22f * std::cos(m.time.launch * 13) * std::exp(-m.time.launch * 2)});
            tail.push_back({mid.x, mid.y, mid.z, len(high - low) / 2 + big * 1.6f});
            ++n;
        }
        return n;
    }

    // ------------------------------------------------------------------- words

    // The pen for the words of one session.
    struct Print {
        V3    o, ux, uy;
        float px    = 1;       // a unit of the picture on the plate
        bool  twice = false;   // see print()
        float ink   = 1;       // see inkOn()
        V3    at(float x, float y) const { return o + ux * (x * px) + uy * (y * px); }
    };

    // Dark ink on the lit plate. Where the plate gets dark the ink has to turn light: such
    // words are printed twice, below in the color of the lit plate, where nobody sees them,
    // and on top in the dark ink, which goes away with the light. That runs through the lines
    // letter by letter: halfway between the inks a letter looks like the plate, and never more
    // than one or two of a line do.
    float print(const Print& p, Font font, float size, V3 at, Col dark, const Text& t, float w, float share = 1) const
    {
        Canvas&     g   = f_.g;
        const float lit = g.level;
        if (p.twice) {
            const Col pale = Col{.30f, .29f, .27f, 0} * (dark.a / std::max(lit, .05f)) + Col{0, 0, 0, dark.a};
            // On a plate that is less than lit it would shine through the dark ink.
            const float       hide = f_.levels.empty() ? 0 : sat((1 - f_.quiet) * 5);
            const std::size_t from = g.inst.size();
            g.text(font, size * p.px, at, p.ux, p.uy, pale, t, w * p.px, share);
            const std::size_t half = g.inst.size();
            const float       wide = g.text(font, size * p.px, at, p.ux, p.uy, dark, t, w * p.px, share) / p.px;
            if (!f_.levels.empty())
                for (std::size_t k = from; k < g.inst.size(); ++k) {
                    Inst&       q    = g.inst[k];
                    const float u    = sat((q.o.x / g.scale() - at.x) / (w * p.px));
                    const float here = sat((p.ink * (1 + kTurns) - u) / kTurns);
                    q.col            = fade(q.col, k < half ? 1 - hide * here : here);
                }
            return wide;
        }
        return g.text(font, size * p.px, at, p.ux, p.uy, dark, t, w * p.px, share) / p.px;
    }

    void words(int i)
    {
        const Session& s     = f_.scene.sessions[static_cast<std::size_t>(i)];
        const Place&   at    = *placeOf(i);
        const float    here  = presence(s.life, f_.now);
        if (here <= .002f)
            return;
        Canvas&        g     = f_.g;
        const float    w     = at.v[kWordsW], nameS = at.v[kName], rowS = at.v[kRow], line = lineOf(rowS);
        const float    stateS = stateSize(rowS), headS = rowS * 1.12f;
        const int      total = static_cast<int>(at.v[kLines] + .5f);
        const Ground   gr    = groundAt(at.x + at.v[kWordsX], at.y);
        Print          p{gr.p, kX, {0, 0, -1 / std::sin(kPitch)}, 1 / gr.k, false, inkOn(at)};

        const bool waits = s.state == State::NeedsYou;
        const float turned = since(s.stateMs, f_.now);
        p.twice = s.state == State::Idle || s.state == State::Awaiting ||
                  (turned < 3 && s.before != State::Working && s.before != State::NeedsYou);
        const AtLevel level(g, f_.level(i));
        g.busy = s.state == State::Working;

        // Deeper colors while something is dimmed, because a lamp is weaker at the ends of the lines.
        const float deep = lerp(.5f, 1, sat((f_.quiet - .2f) / .8f));
        const auto  dye  = [&](float r, float gn, float b, float cover = 1) {
            return ink(r * deep, gn * deep, b * deep, cover * here);
        };
        const Col red = dye(.085f, 0, 0), body = dye(.002f, .003f, .004f);

        const auto  names = wrap(g.metrics(), Font::SansSemi, nameS, s.name, w, namesFor(at.v[kLines]));
        const float high  = static_cast<float>(names.size()) * nameS * 1.06f + stateS * 1.45f
                          + static_cast<float>(total) * line;
        float       y     = -high / 2 + nameS * .8f;
        g.still = true;
        for (const Text& n : names) {
            print(p, Font::SansSemi, nameS, p.at(0, y), dye(.002f, .002f, .003f), n, w);
            y += nameS * 1.06f;
        }
        g.still = false;
        y += stateS * 1.2f - nameS * .82f + 4;
        stateOf(p, s, i, y, stateS, w, waits ? red : body);
        y += line * 1.35f;
        if (total > 0)
            below(p, s, i, y, w, rowS, headS, line, total, here, waits ? red : body, dye);
        g.claim(p.at(w / 2, 0), p.ux, p.uy, w / 2 * p.px, high / 2 * p.px);
        g.busy = false;
    }

    void stateOf(const Print& p, const Session& s, int i, float y, float size, float w, Col c) const
    {
        const Text  t = s.state == State::Awaiting ? joined(stateWord(s), "  ", contextText(s)) : stateLine(s, f_.now);
        const float x = print(p, Font::SansSemi, size, p.at(0, y), c, t, w);
        int         run = 0;
        for (const Agent& a : f_.scene.agents)
            run += a.session == i && a.running && a.life.goneMs == 0;
        // The drops can be counted, but not at a glance. The line under it says it for one that
        // waits for them.
        if (run == 0 || s.state == State::Awaiting)
            return;
        const Text n = joined(countText(run), " ", label(run == 1 ? Label::AgentRuns : Label::AgentsRun));
        const float gap = size * .75f, wide = f_.g.width(Font::SansSemi, size, n);
        if (x + gap + wide <= w)
            print(p, Font::SansSemi, size, p.at(x + gap, y), c, n, w - x - gap);
    }

    // The words of a message: at the sender until it lands, then at the receiver.
    const Message* messageAt(int i, float& show) const
    {
        const Message* m = nullptr;
        show             = 0;
        for (const Flying& f : flying_) {
            if (f.m->words.str().empty())
                continue;   // nothing to make room for
            const FlightTime& t = f.time;
            const float       a = f.q.from == i ? sat(t.charge) * (1 - smooth(0.f, .6f, t.landed))
                                  : f.q.to == i ? smooth(.05f, .6f, t.landed) * (1 - smooth(2.0f, 2.6f, t.landed))
                                                : 0.f;
            if (a > show) {
                show = a;
                m    = f.m;
            }
        }
        return m;
    }

    // Under the state: the end of the terminal, the file that another session changes too, and
    // what it waits for or the words of a message.
    template <class Dye>
    void below(const Print& p, const Session& s, int i, float y, float w, float rowS, float headS, float line,
               int total, float here, Col callInk, const Dye& dye) const
    {
        const Metrics& m = f_.g.metrics();
        float          show = 0;
        const Message* msg  = messageAt(i, show);
        // One after the other, so that no words lie on others: what is in the way fades, the
        // rest moves, the message comes.
        const float gone = smooth(0, .35f, show), moved = smooth(.3f, .7f, show), in = smooth(.65f, 1, show);

        std::vector<Text> shared;
        for (const Conflict& c : f_.scene.conflicts) {
            if (!c.sameFile || (c.a != i && c.b != i))
                continue;
            const Session& other = f_.scene.sessions[static_cast<std::size_t>(c.a == i ? c.b : c.a)];
            if (other.life.goneMs == 0)
                shared.push_back(joined(joined(c.name, "  ", label(Label::AlsoChangedBy)), " ", other.name));
        }
        const int more = static_cast<int>(shared.size()) - 1;
        if (more >= 0)
            shared = wrap(m, Font::SansSemi, headS, shared.front(), w - 14, total >= 5 ? 2 : 1);
        const int room = total - static_cast<int>(shared.size());

        const Text& call = s.state == State::NeedsYou ? s.attention : s.awaits;
        const auto  own  = wrap(m, Font::SansSemi, headS, call, w, std::clamp(room, 0, 2));
        const auto  said = msg ? wrap(m, Font::SansSemi, headS, msg->words, w - 14, std::clamp(room, 1, 3))
                               : std::vector<Text>{};

        // Rows make room for the words of a message and come back after it.
        const int have  = static_cast<int>(s.rows.size());
        const int calm  = std::min(have, room - static_cast<int>(own.size()));
        const int tight = std::min(have, std::max(room - static_cast<int>(said.size()), 0));
        const int push  = msg ? std::max(calm - tight, 0) : 0;
        {
            // They lie in the same light as the name. Ink that is much weaker than that of the name
            // could not be read there, so little of the difference is left.
            const AtLevel level(f_.g, lerp(f_.level(i), f_.panelLevel(i), .1f));
            rows(p, s, y - moved * static_cast<float>(push) * line, w, rowS, line, std::max(calm, 0), push, gone, dye);
        }
        y += static_cast<float>(std::max(calm, 0)) * line + 2;

        const float up = y - static_cast<float>(push) * line;
        for (std::size_t k = 0; k < own.size(); ++k)
            print(p, Font::SansSemi, headS, p.at(0, y + static_cast<float>(k) * line * 1.02f), fade(callInk, 1 - gone),
                  own[k], w);
        if (msg) {
            const Col c = fade(dye(.008f, .010f, .016f), in);
            bar(p, up, headS, line, said.size(), c);
            for (std::size_t k = 0; k < said.size(); ++k)
                print(p, Font::SansSemi, headS, p.at(14, up + static_cast<float>(k) * line * 1.02f), c, said[k],
                      w - 14);
        }
        if (!shared.empty()) {
            const float to = y + static_cast<float>(own.size()) * line * 1.02f;
            const float y1 = lerp(to, up + static_cast<float>(said.size()) * line * 1.02f, msg ? moved : 0.f) + 3;
            const Col   c  = dye(.040f, .010f, 0);
            bar(p, y1, headS, line, shared.size(), ink(.62f, .25f, .02f, here));
            for (std::size_t k = 0; k < shared.size(); ++k) {
                const float yk = y1 + static_cast<float>(k) * line * 1.02f;
                const float x  = print(p, Font::SansSemi, headS, p.at(14, yk), c, shared[k],
                                       w - 14 - (more > 0 ? 40 : 0));
                if (more > 0 && k + 1 == shared.size())
                    print(p, Font::SansSemi, headS, p.at(14 + x + 8, yk), c, moreText(more), 40);
            }
        }
    }

    // A bar at the side of `n` lines.
    void bar(const Print& p, float y, float size, float line, std::size_t n, Col c) const
    {
        const float h = static_cast<float>(n) * line * .5f;
        const V3    o = p.at(3, y - size * .36f + (static_cast<float>(n) - 1) * line * .51f);
        f_.g.rect(o, p.ux, p.uy, 2 * p.px, h * p.px, 1, 0, c, 1, c.a);
    }

    // The last `n` rows of the terminal, typed in as they come. The first `leaving` of them fade
    // as `gone` rises.
    template <class Dye>
    void rows(const Print& p, const Session& s, float y, float w, float size, float line, int n, int leaving,
              float gone, const Dye& dye) const
    {
        const auto first = s.rows.size() - static_cast<std::size_t>(n);
        float      wait  = 0;
        for (int k = 0; k < n; ++k) {
            const Row& r = s.rows[first + static_cast<std::size_t>(k)];
            // Lines that came together are typed one after the other.
            const bool same = k > 0 && r.atMs != 0 && r.atMs == s.rows[first + static_cast<std::size_t>(k) - 1].atMs;
            wait            = same ? std::min(wait + .07f, .35f) : 0;
            const float age = since(r.atMs, f_.now) - wait;
            if (age < 0)
                continue;
            const float share = age / std::clamp(static_cast<float>(r.text.str().size()) / 260.f, .10f, .40f);
            const float cover = k < leaving ? 1 - gone : 1.f;
            if (cover <= 0)
                continue;
            const Col c = r.tone == Tone::Command ? dye(0, .001f, .006f)
                          : r.tone == Tone::Quiet ? dye(.009f, .009f, .008f)
                                                  : dye(.003f, .003f, .003f);
            print(p, Font::Mono, size, p.at(0, y + static_cast<float>(k) * line), fade(c, cover), r.text, w,
                  share);
        }
    }

    Frame&              f_;
    Solids&             s_;
    float               t_;
    std::vector<Beat>   beats_;
    std::vector<Flying> flying_;

    struct Lamp {
        Vec4  pool, body, cap;   // middle and size of both lights and the shade in the still picture
        float much = 0, shade = 0;
    };
    std::vector<Lamp> lamps_;
};

void draw(Frame& f) { Picture1(f).draw(); }

} // namespace

const Look kMeniscus{"meniscus", L"Meniscus", kSize, layout, draw, kBg_meniscus, {.bake = kBake_meniscus}};

} // namespace cx::wet
