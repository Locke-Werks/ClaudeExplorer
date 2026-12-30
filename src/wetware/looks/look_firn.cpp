#include "draw/kit.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBake_firn.h"
#include "kBg_firn.h"
#include "kGlass_firn.h"
#include "kSolid_firn.h"
#include "kVsShadow_firn.h"
#include "kVsSolid_firn.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

// Firn: each session is a drilled ice core on its scale lath, at a slant in a cold dark
// room with the light behind it. The last hour is frozen in as layers. The ice itself is
// in firn/surface.hlsl.
namespace cx::wet {
namespace {

using matter::along;

constexpr float kSlope = .262f;   // 15 degrees, all cores and laths
constexpr float kLean  = -.10f;   // the newer end comes towards the viewer
const float     kCos = std::cos(kSlope), kSin = std::sin(kSlope), kTan = kSin / kCos;

// The room is made for a picture of this width. See Frame::W for how it is scaled.
constexpr float kWide = 2940, kDist = 2600;

constexpr float kSeam = 9;   // between a core and its lath

// Letters on a lath, in look units.
constexpr float kName = 27, kSmallName = 20, kState = 16.5f, kRow = 15.6f, kLine = 17.9f;

// ------------------------------------------------------------------- places

// One way to lay everything out, the best first. `size` is against a picture of 2940 x 1848.
struct Tier {
    float size;
    int   rows;       // of the terminal. 0 is one line for everything
    float least;      // radius of a core
    float gap;        // above a core, where its side cores stand
};
constexpr std::array<Tier, 12> kTiers{{
    {1.36f, 5, 84, 52},
    {1.22f, 5, 72, 52},
    {1.10f, 4, 64, 52},
    {1.00f, 4, 54, 52},
    {1.00f, 4, 48, 44},
    {.96f, 3, 42, 38},
    {.94f, 3, 35, 32},
    {.94f, 2, 29, 28},
    {.94f, 2, 23, 22},
    {.94f, 2, 18, 18},
    {.94f, 0, 16, 15},
    {.94f, 0, 11, 12},
}};

float lathHeight(int rows)
{
    return rows == 0 ? 49.f : std::max(28 + static_cast<float>(rows - 1) * kLine + 8, 60.f);
}

struct Stack {
    float x = 0, half = 0;   // middle and half length of its cores
};

std::vector<Stack> stacksOf(int n, float W)
{
    switch (n) {
    case 1: return {{.050f * W, .385f * W}};
    case 2: return {{-.170f * W, .196f * W}, {.2540f * W, .196f * W}};
    // The camera swings, and then the cap of a core must not reach the lath beside it.
    default: return {{-.235f * W, .130f * W}, {.0435f * W, .130f * W}, {.3220f * W, .130f * W}};
    }
}

struct Field {
    float W = 0, H = 0, stream = 0;   // in look units
    float sway() const { return W / kWide; }
};

// The highest and the lowest middle that a core of a stack may have.
struct Reach {
    float top = 0, bottom = 0;
};
Reach reachOf(const Field& f, const Stack& k, const Tier& t, float r)
{
    const float up = r + t.gap, down = r + kSeam + lathHeight(t.rows), edge = 14 + 34 * f.sway();
    Reach       o;
    o.top    = -f.H / 2 + edge + k.half * kSin + up * kCos;
    o.bottom = f.H / 2 - edge - k.half * kSin - down * kCos;
    // Under the stream, as far as that goes to the right.
    if (const float end = f.W * .25f; k.x - k.half * kCos < end)
        o.top = std::max(o.top, -f.H / 2 + f.stream + 26 * f.sway() + (std::min(k.x + k.half * kCos, end) - k.x) * kTan +
                                    up / kCos);
    return o;
}

float pitchOf(const Tier& t, float r) { return (2 * r + kSeam + lathHeight(t.rows) + t.gap) / kCos; }

// How many cores of the least size a stack has room for.
int roomIn(const Field& f, const Stack& k, const Tier& t)
{
    const Reach a = reachOf(f, k, t, t.least);
    return a.bottom < a.top ? 0 : 1 + static_cast<int>((a.bottom - a.top) / pitchOf(t, t.least));
}

struct Plan {
    const Tier*        tier = nullptr;
    float              scale = 1;
    Field              field;
    std::vector<Stack> stacks;
    std::vector<int>   count;
};

std::optional<Plan> plan(const LayoutTask& task, const Tier& tier, int columns, int n, bool all)
{
    Plan p;
    p.tier  = &tier;
    // Text of a terminal has 14 real pixels at least.
    p.scale = task.ui * std::max(tier.size * std::min(task.W / task.ui / kWide, task.H / task.ui / 1848), .94f);
    p.field  = {task.W / p.scale, task.H / p.scale, task.streamH() / p.scale};
    p.stacks = stacksOf(columns, p.field.W);
    p.count.assign(p.stacks.size(), 0);

    std::vector<int> most;
    int              room = 0;
    for (const Stack& k : p.stacks)
        room += most.emplace_back(roomIn(p.field, k, tier));
    if (all && room < n)
        return {};
    // Each goes where the next one leaves the most room.
    for (int i = 0; i < std::min(n, room); ++i) {
        std::size_t best = 0;
        float       free = -1;
        for (std::size_t c = 0; c < p.stacks.size(); ++c)
            if (const float share = static_cast<float>(most[c]) / static_cast<float>(p.count[c] + 1);
                p.count[c] < most[c] && share > free) {
                free = share;
                best = c;
            }
        ++p.count[best];
    }
    return p;
}

Plan planFor(const LayoutTask& task, int n)
{
    // A few have one stack of long cores.
    if (n <= 4)
        for (std::size_t i = 0; i < 6; ++i)
            if (auto p = plan(task, kTiers[i], 1, n, true))
                return *p;
    for (const Tier& t : kTiers)
        for (const int columns : {2, 3})
            // Three stacks are narrow, so only when two would have to be very thin.
            if (columns == 2 || (t.rows > 0 && t.rows < 3))
                if (auto p = plan(task, t, columns, n, true))
                    return *p;
    if (auto p = plan(task, kTiers.back(), 3, n, true))
        return *p;
    return *plan(task, kTiers.back(), 3, n, false);
}

// What Place::v has for a session.
enum { kRadius, kLath, kRows, kGap, kHidden };

bool isHidden(const Place& p) { return p.v[kHidden] > .5f; }

// Of the ones that do not all fit, these are shown first.
int urgency(const Session& s)
{
    switch (s.state) {
    case State::NeedsYou: return 0;
    case State::Working: return 1;
    case State::Awaiting: return 2;
    default: return 3;
    }
}

bool layout(LayoutTask& task, Layout& out)
{
    const auto session = [&](int i) -> const Session& { return task.scene.sessions[static_cast<std::size_t>(i)]; };

    if (task.previous) {
        out.scale = task.previous->scale;
        int least = 9, most = -1;   // the most urgent one without a place, and the least urgent one with
        for (const int i : task.sessions) {
            const Place* p = task.previous->session(session(i).key);
            if (!p)
                return false;
            out.sessions.push_back(*p);
            if (isHidden(*p))
                least = std::min(least, urgency(session(i)));
            else
                most = std::max(most, urgency(session(i)));
        }
        if (least == 0 && most > 0)
            return false;
    } else {
        const int  n = static_cast<int>(task.sessions.size());
        const Plan p = planFor(task, n);
        out.scale    = p.scale;

        int room = 0;
        for (const int c : p.count)
            room += c;
        std::vector<int> shown = task.sessions;
        if (room < n) {
            std::stable_sort(shown.begin(), shown.end(),
                             [&](int a, int b) { return urgency(session(a)) < urgency(session(b)); });
            shown.resize(static_cast<std::size_t>(room));
            std::sort(shown.begin(), shown.end());
        }

        struct Line {
            float r = 0, bottom = 0, pitch = 0, gap = 0;
        };
        std::vector<Line> lines;
        for (std::size_t c = 0; c < p.stacks.size(); ++c) {
            const Stack& k    = p.stacks[c];
            const float  gaps = static_cast<float>(std::max(p.count[c] - 1, 0));
            // As thick as there is room for.
            float r = std::max(std::min(k.half * .150f, 112.f), p.tier->least);
            Reach a = reachOf(p.field, k, *p.tier, r);
            while (r > p.tier->least && gaps * pitchOf(*p.tier, r) > a.bottom - a.top) {
                r = std::max(r - 1, p.tier->least);
                a = reachOf(p.field, k, *p.tier, r);
            }
            const float pitch = gaps > 0 ? std::min((a.bottom - a.top) / gaps, pitchOf(*p.tier, r) * 1.22f) : 0;
            const float slack = a.bottom - a.top - gaps * pitch;
            const float gap   = p.tier->gap + std::max(pitch - pitchOf(*p.tier, r), 0.f) * kCos;
            lines.push_back({r, a.bottom - slack * .5f, pitch, std::min(gap, 1.4f * p.tier->gap)});
        }

        // From the bottom up, where things are nearest.
        std::size_t next = 0;
        for (int row = 0; next < shown.size(); ++row)
            for (std::size_t c = 0; c < p.stacks.size(); ++c) {
                if (p.count[c] <= row || next >= shown.size())
                    continue;
                Place q;
                q.key         = session(shown[next++]).key;
                q.x           = p.stacks[c].x;
                q.y           = lines[c].bottom - static_cast<float>(row) * lines[c].pitch;
                q.hw          = p.stacks[c].half;
                q.v[kRadius]  = lines[c].r;
                q.v[kLath]    = lathHeight(p.tier->rows) / 2;
                q.v[kRows]    = static_cast<float>(p.tier->rows);
                q.v[kGap]     = lines[c].gap;
                q.hh          = q.v[kRadius] + kSeam / 2 + q.v[kLath];
                // They stand in a plane that leans back.
                q.z = 235 * p.field.sway() - .88f * (q.x * kSin + q.y * kCos);
                out.sessions.push_back(q);
            }
        for (const int i : task.sessions)
            if (!out.session(session(i).key)) {
                Place q;
                q.key         = session(i).key;
                q.x           = p.field.W * .44f;
                q.y           = p.field.H * .46f;
                q.v[kHidden]  = 1;
                out.sessions.push_back(q);
            }
    }

    // Panels are on the lath and on the core of their session, so nothing has to move for one.
    for (const Wanted& w : task.wanted) {
        Place p = placeFor(w);
        if (const Place* s = out.session(session(w.session).key)) {
            p.x = s->x;
            p.y = s->y;
            p.z = s->z;
        }
        out.panels.push_back(p);
    }
    return true;
}

// ------------------------------------------------------------------ geometry

struct Core {
    V3    at, dir, down, out;   // middle, towards the newest end, across, away from the viewer
    float half = 0, r = 0;
    float k    = 1;             // size on the screen of one unit there
    V3    along_(float s) const { return at + dir * (half * s); }   // -1 the oldest, 1 the newest
};

Core coreAt(const Place& p, float dist)
{
    Core o;
    o.k    = dist / (dist + p.z);
    o.at   = {p.x / o.k, p.y / o.k, p.z};
    o.dir  = norm({kCos, -kSin, kLean});
    o.down = norm(kY - o.dir * dot(kY, o.dir));
    o.out  = cross(o.dir, o.down);
    o.half = p.hw / o.k;
    o.r    = p.v[kRadius] / o.k;
    return o;
}

float secondsOf(std::int64_t ms) { return static_cast<float>(ms) / 1000; }

// ------------------------------------------------------------------- data

// How far a core has turned. Each call gives it a push, so it turns as fast as its session
// works. Their part fades over the hour, so none of them is missed when it leaves.
float turnOf(const Frame& f, const Session& s)
{
    double a = f.t * .045 + h01(s.key + 9) * kTau;
    for (const std::int64_t at : s.calls)
        if (const float age = secondsOf(f.now - at); age > 0 && age < 3600)
            a += .13 * (1 - std::exp(-age * 1.6)) * (1 - age / 3600);
    return static_cast<float>(std::fmod(a, static_cast<double>(kTau)));
}

// The hour as sixty densities, newest first. Each call is shared between the two minutes
// next to it, so nothing jumps while they grow older.
std::array<float, 60> hourOf(const Frame& f, const Session& s)
{
    std::array<float, 60> n{};
    for (const std::int64_t at : s.calls) {
        if (at > f.now)
            continue;
        const float grow = sat(secondsOf(f.now - at) / .5f);
        const float a    = std::max(secondsOf(f.now - at) / 60 - .5f, 0.f);
        const int   k    = static_cast<int>(std::min(a, 1000.f));
        const float part = a - static_cast<float>(k);
        if (k < 60)
            n[static_cast<std::size_t>(k)] += (1 - part) * grow;
        if (k + 1 < 60)
            n[static_cast<std::size_t>(k + 1)] += part * grow;
    }
    for (float& x : n)
        x = 1 - std::exp(-x / 9.f);
    return n;
}

struct CallMark {
    float age = 99, power = 0;
};

// ------------------------------------------------------------------- frost

// The needles on a whole core, in its own axes: x along it, y across and z away, all
// against its size. bend() hides those past the end of the ridge.
void frost(Form& form, Key key, float slim)
{
    const int count = std::clamp(static_cast<int>(2 / slim * 28), 60, 460);
    for (int j = 0; j < count; ++j) {
        const std::uint64_t h = key * 31 + static_cast<std::uint64_t>(j) * 17;
        const float         u = (static_cast<float>(j) + h01(h)) / static_cast<float>(count);
        const float         a = (h01(h + 1) - .5f) * 1.25f;
        const V3            up{0, -std::cos(a), std::sin(a)};
        const V3            lean = norm(up + V3{(h01(h + 2) - .35f) * .9f, 0, (h01(h + 3) - .5f) * .7f});
        const float         l    = (5 + 17 * h01(h + 4) * h01(h + 5) + 5 * h01(h + 6)) / 80;
        const matter::Axes  q    = matter::along(lean);
        const V3            foot = up * .975f;
        const auto          put  = [&](V3 p, V3 n) {
            p.x *= slim;   // the form is stretched along the core
            form.vertices.push_back({V3{u * 2 - 1, 0, 0} + p, norm({n.x / slim, n.y, n.z}), u, 0, 0});
        };
        const auto base = static_cast<std::uint32_t>(form.vertices.size());
        for (int k = 0; k < 3; ++k) {
            const float t = static_cast<float>(k) * kTau / 3;
            const V3    n = q.x * std::cos(t) + q.z * std::sin(t);
            put(foot + n * .017f, n);
        }
        put(foot + lean * l, lean);
        for (std::uint32_t k = 0; k < 3; ++k)
            for (const std::uint32_t i : {k, (k + 1) % 3, 3u})
                form.indices.push_back(base + i);
    }
}

// ------------------------------------------------------------------ drawing

class Picture {
public:
    explicit Picture(Frame& f)
        : f_(f), g_(f.g), s_(solids(f)), room_(f.W / kWide), dist_(kDist * room_), all_(beats(f.scene, f.now)),
          flying_(flying(f, 4))
    {
    }
    void draw();

private:
    struct Shared {
        Text file, by;
    };

