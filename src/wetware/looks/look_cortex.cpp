#include "draw/core.h"
#include "draw/motion.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBg_cortex.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

// Cortex: every session is a nerve cell in a dark fluid. Its filaments are the calls
// of its last hour and move like hair in water, its panels hang in the space around
// it, messages run between the cells. bg_cortex.hlsl draws the haze they light.
namespace cx::wet {
namespace {

constexpr Col kCyan{.10f, .72f, 1.0f};
constexpr Col kTeal{.05f, .80f, .86f};
constexpr Col kIce{.62f, .86f, 1.0f};
constexpr Col kViolet{.42f, .26f, 1.0f};
constexpr Col kAmber{1.0f, .50f, .10f};
constexpr Col kHot{1.0f, .24f, .66f};
constexpr Col kWarn{1.0f, .018f, .022f};   // NeedsYou, deep enough to stay red when bright
constexpr Col kWhite{1, 1, 1};

// All depths and distances are for a picture 2940 pixels wide and grow with it,
// so that the perspective is the same on every monitor.
constexpr float kWide = 2940;
constexpr float kDist = 2600;   // of the camera

// The camera goes around a circle, turns on a second one, and comes closer and rolls on
// a third, each at even speed. Something always moves.
constexpr float kCircle = 88, kNearer = 24, kYaw = .040f, kPitch = .030f, kRoll = .0075f;
// Each session rides a small circle of its own, and its panels follow a little behind.
constexpr float  kRide = 17.5f, kRideDeep = 1.2f, kBehind = .45f;
constexpr double kRideEvery = 12.5;
constexpr float  kTurn = .80f, kSwing = .030f;   // panels face the middle, and swing

constexpr float kGolden = 2.39996f;
constexpr float kLong   = 1e5f;   // seconds since something that nobody saw
constexpr float kLabel  = 30;     // how far the name moves the box of a cell down

// Seconds after the event.
constexpr float kIgnite = 1.2f, kNameAt = 2.0f, kTerminalAt = 2.35f;   // a session appears
constexpr float kDrawnIn = .95f, kPoint = 1.25f;                       // it ends
constexpr float kTear = .50f, kArrive = 1.25f;                         // a subagent is born
constexpr float kFold = .35f, kGulp = 1.15f;                           // it finishes
constexpr float kPressed = .80f, kOpens = 1.55f;                       // a compaction
constexpr float kSubDelay = .2f;   // a call of a subagent runs down its link first

// As in the shader.
constexpr std::size_t kMostCells = 14, kInfo = 16, kPanelsAt = 17, kMostPanels = 48, kWays = 100;

Col plus(Col a, Col b, float k = 1) { return {a.r + b.r * k, a.g + b.g * k, a.b + b.b * k, a.a}; }
Col dark(float hides) { return {0, 0, 0, hides}; }

// Where a point of depth z has to be so that it lands on (x, y).
V3 behind(float x, float y, float z, float dist)
{
    const float k = (dist + z) / dist;
    return {x * k, y * k, z};
}

// An angle that grows for days without losing its small steps.
float turn(double t, double seconds) { return static_cast<float>(std::fmod(t / seconds, 1.0)) * kTau; }

// ------------------------------------------------------------------- places

float radiusOf(const Session& s) { return 27 + 8 * std::log2(1 + s.calls.size() / 8.f); }

// How much of its path the camera has. With many sessions the room at the edges would
// cost their text, so it goes less far.
float pathFor(std::size_t sessions)
{
    return std::pow(std::min(1.f, 5.f / static_cast<float>(std::max<std::size_t>(sessions, 1))), 1.4f);
}

// `view` is the size of one pixel of a picture 2940 wide, in look units.
Sway swayFor(float path, float view)
{
    return {kYaw * path, kPitch * path, kTurn * .5f + kSwing, kCircle * path * view,
            kCircle * path * view, kNearer * path * view};
}

void ride(Box& b, float path, float view)
{
    b.hw += (kRide + 5) * path * view;
    b.hh += (kRide + 3) * path * view;
}

// The box of a cell with its name and state below it.
Box cellBox(float x, float y, float r, float z, float dist, float half, float path, float view)
{
    Sway s = swayFor(path, view);
    s.tilt = 0;
    Box b;
    reach(b, 2 * std::max(r * 1.5f + 20, 194.f), 2 * (r * 1.6f + 44), z, dist, half, s);
    ride(b, path, view);
    b.x     = x;
    b.y     = y + kLabel;
    b.fixed = true;
    return b;
}

bool layout(LayoutTask& task, Layout& out)
{
    const std::size_t n = task.sessions.size();
    if (n == 0) {
        out.scale = task.fitScale(1, .5f, 1.35f);
        return true;
    }

    const auto at = [&](int session) {
        return static_cast<int>(std::find(task.sessions.begin(), task.sessions.end(), session) -
                                task.sessions.begin());
    };
    const auto session = [&](std::size_t i) -> const Session& {
        return task.scene.sessions[static_cast<std::size_t>(task.sessions[i])];
    };

    std::vector<float> load(n, 90'000);
    float              area = 90'000.f * n;
    for (const Wanted& w : task.wanted) {
        const float a = (w.w + 30) * (w.h + 30);
        load[static_cast<std::size_t>(at(w.session))] += a;
        area += a;
    }

    const float path = task.previous ? task.previous->session(session(0).key)->v[1] : pathFor(n);
    out.scale = task.previous ? task.previous->scale
                              : task.fitScale(area, n < 3 ? .34f : .50f, 1.35f);
    const float K    = out.scale;
    const float view = task.W / kWide / K;
    const float D    = kDist * view;
    const Sway  sway = swayFor(path, view);
    Room        room;
    room.W   = task.W / K;
    room.H   = task.H / K;
    room.gap = 14;
    // What the camera moves things at the edge, in the worst case of all its circles.
    const float x = room.W / 2, y = room.H / 2 - task.streamH() / K, roll = kRoll * path;
    room.margin = 10 + sway.x + x * sway.z / D + (x * x * sway.yaw + x * y * sway.pitch) / D + y * roll;
    room.top    = (task.streamH() + 8 * task.ui) / K + sway.y + y * sway.z / D +
               (y * y * sway.pitch + x * y * sway.yaw) / D + x * roll * .5f;

    // Cells first, each in the middle of what belongs to it.
    std::vector<Box>   b;
    std::vector<float> z(n), r(n);
    if (task.previous) {
        for (std::size_t i = 0; i < n; ++i) {
            const Place* p = task.previous->session(session(i).key);
            z[i]           = p->z;
            r[i]           = p->v[0];
            b.push_back(cellBox(p->x, p->y, r[i], z[i], D, room.W / 2, path, view));
        }
    } else {
        const std::vector<Box> t = territories(load, room);
        for (std::size_t i = 0; i < n; ++i) {
            z[i] = n < 3 ? 0 : (h01(session(i).key) - .32f) * 620 * view;
            r[i] = radiusOf(session(i));
            b.push_back(cellBox(t[i].x, t[i].y, r[i], z[i], D, room.W / 2, path, view));
        }
    }

    // Panels around them, on a spiral that starts somewhere else for each cell.
    std::vector<float> pz;
    std::vector<int>   count(n, 0);
    for (const Wanted& w : task.wanted) {
        const auto s   = static_cast<std::size_t>(at(w.session));
        const int  k   = count[s]++;
        const Key  key = session(s).key;
        Box        q;
        float      depth;
        if (const Place* p = task.kept(w)) {
            depth   = p->z;
            q.x     = p->x;
            q.y     = p->y;
            q.fixed = true;
        } else {
            const float a = k * kGolden + h01(key + 5) * kTau;
            const float R = r[s] + 190 + 24 * k;
            depth = std::clamp(z[s] + (h01(w.key) - .62f) * 340 * view, -130 * view, 330 * view);
            q.x   = b[s].x + 1.35f * R * std::cos(a);
            q.y   = b[s].y - kLabel + R * std::sin(a);
        }
        reach(q, w.w, w.h, depth, D, room.W / 2, sway);
        ride(q, path, view);
        q.ax    = b[s].x;
        q.ay    = b[s].y - kLabel;
        q.pull  = .006f;
        q.owner = static_cast<int>(s);
        pz.push_back(depth);
        b.push_back(q);
    }

    int homeless = 0;
    if (task.previous) {
        homeless = pack(b, room);
    } else {
        relax(b, 900, room);
        room.gap = 16;
        homeless = spread(b, n < 3, room);

        // The path of the camera leaves little free. The next tool has to fit in as well,
        // or everything would move when it comes.
        if (homeless == 0 && !task.wanted.empty()) {
            std::vector<Box> more = b;
            for (Box& q : more)
                q.fixed = true;
            float w = 0;
            for (const Wanted& q : task.wanted)
                if (q.kind == PanelKind::Work)
                    w = std::max(w, q.w);
            Box q;
            reach(q, w > 0 ? w : 300, task.size.head, -130 * view, D, room.W / 2, sway);
            ride(q, path, view);
            more.push_back(q);
            homeless = pack(more, room);
        }
    }

    for (std::size_t i = 0; i < n; ++i) {
        Place p;
        p.key  = session(i).key;
        p.x    = b[i].x;
        p.y    = b[i].y - kLabel;
        p.hw   = b[i].hw;
        p.hh   = b[i].hh;
        p.z    = z[i];
        p.v[0] = r[i];
        p.v[1] = path;
        out.sessions.push_back(p);
    }
    for (std::size_t j = 0; j < task.wanted.size(); ++j) {
        Place p = placeFor(task.wanted[j]);
        p.x     = b[n + j].x;
        p.y     = b[n + j].y;
        p.hw    = b[n + j].hw;
        p.hh    = b[n + j].hh;
        p.z     = pz[j];
        out.panels.push_back(p);
    }
    return homeless == 0;
}

// -------------------------------------------------------------------- moods

// Light that runs out through the filaments, or inward from their tips. With `from` it
// comes from that side and gets to the far one later.
struct Pulse {
    float age = 0;
    Col   c;
    float power = 0;
    V3    from;
    bool  inward = false;
};

// Where the membrane swells or dents.
struct Bulge {
    float angle = 0, by = 0;
};

// A call of the last seconds.
struct Fresh {
    std::int64_t atMs  = 0;
    float        since = kLong;   // below 0 it has yet to come
    float        done  = -1;      // seconds since its result, below 0 when there is none
    float        light = 1;
};

struct Cell {
    const Session* s = nullptr;   // null while there is nothing to draw
    const Place*   place = nullptr;
    Key            key = 0;
    V3             rest, p;       // where it belongs, and where the last blow has it
    float          R = 0;         // radius at rest
    float          size = 1, length = 1;   // of the core and the filaments, as a share
    float          wake = 0;      // 1 working, 0 at rest, in between while it changes
    float          wakeWas = 0;
    float          beat = 0;      // of its heart, its breath or its waiting
    float          flash = 0;
    float          white = 0;     // while it is packed
    float          drain = 0;     // a message takes its light along
    float          ink = 1;       // 0 before it ignites and after it is gone
    float          gain = 1;      // Beat::room of its appearing or ending

    // Seconds since these began.
    float born = kLong, end = -1, packs = kLong, waits = -1, woke = kLong, rests = kLong;
    float packsGain = 1, wokeGain = 1;
    Col   veil = kWarn;           // what the crack breaks: red, or the violet of its rest

    V3                 wind;      // blows the filaments aside
    std::vector<Pulse> pulses;
    std::vector<Bulge> bulges;
    std::vector<Fresh> fresh;     // by time

    // How much of the veil lies on a place, from 0 at the core to 1 at the tips.
    float veiled(float x) const
    {
        if (waits >= 0)
            return sat((1.2f * out3((waits - .15f) / .65f) - x) / .2f);
        if (woke < 1.1f)
            return sat((x - 1.25f * sat((woke - .08f) / .75f) + .2f) / .2f);
        return 0;
    }
    // Rest sinks in from the tips.
    float wakeAt(float x) const
    {
        if (rests > 1.6f)
            return wake;
        return wakeWas + (wake - wakeWas) * sat((rests / 1.1f * 1.3f - (1 - x)) / .3f);
    }
    float red(float x) const { return veil.g < .1f ? veiled(x) : 0; }
};

float levelOf(State s)
{
    switch (s) {
    case State::Working: return 1;
    case State::NeedsYou: return .40f;
    case State::Awaiting: return .34f;
    default: return .10f;
    }
}

// Comes up slowly, sinks more slowly.
float swell(float x) { return x <= 0 ? 0 : x < .42f ? ease(x / .42f) : std::exp(-(x - .42f) * 2.4f); }

// Two strokes, and a pause that is never quite the same. Each cell has its own time.
float heart(double t, Key key)
{
    constexpr double kEvery = 1.9;
    const double     u      = t / kEvery + h01(key + 21);
    const auto       i      = static_cast<std::int64_t>(std::floor(u));
    const float      x      = static_cast<float>((u - static_cast<double>(i)) * kEvery) -
                    .36f * h01(key + static_cast<Key>(i) * 97);
    return hit(x, .10f, 5) + .5f * hit(x - .34f, .10f, 4.5f);
}

Col baseAt(const Cell& c, float x)
{
    return mix(kViolet * .8f, mix(kTeal, kCyan, .45f), sat((c.wakeAt(x) - .12f) / .40f));
}
Col tint(const Cell& c, float x)
{
    return mix(mix(baseAt(c, x), c.veil, c.veiled(x)), kWhite, .8f * c.white);
}

// A panel with what holds it.
struct Board {
    Drawable d;
    V3       q;
    Curve    tie;          // from its cell
    float    knock = 0;    // of its last call
};

// ------------------------------------------------------------------ drawing

class Picture {
public:
    explicit Picture(Frame& f)
        : f_(f), g_(f.g), st_(f.style), K_(f.layout.scale), view_(f.layout.W / kWide / K_),
          D_(kDist * view_), all_(beats(f.scene, f.now)),
          path_(f.layout.sessions.empty() ? 1 : f.layout.sessions.front().v[1])
    {
    }
    void draw();

private:
    void camera();
    void findCells();
    void feel(const Beat& b);
    void moods(Cell& c);
    void letters();
    void findBoards();
    void light();
    void room();
    void motes(int count, float z0, float z1, float size, Col c, float life, Key seed, V3 way,
               float wander, bool lit);
    void fronts();
    void filaments(const Cell& c);
    void roots(const Cell& c);
    void link(const Board& b);
    void gathers(const Cell& c);
    void ignites(const Cell& c);
    void ends(const Cell& c);
    void packs(const Cell& c);
    void nucleus(const Cell& c);
    void membrane(const Cell& c, float r, float fl, float live);
    void cracks(const Cell& c, float r);
    void name(const Cell& c);
    void messages();
    void drops();
    void drop(const Curve& c, float u, float way, float size);
    void board(const Board& b);
    void shadows();

    // A burst at three speeds, or it would stand on the shell of a ball.
    void spray(Emitter e);
    // Holds what was drawn since `from` below white, hue kept, and its glow down.
    void hold(std::size_t from, float most, float glow);
    V3   onScreen(V3 p) const;
    // 1 in the open, 0 behind a panel.
    float open(V3 p) const;

    Cell*       cell(int session) { return &cells_[static_cast<std::size_t>(session)]; }
    const Board* boardOf(int agent) const;
    // Of a cell and all that belongs to it but its panels, for AtLevel.
    float       levelAt(const Cell& c) const { return f_.level(static_cast<int>(&c - cells_.data())); }
    float      clock(double seconds, float phase = 0) const
    {
        return std::sin(turn(f_.t, seconds) + phase);
    }
    float px(float v) const { return v * view_; }

    Frame&             f_;
    Canvas&            g_;
    Style&             st_;
    float              K_, view_, D_;
    std::vector<Beat>  all_;
    float              path_;
    float              shake_ = 0;
    std::vector<Cell>  cells_;
    std::vector<Board> boards_;
    struct Head {
        V3    p;
        float r;
        Col   c;
    };
    std::vector<Head> heads_;   // these shine over the panels
};

void Picture::spray(Emitter e)
{
    const int   count = e.count;
    const float out   = e.outward, ball = e.ball;
    for (int i = 0; i < 3; ++i) {
        const float k = 1 - .3f * static_cast<float>(i);
        e.outward     = out * k;
        e.ball        = e.pull > 0 ? ball * (1 - .13f * static_cast<float>(i)) : ball * k;
        e.count       = count / 3;
        e.seed += static_cast<Key>(i) * 7;
        g_.emit(e);
    }
}

void Picture::hold(std::size_t from, float most, float glow)
{
    for (std::size_t i = from; i < g_.inst.size(); ++i) {
        Col& c = g_.inst[i].col;
        if (g_.inst[i].type == static_cast<float>(Shape::Glow)) {
            c = c * glow;
            continue;
        }
        if (const float m = std::max({c.r, c.g, c.b}); m > most)
            c = c * (most / m);
    }
}

// The same camera as in common.hlsli. z is the size of a unit there.
V3 Picture::onScreen(V3 p) const
{
    p = p * K_ - V3{st_.camX, st_.camY, st_.camZ};
    const float cy = std::cos(st_.yaw), sy = std::sin(st_.yaw);
    const float cp = std::cos(st_.pitch), sp = std::sin(st_.pitch);
    const float cr = std::cos(st_.roll), sr = std::sin(st_.roll);
    p = {p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
    p = {p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp};
    const float s = st_.dist / std::max(st_.dist + p.z, 60.f);
    return {(p.x * cr - p.y * sr) * s, (p.x * sr + p.y * cr) * s, s};
}

float Picture::open(V3 p) const
{
    float o = 1;
    for (const Board& b : boards_)
        if (b.d.presence > .3f)
            o = std::min(o, sat((std::max(std::fabs(p.x - b.q.x) - b.d.place->w / 2,
                                          std::fabs(p.y - b.q.y) - b.d.place->h / 2) - 4) / 70));
    return o;
}

const Board* Picture::boardOf(int agent) const
{
    for (const Board& b : boards_)
        if (b.d.kind == PanelKind::Agent && b.d.index == agent)
            return &b;
    return nullptr;
}

void Picture::camera()
{
    const float unit = f_.layout.W / kWide;
    st_              = {};
    st_.dist         = kDist * unit;
    st_.fogLen       = 2100 * unit;
    st_.blur         = .0008f / unit;
    st_.dof          = .0040f;
    st_.dofMost      = 3.2f * unit;
    st_.haze0        = {.0003f, .0011f, .0026f};
    st_.haze1        = {.0060f, .0085f, .0230f};
    st_.density      = 1.25f;
    st_.bloom        = .36f;
    st_.aberration   = .0030f;
    st_.vignette     = .80f;

    const float a = turn(f_.t, 25), b = turn(f_.t, 37) + 1.3f, c = turn(f_.t, 31) + .6f;
    st_.camX  = kCircle * path_ * unit * std::cos(a);
    st_.camY  = kCircle * path_ * unit * std::sin(a);
    st_.camZ  = kNearer * path_ * unit * std::cos(c);
    st_.roll  = kRoll * path_ * std::sin(c);
    st_.yaw   = kYaw * path_ * std::cos(b);
    st_.pitch = kPitch * path_ * std::sin(b);
}

// -------------------------------------------- what each session goes through

void Picture::findCells()
{
    const Scene& s = f_.scene;
    cells_.resize(s.sessions.size());
    const float r = px(kRide) * path_;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const Session& q = s.sessions[i];
        const Place*   p = f_.layout.session(q.key);
        if (!p)
            continue;
        Cell& c = cells_[i];
        c.s     = &q;
        c.place = p;
        c.key   = q.key;
        c.R     = p->v[0];
        const float a = turn(f_.t, kRideEvery) + h01(q.key + 31) * kTau;
        c.rest = behind(p->x, p->y, p->z, D_) +
                 V3{r * std::cos(a), r * std::sin(a), r * kRideDeep * clock(2 * kRideEvery, h01(q.key + 32) * kTau)};
        c.p    = c.rest;

        const float to = levelOf(q.state), from = levelOf(q.before);
        const float since = std::min(static_cast<float>(sinceSeen(s, q.stateMs, f_.now)) / 1000, kLong);
        c.wakeWas = from;
        c.wake    = to + (from - to) * std::exp(-since / (to > from ? .22f : .7f));
        if (q.state == State::NeedsYou)
            c.waits = since;
        if (q.life.goneMs)
            c.end = static_cast<float>(f_.now - q.life.goneMs) / 1000;
    }

    // Two big moments of one session come one after the other. Until its turn has come,
    // nothing of the second shows.
    const auto begun = [&](const Event& e) { return newest(all_, e.kind, e.session, e.subject) != nullptr; };
    for (const Event& e : s.events) {
        Cell* c = cell(e.session);
        if (!c->s || begun(e))
            continue;
        if (e.kind == EventKind::SessionAppears)
            c->born = 0;
        if (e.kind == EventKind::SessionEnds)
            c->end = -1;
        if (e.kind == EventKind::SessionWaits)
            c->waits = -1;
        if (e.kind == EventKind::CallStarts)
            c->fresh.push_back({e.atMs, -1, -1, 0});
    }
}

void Picture::feel(const Beat& b)
{
    Cell& c = *cell(b.session);
    if (!c.s)
        return;
    switch (b.kind) {
    case EventKind::SessionAppears:
        c.born = b.age;
        c.gain = b.room;
        break;
    case EventKind::SessionEnds:
        c.end  = b.age;
        c.gain = b.room;
        break;
    case EventKind::SessionWaits:
        if (c.s->state == State::NeedsYou)
            c.waits = b.age;
        c.woke = c.rests = kLong;
        c.veil           = kWarn;
        break;
    case EventKind::SessionWakes:
        // What breaks is the state it was in.
        if (c.rests < kLong)
            c.veil = kViolet * .8f;
        else if (c.s->before != State::NeedsYou && !newest(all_, EventKind::SessionWaits, b.session))
            c.veil = kViolet * .8f;
        c.woke     = b.age;
        c.wokeGain = b.room;
        c.rests    = kLong;
        break;
    case EventKind::SessionRests:
        c.rests = b.age;
        c.woke  = kLong;
        break;
    case EventKind::SessionCompacts:
        c.packs     = b.age;
        c.packsGain = b.room;
        break;
    case EventKind::AgentBorn:
    case EventKind::AgentFinishes: {
        const Place* p = b.agent < 0 ? nullptr
                                     : f_.layout.panel(f_.scene.agents[static_cast<std::size_t>(b.agent)].key);
        if (!p)
            break;
        const V3    d     = norm(V3{p->x - c.place->x, p->y - c.place->y, 0});
        const float angle = std::atan2(d.y, d.x);
        if (b.kind == EventKind::AgentBorn && b.age < 2) {
            const float x = b.age - kTear;
            c.bulges.push_back({angle, x < 0 ? .95f * in3(b.age / kTear) + .22f * sat(b.age / kTear)
                                             : 1.1f * std::cos(x * 24) * std::exp(-x * 5.5f)});
            c.flash += .20f * b.room * hit(x, .05f, 4);
            c.p = c.p - d * (20 * ringing(x, 2.2f, 4));
        }
        if (b.kind == EventKind::AgentFinishes && b.age > kGulp - .25f && b.age < 3.2f) {
            const float x = b.age - kGulp;
            c.bulges.push_back({angle, x < 0 ? -.55f * sat((x + .25f) / .25f)
                                             : .9f * std::cos(x * 17) * std::exp(-x * 4.2f)});
            c.size *= 1 + .30f * ringing(x, 1.7f, 3);
            c.flash += .30f * b.room * hit(x, .06f, 2.4f);
            if (x > 0)
                c.pulses.push_back({x, mix(kCyan, kIce, .4f), 1.1f * b.room, d * -1.f});
        }
        break;
    }
    case EventKind::CallStarts: {
        const float since = b.age - (b.agent >= 0 ? kSubDelay : 0);
        c.fresh.push_back({b.atMs, since, -1, b.room * (.4f + .6f * b.flash)});
        if (since >= 0)
            c.flash += .06f * b.room * b.flash * hit(since, .05f, 7);
        break;
    }
    case EventKind::ResultArrives: {
        // It runs down the filament of its call.
        std::int64_t at = 0;
        if (const Beat* call = newest(all_, EventKind::CallStarts, b.session, b.subject))
            at = call->atMs;
        else
            for (const Work& w : f_.scene.work)
                if (w.key == b.subject)
                    at = w.startedMs;
        const auto it = std::find_if(c.fresh.rbegin(), c.fresh.rend(), [&](const Fresh& q) { return q.atMs == at; });
        if (it != c.fresh.rend())
            it->done = b.age;
        else if (at != 0)
            c.fresh.push_back({at, kLong, b.age, b.room});
        c.flash += .05f * b.room * b.flash * hit(b.age - .42f, .05f, 8);
        break;
    }
    case EventKind::MessageCharges: {
        // One that nothing has confirmed yet. The others are in letters().
        const bool known = std::any_of(f_.scene.messages.begin(), f_.scene.messages.end(),
                                       [&](const Message& m) { return m.key == b.subject; });
        if (!known)
            c.drain = std::max(c.drain, .35f * ease(b.age / .6f) * (1 - ease((b.age - 1.4f) / .8f)));
        break;
    }
    default: break;
    }
}

void Picture::letters()
{
    for (const Flight& q : flightsOf(f_)) {
        Cell &a = *cell(q.from), &b = *cell(q.to);
        if (!q.flies || !a.s || !b.s)
            continue;
        const FlightTime t    = flightTime(q.age);
        const float      room = roomOf(all_, f_.scene.messages[static_cast<std::size_t>(q.index)].key);
        const V3         d    = norm(b.rest - a.rest);
        a.drain = std::max(a.drain, ease(t.charge) * (t.launch < 0 ? 1 : std::exp(-t.launch * 3)));
        a.p     = a.p + d * (-30 * room * ringing(t.launch, 1.9f, 3.4f));
        if (t.landed < 0)
            continue;
        // It pushes the receiver away, which swings back with its filaments blown to the
        // far side.
        const float x = t.landed;
        b.p    = b.p + d * (92 * (.5f + .5f * room) * ringing(x, .62f, 1.9f));
        b.wind = b.wind + d * ((.45f + .55f * room) * 1.5f * hit(x, .09f, 1.7f) *
                               std::cos(std::max(0.f, x - .15f) * 3.1f));
        b.flash += .08f * room * hit(x, .08f, 2.4f);
        b.pulses.push_back({x, plus(kHot, kWhite, .12f), 1.25f * room, d});
        shake_ += 3 * room * ringing(x, 5, 5);
    }
}

void Picture::moods(Cell& c)
{
    const float strong = sat((c.wake - .42f) / .5f);
    c.beat = strong * heart(f_.t, c.key) + (1 - strong) * .55f * breathe(f_.t, 7, h01(c.key) * kTau);
    if (c.waits >= 0) {
        // Two slow, heavy beats, then a pulse for as long as it takes. Its phase is that
        // of the clock, so that it runs on when the event is no longer in the scene.
        const float u = turn(static_cast<double>(f_.now - c.s->stateMs) / 1000 - 3.4, 2.6);
        c.beat = 1.3f * swell(c.waits - .30f) + 1.5f * swell(c.waits - 1.55f) +
                 .9f * sat(c.waits - 3.4f) * std::pow(.5f - .5f * std::cos(u), 2.f);
    }
    if (c.born < kLong) {
        const float x = c.born - kIgnite;
        c.size *= x < 0 ? 0 : over(x / .5f, 2.6f);
        c.ink = sat(x / .25f);
        c.flash += .75f * c.gain * hit(x, .16f, 1.8f);
        if (x > 0 && x < 2)
            c.pulses.push_back({x, kIce, 1.1f * c.gain, {}});
        shake_ += 4 * c.gain * ringing(x, 6, 4.5f);
    }
    if (c.end >= 0) {
        c.size *= (1 + .22f * hit(c.end, .10f, 3)) * (1 - in3((c.end - .60f) / (kPoint - .60f)));
        c.flash += .5f * c.gain * in3(c.end / kPoint);
        c.ink = c.end < kPoint ? 1.f : 0.f;
        shake_ += 3 * c.gain * ringing(c.end - kPoint, 6, 5);
    }
    if (c.packs < 10) {
        const float x     = c.packs - kOpens;
        const float press = x < 0 ? ease(c.packs / kPressed) : 1 - over(x / .75f, 2.6f);
        // It trembles while it holds.
        const float held = x < 0 ? sat((c.packs - kPressed) / .3f) : 0;
        c.p = c.p + V3{std::sin(c.packs * 71), std::cos(c.packs * 83), 0} * (1.8f * held);
        c.length = 1 - .93f * press;
        c.size *= 1 - .52f * press;
        c.white = .15f * (x < 0 ? sat(press) : std::exp(-x * 4));
        c.flash += .5f * c.packsGain * hit(x, .12f, 2.2f);
        if (x > 0 && x < 2)
            c.pulses.push_back({x, mix(kTeal, kIce, .5f), 1.2f * c.packsGain, {}});
        shake_ += 3 * c.packsGain * ringing(x, 5, 4.5f);
    }
    if (c.woke < 3) {
        c.flash += .5f * c.wokeGain * hit(c.woke, .10f, 3);
        c.pulses.push_back({c.woke, kTeal, 1.3f * c.wokeGain, {}});
    }
    if (c.rests < 1.6f)
        c.pulses.push_back({c.rests, mix(kViolet, kIce, .35f), .35f, {}, true});

    // The core draws back from a filament that whips out.
    std::stable_sort(c.fresh.begin(), c.fresh.end(), [](const Fresh& a, const Fresh& b) { return a.atMs < b.atMs; });
}

// ------------------------------------------------------------------ the room

void Picture::light()
{
    float* user = st_.user;
    const float unit = f_.layout.W / kWide;
    // Many cells together would wash the dark lanes out.
    const float share = std::min(1.f, std::sqrt(6.f / static_cast<float>(std::max<std::size_t>(cells_.size(), 1))));
    std::size_t k     = 0;
    for (const Cell& c : cells_) {
        if (!c.s || k == kMostCells)
            continue;
        const float x = c.end - kPoint;   // since it is gone
        Col   col = tint(c, 0);
        float w   = (.034f + .034f * c.wake + .014f * c.beat * (.4f + c.wake) + .010f * std::min(c.flash, 1.2f)) *
                  c.ink * (1 - .75f * c.drain);
        float r = 470 + c.R * 4.2f + 30 * c.beat;
        if (c.waits >= .3f) {
            const float in = sat((c.waits - .3f) / .4f);
            w += (.024f + .055f * c.beat - w) * in;
            r += (560 + 430 * sat(c.beat) - r) * in;
        }
        if (c.born < kIgnite) {
            // The haze gathers with the light in it, and goes out for a beat.
            const float u = c.born / kIgnite;
            r   = 1500 * std::pow(1 - sat(u / .82f), 1.5f) + 60;
            w   = (.02f + .05f * ease(u / .82f) * (1 - sat((u - .82f) / .18f))) * sat(c.born / .3f);
            col = mix(kViolet, kIce, u);
        }
        float beam = c.ink * (1 - c.drain) * (.25f + 1.9f * sat((c.wake - .15f) / .7f) + .25f * std::min(c.flash, 1.5f));
        if (c.waits >= 0)
            beam += (.9f + .8f * c.beat - beam) * sat(c.waits / .5f);
        if (x > 0) {
            w    = .105f * c.gain * hit(x, .16f, 2.2f) + .030f * std::exp(-x * 1.3f) * sat((2.7f - x) / .6f);
            r    = 900;
            col  = mix(kIce, kAmber, .6f);
            beam = .5f * std::exp(-x * 2);
        }

        // The last blow as a shell of light that runs out through the wisps.
        float at = 0, power = 0, wide = 130;
        V3    way;
        const auto shell = [&](float age, float strong, float speed, float decay) {
            const float v = age < 0 ? 0 : strong * std::exp(-age * decay) * ease(age / .22f);
            if (v <= power)
                return false;
            power = v;
            at    = speed * age;
            wide  = 90 + 130 * age;
            return true;
        };
        if (c.waits >= 0) {
            shell(c.waits - .30f, 2.4f, 420, .9f);
            shell(c.waits - 1.55f, 3.0f, 420, .8f);
            if (c.waits > 4.2f)
                shell(turn(static_cast<double>(f_.now - c.s->stateMs) / 1000 - 4.2, 2.6) / kTau * 2.6f, 1.7f, 360, 1);
        }
        shell(c.born - kIgnite, 1.6f * c.gain, 900, 1.5f);
        shell(c.packs - kOpens, 1.1f * c.packsGain, 700, 1.7f);
        shell(c.woke, 1.3f * c.wokeGain, 900, 1.9f);
        for (const Pulse& q : c.pulses) {
            if (len(q.from) < .5f || q.c.r < .9f)
                continue;
            if (shell(q.age, 1.6f * q.power, 1250, 1.5f))
                way = q.from;
            col = mix(col, kHot, .38f * ease(q.age / .2f) * std::exp(-q.age * 1.8f));
        }

        user[4 * k]               = beam * .85f;
        user[4 * k + 1]           = at * K_;
        user[4 * k + 2]           = power * .5f;
        user[4 * k + 3]           = wide * K_;
        user[4 * (kWays + k)]     = way.x;
        user[4 * (kWays + k) + 1] = way.y;
        // The shader multiplies beams and shells by this light, so they follow its level.
        const AtLevel level(g_, levelAt(c));
        g_.light(c.p * K_, r * K_, col * (w * 1.15f * share));
        ++k;
    }
    user[4 * kInfo]     = static_cast<float>(k);
    user[4 * kInfo + 2] = unit;
}

// The panels on the screen, for the beams to be cut by them.
void Picture::shadows()
{
    std::size_t k = 0;
    for (const Board& b : boards_) {
        if (b.d.presence < .02f || k == kMostPanels)
            continue;
        const V3 q     = onScreen(b.q);
        float*   to    = st_.user + 4 * (kPanelsAt + k++);
        const float in = K_ * q.z * ease(b.d.presence);
        to[0]          = q.x;
        to[1]          = q.y;
        to[2]          = b.d.place->w / 2 * in * .97f;
        to[3]          = b.d.place->h / 2 * in;
    }
    st_.user[4 * kInfo + 1] = static_cast<float>(k);
}

// Depths, sizes and ways in pixels of a picture 2940 wide.
void Picture::motes(int count, float z0, float z1, float size, Col c, float life, Key seed, V3 way,
                    float wander, bool lit)
{
    const float z = (z0 + z1) / 2, k = (kDist + z) / kDist;
    Emitter     e;
    e.velocity = way * view_;
    e.at       = V3{0, 0, px(z)} - e.velocity * (life * .45f);
    e.spreadX  = {f_.W * .62f * k, 0, 0};
    e.spreadY  = {0, f_.H * .62f * k, 0};
    e.depth    = px((z1 - z0) / 2);
    e.wander   = px(wander);
    e.life     = life;
    e.vary     = .3f;
    e.size = e.sizeEnd = px(size);
    e.twinkle          = .35f;
    e.seed             = seed;
    // Some of them are seen where no light is.
    e.count = lit ? count * 2 / 3 : count;
    e.lit   = lit;
    e.color = e.colorEnd = c * (lit ? 20.f : 1.f);
    g_.emit(e);
    if (!lit)
        return;
    e.count = count - e.count;
    e.lit   = false;
    e.seed += 1000;
    e.color = e.colorEnd = c * .30f;
    g_.emit(e);
}

// Strands out of focus and dust, far behind everything.
void Picture::room()
{
    constexpr int kStrands = 26;
    for (int i = 0; i < kStrands; ++i) {
        const Key   k = 7717 + static_cast<Key>(i) * 131;
        const float z = 1300 + 2300 * h01(k), far = (kDist + z) / kDist;
        const V3    o{(h01(k + 1) - .5f) * f_.W * 1.25f * far, (h01(k + 2) - .5f) * f_.H * 1.3f * far, px(z)};
        const float a = h01(k + 3) * kTau, L = px(700 + 1100 * h01(k + 4));
        const V3    d{std::cos(a), std::sin(a) * .7f, 0}, q{-d.y, d.x, 0};
        const auto  sway = [&](int j, float by) {
            const float p = static_cast<float>(i + j);
            return V3{px(by) * clock(18.5, p), px(by) * clock(23.3, p * 1.7f + 1.6f), 0};
        };
        const Curve c{o - d * L + sway(0, 60), o - d * (L * .3f) + q * (L * .5f) + sway(1, 150),
                      o + d * (L * .3f) - q * (L * .45f) + sway(2, 150), o + d * L + sway(3, 60)};
        const Col   col = mix(kCyan, kViolet, h01(k + 5)) *
                        ((.075f + .10f * h01(k + 6)) * (.75f + .25f * clock(12.6, static_cast<float>(i))));
        for (int j = 0; j < 3; ++j) {
            const float w = px(12.f + 34 * j);
            stroke(g_, c, 9, w * 1.7f, w * .7f, col * .14f, .3f, 1, 0, .5f);
            stroke(g_, c, 9, w * .7f, w * 1.7f, col * .14f, 1, .2f, .5f, 1);
        }
        g_.glow(c.at(.5f), px(130), col * .8f, 2);
    }
    motes(3600, 700, 3200, 1.8f, kWhite * .55f, 31, 11, {10, -6, 0}, 17, true);
    motes(22, 1300, 2800, 34, mix(kCyan, kViolet, .5f) * .030f, 41, 21, {-11, -5, 0}, 48, false);
    motes(3000, -400, 500, 1.3f, kWhite * .75f, 15, 12, {-63, -29, -7}, 40, true);
}

// The large ones first, there is room for sixteen.
void Picture::fronts()
{
    for (const Cell& c : cells_) {
        if (!c.s)
            continue;
        g_.shock({c.p, c.born - kIgnite, 20 * c.gain, 1350, 190, 1.25f});
        if (c.end >= 0)
            g_.shock({c.p, c.end - kPoint, 14 * c.gain, 1100, 170, 1.3f});
        g_.shock({c.p, c.packs - kOpens, 17 * c.packsGain, 850, 260, 1.2f});
        if (c.waits >= 0) {
            g_.shock({c.p, c.waits - .30f, 14, 460, 260, 1.4f});
            g_.shock({c.p, c.waits - 1.55f, 16, 460, 260, 1.3f});
        }
        g_.shock({c.p, c.woke, 13 * c.wokeGain, 1700, 120, 2});
    }
    for (const Beat& b : all_) {
        const Cell& c = *cell(b.session);
        if (!c.s)
            continue;
        if (b.kind == EventKind::AgentBorn)
            g_.shock({c.p, b.age - kTear, 7 * b.room, 1200, 120, 2.6f});
        if (b.kind == EventKind::AgentFinishes)
            g_.shock({c.p, b.age - kGulp, 11 * b.room, 1100, 160, 1.8f});
        if (b.kind == EventKind::CallStarts && b.front && c.ink > 0)
            g_.shock({c.p, b.age - (b.agent >= 0 ? kSubDelay : 0), 5.5f * b.room, 1500, 85, 3.6f, true});
    }
}

// ----------------------------------------------------------------- filaments

// The body of the cell. They stand for nothing and have no tips.
void Picture::roots(const Cell& c)
{
    const float amp = .55f + .45f * c.wake;
    for (int j = 0; j < 11; ++j) {
        const Key   k = c.key + static_cast<Key>(j);
        const float a = j * kTau / 11 + .5f * h01(k);
        float       grown = c.length;
        if (c.born < kLong)
            grown *= over((c.born - kIgnite - j * .045f) / .5f, 1.6f);
        if (c.end >= 0)
            grown *= 1 - in3((c.end - .02f * j) / .7f);
        if (grown <= .01f)
            continue;
        const float R = c.R, L = R * (1.6f + 1.7f * h01(k + 40)) * grown;
        const V3    d{std::cos(a), std::sin(a), h01(k + 80) - .5f}, q{-d.y, d.x, 0};
        const float sw = clock(7.85, j * 1.9f) * .22f * amp;
        const Curve v{c.p + d * (R * (c.size + .5f)), c.p + d * (R + L * .3f) + q * (L * (.16f + sw * .4f)),
                      c.p + d * (R + L * .7f) - q * (L * (.14f - sw)), c.p + d * (R + L) + q * (L * sw * 1.6f)};
        stroke(g_, v, 9, R * .20f, 1.5f,
               tint(c, .4f) * ((.10f + .10f * c.beat + .10f * std::min(c.flash, 2.f)) * (.4f + .6f * c.wake)), 1, .15f);
    }
}

void Picture::filaments(const Cell& c)
{
    if (c.ink <= 0 || c.born < kIgnite)
        return;
    const AtLevel level(g_, levelAt(c));
    roots(c);

    const Session& s   = *c.s;
    const float    R   = c.R;
    const V3       P   = c.p;
    // It stops for a moment when it begins to wait, and catches up.
    const double freeze = c.waits < 0 ? 0 : c.waits < .15f ? c.waits : .15f * (1 - ease((c.waits - .15f) / 1.5f));
    const double lt     = f_.t - freeze;
    const float  amp    = c.waits >= 0 ? .5f : .55f + .45f * c.wake;
    const float  t1 = turn(lt, 7.3), t2 = turn(lt, 8.16);
    const float  thin  = std::min(1.f, .07f + .93f * c.length * c.length);
    const float  crowd = crowdLight(s.calls.size()), share = thin * crowd;
    const std::int64_t cut = c.packs < kLong ? f_.now - static_cast<std::int64_t>(c.packs * 1000) : 0;
    const bool   blown  = len(c.wind) > .01f;
    // The same colors for all of them, at the middle of each piece.
    constexpr int kMost = 18;
    std::array<Col, kMost + 1> hue;
    for (int j = 0; j <= kMost; ++j)
        hue[static_cast<std::size_t>(j)] = tint(c, j / static_cast<float>(kMost));

    auto fresh = c.fresh.begin();
    for (const std::int64_t h : s.calls) {
        const float hour = (f_.now - h) / 3'600'000.f;
        if (h > f_.now || hour >= 1)
            continue;
        while (fresh != c.fresh.end() && fresh->atMs < h)
            ++fresh;
        const bool  news  = fresh != c.fresh.end() && fresh->atMs == h;
        float       since = news ? fresh->since : kLong;
        const float done  = news ? fresh->done : -1;
        const float light = news ? fresh->light : 1;

        const Key   k  = c.key ^ (static_cast<Key>(h) * 2654435761u);
        const float ph = h01(k + 7);
        if (c.born < kLong)
            since = std::min(since, c.born - kIgnite - .1f - .9f * ph);
        if (since < 0)
            continue;
        const float pull = c.end >= 0 ? 1 - in3((c.end - .30f * ph) / (kDrawnIn - .30f)) : 1;
        if (pull <= .01f)
            continue;

        const float u = (h01(k) * 2 - 1) * .8f, a = h01(k + 1) * kTau, q = std::sqrt(1 - u * u);
        const V3    d{q * std::cos(a), q * std::sin(a), u};
        const V3    w = norm(V3{h01(k + 2) - .5f, h01(k + 3) - .5f, h01(k + 4) - .5f});
        const V3    side = norm(V3{-d.y, d.x, d.z * .3f});

        // It whips out and quivers, and is longest while it is new.
        const bool young = since < 3;
        float      L     = R * (1.2f + 5.4f * hour) * (.8f + .4f * h01(k + 8));
        if (since < 12)
            L += R * (2.6f + 1.4f * ph) * std::exp(-since * .40f);
        if (h < cut && c.packs > kPressed)
            L *= 1 - .45f * (1 - ease((c.packs - 4) / 6));
        L *= (since < .12f ? over(since / .12f, 1.1f) : 1 + .16f * ringing(since - .12f, 5, 6)) * pull * c.length;
        if (c.waits < 0)
            L *= 1 + .035f * c.beat;

        const float phase = ph * 5, s1 = std::sin(t1 + phase + d.x * 1.7f), s2 = std::cos(t2 + phase * 1.15f + d.y * 1.9f);
        const float qv = young ? ringing(since - .05f, 8.5f, 3.4f) * .32f : 0;
        const V3    sw = (V3{s1, s2, .4f * s1} * .15f + V3{s2, -s1, 0} * .06f) * (L * amp);
        const float r  = R * c.size;
        Curve       v{P + d * (r * .5f), P + d * (r + L * .35f) + w * (L * .16f) + sw * .3f + side * (L * qv * .5f),
                P + d * (r + L * .7f) - w * (L * .20f) + sw * .9f - side * (L * qv),
                P + d * (r + L) + sw * 1.5f + side * (L * qv * 1.2f)};
        if (blown) {
            const V3 by = c.wind * (L * (.7f + .6f * ph));
            v.b         = v.b + by * .10f;
            v.c         = v.c + by * .42f;
            v.d         = v.d + by * .95f;
        }

        const float recent = since < 12 ? std::exp(-since * .4f) : 0;
        const float b = (.075f + .52f * std::pow(1 - hour, 1.8f) * (.8f + .2f * recent)) * (.32f + .68f * c.wake) *
                        (1 + .35f * c.beat + .16f * std::min(c.flash, 3.f)) * (1 - .7f * c.drain) * share;
        const bool  call = news && fresh->since < kLong;
        const float hot  = call && since < 6 ? light * std::exp(-since * 1.15f) * sat(since / .05f) : 0;
        // Light runs inward while the session works. A result is a spark that runs down
        // the filament of its call.
        const double per   = 1.7 + 2.0 * ph;
        const float  run   = static_cast<float>(std::fmod(lt + ph * 31, per)) / 1.1f;
        const bool   runs  = run < 1.15f && c.wake > .5f;
        const float  spark = done >= 0 && done < .42f ? 1 - in3(.25f + .75f * done / .42f) : -1;
        const int    pieces = young || spark >= 0 ? kMost : std::clamp(static_cast<int>(L * K_ / 26), 5, 14);

        V3 from = v.a;
        for (int j = 0; j < pieces; ++j) {
            const float e = (j + 1.f) / pieces, m = (j + .5f) / pieces;
            const V3    to = v.at(e);
            Col col = hue[static_cast<std::size_t>(m * kMost + .5f)] * (b * (.76f - .41f * m) * (.32f + .68f * sat(m * 3)));
            if (hour < .02f)
                col = plus(col, kIce, .10f * share * (1 - m) * c.wake);
            if (runs) {
                const float x = (1 - run) - m;
                col = plus(col, kIce, .58f * share * c.wake * std::exp(-x * x * 60) * (.35f + .65f * (1 - hour)));
            }
            if (hot > .01f) {
                col = plus(col, kAmber, hot * (.44f + .7f * std::exp(-since * 8)) * (.18f + .97f * m));
                if (since < .7f) {
                    const float x = since / .20f - m;
                    col           = plus(col, kAmber, .9f * light * std::exp(-x * x * 26));
                }
            }
            for (const Pulse& p : c.pulses) {
                if (p.inward) {
                    const float x = m - (1 - p.age / 1.1f);
                    col = plus(col, p.c, p.power * std::sqrt(share) * std::exp(-x * x * 40));
                    continue;
                }
                const float late = len(p.from) > .5f ? .20f * (1 + d.x * p.from.x + d.y * p.from.y) : .12f * ph;
                const float x    = (p.age - late) / .55f - m;
                if (p.age <= late * .5f)
                    continue;
                const float z = x > 0 ? std::exp(-x * 4.2f) : std::exp(-x * x * 90);
                col = plus(col, p.c, p.power * z * std::sqrt(share) * (.06f + .94f * m * std::min(1.f, m * 1.6f)) *
                                         std::exp(-p.age * .9f));
            }
            if (spark >= 0) {
                const float x = spark - m;
                col = plus(col, kIce, 1.6f * light * (.12f + .88f * m) * std::exp(-x * x * (x < 0 ? 26 : 500)));
            }
            g_.line(from, to, 2.1f - 1.4f * (m - .5f / pieces) + 2.6f * hot, 2.1f - 1.4f * e + 2.6f * hot, col);
            from = to;
        }
        g_.glow(v.d, 4 + 3 * (1 - hour) + 8 * hot,
                plus(hue[kMost] * (b * 1.5f / std::sqrt(crowd)), kAmber, hot * (.5f + .6f * std::exp(-since * 7))), 2);
        if (spark >= 0)
            g_.glow(v.at(sat(spark)), 17, kWhite * (.7f * light * sat(spark * 1.6f)), 2.2f);

        // Amber bursts from its tip and nowhere else.
        if (call && since < 1.1f) {
            g_.glow(v.d, 54, plus(kAmber, kWhite, .15f) * (.30f * light * hit(since - .06f, .09f, 6)), 3);
            if (since > .08f) {
                Emitter e;
                e.at       = v.d;
                e.ball     = 5;
                e.outward  = 330;
                e.drag     = 4.5f;
                e.velocity = d * 260.f;
                e.count    = 45;
                e.life     = 1;
                e.vary     = .6f;
                e.age      = since - .08f;
                e.size     = 2.4f;
                e.sizeEnd  = .8f;
                e.stretch  = .03f;
                e.color    = plus(kAmber, kWhite, .2f) * (1.4f * light);
                e.colorEnd = kAmber * .3f;
                e.seed     = k + 13;
                spray(e);
            }
        }
    }
}

// ------------------------------------------------------------ panels and links

void Picture::findBoards()
{
    for (const Drawable& d : drawables(f_)) {
        const Cell& c = *cell(d.session);
        if (!c.s)
            continue;
        Board b;
        b.d = d;

        // It opens when what it belongs to has arrived.
        float opened = kLong;
        if (c.born < kLong)
            opened = c.born - kTerminalAt;
        if (d.kind == PanelKind::Agent) {
            const Agent& a = f_.scene.agents[static_cast<std::size_t>(d.index)];
            if (const Beat* e = newest(all_, EventKind::AgentBorn, d.session, a.key))
                opened = std::min(opened, e->age - kArrive);
        }
        if (opened < 1) {
            b.d.presence = std::min(d.presence, ease(opened / (d.kind == PanelKind::Agent ? .34f : .48f)));
        }

        const Place& p = *d.place;
        const float  a = turn(f_.t, kRideEvery) + h01(c.key + 31) * kTau - kBehind, r = px(kRide) * path_;
        b.q = behind(p.x, p.y, p.z, D_) +
              V3{r * std::cos(a), r * std::sin(a), r * kRideDeep * clock(2 * kRideEvery, h01(c.key + 32) * kTau - kBehind / 2)};
        boards_.push_back(b);
    }

    for (const Beat& e : all_) {
        if (e.kind != EventKind::CallStarts || e.age > 1.3f)
            continue;
        for (Board& b : boards_)
            if (b.d.session == e.session && (e.agent >= 0 ? b.d.kind == PanelKind::Agent && b.d.index == e.agent
                                                          : b.d.kind == PanelKind::Terminal))
                b.knock = std::min(1.f, b.knock + e.room * hit(e.age, .03f, 7));
    }

    for (Board& b : boards_) {
        const Cell& c  = *cell(b.d.session);
        const V3    p  = c.p;
        const float dx = p.x - b.q.x, dy = p.y - b.q.y;
        const float k  = std::min({1.f, b.d.place->w / 2 / std::max(1.f, std::fabs(dx)),
                                  b.d.place->h / 2 / std::max(1.f, std::fabs(dy))});
        const V3    e  = b.q + V3{dx * k, dy * k, 0}, d = norm(V3{-dx, -dy, 0}), n{d.y, -d.x, 0};
        const float sw = 26 * clock(10.5, h01(b.d.place->key) * kTau);
        b.tie = {p + d * (c.R * c.size), mix(p, e, .4f) + V3{dy * .10f, -dx * .10f, -60} + n * sw,
                 mix(p, e, .75f) + V3{-dy * .06f, dx * .06f, -30} - n * (sw * .6f), e};
    }
}

void Picture::link(const Board& b)
{
    const Cell& c = *cell(b.d.session);
    const float a = b.d.presence * c.ink;
    if (a <= 0)
        return;
    const AtLevel level(g_, b.d.level);
    const bool  agent = b.d.kind == PanelKind::Agent;
    const Col   base  = agent                          ? kCyan
                        : b.d.kind == PanelKind::Work ? kAmber
                                                      : mix(kIce * .6f, kWarn, c.red(.8f));
    stroke(g_, b.tie, 18, 5, 1.6f, base * (.26f * a * (agent || c.wake > .5f ? 1.f : .6f)), 1, .8f);

    // Light runs up from a subagent while it works.
    if (agent && f_.scene.agents[static_cast<std::size_t>(b.d.index)].running)
        for (int m = 0; m < 2; ++m) {
            const float u = 1 - static_cast<float>(std::fmod(f_.t * .30 + m * .5 + h01(b.d.place->key + 5), 1.0));
            const float in = sat((1 - u) / .1f) * sat(u / .1f);
            stroke(g_, b.tie, 6, .8f, 4, kCyan * (.60f * a * in), 1, .1f, u, std::min(1.f, u + .11f));
        }
    if (b.d.kind == PanelKind::Work) {
        const Work& w = f_.scene.work[static_cast<std::size_t>(b.d.index)];
        const float x = sinceSeen(f_.scene, w.life.bornMs, f_.now) / 1000.f;
        g_.glow(b.tie.d, 120, kAmber * (.35f * hit(x, .06f, 6)), 2.8f);
    }
}

// What a call sends along the links, drawn under the cells.
void Picture::board(const Board& b)
{
    if (b.d.presence <= .004f)
        return;
    const AtLevel level(g_, b.d.level);
    const Cell&  c    = *cell(b.d.session);
    const Place&  p    = *b.d.place;
    const bool    term = b.d.kind == PanelKind::Terminal;
    const float   w = term ? c.wake : 1, phase = h01(p.key + 3) * kTau;
    const float   yaw = -(p.x / f_.W) * kTurn + kSwing * path_ * clock(19, phase);
    const float   pit = .022f * clock(21.7, phase * 1.7f) + .02f * b.knock;
    const V3      ux{std::cos(yaw), 0, std::sin(yaw)};
    const V3      uy = norm(V3{std::sin(yaw) * std::sin(pit), std::cos(pit), -std::sin(pit)});

    PanelInk k;
    k.accent  = b.d.kind != PanelKind::Tasks;
    k.prose   = kIce * .62f;
    k.quiet   = kIce * .27f;
    k.command = mix(kCyan, kIce, .15f) * .95f;
    k.frame   = kCyan;
    k.bright  = .88f * (1 + .12f * b.knock);
    switch (b.d.kind) {
    case PanelKind::Terminal:
        k.frame = mix(mix(kViolet * .9f, kCyan, sat((w - .15f) / .5f)), kWarn, c.red(.9f));
        k.bright *= .62f + .38f * sat(w);
        break;
    case PanelKind::Agent:
        if (!f_.scene.agents[static_cast<std::size_t>(b.d.index)].running)
            k.bright *= .5f;
        break;
    case PanelKind::Work:
        k.frame   = kAmber;
        k.command = kAmber * 1.2f;
        k.fill    = .028f;
        break;
    case PanelKind::Tasks:
        k.frame   = kIce * .6f;
        k.command = kCyan * 1.5f;
        k.header  = 0;
        break;
    }

    const std::size_t from = g_.inst.size();
    panel(f_, b.d, b.q + V3{0, 0, 8 * b.knock} + norm(V3{b.q.x - c.p.x, b.q.y - c.p.y, 0}) * (3 * b.knock), ux, uy, k);
    hold(from, (b.d.presence > .98f ? .54f : .8f) * b.d.level, .30f);
    if (b.d.kind == PanelKind::Agent && b.d.presence > .9f) {
        g_.glow(b.tie.d, 28 + 6 * b.knock, kCyan * ((.35f + .20f * b.knock) * k.bright), 2.4f);
        g_.arc(b.tie.d, kX, kY, 8, 1.2f, 0, kTau, kIce * (.42f * k.bright));
    }
}

// -------------------------------------------------------------------- nuclei

// Haze and grains wind in to one point, and the place around it goes dark.
void Picture::gathers(const Cell& c)
{
    const float b = c.born, x = b - kIgnite, u = sat(b);
    if (x > .6f)
        return;
    const AtLevel level(g_, levelAt(c));
    const V3  p = c.p;
    const Key k = c.key;
    g_.glow(p, 560, dark(.60f * ease(b / .9f) * (1 - sat(x / .5f))), 1.6f);

    if (b < 1.35f) {
        Emitter e;
        e.at       = p;
        e.ball     = 780;
        e.target   = p;
        e.pull     = 1;
        e.swirl    = .62f;
        e.count    = 960;
        e.life     = .98f;
        e.vary     = .35f;
        e.age      = b;
        e.stagger  = .20f;
        e.size     = 2.0f;
        e.sizeEnd  = 1.2f;
        e.stretch  = .035f;
        e.color    = kViolet * (.72f * c.gain * ease(b / .35f));
        e.colorEnd = kIce * (.7f * c.gain);
        e.seed     = k;
        spray(e);

        constexpr int kArms = 9, kPieces = 24;
        for (int j = 0; j < kArms; ++j) {
            const float a0   = j * kTau / kArms + .5f * h01(k + static_cast<Key>(j));
            const float show = sat(b / .25f) * (1 - sat((b - 1.05f) / .30f)) * (.45f + .55f * c.gain);
            const float far  = (760 + 260 * h01(k + static_cast<Key>(j) + 20)) * (1 - .93f * ease(b / 1.15f));
            V3          from;
            for (int m = 0; m <= kPieces; ++m) {
                const float v  = m / static_cast<float>(kPieces);
                const float rr = far * std::pow(1 - v, 1.3f) + 6, a = a0 + 2.6f * v + 2.9f * u * u;
                V3          to = p + V3{rr * std::cos(a), rr * std::sin(a) * .82f, 60 * std::sin(a + j)};
                // Around a panel the arm comes apart, as if it had to squeeze past.
                const float o = open(to), torn = h01(k + static_cast<Key>(j * 31 + m));
                to = to + V3{torn - .5f, h01(k + static_cast<Key>(j * 57 + m)) - .5f, 0} * (44 * (1 - o));
                if (m > 0) {
                    const float f    = std::sin(v * kPi) * show * (o + (1 - o) * (torn > .55f ? .7f : .08f));
                    const float w0   = 1 - v, w = w0 * (.4f + .6f * o);
                    const Col   col = mix(kViolet, mix(kCyan, kIce, .4f), v * u);
                    // The wide light is round, bands would show where they meet.
                    g_.glow(to, 70 * w + 8, col * (.17f * f), 2);
                    g_.line(from, to, 9 * w + 2, 8.5f * w + 2, col * (.17f * f));
                    g_.line(from, to, 1.6f, 1.4f, col * (.50f * f));
                }
                from = to;
            }
        }
    }
    g_.glow(p, 16 + 34 * u, mix(kViolet, kIce, u) * (.7f * ease(u) * (1 - sat(x / .3f))), 2.2f);
}

// Threads grow out of the core on winding ways, light at their heads, and fade from
// the root.
void Picture::ignites(const Cell& c)
{
    const float x = c.born - kIgnite;
    if (x < 0 || x > 2.6f)
        return;
    const AtLevel level(g_, levelAt(c));
    constexpr int kThreads = 84;
    const V3      p        = c.p;
    const float   power    = 1.15f * c.gain * ease(x / .10f);
    for (int j = 0; j < kThreads; ++j) {
        const Key   q  = c.key * 17 + static_cast<Key>(j) * 613;
        const float a  = (j + 1.4f * h01(q)) * kTau / kThreads, l = 560 * (.30f + .85f * h01(q + 2) * h01(q + 3));
        const float h  = out3((x - .22f * h01(q + 4)) / (.55f + .5f * h01(q + 5)));
        const float die = std::exp(-std::max(0.f, x - .5f) * (1.4f + 1.6f * h01(q + 6)));
        if (h <= 0 || die < .01f)
            continue;
        const V3    d = norm(V3{std::cos(a), std::sin(a), (h01(q + 1) - .5f) * .9f}), s{-d.y, d.x, 0};
        const float w = (h01(q + 7) - .5f) * l * .55f;
        const Curve k{p + d * 14.f, p + d * (l * .35f) + s * w, p + d * (l * .7f) - s * (w * .9f),
                      p + d * l + s * (w * .5f + 10 * std::sin(x * 3 + j))};
        stroke(g_, k, 10, .9f, 1.6f, mix(kWhite, kCyan, .55f + .45f * sat(x * 2)) * (.42f * power * die), .25f, 1, 0, h);
        stroke(g_, k, 5, .8f, 3.4f, mix(kWhite, kCyan, sat(x)) * (power * die * (1 - .6f * sat(x))), 0, 1,
               std::max(0.f, h - .22f), h);
    }
    Emitter e;
    e.at       = p;
    e.ball     = 60;
    e.outward  = 760;
    e.drag     = 2.4f;
    e.count    = static_cast<int>(660 * c.gain);
    e.life     = 2.4f;
    e.vary     = .6f;
    e.age      = x;
    e.size     = 2.4f;
    e.sizeEnd  = .8f;
    e.stretch  = .04f;
    e.wander   = 46;
    e.color    = mix(kIce, kCyan, .3f) * (.15f + .95f * sat(x / .2f) * std::exp(-x * 1.5f));
    e.colorEnd = kCyan * .25f;
    e.seed     = c.key + 1;
    spray(e);
}

// The light drains to a point, a last strike, and embers drift over a dark patch.
void Picture::ends(const Cell& c)
{
    if (c.end < 0)
        return;
    const AtLevel level(g_, levelAt(c));
    const V3 p = c.p;
    if (c.end < kPoint) {
        Emitter e;
        e.at       = p;
        e.ball     = 520;
        e.target   = p;
        e.pull     = 1;
        e.swirl    = -.18f;
        e.count    = 600;
        e.life     = .8f;
        e.age      = c.end;
        e.stagger  = .4f;
        e.size     = 2.4f;
        e.sizeEnd  = 1.2f;
        e.stretch  = .04f;
        e.color    = tint(c, 0) * .8f;
        e.colorEnd = kIce * 1.1f;
        e.seed     = c.key + 3;
        spray(e);
    }
    if (c.end < kPoint - .15f)
        return;
    const float x = c.end - kPoint, left = sat((2.6f - x) / .8f);   // its place is given away then
    g_.glow(p, 480, dark(.85f * sat(x / .25f) * (1 - ease((x - 1.2f) / 1.4f))), 1.1f);
    g_.glow(p, 24, mix(kWhite, kAmber, sat(x * 5)) * (1.3f * c.gain * hit(x, .03f, 11)), 2);
    g_.glow(p, 9, mix(kWhite, kAmber, .5f) * (1.4f * hit(x, .02f, .9f) * left), 1.5f);
    if (x <= 0)
        return;
    Emitter e;
    e.at       = p;
    e.ball     = 85;
    e.outward  = 260;
    e.drag     = 1;
    e.gravity  = {14, 38, 0};
    e.wander   = 46;
    e.count    = static_cast<int>(640 * (.4f + .6f * c.gain));
    e.life     = 2.75f;
    e.vary     = .55f;
    e.age      = x;
    e.size     = 3.4f;
    e.sizeEnd  = 1.2f;
    e.color    = mix(kIce, kAmber, .88f) * (.08f + 1.05f * ease(x / .55f));
    e.colorEnd = mix(kViolet, kAmber, .4f) * .35f;
    e.twinkle  = .6f;
    e.seed     = c.key + 2;
    spray(e);
}

void Picture::packs(const Cell& c)
{
    const float x = c.packs - kOpens;
    Emitter     e;
    e.at = c.p;
    if (c.packs < 1.1f) {
        e.ball     = c.R * 6.5f;
        e.target   = c.p;
        e.pull     = 1;
        e.count    = 1200;
        e.life     = .7f;
        e.vary     = .3f;
        e.age      = c.packs;
        e.stagger  = .35f;
        e.size     = 2.6f;
        e.sizeEnd  = 1.3f;
        e.stretch  = .05f;
        e.color    = kCyan * (.7f * c.packsGain);
        e.colorEnd = kTeal * (.22f * c.packsGain);
        e.seed     = c.key + 4;
        spray(e);
    }
    if (x >= 0 && x < 2.6f) {
        e          = {};
        e.at       = c.p;
        e.ball     = c.R;
        e.outward  = 620;
        e.drag     = 1.7f;
        e.wander   = 40;
        e.count    = 420;
        e.life     = 2.6f;
        e.age      = x;
        e.size     = 2.6f;
        e.sizeEnd  = 1;
        e.color    = mix(kWhite, kTeal, .4f) * (c.packsGain * (.45f + .35f * sat(x / .2f) * std::exp(-x * 3)));
        e.colorEnd = kTeal * (.3f * c.packsGain);
        e.seed     = c.key + 5;
        spray(e);
    }
}

// It swells where a subagent leaves and dents where one comes back.
void Picture::membrane(const Cell& c, float r, float fl, float live)
{
    constexpr int kPieces = 64;
    const float   phase = h01(c.key) * 6;
    const Col     col   = tint(c, 0) * ((.27f + .10f * c.wake + .22f * c.beat + .25f * fl) * live);
    const float   s3 = turn(f_.t, 7), s5 = turn(f_.t, 4.83);
    V3            from;
    for (int j = 0; j <= kPieces; ++j) {
        const float a = j * kTau / kPieces;
        float       m = 1.20f + .035f * std::sin(3 * a + s3 + phase) + .025f * std::sin(5 * a - s5) + .075f * c.beat;
        for (const Bulge& b : c.bulges) {
            const float x = std::remainder(a - b.angle, kTau);
            m += b.by * std::exp(-x * x / .11f);
        }
        const V3 to = c.p + V3{std::cos(a), std::sin(a), 0} * (r * m);
        if (j > 0)
            g_.line(from, to, 2.4f, 2.4f, col);
        from = to;
    }
    for (const Bulge& b : c.bulges)
        if (b.by > 0)
            g_.glow(c.p + V3{std::cos(b.angle), std::sin(b.angle), 0} * (r * (.9f + .75f * b.by)),
                    r * (.5f + .55f * b.by), mix(kCyan, kIce, .5f) * (.8f * std::min(1.f, b.by)), 1.7f);
}

// Its rest breaks: a jagged crack, and shards of the old color fly off.
void Picture::cracks(const Cell& c, float r)
{
    const float x = c.woke;
    if (x > 2.5f)
        return;
    const float f = hit(x, .03f, 5.5f) * (.4f + .6f * c.wokeGain);
    for (int j = 0; j < 7; ++j) {
        const Key   q = c.key + 60 + static_cast<Key>(j);
        const float a = j * kTau / 7 + 1.1f * h01(q), l = r * (3.5f + 3 * h01(q + 10)) * sat(x / .05f);
        V3          from = c.p;
        for (int m = 1; m <= 7 && f > .01f; ++m) {
            const float at = a + (h01(c.key + static_cast<Key>(j * 13 + m)) - .5f) * 1.5f;
            const V3    to = from + V3{std::cos(at), std::sin(at), 0} * (l / 7);
            g_.line(from, to, 4.6f - .55f * m, 4.0f - .55f * m, mix(kIce, kTeal, .3f) * (1.5f * f));
            from = to;
        }
    }
    Emitter e;
    e.at       = c.p;
    e.ball     = r * 1.4f;
    e.outward  = 1050;
    e.drag     = 3.2f;
    e.gravity  = {0, 80, 0};
    e.count    = static_cast<int>(700 * (.4f + .6f * c.wokeGain));
    e.life     = 1.7f;
    e.vary     = .6f;
    e.age      = x;
    e.size     = 3;
    e.sizeEnd  = .8f;
    e.stretch  = .03f;
    e.color    = c.veil * (1 + 1.1f * std::exp(-x * 7));
    e.colorEnd = kTeal * .5f;
    e.seed     = c.key + 6;
    spray(e);
}

void Picture::nucleus(const Cell& c)
{
    if (c.born < kIgnite || c.ink <= 0)
        return;
    const AtLevel level(g_, levelAt(c));
    const V3   p = c.p;
    const float R = c.R, r = R * c.size, red = c.red(0);
    const float w    = std::max(c.wake, .85f * red);
    const float fl   = c.flash / (1 + .35f * c.flash);
    const float live = (1 - .75f * c.drain) * c.ink, calm = 1 - .50f * sat((R - 50) / 28);
    const Col   base = tint(c, 0);

    g_.glow(p, r * 1.75f, dark(.80f * live), 1);
    g_.glow(p, r * 4.2f, base * (((.04f + .07f * w + .07f * c.beat) * calm + .13f * fl) * live), 2.8f);
    g_.glow(p, r * (1.1f + .10f * c.beat),
            mix(base, kIce, .35f * w * (1 - red)) * (((.06f + .12f * w + .10f * c.beat) * calm + .15f * fl) * live), 1.9f);
    g_.glow(p, r * (.40f + .06f * c.beat),
            mix(kIce, plus(kWarn, kWhite, .25f), red) * (((.08f + .10f * w + .21f * c.beat) * calm + .28f * fl) * live), 1.9f);

    // Plasma that turns inside the membrane.
    for (int j = 0; j < 5; ++j) {
        const float a = turn(f_.t, 12.6 / (1 + .44 * j)) * (j % 2 ? -1.f : 1.f) + j * 1.9f;
        const float q = r * (.45f + .22f * clock(9, j * 2.1f));
        g_.glow(p + V3{q * std::cos(a), q * std::sin(a) * .85f, 0}, r * .42f,
                base * ((.08f + .10f * w + .08f * c.beat) * calm * live), 1.8f);
    }
    Emitter e;
    e.at       = p;
    e.ball     = r * 1.35f;
    e.count    = 220;
    e.life     = 5;
    e.swirl    = .05f;
    e.wander   = 12;
    e.size     = 1.7f;
    e.sizeEnd  = 1.2f;
    e.color    = mix(base, kIce, .4f) * ((.35f + .9f * w) * live);
    e.colorEnd = base * (.4f * live);
    e.twinkle  = .5f;
    e.seed     = c.key + 9;
    g_.emit(e);

    membrane(c, r, fl, live);

    // Two tilted rings, so that the cell reads as a body in space.
    const float a = 1 + .5f * h01(c.key + 9), b = h01(c.key + 10) * kTau + turn(f_.t, 18), b2 = 1 - turn(f_.t, 26);
    const V3    u1 = norm(V3{std::cos(b), std::sin(b) * .5f, std::sin(b)});
    const V3    v1 = norm(V3{-std::sin(b) * std::cos(a), std::cos(a) * .9f, std::cos(b)});
    const V3    u2 = norm(V3{std::cos(b2) * .6f, std::sin(b2), std::cos(b2)});
    const V3    v2 = norm(V3{-std::sin(b2), .5f, std::sin(b2) * .8f});
    g_.arc(p, u1, v1, r * 1.62f, .9f, 0, kTau, base * (.7f * live));
    g_.arc(p, u2, v2, r * 1.75f, .7f, 0, kTau, base * (.4f * live));

    // It waits for its own background work: half bright, and a dashed ring that turns.
    if (c.s->state == State::Awaiting) {
        const float o = turn(f_.t, 25), in = sat(c.rests / 1.1f);
        g_.arc(p, V3{std::cos(o), std::sin(o), 0}, V3{-std::sin(o), std::cos(o), 0}, r * 1.50f, 1.4f, 0, kTau,
               kIce * (.42f * live * in), 28, .5f);
    }
    if (c.s->context >= 0) {
        const float share = std::min(1.f, c.s->context) * (c.born < kLong ? ease((c.born - 1.7f) / .7f) : 1);
        const Col   col   = mix(c.s->context > .8f ? kAmber : kIce, kWarn, .7f * red) * live;
        if (share > 0)
            g_.arc(p, kX, kY, r * 1.36f, 2.8f, 0, kTau * share, col * (.30f + .06f * w + .15f * fl));
        g_.arc(p, kX, kY, r * 1.36f, .6f, 0, kTau, col * .18f);
    }

    if (c.waits >= 0) {
        const float in = ease((c.waits - .15f) / .8f);
        g_.glow(p, r * (2.6f + 1.6f * c.beat), kWarn * (.10f * in + .20f * c.beat), 2.6f);
        // Red motes carry it outward.
        e          = {};
        e.at       = p;
        e.ball     = r * .8f;
        e.outward  = 120;
        e.drag     = .25f;
        e.wander   = 60;
        e.count    = 500;
        e.life     = 4.2f;
        e.vary     = .4f;
        e.size     = 2.4f;
        e.sizeEnd  = 1.3f;
        e.color    = kWarn * ((.9f + .5f * c.beat) * in);
        e.colorEnd = kWarn * (.12f * in);
        e.twinkle  = .4f;
        e.seed     = c.key + 12;
        spray(e);
    }
    packs(c);
    cracks(c, r);
}

// Name and state on a patch of dark, so that the hair behind does not eat them. They
// stay where the cell belongs while a blow moves it.
void Picture::name(const Cell& c)
{
    constexpr float kSize = 27, kState = 13.5f, kMost = 360;
    const Session&  s   = *c.s;
    const float     ink = (c.born < kLong ? sat((c.born - kNameAt) / .25f) : 1) *
                      (c.end >= 0 ? 1 - sat((c.end - .3f) / .5f) : 1);
    if (ink <= 0)
        return;
    const AtLevel level(g_, levelAt(c));
    const V3    p  = c.rest;
    const float w  = std::max(c.wake, .85f * c.red(0)), y = c.R * 1.6f + 36;
    const Text  line = s.state == State::NeedsYou && !s.attention.empty() ? s.attention : stateLine(s, f_.now);
    const float tw = std::min(kMost, g_.width(Font::Head, kSize, s.name));
    const float lw = std::min(kMost, g_.width(Font::Mono, kState, line));
    const float hot = sat(c.flash / (1 + .35f * c.flash) * 1.1f - .15f);

    g_.glow(p + V3{0, y - 2, 0}, tw * .72f + 40, dark(.95f * ink), .55f, .26f);
    if (hot > 0)
        g_.rect(p + V3{0, y - 1, 0}, kX, kY, std::max(tw, lw) / 2 + 16, 31, 14, 0, dark(0), 0, .88f * hot * ink);
    if (ink > .5f && !s.life.goneMs)
        g_.claim(p + V3{0, y, 0}, kX, kY, std::max(tw, lw) / 2, 26);

    g_.still = true;
    g_.busy  = s.state == State::Working && !s.life.goneMs;
    g_.text(Font::Head, kSize, p + V3{-tw / 2, y, 0}, kX, kY,
            mix(mix(kIce, kWhite, .35f) * (.52f + .09f * w + .30f * hot), mix(kWarn, kWhite, .45f) * (.66f + .25f * hot),
                c.red(.5f)) * ink,
            s.name, kMost, c.born < kLong ? sat((c.born - kNameAt) / .5f) : 1);
    g_.text(Font::Mono, kState, p + V3{-lw / 2, y + 20, 0}, kX, kY,
            mix(kIce * (.45f + .20f * w), mix(kWarn, kWhite, .4f) * .7f, c.red(.6f)) * ink, line, kMost);
    g_.busy  = false;
    g_.still = false;
}

// ------------------------------------------------------ what is on its way

void Picture::messages()
{
    const auto path = [&](const Flight& q) {
        const V3    a = cell(q.from)->rest, b = cell(q.to)->rest, d = b - a;
        const Key   k = f_.scene.messages[static_cast<std::size_t>(q.index)].key;
        const float L = len(d), side = (hashOf(k) & 1 ? -1.f : 1.f) * .20f * (.6f + .6f * h01(k + 1));
        const V3    by = norm(V3{-d.y, d.x, 0}) * (L * side) + V3{0, 0, -L * .30f};
        return Curve{a, a + d * .28f + by, a + d * .72f + by, b};
    };

    FlightInk ink;
    ink.hot        = kHot * 1.75f;
    ink.cold       = kHot * .55f;
    ink.link       = kHot * .05f;
    ink.width      = 5.2f;
    ink.clearStart = 130;
    ink.front      = 18;
    const std::size_t before = g_.bursts.size();
    flights(f_, ink, path);
    // The cell throws grains of its own below. Those of the impact would fill it with
    // white, so few of them stay and they light up on their way out.
    for (std::size_t i = before; i < g_.bursts.size(); ++i) {
        Emitter& e = g_.bursts[i].e;
        if (e.along || e.age < 0 || e.outward <= 0)
            continue;
        e.count /= 2;
        e.color = e.color * (.15f + .85f * ease(e.age / .4f));
    }

    for (const Flight& q : flightsOf(f_)) {
        const Cell &a = *cell(q.from), &b = *cell(q.to);
        if (!q.flies || !a.s || !b.s)
            continue;
        const FlightTime t    = flightTime(q.age);
        const Key        key  = f_.scene.messages[static_cast<std::size_t>(q.index)].key;
        const float      room = roomOf(all_, key);
        if (t.launch >= 0 && t.landed < 0) {
            const V3 p = path(q).at(t.head);
            heads_.push_back({p, 130, kHot * (.28f * room)});
            heads_.push_back({p, 24, plus(kHot, kWhite, .4f) * (.9f * room)});
        }
        if (t.landed < 0)
            continue;
        // Through the cell and out on its far side. It starts as wide as the cell and
        // lights up while it spreads, so there is never a bright ball.
        const AtLevel level(g_, 1);
        const float x = t.landed;
        const V3    d = norm(b.rest - a.rest);
        Emitter     e;
        e.at       = b.p - d * (b.R * .8f);
        e.ball     = b.R * 2.3f;
        e.velocity = d * 720.f;
        e.outward  = 360;
        e.drag     = 2.1f;
        e.count    = static_cast<int>(420 * room);
        e.life     = 1.9f;
        e.vary     = .6f;
        e.age      = x;
        e.size     = 2.4f;
        e.sizeEnd  = .8f;
        e.stretch  = .05f;
        e.wander   = 30;
        e.color    = plus(kHot, kWhite, .2f) * (.04f + 1.0f * ease((x - .08f) / .42f) * std::exp(-x * 1.7f));
        e.colorEnd = kHot * .25f;
        e.seed     = key + 5;
        spray(e);
    }
}

void Picture::drop(const Curve& c, float u, float way, float size)
{
    const Col ink = mix(kCyan, kIce, .5f);
    const V3  p   = c.at(u), v = norm(c.at(std::min(1.f, u + .02f)) - c.at(std::max(0.f, u - .02f))) * way;
    // Soft all the way, a line that widens would show as a wedge in the ring.
    for (int i = 0; i < 5; ++i) {
        const float x = static_cast<float>(i) / 4;
        g_.glow(p - v * (size * 1.9f * x), size * (.95f - .7f * x), ink * (.34f - .20f * x), 1.6f);
    }
    g_.glow(p, size * 1.5f, ink * .30f, 1.5f);
    g_.arc(p, kX, kY, size * .95f, 2.4f, 0, kTau, kIce * .7f);
    g_.glow(p - V3{size * .3f, size * .3f, 0}, size * .35f, kWhite * .8f, 1.8f);
    g_.light(p * K_, 420 * K_, kCyan * .05f);
    heads_.push_back({p, size * 3.4f, ink * .14f});
}

// Subagents leave their cell as a drop and come back as one.
void Picture::drops()
{
    const AtLevel level(g_, 1);   // all of it is seconds old
    const Col ink = mix(kCyan, kIce, .5f);
    for (const Beat& e : all_) {
        const bool born = e.kind == EventKind::AgentBorn;
        if ((!born && e.kind != EventKind::AgentFinishes) || e.age > 3.2f)
            continue;
        const Board* b = boardOf(e.agent);
        const Cell&  c = *cell(e.session);
        if (!b || !c.s || c.ink <= 0)
            continue;
        const float a    = e.age;
        const Place& p   = *b->d.place;
        const float  dim = .4f + .6f * e.room;
        Curve        way = b->tie;
        way.d            = b->q;

        Emitter tail;
        tail.along    = true;
        tail.curve    = way;
        tail.width    = 8;
        tail.outward  = 42;
        tail.count    = 260;
        tail.life     = .6f;
        tail.size     = 2.2f;
        tail.sizeEnd  = .7f;
        tail.color    = kIce * (.9f * dim);
        tail.colorEnd = kCyan * (.3f * dim);
        tail.seed     = e.subject + 1;

        Emitter edge;   // grains all over the panel
        edge.at      = b->q;
        edge.spreadX = kX * (p.w * .5f);
        edge.spreadY = kY * (p.h * .5f);
        edge.size    = 2.4f;
        edge.stretch = .03f;
        edge.seed    = e.subject + 2;

        if (born) {
            if (a >= kTear && a < kArrive) {
                const float fl = (a - kTear) / (kArrive - kTear), u = fl * fl * (1.8f - .8f * fl), left = 1 - fl;
                // A bridge of light that stretches and tears.
                if (fl < .55f) {
                    stroke(g_, way, 22, 34 * left * left, 10 * left + 2, ink * (.8f * dim), 1, 1, 0, u);
                } else {
                    const float back = (fl - .55f) / .45f;
                    stroke(g_, way, 12, 9 * (1 - back), 1, ink * (.9f * dim), 1, .2f, 0, .30f * (1 - back));
                    stroke(g_, way, 12, 1, 9, ink * dim, 0, 1.2f, std::max(0.f, u - .35f * (1 - .5f * back)), u);
                }
                drop(way, u, 1, 26 + 5 * std::sin(a * 40) * left);
                tail.from = std::max(0.f, u - .4f);
                tail.to   = u;
                g_.emit(tail);
            }
            g_.glow(way.at(.02f), 50, kIce * (.6f * dim * hit(a - kTear, .04f, 7)), 2.4f);
            if (const float x = a - kArrive; x >= 0) {
                g_.shock({b->q, x, 13 * e.room, 1300, 130, 2});
                edge.outward  = 300;
                edge.drag     = 3.4f;
                edge.count    = 220;
                edge.life     = 1.4f;
                edge.vary     = .6f;
                edge.age      = x;
                edge.sizeEnd  = .8f;
                edge.color    = ink * dim;
                edge.colorEnd = kCyan * .25f;
                g_.emit(edge);
            }
            continue;
        }

        if (a < kFold + .2f) {
            g_.glow(b->q, 120 * (1 - a) + 40, ink * (dim * (.15f + .45f * sat(a / kFold)) * sat((kFold + .2f - a) / .2f)), 2.8f, .6f);
            edge.target   = b->q;
            edge.pull     = 1;
            edge.count    = 420;
            edge.life     = .42f;
            edge.age      = a;
            edge.stagger  = .1f;
            edge.sizeEnd  = 1.5f;
            edge.color    = kCyan * dim;
            edge.colorEnd = kIce * (.9f * dim);
            g_.emit(edge);
        }
        if (a >= kFold && a < kGulp) {
            const float fl = (a - kFold) / (kGulp - kFold), u = 1 - fl * fl * (1.6f - .6f * fl);
            stroke(g_, way, 26, 14, 1, ink * dim, 1.1f, 0, u, std::min(1.f, u + .32f));
            drop(way, u, -1, 30);
            tail.from = u;
            tail.to   = std::min(1.f, u + .5f);
            tail.life = .7f;
            g_.emit(tail);
        }
    }
}

// ---------------------------------------------------------------- the picture

void Picture::draw()
{
    camera();
    findCells();
    for (const Beat& b : all_)
        feel(b);
    letters();
    for (Cell& c : cells_)
        if (c.s) {
            moods(c);
            for (const Fresh& q : c.fresh)
                if (q.since >= 0 && q.since < 1.2f) {
                    const Key   k = c.key ^ (static_cast<Key>(q.atMs) * 2654435761u);
                    const float a = h01(k + 1) * kTau;
                    c.p = c.p - V3{std::cos(a), std::sin(a), 0} * (c.R * .22f * q.light * ringing(q.since, 2.6f, 5.5f));
                }
        }
    const float unit = f_.layout.W / kWide;
    shake_           = std::clamp(shake_, -5.f, 5.f) * unit;
    st_.camX += shake_;
    st_.camY += shake_ * .6f;

    findBoards();
    light();
    room();
    fronts();

    for (const Cell& c : cells_)
        if (c.s)
            filaments(c);

    conflicts(f_, kIce * .13f, [&](int a, int b) {
        const V3 p = cell(a)->rest, q = cell(b)->rest;
        return Curve{p, mix(p, q, .3f) + V3{0, 120, 100}, mix(p, q, .7f) + V3{0, 120, 100}, q};
    });
    for (const Board& b : boards_)
        link(b);

    // The near dust floats before the filaments and behind everything that can be read.
    motes(420, -900, -300, 2.2f, kWhite * .55f, 10, 15, {90, -41, -17}, 60, true);
    motes(46, -1250, -500, 7, kWhite * .16f, 10, 16, {-137, -49, -19}, 72, true);
    motes(13, -1650, -900, 19, kWhite * .060f, 11, 17, {127, -56, -19}, 96, true);
    motes(5, -1850, -1350, 50, kWhite * .022f, 14, 18, {-117, 36, -12}, 108, true);

    // A call of a subagent lights its link first. One of the session runs out to its
    // terminal.
    for (const Beat& e : all_) {
        if (e.kind != EventKind::CallStarts || e.age > .3f)
            continue;
        const AtLevel level(g_, callLevel(f_, e.session, e.age));
        for (const Board& b : boards_) {
            if (b.d.session != e.session || b.d.presence < .5f)
                continue;
            if (e.agent >= 0 && b.d.kind == PanelKind::Agent && b.d.index == e.agent && e.age < .24f) {
                const float u = 1 - e.age / .22f;
                stroke(g_, b.tie, 9, .8f, 3, kAmber * (.6f * e.room), 1, 0, std::max(0.f, u), std::min(1.f, u + .3f));
            }
            if (e.agent < 0 && b.d.kind == PanelKind::Terminal) {
                const float u = e.age / .26f;
                stroke(g_, b.tie, 9, 6, 1, kIce * (.7f * e.room), 0, 1.1f, std::clamp(u - .35f, 0.f, 1.f), std::min(1.f, u));
            }
        }
    }

    // What darkens its surroundings comes before all cells, or it would hide a neighbor.
    for (const Cell& c : cells_)
        if (c.s) {
            if (c.born < kLong)
                gathers(c);
            ends(c);
        }
    for (const Cell& c : cells_)
        if (c.s) {
            if (c.born < kLong)
                ignites(c);
            nucleus(c);
        }
    messages();
    drops();
    for (const Cell& c : cells_)
        if (c.s)
            name(c);

    std::stable_sort(boards_.begin(), boards_.end(),
                     [](const Board& a, const Board& b) { return a.d.place->z > b.d.place->z; });
    for (const Board& b : boards_)
        board(b);
    for (const Head& h : heads_) {
        const AtLevel level(g_, 1);
        g_.glow(h.p, h.r, h.c, 3);
    }
    shadows();

    const std::size_t from = g_.inst.size();
    stream(f_, kCyan * .80f, kIce * .60f);
    hold(from, .50f, 1);
}

void draw(Frame& f) { Picture(f).draw(); }

} // namespace

const Look kCortex{"cortex", L"Cortex", {}, layout, draw, kBg_cortex};

} // namespace cx::wet
