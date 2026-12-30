#include "draw/kit.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBg_telex.h"
#include "kGlass_telex.h"
#include "kSolid_telex.h"
#include "kVsShadow_telex.h"
#include "kVsSolid_telex.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// Telex: each session is a roll of paper tape in deep space. The tape winds off it in
// large loops towards the viewer, punched with the last hour, and ends in a flat stretch
// that carries the name and the terminal. Its subagents are narrow tapes from the same roll.
//
// The prints stand in two columns, and the loops fill the space between them. No words are
// ever there, so messages fly through it.
//
// A tape is a line of points made here in every picture. The grid that follows it stays on
// the card, see bend() in telex/surface.hlsl.
namespace cx::wet {
namespace {

// Units. At a scale of 1 the picture of 2940 pixels is the one this was drawn for.
constexpr float kName = 34, kRow = 16.5f, kLine = 20.5f, kSmall = 15.4f;
constexpr float kPad     = 26;     // from the ends of the print to its words
constexpr float kStrip   = 24;     // from one subagent's tape to the next
constexpr float kStripHw = 10.6f;
constexpr float kUnder   = 10;     // between a print and what is below it, besides the strips
constexpr float kBarUp   = 18;     // the bar of the context, from the lower edge
constexpr float kLeast   = .91f;   // pixels for a unit: terminals of 15 pixels, strips of 14
constexpr float kSmallH  = 95;     // prints lower than that carry the name and one line

constexpr PanelSize kSize{.text = kRow, .line = kLine, .head = 24, .terminalRows = 0, .idleRows = 0,
                          .agentRows = 0, .workRows = 0, .taskRows = 0};

// ------------------------------------------------------------------- camera

struct Eye {
    float dist, x, yaw, pitch, roll;
};
constexpr float kPath = 34;   // seconds

Eye eyeAt(double t, float W)
{
    return {.782f * W, 14 * wave(t, kPath, .4f), .085f * wave(t, kPath), .035f * wave(t, kPath, 1.3f),
            .006f * wave(t, kPath, 2.f)};
}

// A point that is at (x, y) in the picture at rest, at depth z.
V3 seen(float dist, float x, float y, float z)
{
    const float k = (dist + z) / dist;
    return {x * k, y * k, z};
}

V3 through(const Eye& e, V3 p)
{
    p.x -= e.x;
    const float cy = std::cos(e.yaw), sy = std::sin(e.yaw);
    p              = {p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
    const float cp = std::cos(e.pitch), sp = std::sin(e.pitch);
    p              = {p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp};
    const float cr = std::cos(e.roll), sr = std::sin(e.roll);
    const float k  = e.dist / std::max(e.dist + p.z, 60.f);
    return {(p.x * cr - p.y * sr) * k, (p.x * sr + p.y * cr) * k, 0};
}

// ------------------------------------------------------------------- places

constexpr float kDeep = 60;  // prints lie at most this far before or behind the plane

// What of a Place::v means what.
enum At : std::size_t {
    Dir  = 0,   // sessions: 1 in the left column, its loops to the right; -1 in the other one
    Free = 1,   // sessions: from the print down to the next one
    Few  = 2,   // sessions: 1 when there are at most two, for wider loops
    Hang = 3,   // sessions: as Free, for the torn end
    Slot = 0,   // subagents: which strip below the print
    Hid  = 1,   // subagents: 1 when only counted
};

struct Room4 {
    float left = 0, right = 0, top = 0, bottom = 0;
};

// Where prints may be so that they stay in the picture, and below the stream, all along
// the path of the camera.
Room4 roomFor(float W, float H, float stream)
{
    Room4       r{-.344f * W, .4476f * W, -H / 2 + stream, H / 2 - 14};
    const Room4 want{0, 0, r.top + 7, r.bottom - 7};
    for (int round = 0; round < 3; ++round) {
        float up = 1e6f, down = -1e6f;
        for (int i = 0; i < 24; ++i) {
            const Eye e = eyeAt(kPath * i / 24.0, W);
            for (const float x : {r.left, r.right})
                for (const float z : {-kDeep, kDeep}) {
                    up   = std::min(up, through(e, seen(e.dist, x, r.top, z)).y);
                    down = std::max(down, through(e, seen(e.dist, x, r.bottom, z)).y);
                }
        }
        r.top += want.top - up;
        r.bottom += want.bottom - down;
    }
    return r;
}

struct Column {
    std::vector<std::size_t> of;   // into LayoutTask::sessions
    float                    h = 0;
};

struct Fit {
    float                 k = 1, h = 0;
    Room4                 room;
    std::array<Column, 2> columns;
};

int slotsIn(float free) { return std::max(1, static_cast<int>((free - kUnder + .5f) / kStrip)); }

bool fits(const LayoutTask& task, const std::vector<int>& agents, float k, float h, int cap, Fit& out)
{
    out.k    = k;
    out.h    = h;
    out.room = roomFor(task.W / k, task.H / k, task.streamH() / k);
    out.columns = {};
    // In the order of the scene, so that one more session at the end leaves the others in
    // their columns.
    for (std::size_t i = 0; i < agents.size(); ++i) {
        Column& c = out.columns[out.columns[1].h < out.columns[0].h ? 1 : 0];
        c.of.push_back(i);
        c.h += h + kUnder + kStrip * static_cast<float>(std::max(1, std::min(cap, agents[i])));
    }
    return std::max(out.columns[0].h, out.columns[1].h) <= out.room.bottom - out.room.top;
}

// The largest units for which all fits, then lower prints and fewer strips, and small
// words only when nothing else is left.
Fit bestFit(const LayoutTask& task, const std::vector<int>& agents)
{
    struct Try {
        float h;
        int   cap;
    };
    const std::size_t n    = agents.size();
    const float       most = n <= 1 ? 1.75f : n == 2 ? 1.55f : n <= 4 ? 1.4f : n <= 6 ? 1.2f : 1.06f;
    const float       low  = std::clamp(task.W / 2110, kLeast, kLeast * task.ui);
    const float       high = std::max(low, std::min(most * task.ui, task.W / (n <= 2 ? 1750.f : 2110.f)));
    const float       fair = std::clamp(task.ui, low, high);

    Fit f;
    // With few there is room for more of the terminal.
    const float tallest = n <= 1 ? 234.f : n == 2 ? 213.f : n <= 4 ? 193.f : 172.f;
    for (const Try t : {Try{tallest, 99}, {172, 99}, {172, 6}, {151, 6}})
        for (float k = high; k >= fair * .999f; k *= .97f)
            if (fits(task, agents, k, t.h, t.cap, f))
                return f;
    for (const Try t : {Try{151, 5}, {151, 3}, {131, 3}, {131, 2}, {110, 3}, {110, 1}, {86, 2}, {86, 1}})
        for (const float k : {fair, low})
            if (fits(task, agents, k, t.h, t.cap, f))
                return f;
    for (float k = low; k > .1f; k *= .95f)
        if (fits(task, agents, k, 86, 1, f))
            break;
    return f;
}

Place stripPlace(const Wanted& w, const Place& tape, int slot, bool hid)
{
    Place p   = placeFor(w);
    p.v[Slot] = static_cast<float>(slot);
    p.v[Hid]  = hid ? 1.f : 0.f;
    p.w       = tape.w;
    p.h       = kStrip;
    p.x       = tape.x;
    p.y       = tape.y + tape.hh + 15 + kStrip * static_cast<float>(slot);
    p.z       = tape.z;
    p.hw      = tape.hw;
    p.hh      = kStripHw;
    return p;
}

// Gives the subagents of a session its strips: those that have one keep it, then the
// running ones, then the rest. Who gets none is counted on the last strip.
void placeAgents(const LayoutTask& task, int session, const Place& tape, Layout& out)
{
    const int         slots = slotsIn(tape.v[Free]);
    std::vector<char> taken(static_cast<std::size_t>(slots));
    const auto        hold = [&](const Place* p) {
        const int slot = p && p->v[Hid] < .5f ? static_cast<int>(std::lround(p->v[Slot])) : -1;
        if (slot < 0 || slot >= slots)
            return false;
        taken[static_cast<std::size_t>(slot)] = 1;
        return true;
    };
    std::vector<const Wanted*> open;
    if (task.previous)
        for (const Agent& a : task.scene.agents)
            if (a.session == session && a.life.goneMs)
                hold(task.previous->panel(a.key));
    for (const Wanted& w : task.wanted) {
        if (w.session != session || w.kind != PanelKind::Agent)
            continue;
        if (const Place* p = task.previous ? task.previous->panel(w.key) : nullptr; hold(p))
            out.panels.push_back(*p);
        else
            open.push_back(&w);
    }
    std::stable_sort(open.begin(), open.end(), [&](const Wanted* a, const Wanted* b) {
        const auto runs = [&](const Wanted* w) {
            return task.scene.agents[static_cast<std::size_t>(w->index)].running;
        };
        return runs(a) > runs(b);
    });
    for (const Wanted* w : open) {
        const auto free = std::find(taken.begin(), taken.end(), 0);
        const bool hid  = free == taken.end();
        const int  slot = hid ? slots - 1 : static_cast<int>(free - taken.begin());
        if (!hid)
            *free = 1;
        out.panels.push_back(stripPlace(*w, tape, slot, hid));
    }
}

bool layout(LayoutTask& task, Layout& out)
{
    const Scene& s = task.scene;
    if (task.previous) {
        out.scale = task.previous->scale;
        for (const int i : task.sessions) {
            const Place* p = task.previous->session(s.sessions[static_cast<std::size_t>(i)].key);
            if (!p)
                return false;
            out.sessions.push_back(*p);
            placeAgents(task, i, *p, out);
        }
        return true;
    }

    std::vector<int> agents;
    for (const int i : task.sessions)
        agents.push_back(static_cast<int>(std::count_if(task.wanted.begin(), task.wanted.end(), [&](const Wanted& w) {
            return w.session == i && w.kind == PanelKind::Agent;
        })));
    const Fit   f    = bestFit(task, agents);
    const auto  n    = task.sessions.size();
    const bool  few  = n <= 2;
    const float span = f.room.right - f.room.left, tall = f.room.bottom - f.room.top;
    out.scale        = f.k;

    // With one or two the prints are never beside each other, and may be longer.
    const float most  = few ? (n == 1 ? .64f : .56f) * span : (span - std::min(480.f, .3f * span)) / 2;
    const float least = std::min(few ? 780.f : 690.f, most);
    for (std::size_t c = 0; c < 2; ++c) {
        const Column&     col = f.columns[c];
        const std::size_t in  = col.of.size();
        // The strips that there is room for, one after the other to each print that wants
        // more, and what is left over goes between the prints.
        std::vector<int> hung(in, 1);
        float            rest = tall - static_cast<float>(in) * (f.h + kUnder + kStrip);
        for (bool more = true; more;) {
            more = false;
            for (std::size_t m = 0; m < in; ++m)
                if (rest >= kStrip && hung[m] < agents[col.of[m]])
                    ++hung[m], rest -= kStrip, more = true;
        }
        rest            = std::max(rest, 0.f);
        const float gap = in > 1 ? rest / static_cast<float>(in - 1) : 0;
        float       y   = f.room.top + (in > 1 ? 0 : rest * (n == 1 ? .34f : c == 0 ? .10f : .82f));
        for (std::size_t m = 0; m < in; ++m) {
            const int      i = task.sessions[col.of[m]];
            const Session& q = s.sessions[static_cast<std::size_t>(i)];
            const auto     wide = [&](Font font, float size, const Text& t) {
                float w = 0;
                Canvas::forEach(t.str(), [&](char32_t ch) { w += task.metrics.advance(font, ch); });
                return w * size;
            };
            const float words =
                std::max(wide(Font::Head, kName, q.name), wide(Font::Mono, kRow, stateLine(q, s.madeMs)));
            const float want = std::clamp(words + 70, least, std::min(most, few ? 860.f : 800.f));
            const float nth  = static_cast<float>(m);
            const float off  = std::min(46.f, most - want) * (.5f + .5f * std::sin(nth * 1.9f + 1));

            Place p;
            p.key     = q.key;
            p.w       = want;
            p.h       = f.h;
            p.hw      = want / 2;
            p.hh      = f.h / 2;
            p.x       = c == 0 ? f.room.left + off + p.hw : f.room.right - off - p.hw;
            p.y       = y + p.hh;
            // The lower, the nearer: then no print throws its shadow on the words of the next.
            p.z       = (in > 1 ? 55 - 110 * nth / static_cast<float>(in - 1) : 0) +
                  4 * std::sin(nth * 2.3f + static_cast<float>(c));
            p.v[Dir]  = c == 0 ? 1.f : -1.f;
            p.v[Few]  = few ? 1.f : 0.f;
            p.v[Free] = in > 1 ? kUnder + kStrip * static_cast<float>(hung[m]) + (m + 1 < in ? gap : 0)
                               : f.room.bottom - (y + f.h);
            // Down to the edge of the picture, where no words may be but a torn end may.
            p.v[Hang] = p.v[Free] + (m + 1 < in ? 0.f : 24.f);
            out.sessions.push_back(p);
            y += f.h + p.v[Free];
        }
    }
    for (const int i : task.sessions)
        if (const Place* p = out.session(s.sessions[static_cast<std::size_t>(i)].key)) {
            const Place tape = *p;
            placeAgents(task, i, tape, out);
        }
    return true;
}

// ------------------------------------------------------------------- tapes

// How the tape of a session in some state hangs, and what it is made of.
struct Form1 {
    float turns, rx, rzPart, lead, climb, deep, side;
    float live;    // how much it moves
    float slack;   // long soft waves
    float dark;    // 1 for the dark paper of an idle one
    float full;    // radius of the full roll
    float curl;    // of the end, in half turns
    float pale;    // light print
};

Form1 mixed(const Form1& a, const Form1& b, float u)
{
    const auto m = [u](float x, float y) { return x + (y - x) * u; };
    return {m(a.turns, b.turns), m(a.rx, b.rx),       m(a.rzPart, b.rzPart), m(a.lead, b.lead), m(a.climb, b.climb),
            m(a.deep, b.deep),   m(a.side, b.side),   m(a.live, b.live),     m(a.slack, b.slack), m(a.dark, b.dark),
            m(a.full, b.full),   m(a.curl, b.curl),   m(a.pale, b.pale)};
}

Form1 formOf(State state, float seed, float few)
{
    const bool  idle = state == State::Idle, slack = state == State::Awaiting;
    const Form1 many{(idle ? 2.6f : slack ? 2.2f : 2.35f) + .12f * std::sin(seed * 2.1f),
                     idle ? 130.f : 285.f + 35 * std::sin(seed * 3.1f),
                     idle ? 1.f : 1.15f,
                     idle ? 60.f : 190.f,
                     idle ? 130.f : 265.f,
                     idle ? 260.f : 620 + 160 * std::sin(seed * 1.3f),
                     idle ? 60.f : 110 + 90 * std::sin(seed * 2.9f),
                     state == State::Working ? 1.f : idle ? .25f : .6f,
                     slack ? 1.f : 0.f,
                     idle ? 1.f : 0.f,
                     idle ? 82.f : 112.f,
                     idle ? 1.5f : .85f,
                     idle || slack ? 1.f : 0.f};
    if (few <= 0)
        return many;
    // Room for wide loops. An idle tape is shorter, so that its old holes come round to
    // the front.
    Form1 wide = many;
    wide.turns = (idle ? 1.6f : slack ? 2.2f : 2.35f) + .12f * std::sin(seed * 2.1f);
    wide.rx    = idle ? 213.f : 277.f;
    wide.lead  = 335;
    wide.climb = 335;
    wide.deep  = 580;
    wide.side  = 213;
    return mixed(many, wide, few);
}

struct Sample {
    V3    p, w;
    float s = 0;
};

constexpr int kLoop = 78, kLead = 4, kFlat = 4, kEnd = 22;
constexpr int kPoints      = kLoop + kLead + kFlat + kEnd;
constexpr int kStripPoints = 16 + 3 + 6;

struct Tape {
    const Place*   place = nullptr;
    const Session* s     = nullptr;
    int            index = 0;
    float          dir   = 1;
    float          x0 = 0, x1 = 0, y = 0, z = 0, k = 1, half = 0;
    float          there = 0;   // how much of it is off its roll
    float          words = 0;   // how much of the print is to be seen
    float          red = 0, wait = 1e6f;
    float          hit = 0, hitAge = 99, landed = 99;
    float          turn = 1;    // from its last state to this one
    Form1          form{};
    float          fy = 0;
    V3             roll;
    Axes           axis;
    float          rollR = 0;
};

class Telex {
public:
    explicit Telex(Frame& frame) : f(frame), g(frame.g), s(solids(frame)), beats_(beats(frame.scene, frame.now)) {}

    void draw()
    {
        const Eye e = eyeAt(f.t, f.W);
        dist_       = e.dist;
        camera(f, e.dist, {e.x, 0, 0}, e.yaw, e.pitch, e.roll);
        f.style.vignette = .35f;
        f.style.bloom    = .018f;   // more would lay a veil over dark print on bright paper
        f.style.fogLen   = 1e6f;
        // The half see-through tape lies below its own print.
        s.glassAt = g.inst.size();
        light();
        band_ = s.keep(1, 1, [](Form& m) { grid(m, (kPoints - 1) * 3 + 1, 3); });
        thin_ = s.keep(2, 1, [](Form& m) { grid(m, (kStripPoints - 1) * 3 + 1, 2); });

        for (std::size_t i = 0; i < f.scene.sessions.size(); ++i)
            find(static_cast<int>(i));
        if (std::none_of(tapes_.begin(), tapes_.end(), [](const Tape& a) { return !a.s->life.goneMs; }))
            spindle();
        for (Tape& a : tapes_) {
            const AtLevel level(g, f.level(a.index));
            s.level = paperLevel(g.level, a.form.pale);
            tape(a);
            s.level = g.level;
            print(a);
            strips(a);
        }
        messages();
        dust();
        stream(f, {.95f, .74f, .40f, 0}, {.74f, .76f, .80f, 0});
    }

private:
    // Light paper keeps more of its light than the dark print on it, or the print would drown.
    // On dark paper it is the other way round: the pale print keeps more. `pale` from 0 to 1.
    static float paperLevel(float level, float pale) { return std::pow(level, lerp(.55f, 1.f, pale)); }
    static float printLevel(float level, float pale) { return std::pow(level, lerp(1.f, .78f, pale)); }

    static void grid(Form& m, int nu, int nv)
    {
        m.sheet(nu, nv, [](float u, float v) { return V3{u, v, 0}; });
    }

    void lamp(V3 p, float r, Col c) { g.light(p * g.scale(), r * g.scale(), c); }

    void light()
    {
        Studio& u  = s.studio;
        u.sun      = norm({.62f, -.52f, -.42f});
        u.sunColor = {2.9f, 2.65f, 2.25f};
        u.sunSize  = 13;   // no hard shadow may cross the print
        u.shadow   = .8f;
        u.sky      = {.075f, .10f, .145f};
        u.ground   = {.030f, .030f, .040f};
        u.box[0]   = {{.6f, -.5f, -.5f}, .4f, {1.6f, 1.45f, 1.2f}, .2f};
        u.box[1]   = {{-.8f, -.2f, -.4f}, .3f, {.4f, .6f, .9f}, .2f};
        u.centre   = {0, 0, 450};
        u.radius   = std::max(f.W, f.H * 1.4f) * .646f;
        u.aoRadius = 80;
        u.fog      = {.010f, .015f, .026f};
        u.fogStart = 250;
        u.fogLen   = 2100;
        // A warm light inside the bundle, which comes through the paper.
        lamp({160 + 90 * wave(f.t, 29), -120, 760}, 620, {1.25f, .85f, .48f});
    }

    float since(std::int64_t atMs) const { return static_cast<float>(f.now - atMs) / 1000; }

    // -------------------------------------------------------------- what is where
    void find(int index)
    {
        const Session& q = f.scene.sessions[static_cast<std::size_t>(index)];
        const Place*   p = f.layout.session(q.key);
        if (!p)
            return;
        Tape a;
        a.place = p;
        a.s     = &q;
        a.index = index;
        a.dir   = p->v[Dir] < 0 ? -1.f : 1.f;
        // It unrolls when it comes. When it goes, its words fade first. One that changes the
        // column is drawn in and comes out on the other side.
        a.there = std::fabs(p->v[Dir]);
        if (q.life.bornMs)
            a.there *= ease(since(q.life.bornMs) / 1.1f);
        a.words = smooth(.93f, 1, a.there) * (q.life.goneMs ? presence(q.life, f.now) : 1);
        if (q.life.goneMs)
            a.there *= 1 - ease((since(q.life.goneMs) - .3f) / 1.5f);
        if (a.there <= .002f)
            return;

        const float seed = static_cast<float>(q.key % 97), few = std::clamp(p->v[Few], 0.f, 1.f);
        const float ago =
            static_cast<float>(std::min<std::int64_t>(sinceSeen(f.scene, q.stateMs, f.now), 1'000'000)) / 1000;
        a.turn = ease(ago / 1.1f);
        a.form = mixed(formOf(q.before, seed, few), formOf(q.state, seed, few), a.turn);
        a.wait = sinceWait(f, index);
        a.red  = q.state == State::NeedsYou    ? smooth(0, .45f, a.wait)
                 : q.before == State::NeedsYou ? 1 - smooth(0, .45f, ago)
                                               : 0;
        for (const Beat& b : beats_) {
            if (b.session != index)
                continue;
            if (b.kind == EventKind::CallStarts && b.age < a.hitAge) {
                a.hitAge = b.age;
                a.hit    = std::max(.4f, b.room * b.flash);
            }
            if (b.kind == EventKind::MessageLands)
                a.landed = std::min(a.landed, b.age);
        }
        a.half = p->hh;
        a.z    = p->z;
        a.k    = (dist_ + a.z) / dist_;
        a.x0   = p->x - p->hw;
        a.x1   = p->x + p->hw;
        a.y    = p->y;
        // Room for the torn end inside the picture.
        (a.dir < 0 ? a.x1 : a.x0) += a.dir * a.red * std::max(a.half * 2.6f - 52, 10.f);
        const float nod = a.hitAge < 4 ? a.hit * 5 * ringing(a.hitAge - .32f, 1.7f, 2.2f) : 0;
        const float slow = 7.5f + .6f * static_cast<float>(index % 9);
        a.fy            = 3.5f * a.form.live * wave(f.t, slow, seed * 1.7f) + nod +
               (a.landed < 4 ? 4 * ringing(a.landed, 1.9f, 2.1f) : 0);
        tapes_.push_back(a);
    }

    // The points of a tape, for bend(). Returns where they start in Solids::data.
    int pushLine(std::span<const Sample> way)
    {
        line_.clear();
        for (const Sample& q : way) {
            line_.push_back({q.p.x, q.p.y, q.p.z, q.s});
            line_.push_back({q.w.x, q.w.y, q.w.z, 0});
        }
        return s.push(line_);
    }

    static void measure(std::span<Sample> way)
    {
        for (std::size_t i = 1; i < way.size(); ++i)
            way[i].s = way[i - 1].s + len(way[i].p - way[i - 1].p);
    }

    // How far a tape has turned from level to hanging at part v of its corner. It gets into
    // the bend and out of it by and by, as paper does: a circle would begin with a jolt.
    static float turned(float v)
    {
        constexpr float kIn = .25f;
        v                   = sat(v);
        const float part    = v < kIn       ? v * v / (2 * kIn)
                              : v < 1 - kIn ? v - kIn / 2
                                            : 1 - kIn - (1 - v) * (1 - v) / (2 * kIn);
        return part / (1 - kIn) * kPi / 2;
    }

    // ------------------------------------------------------------- one tape
    void tape(Tape& a)
    {
        const Session& q    = *a.s;
        const Form1&   m    = a.form;
        const float    seed = static_cast<float>(q.key % 97), own = static_cast<float>(a.index % 9);
        const float    d = a.dir, live = m.live;
        const double   t = f.t;
        const V3       in   = seen(dist_, d > 0 ? a.x1 : a.x0, a.y + a.fy, a.z);
        const V3       far_ = seen(dist_, d > 0 ? a.x0 : a.x1, a.y + a.fy, a.z);
        const V3       out  = mix(in, far_, std::max(a.there, .02f));
        const float    hw   = a.half * a.k * smooth(0, .25f, a.there);

        // From the roll: loops around an upright axis, wider and nearer all the time.
        const float rx    = m.rx * (1 + .035f * live * wave(t, 8.5f + .4f * own, seed)) * (.35f + .65f * a.there);
        const float rz    = rx * m.rzPart;
        const float lead  = m.lead * d, side = m.side * d;
        // Towards the middle of the picture's height, so that no roll leaves it.
        const float climb = m.climb * (a.y > 80 ? -1.f : 1.f);
        std::array<Sample, kPoints> way;
        std::size_t                 n = 0;
        for (int i = 0; i < kLoop; ++i) {
            const float u  = static_cast<float>(i) / (kLoop - 1), b = 1 - u;
            const float ph = d * kTau * m.turns * b, sn = std::sin(ph), cs = std::cos(ph);
            const float r  = lerp(1.f, .52f, b), bow = std::sin(u * kPi);
            const float sw = live * 14 * wave(t, 6.8f + .5f * own, ph * .8f + seed);
            // The loops lean, higher at the back, so that one sees into them. They stay
            // behind the prints and throw no shadow on them.
            const float back = rz * (1 - r * cs);
            way[n].p = in + V3{lead + side * b + rx * r * sn + sw * b,
                               climb * b * (1 + .1f * wave(t, 9, seed)) + sw * 2 * b * u - .22f * back * (1 - .4f * b),
                               back + m.deep * b * b + 90 * smooth(0, .12f, b)};
            way[n].w = norm(V3{.22f * std::sin(ph * .5f + seed) * bow, 1,
                               .62f * smooth(.15f, 1.f, b) + .16f * std::sin(ph + seed) * bow});
            ++n;
        }
        const V3 last = way[n - 1].p;
        for (int i = 1; i <= kLead; ++i, ++n)
            way[n] = {mix(last, in, static_cast<float>(i) / kLead), kY, 0};
        const std::size_t flat = n - 1;
        // Points close to both ends keep the print flat up to there.
        for (const float u : {.02f, .5f, .98f, 1.f}) {
            way[n++] = {mix(in, out, u), kY, 0};
        }
        // The end: a short curl to the back, or, waiting for the user, a corner beyond the
        // words from which it hangs down.
        // The corner is so long that its inner edge has a small radius left: no fold there.
        const float bend = hw * 2.5f, under = a.place->v[Hang] * a.k;
        const float hang = std::clamp(under - .58f * hw - 16, 20.f, 98.f);
        const float each = (bend + hang) / kEnd;
        V3          torn = out;
        for (int i = 1; i <= kEnd; ++i, ++n) {
            const float u = static_cast<float>(i) / kEnd, w = u * m.curl * kPi;
            const float sag  = std::min(26.f, under * .3f) * u * u;
            const V3    curl = out + V3{-d * (46 * std::sin(w)), sag, 46 * (1 - std::cos(w))};
            // One line all the way: every step goes where the tape points in its middle.
            const float turn = turned((static_cast<float>(i) - .5f) * each / bend);
            torn             = torn + V3{-d * std::cos(turn), std::sin(turn), 0} * each;
            const float c    = turned(static_cast<float>(i) * each / bend);
            const float back = std::sin(std::min(static_cast<float>(i) * each / bend, 1.f) * kPi);
            // Both start level, or they would put a crease into the paper.
            const float loose = u * u * u, sway = 11 * loose * wave(t, 3.4f, seed + u * 2);
            const V3    rest{sway, 0, 10 * back * back - .55f * hang * loose + sway};
            way[n].p = mix(curl, torn + rest, a.red);
            way[n].w = norm(mix(kY, V3{d * std::sin(c), std::cos(c), 0}, a.red));
        }
        measure(way);

        // A blow runs along the loops as a wave, and all of it breathes.
        const float print = way[flat].s;
        std::array<V3, kPoints> moved;
        for (std::size_t i = 0; i < flat; ++i) {
            const float at   = way[i].s;
            const float free = smooth(0, 160, at) * (1 - smooth(print - 330, print - 60, at));
            float       by   = live * 9 * wave(t, 5.6f + .3f * own, at * .006f);
            if (a.hitAge < 3) {
                const float x = (at - 3300 * a.hitAge) / 210;
                by += a.hit * 74 * std::exp(-x * x) * std::exp(-a.hitAge * .8f);
                by += a.hit * 16 * ringing(a.hitAge, 2.2f, 1.7f) * std::sin(at * .011f);
            }
            by += m.slack * 26 * std::sin(at * .009f + .8f * wave(t, 9));
            const V3 along = way[i + 1].p - way[i ? i - 1 : 0].p;
            moved[i]       = way[i].p + norm(cross(norm(along), way[i].w)) * (by * free * a.there);
        }
        for (std::size_t i = 0; i < flat; ++i)
            way[i].p = moved[i];
        measure(way);

        // ------------------------------------------------- the hour, by minutes
        const std::int64_t minute = f.now / 60'000;
        const float        part   = static_cast<float>(f.now % 60'000) / 60'000.f;
        std::array<int, 60> calls{};
        for (auto at = q.calls.rbegin(); at != q.calls.rend(); ++at) {
            const std::int64_t back = minute - *at / 60'000;
            if (back >= 60)
                break;
            if (*at <= f.now)
                ++calls[static_cast<std::size_t>(back)];
        }
        const float share = q.context >= 0 ? std::min(q.context, 1.f) : -1;
        const float amber = smooth(.795f, .805f, share);
        const float wide  = len(out - in), s0 = way[flat].s, pad = kPad * a.k, field = (wide - 2 * pad) / 60;
        // On the print time runs as one reads, whichever side the roll is on.
        std::array<Vec4, 8> own4{};
        own4[0] = {part, a.hitAge > 60 ? 1 : over(a.hitAge / .2f), a.red, amber};
        own4[1] = {s0, way.back().s, std::max(m.dark, .8f * m.slack), s0 + wide};
        own4[2] = {d > 0 ? s0 + wide - pad : s0 + pad, d > 0 ? s0 + pad : s0 + wide - pad, -hw + 15.5f * a.k,
                   a.there > .5f ? field : 0};
        for (std::size_t i = 0; i < 60; i += 3) {
            const auto b = [&](std::size_t j) { return static_cast<float>(std::min(calls[j], 255)); };
            (&own4[3 + i / 12].x)[i / 3 % 4] = b(i) + b(i + 1) * 256 + b(i + 2) * 65536;
        }
        const int numbers = s.push(own4);
        const int line    = pushLine(way);

        const bool slack = q.state == State::Awaiting || (q.before == State::Awaiting && a.turn < 1);
        const Col  paper = mix(Col{.84f, .745f, .58f, 1}, Col{.054f, .055f, .058f, 1}, m.dark);
        Mat        mat{.color = paper, .rough = .82f, .soft = lerp(.8f, .15f, m.dark), .kind = 1, .scale = hw};
        mat.p[0] = static_cast<float>(numbers);
        mat.p[1] = static_cast<float>(line);
        mat.p[2] = kPoints;
        mat.p[3] = std::min(hang / 70, 1.f);
        if (slack)
            // Paper gets thin before light falls through it, so that nothing jumps.
            mat.color = mix(Col{paper.r, paper.g, paper.b, .97f}, Col{.066f, .074f, .086f, .62f}, m.slack);
        s.mesh(band_, {}, {}, {1, 1, 1}, mat, true, slack);

        roll(a, way[0], way[1], hw, in + V3{lead + side, 0, 0}, share, amber);

        // The punch: a flash at the roll and the paper dots that fly from it.
        if (a.hitAge < 1.6f) {
            const V3    at = way[1].p, along = norm(way[2].p - way[0].p);
            const float k  = a.hit * hit(a.hitAge, .03f, 5) * a.there;
            lamp(at - V3{0, 0, 60}, 240, Col{3.4f, 2.9f, 2.1f} * k);
            g.glow(at, 170, Col{.22f, .18f, .12f} * k, 2.6f);
            Emitter e;
            e.at       = at;
            e.spreadX  = along * 12;
            e.spreadY  = way[1].w * (hw * .8f);
            e.velocity = {0, -60, -160};
            e.outward  = 190;
            e.gravity  = {0, 330, 0};
            e.drag     = .9f;
            e.count    = 54;
            e.life     = 1.5f;
            e.age      = a.hitAge;
            e.stagger  = .05f;
            e.size     = 3.6f;
            e.sizeEnd  = 2.2f;
            e.color    = Col{.85f, .78f, .64f} * a.hit;
            e.colorEnd = {.10f, .09f, .07f};
            e.seed     = q.key + static_cast<Key>(q.lastCallMs);
            g.emit(e);
        }
        if (a.red > 0) {
            const float b = a.red * a.there * (.86f + .14f * wave(t, 2.4f));
            const V3    p = way[kPoints - 5].p;
            lamp(p + V3{0, 0, -30}, 170, Col{3.4f, .06f, .03f} * b);
            g.glow(p, 230 * a.half / 86, Col{.20f, .006f, .003f} * b, 2.4f);
        }
    }

    void roll(Tape& a, const Sample& q0, const Sample& q1, float hw, V3 toward, float share, float amber)
    {
        const Form1& m    = a.form;
        const float  size = smooth(0, .3f, a.there), core = 26 * size, full = m.full * size;
        const V3     along = norm(q1.p - q0.p), up = norm(q0.w - along * dot(q0.w, along)), n = cross(along, up);
        const V3     inward = n * (dot(n, toward - q0.p) > 0 ? 1.f : -1.f);
        a.rollR  = share < 0 ? core * 1.6f : std::sqrt(core * core + (1 - share) * (full * full - core * core));
        a.roll   = q0.p + inward * a.rollR;
        a.axis.y = up;
        a.axis.x = inward;
        a.axis.z = cross(a.axis.x, a.axis.y);

        const float own  = static_cast<float>(a.index % 9);
        const float step = a.hitAge < 5 ? -.9f * a.hit * out3(a.hitAge / .35f) * std::exp(-a.hitAge * .9f) : 0;
        const Axes  ax   = a.axis.turned(a.axis.y, step + .1f * m.live * wave(f.t, 6.8f + .5f * own, own));
        const Col   side = mix(Col{.50f, .43f, .33f, 1}, Col{.071f, .072f, .076f, 1}, m.dark);
        Mat         rm{.color = side * (1 - .5f * m.slack),
                       .rough = .85f, .soft = .2f, .kind = 2};
        rm.p[0] = amber;
        s.cylinder(a.roll, ax, a.rollR, hw * .985f, 2, rm, true);
        reel(a.roll, ax, core, hw, full, share >= 0, 1 - .5f * m.dark);
    }

    // The core, and rims that show how large the full roll was.
    void reel(V3 at, const Axes& ax, float core, float hw, float full, bool rims, float bright)
    {
        const Mat steel{.color = Col{.30f, .33f, .38f, 1} * bright, .rough = .3f, .metal = 1, .kind = 3};
        s.cylinder(at, ax, core * .42f, hw + 26, 6, steel);
        if (!rims)
            return;
        s.torus(ax.at(at, 0, -hw - 5, 0), ax, full, 2.6f, steel);
        s.cylinder(ax.at(at, 0, hw + 5, 0), ax, full, 2.4f, 1, steel, true);
        for (int i = 0; i < 3; ++i) {
            const float w = static_cast<float>(i) * kTau / 3;
            s.rod(ax.at(at, 0, -hw - 5, 0), ax.at(at, std::cos(w) * full, -hw - 5, std::sin(w) * full), 2, 1, steel);
        }
    }

    // Nobody is here: a bare reel that turns slowly in the light.
    void spindle()
    {
        Axes ax;
        ax = ax.turned(kX, .50f + .05f * wave(f.t, 19)).turned(kZ, .30f + .06f * wave(f.t, 23, 1));
        ax = ax.turned(ax.y, static_cast<float>(std::fmod(f.t, 60.0) / 60) * kTau);
        const V3 at{150, 40 + 8 * wave(f.t, 11), 120};
        reel(at, ax, 62, 150, 235, true, .8f);
        const Mat wood{.color = {.34f, .24f, .14f, 1}, .rough = .7f, .kind = 0};
        s.cylinder(at, ax, 52, 148, 5, wood, true);
        lamp(at + V3{260, -220, -260}, 420, {1.3f, 1.05f, .75f});
    }

    // ------------------------------------------------------------- words
    void print(const Tape& a)
    {
        if (a.words <= 0)
            return;
        const Session& q    = *a.s;
        const float    k    = a.k, high = a.half * 2, maxW = (a.x1 - a.x0 - 2 * kPad) * k;
        const bool     tiny = high < kSmallH;
        const V3       tl   = seen(dist_, a.x0, a.y + a.fy - a.half, a.z) + V3{0, 0, -2.5f};
        const auto     spot = [&](float x, float y) { return tl + V3{(kPad + x) * k, y * k, 0}; };
        // Dark print on paper, pale on what is dark or half see-through.
        const auto tone = [&](Col dark, Col pale) { return fade(mix(dark, pale, a.form.pale), a.words); };
        const Col  dark = tone(ink(.003f, .003f, .004f), ink(.92f, .94f, .97f));
        // Little light is left for shades of the pale print: dimmed, all of it is equally pale.
        const Col  mid  = tone(ink(.010f, .008f, .007f), mix(ink(.80f, .82f, .85f), ink(.74f, .76f, .79f), g.level));
        const AtLevel level(g, printLevel(g.level, a.form.pale));
        const Col  call = fade(ink(.118f, .0f, .0f), a.words);
        g.busy          = q.state == State::Working;

        const bool  asks    = q.state == State::NeedsYou;
        const float size    = tiny ? 30.f : kName, ss = kRow * 1.02f;
        float       y       = tiny ? 44.5f : 52.f;
        const Text  state   = tiny ? stateWord(q) : stateLine(q, f.now);
        const float stateW  = g.widthOf(Font::Mono, ss * k, state.str()), room = maxW - stateW - 24 * k;
        const float natural = g.widthOf(Font::Head, size * k, q.name.str());
        const bool  beside  = tiny || natural <= room;
        const float nameW   = g.text(Font::Head, size * k, spot(0, y), kX, kY, dark, q.name, beside ? room : maxW);
        if (beside)
            g.text(Font::Mono, ss * k, spot(nameW / k + 24, y), kX, kY, asks ? call : mid, state, stateW + 1);
        else
            g.text(Font::Mono, ss * k, spot(0, y += 22), kX, kY, asks ? call : mid, state, maxW);
        y += tiny ? 20.f : 24.5f;

        const float end  = high - kBarUp - (tiny ? 2.f : 5.f);
        int         left = std::max(static_cast<int>((end - y) / kLine + .02f) + 1, tiny ? 1 : 0);
        if (asks && !q.attention.empty() && left > 0) {
            g.text(Font::Body, kRow * 1.2f * k, spot(0, y), kX, kY, call, q.attention, maxW, a.wait / .5f);
            y += kLine * 1.1f;
            --left;
        }
        if (left > 0)
            left -= shared(a, spot(0, y), maxW, tone(ink(.092f, .017f, .0f), ink(1, .42f, .08f)));
        if (const int rows = std::min(left, static_cast<int>(q.rows.size())); rows > 0) {
            // Empty rows would leave holes in the little there is.
            std::vector<Row> said;
            for (auto r = q.rows.rbegin(); r != q.rows.rend() && static_cast<int>(said.size()) < rows; ++r)
                if (!r->text.empty())
                    said.insert(said.begin(), *r);
            const float first = y + (shared_ ? kLine : 0);
            terminal(f, said, spot(0, first), kX, kY * k, maxW, kRow * k, kLine, rows, {dark, dark, mid});
        }
        g.busy = false;

        // Context once more at the lower edge: the roll is often hidden by its loops.
        if (q.context >= 0) {
            const float share = std::min(q.context, 1.f), tall = (tiny ? 3.5f : 5.f) * k;
            const V3    o     = spot(0, high - (tiny ? 10.5f : kBarUp));
            const Col   used  = share > .8f ? fade(ink(1.f, .42f, .03f), a.words)
                                            : tone(ink(.030f, .026f, .022f), ink(.46f, .47f, .48f));
            const Col   rest  = tone(ink(.20f, .172f, .125f), ink(.03f, .032f, .035f));
            g.quad(o, kX * maxW, kY * tall, Col{rest.r, rest.g, rest.b, 0}, 1, 1, 1, 1, a.words);
            g.quad(o + V3{0, 0, -.5f}, kX * (maxW * share), kY * tall, Col{used.r, used.g, used.b, 0}, 1, 1, 1, 1,
                   a.words);
        }
        const float top = tiny ? 21.f : 25.f, low = high - (tiny ? 7.f : 9.f);
        g.claim(spot((a.x1 - a.x0) / 2 - kPad, (top + low) / 2), kX, kY, maxW / 2 + 4 * k, (low - top) / 2 * k);
    }

    // A file that another session changed as well, and how many more such there are. Returns
    // how many lines that took.
    int shared(const Tape& a, V3 o, float maxW, Col c)
    {
        const Conflict* first = nullptr;
        const Session*  other = nullptr;
        int             more  = 0;
        for (const Conflict& q : f.scene.conflicts) {
            if (!q.sameFile || (q.a != a.index && q.b != a.index))
                continue;
            const Session& with = f.scene.sessions[static_cast<std::size_t>(q.a == a.index ? q.b : q.a)];
            if (with.life.goneMs)
                continue;
            if (first)
                ++more;
            else
                first = &q, other = &with;
        }
        shared_ = first != nullptr;
        if (!first)
            return 0;
        const float size = kRow * a.k, gap = size * .6f;
        const Text& also = label(Label::AlsoChangedBy);
        const Text  rest = more ? moreText(more) : Text();
        // The count has its room before the names get theirs, so it is never cut.
        const float room = maxW - (more ? g.width(Font::Mono, size, rest) + gap : 0);
        const float most = std::max(room - g.width(Font::Mono, size, also) - 2 * gap, 0.f) * .6f;
        float       x    = g.text(Font::Mono, size, o, kX, kY, c, first->name, most) + gap;
        x += g.text(Font::Mono, size, o + kX * x, kX, kY, c, also) + gap;
        x += g.text(Font::Mono, size, o + kX * x, kX, kY, c, other->name, room - x) + gap;
        if (more)
            g.text(Font::Mono, size, o + kX * x, kX, kY, c, rest);
        return 1;
    }

    // ------------------------------------------- subagents: narrow tapes
    void strips(const Tape& a)
    {
        const float d = a.dir, seed = static_cast<float>(a.s->key % 97), hw = a.half * a.k;
        int         more = 0, lowest = -1;
        const std::vector<int> all = agentsOf(f.scene, a.index);
        for (const int i : all) {
            const Agent& q = f.scene.agents[static_cast<std::size_t>(i)];
            const Place* p = f.layout.panel(q.key);
            if (!p || q.life.goneMs)
                continue;
            if (p->v[Hid] > .5f)
                ++more;
            else
                lowest = std::max(lowest, static_cast<int>(std::lround(p->v[Slot])));
        }
        const float slots = static_cast<float>(std::max(lowest + 1, 1));
        for (const int i : all) {
            const Agent& q = f.scene.agents[static_cast<std::size_t>(i)];
            const Place* p = f.layout.panel(q.key);
            if (!p)
                continue;
            // It is drawn off the roll when it starts, and back in when it goes.
            float there = a.there * (1 - std::clamp(p->v[Hid], 0.f, 1.f));
            if (q.life.bornMs)
                there *= ease(since(q.life.bornMs) / .9f);
            float words = smooth(.93f, 1, there) * a.words;
            if (q.life.goneMs) {
                words *= presence(q.life, f.now);
                there *= 1 - ease((since(q.life.goneMs) - .3f) / 1.2f);
            }
            if (there <= .01f)
                continue;

            const AtLevel level(g, agentLevel(f, i));
            const float n    = p->v[Slot];
            const bool  on   = q.running && q.life.goneMs == 0;
            // The small dark print of a running strip needs lighter paper than a tape does.
            s.level          = on ? std::pow(g.level, .12f) : paperLevel(g.level, 1);
            const bool  tail = more > 0 && std::lround(n) == lowest;
            const Text  text = joined(q.type, "  ", q.task);
            const Text  rest = tail ? moreText(more) : Text();
            const float z = a.z + 14 + 5 * n, kk = (dist_ + z) / dist_, size = kSmall * kk;
            const float restW = tail ? g.width(Font::Mono, kSmall, rest) + 22 : 0;
            const float tw    = g.width(Font::Mono, kSmall, text) + restW;
            const float yy    = a.y + a.fy + a.half + 15 + kStrip * n + 1.2f * wave(f.t, 5 + .4f * n, n * 1.3f + seed);
            const float lag   = 14 + 16 * std::sin(n * 1.7f + seed);
            const float xa = d > 0 ? a.x0 + 20 + lag : a.x0 + 12;
            const float xb = d > 0 ? a.x1 - 6 : std::min(xa + tw + 46, a.x1 - 4);
            const V3    from = a.axis.at(a.roll, 0, hw * lerp(-.8f, .8f, std::min((n + .5f) / slots, 1.f)), 0) +
                            V3{d * a.rollR * -.6f, 0, -a.rollR * .7f};
            const V3    to   = seen(dist_, d > 0 ? xb : xa, yy, z);
            const V3    end  = mix(to, seen(dist_, d > 0 ? xa : xb, yy, z), there);
            // The near end of the strip is where the loops are.
            const V3    near_ = d > 0 ? to : seen(dist_, xa, yy, z);
            const float wide  = 170 + 34 * std::min(n, 8.f);
            const Curve fly{from, from + V3{d * wide, 60 + 10 * n, -260},
                            near_ + V3{d * wide * 1.25f, 6 * n, 40 + 24 * n}, near_};

            std::array<Sample, kStripPoints> way;
            std::size_t                      c = 0;
            for (int j = 0; j < 16; ++j, ++c) {
                const float u = static_cast<float>(j) / 15;
                way[c].p = fly.at(u) +
                           V3{0, 7 * (on ? 1.f : .3f) * wave(f.t, 4.6f + .3f * n, u * 7 + n) * std::sin(u * kPi), 0};
                way[c].w = norm(mix(a.axis.y, kY, smooth(0, .8f, u)));
            }
            for (const float u : {.02f, .98f, 1.f})
                way[c++] = {mix(near_, end, u), kY, 0};
            for (int j = 1; j <= 6; ++j, ++c) {
                const float w = static_cast<float>(j) / 6 * kPi * 1.3f;
                way[c]        = {end + V3{-d * 13 * std::sin(w), 0, 13 * (1 - std::cos(w))}, kY, 0};
            }
            measure(way);
            const float runs = on ? 1.f : 0.f;
            Mat mat{.color = mix(Col{.07f, .071f, .075f, 1}, Col{.78f, .69f, .54f, 1}, runs), .rough = .85f,
                    .soft = lerp(.1f, .7f, runs), .kind = 4, .scale = kStripHw * kk * smooth(0, .2f, there)};
            mat.p[1] = static_cast<float>(pushLine(way));
            mat.p[2] = kStripPoints;
            s.mesh(thin_, {}, {}, {1, 1, 1}, mat, true);
            s.level = g.level;
            if (words <= 0)
                continue;

            const AtLevel print(g, printLevel(g.level, on ? 0.f : 1.f));
            const Col   c0 = fade(on ? ink(.003f, .003f, .004f) : ink(.60f, .60f, .61f), words);
            const float room = (xb - xa - 20) * kk;
            const V3    o    = seen(dist_, xa + 12, yy + 5, z) + V3{0, 0, -2.5f};
            const float used = g.text(Font::Mono, size, o, kX, kY, c0, text, room - restW * kk);
            if (tail)
                g.text(Font::Mono, size, o + kX * (used + 22 * kk), kX, kY, c0, rest);
            g.claim(seen(dist_, (xa + xb) / 2 + 2, yy, z) + V3{0, 0, -2.5f}, kX, kY, (xb - xa - 16) / 2 * kk,
                    9.2f * kk);
        }
    }

    // --------------------------------------------- a message: a strip that flies
    const Tape* tapeOf(int session) const
    {
        for (const Tape& a : tapes_)
            if (a.index == session)
                return &a;
        return nullptr;
    }

    // Seconds from landing until it is drawn in.
    static constexpr float kStays = 2.4f;

    void messages()
    {
        const std::vector<Flying> all = flying(f, kStays);
        if (all.empty())
            return;
        // The prints with all that hangs below them, and the stream.
        std::vector<Block> blocks;
        const float        low = -f.H / 2 + LayoutTask::kStreamH * f.layout.ui / g.scale();
        blocks.push_back({0, -f.H, f.W, f.H + low + 12});
        float inL = -1e6f, inR = 1e6f;
        for (const Tape& a : tapes_) {
            int hung = 0;
            for (const int i : agentsOf(f.scene, a.index)) {
                const Place* p = f.layout.panel(f.scene.agents[static_cast<std::size_t>(i)].key);
                if (p && p->v[Hid] < .5f)
                    hung = std::max(hung, static_cast<int>(std::lround(p->v[Slot])) + 1);
            }
            const float under = hung ? 6 + kStrip * static_cast<float>(hung) : 0;
            const Place& p    = *a.place;
            blocks.push_back({p.x, p.y + under / 2, p.hw, p.hh + under / 2});
            (a.dir > 0 ? inL : inR) = a.dir > 0 ? std::max(inL, p.x + p.hw) : std::min(inR, p.x - p.hw);
        }
        const bool  between = inR - inL > 200 && inR < 1e5f && inL > -1e5f;
        const float room    = between ? inR - inL : 640;
        int         nth     = 0;
        for (const Flying& m : all)
            card(m, blocks, between, inL, inR, std::min(room - 44, 640.f), nth++);
    }

    void card(const Flying& m, std::vector<Block> blocks, bool between, float inL, float inR, float most, int nth)
    {
        const Tape *a = tapeOf(m.q.from), *b = tapeOf(m.q.to);
        if (!a || !b)
            return;
        const AtLevel level(g, 1);
        constexpr float kPadIn = 26, kSize27 = 25, kStep = 32;
        // Broken into all its lines, and the first three are shown.
        std::vector<Text> lines = wrap(g.metrics(), Font::Body, kSize27, m.m->words, most - 2 * kPadIn, 40);
        const bool        cut = lines.size() > 3;
        if (cut)
            lines.erase(lines.begin() + 3, lines.end());
        const float inside = most - 2 * kPadIn;
        float       w      = std::min(90.f, inside);   // a message without words is an empty slip
        for (const Text& t : lines)
            w = std::max(w, std::min(g.width(Font::Body, kSize27, t) + (cut ? kSize27 : 0), inside));
        const float length = w + 2 * kPadIn;
        const float high   = (static_cast<float>(std::max<std::size_t>(lines.size(), 1)) * kStep + 18) / 2;

        // Its middle keeps so far away from all prints that no corner of it touches one.
        for (Block& k : blocks) {
            k.hw += length / 2 + 14;
            k.hh += high + 12;
        }
        const auto gate = [&](const Tape& q) {
            const float edge = between ? (q.dir > 0 ? inL : inR) : q.place->x + q.dir * q.place->hw;
            return V3{edge + q.dir * (length / 2 + 15), q.place->y, q.z - 44 - 26 * static_cast<float>(nth)};
        };
        const Way   way  = wayAround(blocks, gate(*a), gate(*b), 0, 130);
        const float t    = static_cast<float>(f.t);
        const float grow = m.time.launch < 0 ? out3(m.time.charge) : 1;
        const float gone = m.time.landed < 0 ? 0 : smooth(kStays - .6f, kStays - .05f, m.time.landed);
        const float kick = m.time.landed < 0 ? 0 : ringing(m.time.landed, 2.1f, 2.4f);
        const float u    = m.time.landed >= 0 ? 1 : m.time.launch < 0 ? 0 : m.time.head;
        V3          mid  = way.at(u);
        mid.x += b->dir * std::max(kick, 0.f) * 14;
        mid.z -= 60 * std::sin(u * kPi);
        mid = seen(dist_, mid.x, mid.y, mid.z);
        const float speed = m.time.launch >= 0 && m.time.landed < 0 ? std::sin(sat(m.time.launch / 1.5f) * kPi) : 0;
        const float tilt  = .035f * speed * way.along(u).y;
        const auto  at    = [&](float x, float y) {   // x from the middle, y as well
            const float q = x / length;
            const float z = (8 + 26 * speed + 14 * std::fabs(kick)) * std::sin(x * .0115f - t * 5.5f);
            return mid + V3{x, y + x * tilt + 6 * speed * std::sin(x * .009f - t * 4 + 1), z + 160 * speed * q * q};
        };
        // It is drawn out of the sender's side, and at last into the receiver's.
        const float shown = length * grow * (1 - gone);
        const bool  left  = gone > 0 ? b->dir > 0 : a->dir > 0;
        const float l0    = left ? -length / 2 : length / 2 - shown;
        if (shown < 2)
            return;
        const Mat paper{
            .color = {.50f, .45f, .36f, 1}, .rough = .8f, .emit = .06f + .10f * speed, .soft = .8f, .kind = 5};
        s.sheet(48, 3, paper,
                [&](float p, float q) { return at(l0 + p * shown, (q * 2 - 1) * high); });
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const float y     = (static_cast<float>(i) - static_cast<float>(lines.size() - 1) / 2) * kStep + 8;
            const float full  = g.width(Font::Body, kSize27, lines[i]);
            const bool  ends  = (cut && i + 1 == lines.size()) || full > inside;
            const float stop  = ends ? std::min(full, inside - kSize27) : full + 1;
            float       pen0  = 0;
            const auto  place = [&](float pen, float adv, Canvas::Pen& q) {
                const float x = -length / 2 + kPadIn + pen;
                if (x + adv > l0 + shown || x < l0)
                    return false;
                q.ux = norm(at(x + adv, y) - at(x, y));
                q.uy = kY;
                q.o  = at(x, y) + V3{0, 0, -3};
                return true;
            };
            const Col black = ink(.003f, .003f, .004f);
            g.pathText(Font::Body, kSize27, black, lines[i], [&](float pen, float adv, Canvas::Pen& q) {
                if (pen + adv > stop)
                    return false;
                pen0 = pen + adv;
                return place(pen, adv, q);
            });
            // Room for the ellipsis alone gives the ellipsis alone.
            if (Canvas::Pen q; ends && place(pen0, kSize27 * .8f, q))
                g.text(Font::Body, kSize27, q.o, q.ux, q.uy, black, m.m->words,
                       g.metrics().advance(Font::Body, 0x2026) * kSize27 + .01f);
        }
        lamp(mid + V3{0, 0, -160}, 300, Col{1.0f, .85f, .6f} * (.3f * grow * (1 - gone) + speed));
        if (m.time.landed >= 0 && m.time.landed < 1.5f)
            g.glow(seen(dist_, gate(*b).x - b->dir * length / 2, b->y, -40), 330,
                   Col{.20f, .165f, .11f} * hit(m.time.landed, .05f, 3), 2.4f);
    }

    // ---------------------------------------------------------------- the air
    void dust()
    {
        Emitter e;
        e.at       = {.07f * f.W, 0, 500};
        e.spreadX  = kX * (.58f * f.W);
        e.spreadY  = kY * (.62f * f.H);
        e.depth    = 1500;
        e.velocity = {-9, 7, -14};
        e.wander   = 46;
        e.count    = 700;
        e.life     = 13;
        e.size     = 2.0f;
        e.sizeEnd  = 1.5f;
        e.color    = {.16f, .15f, .13f};
        e.colorEnd = {.05f, .06f, .08f};
        e.twinkle  = .4f;
        e.seed     = 1;
        g.emit(e);
    }

    Frame&            f;
    Canvas&           g;
    Solids&           s;
    std::vector<Beat> beats_;
    std::vector<Tape> tapes_;
    std::vector<Vec4> line_;
    MeshPtr           band_, thin_;
    float             dist_   = 2300;
    bool              shared_ = false;   // print() has just written such a line
};

void draw(Frame& f) { Telex(f).draw(); }

} // namespace

const Look kTelex{"telex",
                  L"Telex",
                  kSize,
                  layout,
                  draw,
                  kBg_telex,
                  {.solid    = kSolid_telex,
                   .glass    = kGlass_telex,
                   .vsSolid  = kVsSolid_telex,
                   .vsShadow = kVsShadow_telex}};

} // namespace cx::wet