    void         view();
    void         studio();
    CallMark     newestCall(int session, int agent) const;
    const Place* placeOf(int session) const;
    void         session(int i);
    void         lath(const Core& k, const Place& p, int i, float awake, float red, float there);
    void         words(const Core& k, const Place& p, int i, V3 corner);
    void         sideCores(const Core& k, const Place& p, int i, int first, float light, float there);
    Shared       sharedWith(int session) const;
    void         hidden();
    Way          pathOf(int from, int to) const;
    void         message(const Flying& m);
    void         strips();
    void         dust();

    Frame&              f_;
    Canvas&             g_;
    Solids&             s_;
    float               room_, dist_;
    std::vector<Beat>   all_;
    std::vector<Flying> flying_;
};

void Picture::view()
{
    camera(f_, dist_, V3{16 * wave(f_.t, 34, 1.9f), 0, 34 * wave(f_.t, 34, 3.6f)} * room_, .050f * wave(f_.t, 34, .6f),
           .022f * wave(f_.t, 34, 2.1f), .0035f * wave(f_.t, 34, .2f));
    f_.style.vignette = .42f;
    f_.style.bloom    = .10f;
}

void Picture::studio()
{
    Studio& l    = s_.studio;
    l.sun        = norm({.46f, -.62f, .52f});
    l.sunColor   = {1.0f, 1.45f, 1.85f};
    l.sunSize    = 5;
    l.sky        = {.040f, .066f, .090f};
    l.ground     = {.008f, .014f, .020f};
    l.box[0]     = {norm({.35f, -.92f, .10f}), .22f, {1.5f, 2.2f, 2.8f}, .10f};
    l.box[1]     = {norm({-.75f, -.42f, -.20f}), .16f, {.25f, .42f, .60f}, .16f};
    l.box[2]     = {norm({.80f, .30f, .50f}), .20f, {.6f, 1.0f, 1.4f}, .2f};
    l.centre     = V3{150, 0, 200} * room_;
    l.radius     = 1900 * room_;
    l.fog        = {.012f, .024f, .036f};
    l.fogStart   = 700 * room_;
    l.fogLen     = 1500 * room_;
    // The ice makes its own light and the laths are nearly black, so it would not show.
    l.ao         = 0;
    l.shadowTaps = 5;
    l.shadowSize = 2048;
    s_.bakes[0]  = {257, 257, 1, false};
}

CallMark Picture::newestCall(int session, int agent) const
{
    CallMark m;
    for (const Beat& b : all_)
        if (b.kind == EventKind::CallStarts && b.session == session && (agent < 0 || b.agent == agent) && b.age < m.age)
            m = {b.age, b.room * b.flash * sat(b.age / .03f)};
    return m;
}

const Place* Picture::placeOf(int session) const
{
    const Place* p = f_.layout.session(f_.scene.sessions[static_cast<std::size_t>(session)].key);
    return p && !isHidden(*p) ? p : nullptr;
}

// How much of a core is there: it grows in from its old end, and melts away.
float grown(const Life& life, std::int64_t now)
{
    float u = life.bornMs == 0 ? 1.f : ease(secondsOf(now - life.bornMs) / .9f);
    if (life.goneMs != 0)
        u = std::min(u, 1 - ease(secondsOf(now - life.goneMs) / 1.6f));
    return u;
}

void Picture::session(int i)
{
    const Session& s = f_.scene.sessions[static_cast<std::size_t>(i)];
    const Place*   p = placeOf(i);
    const float    there = grown(s.life, f_.now);
    if (!p || there <= .01f)
        return;
    const AtLevel level(g_, f_.level(i));
    Core          k = coreAt(*p, dist_);
    k.at            = k.along_(there - 1);
    k.half *= there;
    k.r *= smooth(-.1f, .5f, there);

    const CallMark call  = newestCall(i, -1);
    const float    wait  = sinceWait(f_, i);
    const float    since = s.stateMs == 0 ? 1e5f : secondsOf(f_.now - s.stateMs);
    float          red   = 0;
    if (s.state == State::NeedsYou) {
        const float pulse = .84f + .16f * wave(f_.t, 2.6f, h01(s.key) * kTau);
        red               = (over(wait / .7f, 1.2f) + 1.1f * hit(wait, .08f, 2.2f) * (wait < 60 ? 1.f : 0.f)) * pulse * there;
    }
    float into = 99, from = 99;   // a message came in, went out
    for (const Flying& m : flying_) {
        if (m.m->to == i && m.time.landed >= 0)
            into = std::min(into, m.time.landed);
        if (m.m->from == i && m.time.launch >= 0)
            from = std::min(from, m.time.launch);
    }
    const auto lightOf = [](State x) {
        return x == State::Working ? 1.f : x == State::NeedsYou ? .72f : x == State::Awaiting ? .50f : .42f;
    };
    const float turned  = smooth(0, 1.2f, since);
    const auto  share   = [&](State x) { return lerp(s.before == x ? 1.f : 0.f, s.state == x ? 1.f : 0.f, turned); };
    const float light   = lerp(lightOf(s.before), lightOf(s.state), turned) * (1 + .05f * wave(f_.t, 9, h01(s.key) * kTau)) * there;

    // Its context shrinks when it is compacted.
    float context = s.context;
    if (const Beat* e = newest(all_, EventKind::SessionCompacts, i); e && context >= 0)
        context += (1 - context) * (1 - out3(e->age / 1.4f));
    const float full = smooth(.79f, .81f, context);

    const std::array<float, 60> n = hourOf(f_, s);
    std::array<float, 20>       packed{};
    for (std::size_t j = 0; j < packed.size(); ++j) {
        const auto b = [&](std::size_t m) { return std::floor(sat(n[j * 3 + m]) * 255 + .5f); };
        packed[j]    = b(0) + 256 * b(1) + 65536 * b(2);
    }
    std::array<Vec4, 8> d{};
    for (std::size_t j = 0; j < 5; ++j)
        d[j] = {packed[j * 4], packed[j * 4 + 1], packed[j * 4 + 2], packed[j * 4 + 3]};
    d[5]            = {call.age, call.power, red, share(State::Awaiting)};
    d[6]            = {share(State::Idle), h01(s.key), light, into};
    d[7]            = {context, full, from, 0};
    const int first = s_.push(d);

    const Axes a = along(k.dir * -1.f).turned(k.dir * -1.f, turnOf(f_, s));
    s_.cylinder(k.at, a, k.r, k.half, std::min(3.f, k.r * .1f),
                {.color = {.6f, .8f, 1, 1}, .rough = .2f, .kind = 1, .p = {static_cast<float>(first)}}, true);

    if (context >= 0) {
        // Its shape follows from how slim the core is, in steps, so that nothing is built
        // while places glide.
        const float   slim = std::max(std::round(p->v[kRadius] / p->hw * 40) / 40, .025f);
        const MeshPtr m    = s_.keep(s.key, Hash{}.add(slim, .001f).value, [&](Form& form) { frost(form, s.key, slim); });
        s_.mesh(m, k.at, {k.dir, k.down, k.out}, {k.half, k.r, k.r},
                {.color  = {.62f, .78f, .90f, 1},
                 .rough  = .9f,
                 .kind   = 3,
                 .p      = {light * (1 - .3f * share(State::Idle)), context, full},
                 .shadow = false},
                true);
    }

    lath(k, *p, i, light, red, there);
    sideCores(k, *p, i, first, light, there);

    // Light that leaves the ice.
    if (call.age < 3)
        g_.light(k.along_(.9f - sat(call.age / .45f) * 1.4f) * g_.scale(), 210 * room_ * g_.scale(),
                 Col{.35f, .60f, .75f, 0} * (call.power * std::exp(-call.age * 2.4f)));
}

void Picture::lath(const Core& k, const Place& p, int i, float awake, float red, float there)
{
    const Session& s  = f_.scene.sessions[static_cast<std::size_t>(i)];
    const float    size = smooth(0, .35f, there);   // the last of it gets small as a whole
    const float    hh   = p.v[kLath] / k.k * size;
    const float    dz = -k.r * .35f;
    const V3       at = k.at + k.down * (k.r + kSeam / k.k + hh) + k.out * dz;
    const Axes     a{k.dir, k.down, k.out};
    float          shared = 0;
    for (const Conflict& x : f_.scene.conflicts)
        if (x.sameFile && (x.a == i || x.b == i))
            shared = 1;
    s_.box(at, a, k.half, hh, 6, 2.5f,
           {.color = {.030f, .040f, .050f, 1},
            .rough = .42f,
            .metal = .55f,
            .kind  = 4,
            .p     = {.35f + .65f * awake, red, k.half * .12f, shared}},
           true);

    // Two straps hold the core; it turns in them.
    const float thick = std::clamp(k.r * .055f, 1.8f, 5.f) * size;
    const Mat  steel{.color = {.09f, .11f, .13f, 1}, .rough = .3f, .metal = 1, .shadow = false};
    for (const float e : {-.955f, .955f}) {
        const V3 q = k.along_(e);
        s_.torus(q, along(k.dir), k.r + thick * 1.1f, thick, steel);
        s_.rod(q + k.down * (k.r + 2) + k.out * (dz * .6f), at + k.dir * (e * k.half) - k.down * (hh - 14 * size) + k.out * (8 * size), thick, 2,
               steel);
    }

    if (s.life.goneMs)
        return;
    // The letters stand where they will be from the start, and come up when the lath is there.
    const Core rest   = coreAt(p, dist_);
    const V3   middle = rest.at + rest.down * (rest.r + kSeam / rest.k + hh) - rest.out * (rest.r * .35f + 8.5f);
    g_.claim(middle, rest.dir, rest.down, rest.half, hh);
    if (there > .5f)
        words(rest, p, i, middle - rest.dir * rest.half - rest.down * hh);
}

// The file that another session changed as well, and which one.
Picture::Shared Picture::sharedWith(int session) const
{
    Shared one;
    int    more = -1;
    for (const Conflict& x : f_.scene.conflicts) {
        if (!x.sameFile || (x.a != session && x.b != session))
            continue;
        if (++more == 0)
            one = {x.name, joined(label(Label::AlsoChangedBy), " ",
                                  f_.scene.sessions[static_cast<std::size_t>(x.a == session ? x.b : x.a)].name)};
    }
    if (more > 0)
        one.file = joined(moreText(more), "  ", one.file);
    return one;
}

void Picture::words(const Core& k, const Place& p, int i, V3 corner)
{
    const Session& s   = f_.scene.sessions[static_cast<std::size_t>(i)];
    const float    ink = sat((grown(s.life, f_.now) - .5f) * 2);
    const float    px  = 1 / k.k;   // what is one unit of the picture there
    const auto     put = [&](float x, float y) { return corner + k.dir * (x * px) + k.down * (y * px); };
    const int      fit = static_cast<int>(std::lround(p.v[kRows]));
    const float    wide = p.hw * 2, high = p.v[kLath] * 2, left = 24;
    const bool     waits = s.state == State::NeedsYou, line = fit == 0;
    const float    level = f_.level(i), panel = f_.panelLevel(i);

    // Letters of what rests are a little darker. When it is dimmed as well, they give that
    // back, or nobody could read them.
    const float rest  = s.state == State::Idle ? .66f : s.state == State::Awaiting ? .80f : 1.f;
    const auto  tint  = [&](Col c, float at) { return c * (ink * std::min(rest * (1 + 1.1f * (1 - at)), rest / std::max(at, .01f))); };
    const Col   name  = tint({.86f, .95f, 1.0f, 0}, level);
    const Col   state = waits ? Col{1.5f, .10f, .07f, 0} * ink : tint({.40f, .66f, .82f, 0}, level);

    g_.busy = s.state == State::Working;
    const auto stateText = [&](float most) {
        // Never cut inside, because half a number is a wrong one.
        const auto fits  = [&](const Text& t) { return g_.width(Font::DinBold, kState, t) <= most - 2; };
        const Text whole = s.state == State::Awaiting ? joined(stateWord(s), "  ", contextText(s)) : stateLine(s, f_.now);
        if (fits(whole))
            return whole;
        if (const Text part = stateLine(s, f_.now, false); s.state != State::Awaiting && fits(part))
            return part;
        return stateWord(s);
    };

    float col = std::clamp(wide * .39f, 236.f, 520.f);
    float y0  = 28;
    if (line) {
        // Name, state and one row side by side.
        const float nameW = wide * .30f, stateW = wide * .25f;
        const Text  text  = stateText(stateW);
        g_.still          = true;
        const float w     = g_.text(Font::DinBold, kSmallName * px, put(left, 28), k.dir, k.down, name, s.name, nameW * px) / px;
        g_.still          = false;
        if (waits && !s.attention.empty()) {
            // The red question says that it waits, and needs the room of the words for that.
            col = left + w - 10;
        } else {
            const float w2 = g_.text(Font::DinBold, kState * px, put(left + w + 16, 28), k.dir, k.down, state, text, stateW * px) / px;
            col            = std::max(left + w + 16 + w2, wide * .42f);
        }
    } else {
        const float most  = (col - left) * px;
        const int   lines = fit >= 4 ? 2 : 1;
        // On one line a long name gets smaller letters before it is cut.
        const float size  = lines > 1 ? kName
                                      : std::clamp(kName * most / std::max(g_.width(Font::DinBold, kName * px, s.name), 1.f),
                                                   kSmallName, kName);
        const auto  names = wrap(g_.metrics(), Font::DinBold, size * px, s.name, most, lines);
        float       y     = names.size() > 1 ? 34.f : std::min(high * .5f, 46.f) + (fit < 4 ? 3.f : 0.f);
        g_.still          = true;
        for (const Text& n : names) {
            g_.text(Font::DinBold, size * px, put(left, y), k.dir, k.down, name, n, most);
            y += size * 1.02f;
        }
        g_.still = false;
        y        = std::min(y - size * 1.02f + kState * 1.28f, high - 7);
        g_.text(Font::DinBold, kState * px, put(left, y), k.dir, k.down, state, stateText(col - left), most);
    }

    const float x0 = col + 26, maxW = (wide - x0 - 24) * px;
    const Text& call   = waits ? s.attention : s.awaits;
    const auto  shared = sharedWith(i);
    const int   rows   = std::max(fit, 1);
    // What it asks for comes first, in as many lines as it needs, then a file in two hands,
    // then the terminal. Even a lath of one row has two lines for a question.
    std::vector<Text> asks;
    if (waits)
        asks = wrap(g_.metrics(), Font::DinBold, kState * px, call, maxW, std::max(rows, 2));
    else if (!call.empty())
        asks.push_back(call);
    const int  used       = static_cast<int>(asks.size());
    const bool showShared = !shared.file.empty() && rows > used;
    const int  extra      = std::min(rows, used + (showShared ? 1 : 0));
    if (used > rows)
        y0 = 24;
    int         got   = 0;
    if (rows > extra) {
        const AtLevel at(g_, panel);
        got = terminal(f_, s.rows, put(x0, y0), k.dir, k.down, maxW, kRow * px, kLine * px, rows - extra,
                       {tint({.60f, .92f, 1.0f, 0}, panel), tint({.60f, .70f, .78f, 0}, panel), tint({.36f, .46f, .54f, 0}, panel)});
    }
    const auto next = [&] { return put(x0, y0 + static_cast<float>(got++) * kLine + 1); };
    if (showShared) {
        // Both parts are cut when there is little room, so that neither is lost.
        const Col   amber = tint({1.15f, .52f, .10f, 0}, level);
        const V3    o     = next();
        const float space = 9 * px, by = std::min(g_.width(Font::DinBold, kState * px, shared.by), maxW * .56f);
        const float w     = g_.text(Font::DinBold, kState * px, o, k.dir, k.down, amber, shared.file, maxW - by - space);
        g_.text(Font::DinBold, kState * px, o + k.dir * (w + space), k.dir, k.down, amber, shared.by, maxW - w - space);
    }
    for (const Text& t : asks)
        g_.text(Font::DinBold, kState * px, next(), k.dir, k.down,
                waits ? Col{1.7f, .16f, .11f, 0} * ink : tint({.48f, .72f, .86f, 0}, level), t, maxW);
    g_.busy = false;
}

// Subagents: thin side cores that lean on it from behind.
void Picture::sideCores(const Core& k, const Place& p, int i, int first, float light, float there)
{
    const std::vector<int> agents = agentsOf(f_.scene, i);
    const float            count  = static_cast<float>(agents.size());
    const float            step   = std::min(.125f, 1.60f / std::max(count, 1.f));
    const float            stands = p.v[kGap] * .74f;   // over the core, below the next lath
    const float            most   = step * p.hw * .40f;
    for (std::size_t j = 0; j < agents.size(); ++j) {
        const Agent& q    = f_.scene.agents[static_cast<std::size_t>(agents[j])];
        const float  born = std::min(grown(q.life, f_.now), there);
        if (born <= .01f)
            continue;
        const AtLevel level(g_, agentLevel(f_, agents[j]));
        const float   at   = .80f - static_cast<float>(j) * step - .03f * h01(q.key) * step / .125f;
        const float   r    = std::min((q.running ? .21f : .165f) * std::clamp(p.v[kRadius], 34.f, 90.f), most) / k.k;
        const V3      lean = norm(k.down * -1.f + k.dir * (.50f + .16f * (h01(q.key + 1) - .5f)) + k.out * -.16f);
        const V3      foot = k.along_(at) + k.out * (k.r + r + 1);
        const float   up   = (k.r + stands * (.78f + .22f * h01(q.key + 2)) / k.k - r * .45f) / .87f;
        const float   l    = std::max(up * born, 2.f);
        const float   spin = static_cast<float>(std::fmod(f_.t * .12 + h01(q.key + 4) * kTau, static_cast<double>(kTau)));
        const float   age  = q.lastCallMs == 0 || q.lastCallMs > f_.now ? 99.f : secondsOf(f_.now - q.lastCallMs);
        s_.cylinder(foot + lean * (l * .5f), along(lean * -1.f).turned(lean * -1.f, spin), r, l * .5f, std::min(2.f, r * .2f),
                    {.color  = {.6f, .8f, 1, 1},
                     .rough  = .2f,
                     .kind   = 2,
                     .scale  = (q.running ? .62f : .25f) * std::max(light, .5f),
                     .p      = {static_cast<float>(first), age, age < 12 ? .8f * sat((12 - age) / 4) : 0.f, h01(q.key)},
                     .shadow = false},
                    true);
    }
}

// How many sessions found no place at all.
void Picture::hidden()
{
    int n = 0;
    for (const Session& s : f_.scene.sessions)
        if (const Place* p = f_.layout.session(s.key); p && isHidden(*p) && !s.life.goneMs)
            ++n;
    if (n == 0)
        return;
    const Text  t = moreText(n);
    const float w = g_.width(Font::DinBold, kName, t);
    const V3    o{f_.W * .47f - 40 * room_ - w, f_.H * .5f - 60 * room_, 0};
    g_.claim(o + V3{w / 2, -kName * .35f, 0}, kX, kY, w / 2 + 4, kName * .5f);
    g_.text(Font::DinBold, kName, o, kX, kY, {.86f, .95f, 1.0f, 0}, t);
}

// ------------------------------------------------------------------ messages

// From the new end of one core to the old end of the other, through the lanes between
// cores and laths. In axes along and across the slant all of these are upright boxes.
Way Picture::pathOf(int from, int to) const
{
    const auto slant = [](float x, float y) { return V3{x * kCos - y * kSin, x * kSin + y * kCos, 0}; };
    std::vector<Block> blocks;
    for (std::size_t i = 0; i < f_.scene.sessions.size(); ++i)
        if (const Place* p = placeOf(static_cast<int>(i)); p && !f_.scene.sessions[i].life.goneMs) {
            const V3    c  = slant(p->x, p->y);
            const float up = p->v[kRadius], down = p->v[kRadius] + kSeam + 2 * p->v[kLath];
            blocks.push_back({c.x, c.y + (down - up) / 2, p->hw, (up + down) / 2});
        }
    // The stream at the top, in pieces, because it is not at a slant.
    const float high = LayoutTask::kStreamH * f_.layout.ui / g_.scale(), piece = f_.W * .75f / 10;
    for (int i = 0; i < 10; ++i) {
        const V3 c = slant(-f_.W / 2 + (static_cast<float>(i) + .5f) * piece, -f_.H / 2 + high / 2);
        blocks.push_back({c.x, c.y, piece * .5f, high * .5f});
    }

    const Place &a = *placeOf(from), &b = *placeOf(to);
    const float  out = 16 * room_;
    const V3     s = slant(a.x, a.y) + V3{a.hw + out, 0, 0}, e = slant(b.x, b.y) - V3{b.hw + out, 0, 0};
    Way          w = wayAround(blocks, s, e, std::min(a.v[kGap] * .4f, out - 2), 70 * room_);
    // Back into the picture, and a little in front of the plane of the cores.
    w.length = 0;
    for (std::size_t i = 0; i < w.points.size(); ++i) {
        const V3    q = w.points[i];
        const float z = 175 * room_ - .88f * q.y, k = dist_ / (dist_ + z);
        w.points[i]   = {(q.x * kCos + q.y * kSin) / k, (-q.x * kSin + q.y * kCos) / k, z};
        w.length += i ? len(w.points[i] - w.points[i - 1]) : 0;
        w.run[i] = w.length;
    }
    return w;
}

void Picture::message(const Flying& m)
{
    if (!placeOf(m.m->from) || !placeOf(m.m->to) || m.time.landed > 2.4f)
        return;
    const AtLevel level(g_, 1);
    const float   px = g_.scale();
    const Core    a  = coreAt(*placeOf(m.m->from), dist_);
    const float   room = std::max(roomOf(all_, m.m->key), .5f);
    if (m.time.launch < 0) {
        const float u = m.time.charge;
        g_.light(a.along_(.9f) * px, 260 * room_ * px, Col{.8f, 1.2f, 1.4f, 0} * (u * u * room));
        g_.glow(a.along_(1.0f) - a.out * 20.f, 210 * room_ * (1.3f - .5f * u), Col{.5f, .8f, 1, 0} * (u * u * .9f * room), 3);
        return;
    }
    const Way   way  = pathOf(m.m->from, m.m->to);
    const float head = m.time.head, L = std::max(way.length, 1.f);
    const float fade = (m.time.landed < 0 ? 1.f : std::exp(-m.time.landed * 2.6f)) * room;
    const V3    p    = way.at(head);
    // The trail has the same length on a short way and on a long one.
    const float tail = std::min(460 * room_ / L, .6f);
    for (int j = 0; j < 40; ++j) {
        const float u0 = head - static_cast<float>(j) * tail / 40, u1 = u0 - tail / 40;
        const float w  = 1 - static_cast<float>(j) / 40;
        if (u1 < 0)
            break;
        g_.line(way.at(u0), way.at(u1), 6 * w * room_, 6 * w * room_, Col{.55f, .85f, 1, 0} * (1.6f * w * w * fade));
    }
    if (m.time.landed < 0) {
        // No wider than the lane, or its light would lie on the words beside it.
        g_.glow(p, 78 * room_, Col{.55f, .8f, 1.0f, 0} * room, 3.4f);
        g_.glow(p, 27 * room_, Col{4, 5, 5.5f, 0} * room, 1.6f);
    }
    g_.light(p * px, 260 * room_ * px, Col{.8f, 1.25f, 1.5f, 0} * fade);

    if (m.time.landed < 0) {
        Emitter e;
        e.at       = p;
        e.ball     = 4 * room_;
        e.count    = 60;
        e.life     = .5f;
        e.size     = 2.2f * room_;
        e.sizeEnd  = .6f * room_;
        e.velocity = way.along(head) * (-260 * room_);
        e.wander   = 26 * room_;
        e.color    = Col{.5f, .8f, 1, 0} * fade;
        e.twinkle  = .6f;
        e.seed     = m.m->key;
        g_.emit(e);
        return;
    }
    Emitter x;
    x.at      = way.at(1);
    x.count   = 130;
    x.age     = m.time.landed;
    x.life    = 1.8f;
    x.vary    = .8f;
    x.drag    = 3;
    x.spreadX = V3{26, 0, 0} * room_;
    x.spreadY = V3{0, 40, 0} * room_;
    x.depth   = 40 * room_;
    x.wander  = 90 * room_;
    x.stagger = .12f;
    x.gravity = V3{0, 160, 0} * room_;
    for (int j = 0; j < 3; ++j) {
        const float k = static_cast<float>(j);
        x.outward     = (90 + 130 * k) * room_;
        x.velocity    = V3{-60 * k, -30, -40} * room_;
        x.size        = (2.8f - .5f * k) * room_;
        x.sizeEnd     = .5f * room_;
        x.color       = Col{1.0f, 1.5f, 1.8f, 0} * room;
        x.twinkle     = .5f;
        x.seed        = m.m->key + 5 + static_cast<Key>(j);
        g_.emit(x);
    }
    g_.shock({way.at(1), m.time.landed, 7 * room_ * room, 900 * room_, 120 * room_, 1.8f});
}

// The words of messages, on a dark strip that opens across the ice of the sender and, once
// the light has gone in, across that of the receiver. It lies on no other words: a core has
// one at a time, and the newest wins.
void Picture::strips()
{
    struct Strip {
        const Message* m    = nullptr;
        float          open = 0, place = 0;
    };
    const AtLevel level(g_, 1);
    for (std::size_t i = 0; i < f_.scene.sessions.size(); ++i) {
        const Place* p = placeOf(static_cast<int>(i));
        if (!p || f_.scene.sessions[i].life.goneMs)
            continue;
        std::vector<Strip> all;
        for (const Flying& m : flying_) {
            const FlightTime& t = m.time;
            if (m.m->words.empty())
                continue;
            if (m.m->from == static_cast<int>(i))
                all.push_back({m.m, sat(t.charge) * (1 - sat(t.landed / .35f)), .6f});
            if (m.m->to == static_cast<int>(i) && t.landed >= 0)
                all.push_back({m.m, sat(t.landed / .4f) * (1 - sat((t.landed - 2.6f) / .45f)), -.6f});
        }
        float left = 1;
        bool  first = true;
        for (auto q = all.rbegin(); q != all.rend(); ++q) {
            const float open = ease(std::min(q->open, left));
            left             = std::max(left - q->open, 0.f);
            if (open <= .01f)
                continue;
            const Core  o    = coreAt(*p, dist_);
            // Smaller letters before words are cut.
            const float most = o.half * 1.80f, large = std::clamp(p->v[kRadius] * .42f, kRow, 24.f) / o.k;
            const float size = std::clamp(large * most / std::max(g_.width(Font::DinBold, large, q->m->words) + 2, 1.f),
                                          kRow / o.k, large);
            const float hh   = std::min(size * .88f, o.r * .9f);
            const float w  = std::min(g_.width(Font::DinBold, size, q->m->words), most);
            const float hw = w / 2 + size * .8f;
            const V3    c  = o.at + o.dir * (std::max(o.half * .93f - hw, 0.f) * q->place) - o.out * (o.r + 9);
            s_.box(c - o.dir * (hw * (1 - open)), {o.dir, o.down, o.out}, hw * open, hh * smooth(0, .3f, open), 4, std::min(3.f, hh * .5f * smooth(0, .3f, open)),
                   {.color = {.020f, .034f, .046f, 1}, .rough = .25f, .kind = 5}, true);
            g_.text(Font::DinBold, size, c - o.dir * (w / 2) + o.down * (size * .35f) - o.out * 6.f, o.dir, o.down,
                    {.85f, 1.15f, 1.3f, 0}, q->m->words, w + 2, sat(open * 1.08f - .05f));
            if (first)
                g_.claim(c - o.out * 6.f, o.dir, o.down, hw, hh);
            first = false;
        }
    }
}

// Ice dust, lit by what glows near it, and a slow breath of it in front.
void Picture::dust()
{
    Emitter d;
    d.at       = V3{150, 0, 200} * room_;
    d.spreadX  = V3{1500, 0, 0} * room_;
    d.spreadY  = V3{0, 1000, 0} * room_;
    d.depth    = 1300 * room_;
    d.velocity = V3{-14, 9, -6} * room_;
    d.wander   = 46 * room_;
    d.count    = 900;
    d.life     = 13;
    d.size     = 1.7f * room_;
    d.sizeEnd  = 1.3f * room_;
    d.color = d.colorEnd = {.10f, .16f, .21f, 0};
    d.twinkle            = .7f;
    d.seed               = 11;
    g_.emit(d);
    d.lit   = true;
    d.count = 1300;
    d.color = d.colorEnd = {.9f, .9f, .9f, 0};
    d.size               = 2.4f * room_;
    d.seed               = 12;
    g_.emit(d);
}

void Picture::draw()
{
    view();
    studio();
    for (std::size_t i = 0; i < f_.scene.sessions.size(); ++i)
        session(static_cast<int>(i));
    hidden();
    dust();
    for (const Flying& m : flying_)
        message(m);
    strips();
    stream(f_, {.62f, .90f, 1, 0}, {.52f, .62f, .70f, 0});
}

void draw(Frame& f) { Picture(f).draw(); }

constexpr PanelSize kSize{1100, 300, 300, 300, kRow, kLine, 60, 5, 5, 5, 5, 10};

} // namespace

const Look kFirn{"firn", L"Firn", kSize, layout, draw, kBg_firn,
                 {.solid = kSolid_firn, .glass = kGlass_firn, .vsSolid = kVsSolid_firn, .vsShadow = kVsShadow_firn, .bake = kBake_firn}};

} // namespace cx::wet
