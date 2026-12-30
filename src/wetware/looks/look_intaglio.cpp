#include "draw/kit.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBake_intaglio.h"
#include "kBg_intaglio.h"
#include "kGlass_intaglio.h"
#include "kSolid_intaglio.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

// Intaglio: one slab of wet clay from steeply above. Each session is a steel cylinder
// seal that rolls along its lane and leaves the last hour behind it: an ear of corn a
// minute, a grain for each call.
//
// The slab is the plane y = 0. Places are found in the picture, because that is where
// things have to fit, and brought onto the slab with the camera at rest.
namespace cx::wet {
namespace {

// Only for the panels that the core asks for: this look finds its own sizes.
constexpr PanelSize kSize{.text = 15, .line = 19};

constexpr float kPitch = .98f, kYaw = -.075f;
constexpr float kTilt  = 1.12f;   // letters are made taller, because the slab leans away
constexpr float kOver  = 1.16f;   // baked0 covers this much more than the picture
constexpr float kStep  = 1.25f;   // from line to line, in sizes of the letters

// ------------------------------------------------------------------- the slab

// The camera at rest, for points of the slab. All in look units.
struct Rest {
    float D = 0, W = 0, H = 0, m = 1;   // m: 1 for a picture of 2940x1848
    float cy = 0, sy = 0, cp = 0, sp = 0;

    Rest(float w, float h) : W(w), H(h)
    {
        m  = std::max(W / 2940, H / 1848);
        D  = 3000 * m;
        cy = std::cos(kYaw), sy = std::sin(kYaw), cp = std::cos(kPitch), sp = std::sin(kPitch);
    }
    // Where it is in the picture, and how large one unit is there.
    V3 seen(float x, float z) const
    {
        const float X = x * cy + z * sy, Z = -x * sy + z * cy, k = D / (D + Z * cp);
        return {X * k, -Z * sp * k, k};
    }
    float depthOf(float y) const { return -y * D / (sp * D + y * cp); }
    // The place that is seen at x, y of the picture.
    V3 at(float x, float y) const
    {
        const float Z = depthOf(y), X = x * (D + Z * cp) / D;
        return {X * cy - Z * sy, 0, X * sy + Z * cy};
    }
    // The z that is seen at height y, on the line of the slab with this x.
    float zAt(float x, float y) const { return (depthOf(y) + x * sy) / cy; }

    // From (x, z, 1) to the place in baked0, and back.
    std::array<Vec4, 6> maps() const
    {
        const double w = W * kOver, h = H * kOver;
        const double c[3] = {-sy * cp, cy * cp, D};
        const double a[3] = {D * cy / w + c[0] / 2, D * sy / w + c[1] / 2, c[2] / 2};
        const double b[3] = {D * sp * sy / h + c[0] / 2, -D * sp * cy / h + c[1] / 2, c[2] / 2};
        const auto   cut  = [](const double* p, const double* q) {
            return std::array<double, 3>{p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]};
        };
        const auto   bc = cut(b, c), ca = cut(c, a), ab = cut(a, b);
        const double det = a[0] * bc[0] + a[1] * bc[1] + a[2] * bc[2];
        const auto   row = [](double x, double y, double z) {
            return Vec4{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), 0};
        };
        std::array<Vec4, 6> out{row(a[0], a[1], a[2]), row(b[0], b[1], b[2]), row(c[0], c[1], c[2])};
        for (std::size_t i = 0; i < 3; ++i)
            out[3 + i] = row(bc[i] / det, ca[i] / det, ab[i] / det);
        return out;
    }
};

// ------------------------------------------------------------------- places

// What a Place of a session carries. Heights are in the picture.
enum At : std::size_t { kBand, kName, kRow, kRows, kLines, kAgentStep, kAgentsAt, kCounts };

// From the most generous to the tightest. Rows count what stands below the line of the
// name. Of more than `agents` subagents the last line is a count, and with fewer than
// two lines the count goes beside the state.
struct Tier {
    float name, row, works, rests;   // heights: letters, channels of working and of idle sessions
    int   rowsWorks, rowsWaits, rowsIdle, agents;
};
constexpr Tier kTiers[] = {
    {58, 22, 330, 270, 9, 8, 7, 99}, {52, 21, 290, 220, 8, 8, 6, 99}, {47, 20, 245, 180, 8, 7, 5, 99},
    {42, 18, 205, 140, 7, 6, 4, 99}, {37, 17, 165, 105, 6, 5, 3, 99}, {34, 16, 140, 84, 5, 4, 2, 99},
    {32, 16, 124, 72, 4, 3, 2, 99},  {31, 16, 118, 66, 3, 2, 1, 99},  {30, 16, 106, 60, 3, 2, 1, 99},
    {29, 15.5f, 96, 54, 3, 2, 1, 99}, {28, 15.5f, 88, 50, 2, 2, 1, 99}, {27, 15, 80, 46, 2, 1, 1, 8},
    {27, 15, 78, 46, 2, 1, 1, 5},    {26, 15, 74, 44, 2, 1, 1, 3},    {26, 15, 68, 42, 1, 1, 1, 3},
    {26, 15, 64, 40, 1, 1, 0, 2},    {25, 15, 58, 38, 1, 1, 0, 1},    {24, 15, 52, 36, 1, 1, 0, 0},
    {24, 15, 46, 34, 0, 0, 0, 0},    {23, 15, 40, 30, 0, 0, 0, 0},    {21, 14.5f, 32, 26, 0, 0, 0, 0},
    {20, 14.5f, 26, 22, 0, 0, 0, 0},
};

struct LaneWish {
    State state  = State::Idle;
    int   rows   = 0;   // that it has to show
    int   agents = 0;
    float asks   = 0;   // how long its question is, in widths of the picture for letters of size 1
};
// The question of a waiting session is what the picture is for: it has its lines in every
// tier, and two where one is too short.
constexpr float kAsks = 1.22f;   // its letters, beside those of the terminal
int linesToAsk(const LaneWish& w, float row) { return w.asks <= 0 ? 0 : w.asks * row * kAsks > .29f ? 2 : 1; }

struct LaneSize {
    float h = 0;
    std::array<float, 8> v{};
};

float padBelow(float band) { return 6 + band * .07f; }
// The letters of subagents, beside a terminal with letters of `row`.
float smallText(float row) { return std::min(row, std::max(15.f, row * .82f)); }

LaneSize sizeOf(const LaneWish& w, const Tier& t)
{
    LaneSize  s;
    const bool works = w.state == State::Working, idle = w.state == State::Idle;
    const int  most  = works ? t.rowsWorks : idle ? t.rowsIdle : t.rowsWaits;
    // One that works will soon have something to say.
    const int   asks   = linesToAsk(w, t.row);
    const int   rows   = std::max(std::min(most, works ? std::max(w.rows, 3) : w.rows + std::max(asks - 1, 0)), asks);
    const float band   = works ? t.works : idle ? t.rests : lerp(t.rests, t.works, .55f);
    const bool  counts = w.agents > t.agents && t.agents >= 2;
    const int   lines  = w.agents <= t.agents ? w.agents : counts ? t.agents : 0;
    const float step   = smallText(t.row) * 1.27f;
    const float words  = t.name * 1.05f + static_cast<float>(rows) * t.row * kStep + 4;
    const float above  = std::max(band + padBelow(band), words);
    s.h = above + static_cast<float>(lines) * step + std::min(22.f, 3 + band * .15f);
    s.v = {band, t.name, t.row, static_cast<float>(rows), static_cast<float>(lines), step, above, counts ? 1.f : 0.f};
    return s;
}

struct Plan {
    std::vector<LaneSize> lanes;
    float                 top = 0, gap = 0;
    bool                  fits = false;
};

// Below the stream of calls, and off the lower edge wherever the camera is.
Plan planFor(const std::vector<LaneWish>& wishes, float H, float streamH)
{
    Plan        p;
    const float from = -H / 2 + streamH + 34, room = H * .408f - from;
    const auto  n = static_cast<float>(wishes.size());
    for (const Tier& t : kTiers) {
        p.lanes.clear();
        float sum = 0;
        for (const LaneWish& w : wishes) {
            p.lanes.push_back(sizeOf(w, t));
            sum += p.lanes.back().h;
        }
        if (sum > room)
            continue;
        const float left = room - sum;
        p.gap  = n > 0 ? std::min(left / n, 170.f) : 0;
        p.top  = from + (left - p.gap * n) * .42f;
        p.fits = true;
        break;
    }
    return p;
}

bool layout(LayoutTask& task, Layout& out)
{
    const Scene& scene = task.scene;
    out.scale          = task.previous ? task.previous->scale : task.ui * task.shrink;
    const float W = task.W / out.scale, H = task.H / out.scale;

    std::vector<std::vector<const Wanted*>> agents(task.sessions.size());
    std::vector<LaneWish>                   wishes;
    for (std::size_t i = 0; i < task.sessions.size(); ++i) {
        const Session& s = scene.sessions[static_cast<std::size_t>(task.sessions[i])];
        for (const Wanted& w : task.wanted)
            if (w.kind == PanelKind::Agent && w.session == task.sessions[i])
                agents[i].push_back(&w);
        LaneWish w;
        w.state = s.state;
        w.rows  = static_cast<int>(std::count_if(s.rows.begin(), s.rows.end(), [](const Row& r) { return !r.text.empty(); }));
        if (s.state == State::NeedsYou && !s.attention.empty()) {
            ++w.rows;
            Canvas::forEach(s.attention.str(), [&](char32_t c) { w.asks += task.metrics.advance(Font::Body, c) / W; });
        }
        w.rows += std::any_of(scene.conflicts.begin(), scene.conflicts.end(), [&](const Conflict& c) {
            return c.sameFile && (c.a == task.sessions[i] || c.b == task.sessions[i]);
        });
        w.rows += s.state == State::Awaiting;   // what it waits for takes a line of its own
        w.agents = static_cast<int>(agents[i].size());
        wishes.push_back(w);
    }
    const Plan plan = planFor(wishes, H, task.streamH() / out.scale);
    if (!plan.fits)
        return false;

    const auto agentPlace = [&](const Wanted& w, const Place& lane, int line, bool shown) {
        Place p = placeFor(w);
        p.x     = W * .3f;
        p.y     = lane.y - lane.hh + lane.v[kAgentsAt] + (static_cast<float>(line) + .55f) * lane.v[kAgentStep];
        p.hw    = W * .2f;
        p.hh    = lane.v[kAgentStep] / 2;
        p.v[0]  = shown ? 1.f : 0.f;
        p.v[1]  = static_cast<float>(line);
        return p;
    };

    if (task.previous) {
        const bool leaves = std::any_of(scene.sessions.begin(), scene.sessions.end(),
                                        [](const Session& s) { return s.life.goneMs != 0; });
        for (std::size_t i = 0; i < task.sessions.size(); ++i) {
            const Session& s    = scene.sessions[static_cast<std::size_t>(task.sessions[i])];
            const Place*   lane = task.previous->session(s.key);
            if (!lane)
                return false;
            // A line stays taken until the one that had it is gone.
            const int         lines = static_cast<int>(lane->v[kLines] - lane->v[kCounts] + .5f);
            std::vector<char> taken(static_cast<std::size_t>(std::max(lines, 0)));
            const auto        had = [&](Key k) -> const Place* {
                const Place* p = task.previous->panel(k);
                return p && p->v[0] > .5f ? p : nullptr;
            };
            const auto take = [&](const Place& p) {
                if (const auto at = static_cast<std::size_t>(p.v[1] + .5f); at < taken.size())
                    taken[at] = 1;
            };
            for (const Agent& a : scene.agents)
                if (a.session == task.sessions[i])
                    if (const Place* p = had(a.key))
                        take(*p);
            int hidden = 0;
            for (const Wanted* w : agents[i]) {
                if (const Place* p = had(w->key)) {
                    out.panels.push_back(*p);
                    continue;
                }
                const auto free = static_cast<std::size_t>(std::find(taken.begin(), taken.end(), 0) - taken.begin());
                const bool room = free < taken.size();
                if (room)
                    taken[free] = 1;
                hidden += !room;
                out.panels.push_back(agentPlace(*w, *lane, room ? static_cast<int>(free) : lines, room));
            }
            // Things move only when that shows clearly more.
            const LaneSize& fresh    = plan.lanes[i];
            const int       wouldBe  = wishes[i].agents - static_cast<int>(fresh.v[kLines] - fresh.v[kCounts] + .5f);
            const float     rows     = lane->v[kRows], better = fresh.v[kRows];
            const bool      speaks   = s.state == State::Working || s.state == State::NeedsYou;
            const bool      unasked  = rows + .5f < static_cast<float>(linesToAsk(wishes[i], lane->v[kRow]));
            if (!leaves && (wouldBe < hidden || unasked || (speaks && (better >= rows + 2 || (rows < 1 && better >= 1)))))
                return false;
            out.sessions.push_back(*lane);
        }
        return true;
    }

    float y = plan.top;
    for (std::size_t i = 0; i < task.sessions.size(); ++i) {
        const LaneSize& size = plan.lanes[i];
        Place           p;
        p.key = scene.sessions[static_cast<std::size_t>(task.sessions[i])].key;
        p.hw  = W / 2;
        p.hh  = (size.h + plan.gap) / 2;
        p.y   = y + p.hh;
        p.w   = W;
        p.h   = p.hh * 2;
        p.v   = size.v;
        y += p.h;
        out.sessions.push_back(p);
        const int lines = static_cast<int>(size.v[kLines] - size.v[kCounts] + .5f);
        for (std::size_t k = 0; k < agents[i].size(); ++k) {
            const int line = static_cast<int>(k);
            out.panels.push_back(agentPlace(*agents[i][k], p, std::min(line, lines), line < lines));
        }
    }
    return true;
}

// ------------------------------------------------------------------- the picture

struct Lane {
    int            session = 0;
    const Session* s       = nullptr;
    const Place*   place   = nullptr;
    float          top = 0, bottom = 0;           // z on the slab
    float          bandTop = 0, bandBottom = 0;
    float          xs = 0, x0 = 0, fw = 0;        // seal at rest, newest field, width of a field
    float          r = 0, x = 0;                  // radius and place of the seal
    float          there = 1;                     // presence
    float          works = 0, waits = 0, lifted = 0, idle = 0;   // how much it is in that state
    float          kick = 0, rise = 1;            // from its calls
    std::array<Vec4, 2> ridges{};

    float middle() const { return (bandTop + bandBottom) / 2; }
    float half() const { return (bandTop - bandBottom) / 2; }
};

class Drawing {
public:
    explicit Drawing(Frame& f)
        : f_(f), g_(f.g), s_(solids(f)), rest_(f.W, f.H), beats_(beats(f.scene, f.now))
    {
        const float m = rest_.m;
        camera(f, rest_.D, {46 * m * wave(f.t, 34, .5f), 0, 26 * m * wave(f.t, 34, 2.4f)}, kYaw + .025f * wave(f.t, 34),
               kPitch + .022f * wave(f.t, 34, 1.4f));
        f.style.vignette   = .45f;
        f.style.bloom      = .024f; // more of it, and the words light up the clay between their letters
        f.style.aberration = 0;
    }

    void all()
    {
        findLanes();
        light();
        numbers();
        slab();
        for (std::size_t i = 0; i < lanes_.size(); ++i) {
            seal(i);
            wire(lanes_[i]);
            words(lanes_[i]);
            subagents(lanes_[i]);
        }
        messages();
        air();
        stream(f_, {.95f, .70f, .34f}, {.78f, .76f, .72f});
    }

private:
    float since(std::int64_t atMs) const { return static_cast<float>(f_.now - atMs) / 1000; }
    // 0 to 1: how far the session has come into a state, or is out of it.
    float in(const Session& s, State state, float seconds) const
    {
        const float is = s.state == state ? 1.f : 0.f, was = s.before == state ? 1.f : 0.f;
        return s.stateMs == 0 ? is : lerp(was, is, smooth(0, seconds, since(s.stateMs)));
    }

    void findLanes()
    {
        const float m = rest_.m, W = f_.W;
        middle_ = .0204f * W;
        for (std::size_t i = 0; i < f_.scene.sessions.size(); ++i) {
            const Session& s = f_.scene.sessions[i];
            const Place*   p = f_.layout.session(s.key);
            if (!p)
                continue;
            Lane l;
            l.session = static_cast<int>(i);
            l.s       = &s;
            l.place   = p;
            lanes_.push_back(l);
        }
        std::stable_sort(lanes_.begin(), lanes_.end(), [](const Lane& a, const Lane& b) { return a.place->y < b.place->y; });

        const float across = middle_ + .17f * W;   // where the heights of the picture hold
        float       reach  = middle_;
        for (Lane& l : lanes_) {
            const Session& s = *l.s;
            const auto&    v = l.place->v;
            const float    y = l.place->y - l.place->hh;
            l.there      = presence(s.life, f_.now);
            l.top        = rest_.zAt(across, y - 6);
            l.bandTop    = rest_.zAt(across, y);
            l.bandBottom = rest_.zAt(across, y + v[kBand]);
            l.bottom     = rest_.zAt(across, y + l.place->hh * 2 - 6);
            // Out of line by something that stays with the session.
            l.xs = middle_ + 62 * m * (2 * h01(s.key) - 1);
            l.r  = std::clamp(l.half() * .80f, 11.f, 128.f);
            l.x0 = l.xs - l.r - 4;
            // The hour ends at the same distance from the edge of the picture in all lanes.
            const V3 left = rest_.at(-W * .425f, rest_.seen(-W * .4f, l.middle()).y);
            l.fw = (l.x0 - left.x) / 60;

            l.works  = in(s, State::Working, 1.2f);
            l.waits  = in(s, State::NeedsYou, .6f);
            l.lifted = in(s, State::Awaiting, 1.6f);
            l.idle   = in(s, State::Idle, 2.f);
            struckBy(l);
            // It rolls on over fresh clay and back, and each call throws it forward.
            const float ph = 6.3f * h01(s.key + 1);
            l.x = l.xs + l.works * l.r * (.34f + .34f * wave(f_.t, 6.5f + 1.4f * h01(s.key + 2), ph)) + l.kick * l.r * .8f;
            reach = std::max(reach, l.xs + l.r * 2.55f);
        }
        text_ = std::max(reach + 34 * m, middle_ + .098f * W);
    }

    void struckBy(Lane& l)
    {
        const float m   = rest_.m;
        float       sum = 0;
        std::size_t k   = 0;
        for (auto b = beats_.rbegin(); b != beats_.rend(); ++b) {
            if (b->kind != EventKind::CallStarts || b->session != l.session)
                continue;
            const float power = std::max(.35f, b->room * b->flash);
            if (k == 0)
                l.rise = over(b->age / .28f);
            if (k < l.ridges.size() && b->age < 4)
                l.ridges[k] = {(60 + 520 * b->age) * m, (22 + 40 * b->age) * m,
                               15 * power * std::exp(-b->age * 1.7f) * sat(b->age / .03f) * l.there, 0};
            sum += power * out3(b->age / .22f) * std::exp(-b->age * 1.1f);
            ++k;
        }
        l.kick = 1 - std::exp(-sum);
    }

    void light()
    {
        const float m     = rest_.m;
        const float swing = .42f * wave(f_.t, 38, -.6f);
        low_              = norm({-std::cos(.62f + swing), 0, std::sin(.62f + swing)});
        Studio& u         = s_.studio;
        u.sun      = norm({low_.x, -.95f, low_.z});   // higher than the rake, so that no shadow reaches the words
        u.sunColor = {4.9f, 3.9f, 2.8f};
        u.sunSize  = 3;
        u.sky      = {.030f, .046f, .070f};
        u.ground   = {.03f, .024f, .018f};
        u.box[0]   = {{-.5f, -.75f, .55f}, .22f, {1.35f, 1.2f, 1.0f}, .10f};
        u.box[1]   = {{.75f, -.62f, .1f}, .16f, {1.1f, 1.5f, 1.9f}, .08f};
        u.box[2]   = {{.05f, -.35f, -.95f}, .30f, {.75f, .70f, .62f}, .16f};
        u.centre   = {120 * m, 0, 0};
        u.radius   = 1750 * m;
        u.aoRadius = 70;
        u.lamps    = 1;
        u.shadowSize = 3072;
        u.shadowTaps = 9;
    }

    // Everything the shaders know, in the order of clay.hlsli, and what it means for the
    // two baked pictures.
    void numbers()
    {
        const float       m = rest_.m;
        const auto        n = lanes_.size();
        std::vector<Vec4> d;
        d.push_back({static_cast<float>(n), 1 / std::max(static_cast<float>(n), 1.f), f_.quiet,
                     .034f - .014f * smooth(90, 260, lanes_.empty() ? 0 : lanes_.front().place->v[kBand])});
        for (const Vec4& v : rest_.maps())
            d.push_back(v);
        d.push_back({low_.x, low_.z, .30f, text_});
        d.push_back({(260 + 70 * wave(f_.t, 38)) * m, (-20 + 50 * wave(f_.t, 38, 1.2f)) * m, 1260 * m, 1250 * m});
        d.push_back({-560 * m, 520 * m, rest_.zAt(-700 * m, -f_.H / 2 + 250 * f_.layout.ui / f_.layout.scale), 170});

        Hash still, hour;
        still.add(f_.W, .1f).add(f_.H, .1f).add(d[0].w, .0005f).add(n);
        hour.add(n);
        for (std::size_t i = 0; i < n; ++i) {
            const Lane& l    = lanes_[i];
            const float span = l.bandTop - l.bandBottom;
            const float rows = std::clamp(span / (l.fw * .74f), 2.f, 12.f);
            const float dry  = std::round(l.idle * l.there * 50) / 50;
            const float part = static_cast<float>(f_.now % 60'000) / 60'000;
            const float glow = l.waits * (.82f + .18f * wave(f_.t, 2.6f)) * l.there;
            const float rise = std::round(l.rise * 60) / 60;
            const std::array<Vec4, 6> v{
                Vec4{l.bandTop, l.bandBottom, l.x0, l.fw},
                Vec4{part, dry, f_.level(l.session), std::clamp(l.fw * .33f, 3.f, 11.f) * l.there},
                Vec4{rise, l.r, l.x, glow},
                Vec4{l.top, l.bottom, rows, l.there},
                l.ridges[0], l.ridges[1]};
            d.insert(d.end(), v.begin(), v.end());
            for (const float x : {l.bandTop, l.bandBottom, l.x0, l.top, l.bottom, l.r})
                still.add(x, .05f);
            still.add(l.fw, .001f).add(dry, .02f).add(l.there, .02f);
            hour.add(l.fw, .01f).add(span, .1f).add(rows, .01f).add(rise, .01f);
        }
        const std::int64_t minute = f_.now / 60'000;
        for (const Lane& l : lanes_) {
            std::array<Vec4, 15> v{};
            for (const std::int64_t at : l.s->calls)
                if (const std::int64_t k = minute - at / 60'000; at <= f_.now && k < 60) {
                    Vec4& q = v[static_cast<std::size_t>(k / 4)];
                    (k % 4 == 0 ? q.x : k % 4 == 1 ? q.y : k % 4 == 2 ? q.z : q.w) += 1;
                }
            for (const Vec4& q : v)
                hour.add(q.x, 1).add(q.y, 1).add(q.z, 1).add(q.w, 1);
            d.insert(d.end(), v.begin(), v.end());
        }
        s_.push(d);

        const float w = f_.layout.W * kOver, h = f_.layout.H * kOver;
        const float k = std::min(1.f, std::sqrt(5.4e6f / (w * h)));
        s_.bakes[0]   = {static_cast<int>(w * k), static_cast<int>(h * k), still.value | 1, false};
        s_.bakes[1]   = {1536, 1280, hour.value | 1, false};
    }

    void slab()
    {
        // Beyond the picture on all sides, however the camera drifts.
        const V3 a = rest_.at(-f_.W * .62f, -f_.H * .62f), b = rest_.at(f_.W * .62f, -f_.H * .62f);
        const V3 c = rest_.at(0, f_.H * .66f);
        const float zFar = std::max(a.z, b.z), zNear = c.z - 200, thick = 90;
        const AtLevel level(g_, 1);   // each lane has its own, in the shader
        s_.box({(a.x + b.x) / 2, thick, (zFar + zNear) / 2}, Axes{}, (b.x - a.x) / 2, thick, (zFar - zNear) / 2, 4,
               {.color = {.40f, .35f, .29f, 1}, .rough = .6f, .kind = 1, .shadow = false});
    }

    // ----------------------------------------------------------------- the seal
    void seal(std::size_t n)
    {
        const Lane&    l = lanes_[n];
        const Session& s = *l.s;
        if (l.there <= 0)
            return;
        const AtLevel level(g_, f_.level(l.session));
        const float   zc = l.middle(), size = l.r / 50;
        float         jolt = 0, youngest = 99;
        for (const Beat& b : beats_)
            if (b.kind == EventKind::CallStarts && b.session == l.session && b.age < 3) {
                const float p = std::max(.35f, b.room * b.flash);
                jolt += p * (7 * hit(b.age, .035f, 9) - 9 * std::max(0.f, ringing(b.age - .05f, 3.2f, 4.f)));
                youngest = b.age;
            }
        jolt = std::clamp(jolt, -10.f, 10.f) * size;
        // It comes from above and goes there.
        const float down = (1 - l.there) * 260 * rest_.m;

        const Col steel{.60f, .61f, .63f, 1}, brass{.55f, .50f, .42f, 1}, dull{.30f, .29f, .27f, 1};
        const V3  at{l.x, -l.r + 5 + jolt - down, zc};
        if (l.lifted > .01f) {
            // Off the clay and hollow: two rims and a few staves, its shadow below.
            const float up   = l.lifted, half = l.half() * .96f - 6 * size;
            const V3    o    = at + V3{0, -(58 + 12 * wave(f_.t, 5.2f)) * size * up, -34 * size * up};
            const Axes  a    = Axes{kX, kZ, {0, -1, 0}}
                                .turned(kZ, static_cast<float>(std::fmod(f_.t * .16, kTau)))
                                .turned(kX, .07f * wave(f_.t, 7.5f) * up);
            const float r    = (l.r - 5 * size), thin = std::min(up * 2, 1.f) * size;
            const Mat   m{.color = steel * .55f, .rough = .3f, .metal = 1, .kind = 4};
            for (const float q : {-1.f, 1.f})
                s_.torus(a.at(o, 0, q * half, 0), a, r, 5 * thin, m);
            for (int k = 0; k < 9; ++k) {
                const float w = static_cast<float>(k) / 9 * kTau;
                s_.rod(a.at(o, std::cos(w) * r, -half, std::sin(w) * r), a.at(o, std::cos(w) * r, half, std::sin(w) * r), 3.2f * thin, 3 * thin, m);
            }
            s_.rod(a.at(o, 0, -half - 14 * size, 0), a.at(o, 0, half + 14 * size, 0), 5 * thin, 4 * thin, m);
        }
        if (const float solid = 1 - l.lifted; solid > .02f) {
            const float r = l.r * solid * (.4f + .6f * l.there);
            Axes        a = Axes{kX, kZ, {0, -1, 0}}.turned(kZ, (l.x - l.xs) / l.r).turned(kY, .16f * l.idle);
            Mat         m{.color = mix(steel, dull, l.idle),
                          .rough = lerp(.17f, .62f, l.idle),
                          .metal = 1,
                          .kind  = l.waits > 0 ? 3.f : 2.f};
            // A little narrower than the lane, so that the pressed edge stays in sight.
            const float half = l.half() * .92f;
            const float beat = l.waits * (.82f + .18f * wave(f_.t, 2.6f));
            m.p[0] = static_cast<float>(n), m.p[1] = r, m.p[2] = half, m.p[3] = beat;
            s_.cylinder(at, a, r, half, std::min(5 * size + 1, r * .4f), m, true);
            Mat caps{.color = mix(brass, dull, l.idle), .rough = lerp(.22f, .6f, l.idle), .metal = 1, .kind = 4};
            caps.color = mix(caps.color, {.5f, .02f, .008f, 1}, l.waits);
            caps.emit  = .5f * l.waits;
            for (const float q : {-1.f, 1.f}) {
                s_.cylinder(a.at(at, 0, q * (half + 3 * size), 0), a, r * .52f, 6 * size, 3 * size, caps, true);
                s_.cylinder(a.at(at, 0, q * (half + 14 * size), 0), a, r * .17f, 9 * size, 4 * size, caps);
            }
        }
        if (l.waits > 0) {
            const float b = l.waits * l.there * (.85f + .15f * wave(f_.t, 2.6f)), px = g_.scale();
            g_.light(V3{l.x, -l.r * .6f, zc} * px, l.r * 2.6f * px, Col{5.2f, .14f, .03f} * b);
            g_.glow({l.x, -l.r, zc}, l.r * 3.0f, Col{.060f, .0025f, .0006f} * b, 2.4f);
            Emitter e;
            e.at       = {l.x, -l.r * 1.7f, zc};
            e.spreadX  = kX * (l.r * .7f);
            e.spreadY  = kZ * (l.half() * .8f);
            e.velocity = V3{5, -62, 12} * size;
            e.wander   = 16 * size;
            e.count    = 26;
            e.life     = 2.6f;
            e.size     = 2.1f;
            e.sizeEnd  = .5f;
            e.color    = Col{2.4f, .16f, .05f} * (l.waits * l.there);
            e.colorEnd = Col{.4f, .01f, .0f} * (l.waits * l.there);
            e.seed     = s.key;
            g_.emit(e);
        }
        // Wet crumbs fly at a blow.
        if (youngest < 1.4f) {
            const float   p = .5f + .5f * l.kick;
            Emitter       e;
            e.at       = {l.x - l.r * .4f, -6, zc};
            e.spreadX  = kX * (14 * size);
            e.spreadY  = kZ * (l.half() * .9f);
            e.velocity = V3{-30, -190, 0} * size;
            e.outward  = 130 * size;
            e.gravity  = V3{0, 620, 0} * size;
            e.count    = 46;
            e.life     = .95f;
            e.age      = youngest;
            e.stagger  = .05f;
            e.size     = 2.6f;
            e.sizeEnd  = 1.4f;
            e.stretch  = .018f;
            e.color    = Col{.9f, .78f, .6f} * p;
            e.colorEnd = {.3f, .25f, .18f};
            e.seed     = s.key + static_cast<Key>(s.lastCallMs);
            g_.emit(e);
        }
    }

    // Context: wire laid into the lower edge of the lane.
    void wire(const Lane& l)
    {
        if (l.s->context < 0 || l.there <= 0)
            return;
        const AtLevel level(g_, f_.level(l.session));
        const float   band = l.place->v[kBand], k = std::clamp(band / 118, .5f, 1.5f);
        const float   z    = l.bandBottom - padBelow(band) * .85f, long_ = l.fw * 60, left = l.x0 - long_;
        const float   share = std::min(l.s->context, 1.f) * l.there;
        const bool    much  = l.s->context > .8f;
        s_.box({l.x0 - long_ / 2, .5f, z}, Axes{}, long_ / 2, 1.2f, 1.6f * k, 1,
               {.color = {.03f, .026f, .022f, 1}, .rough = .9f, .kind = 4, .shadow = false});
        s_.rod({left, -1, z}, {left + long_ * share, -1, z}, 4.2f * k, 3 * k,
               {.color = much ? Col{1.f, .50f, .07f, 1} : Col{.70f, .72f, .74f, 1}, .rough = .25f, .metal = .9f,
                .emit = much ? .55f : .10f, .kind = 7, .shadow = false});
    }

    // ----------------------------------------------------------------- the words

    // Letters pressed into the clay: the light catches the far wall of the recess. The
    // baseline is at height y of the picture. Returns the width in the picture.
    float say(Font font, float size, float x, float y, Col c, const Text& t, float most, float share = 1, bool holds = true)
    {
        if (t.empty() || most <= 0 || c.a <= 0)
            return 0;
        const float k = unit(y), at = text_ + x * k, px = size * k;
        const V3    o{at, -1.5f, rest_.zAt(text_, y)}, uy{0, 0, -kTilt};
        const float w = std::min(g_.width(font, px, t), most * k);
        g_.text(font, px, o + V3{-px * .035f - .4f, 0, px * .04f + .4f}, kX, uy, ink(.004f, .003f, .002f, .85f * c.a), t, most * k, share);
        g_.text(font, px, o, kX, uy, c, t, most * k, share);
        if (holds)
            g_.claim(o + uy * (-.27f * px) + kX * (w / 2), kX, uy, w / 2, px * .47f);
        return w / k;
    }
    // Words in a lane that is dimmed keep more of their light than the clay below them.
    Col read(Col c, float level, float by = .8f) const { return c * (1 + by * (1 - level) / .8f); }
    // Look units on the slab for one of the picture, at this height.
    float unit(float y) const { return 1 / rest_.seen(text_ + .12f * f_.W, rest_.zAt(text_, y)).z; }
    // How much room there is to the right edge, however the camera drifts.
    float roomAt(float y) const
    {
        return (rest_.at(f_.W / 2 - 74 * rest_.m, y).x - text_) / unit(y);
    }
    float widthOf(Font font, float size, const Text& t) const { return g_.width(font, size, t); }

    void words(const Lane& l)
    {
        const Session& s = *l.s;
        const auto&    v = l.place->v;
        if (l.there <= 0)
            return;
        g_.busy           = s.state == State::Working && !s.life.goneMs;
        const bool  holds = !s.life.goneMs;
        const float p = l.there, dim = 1 - .28f * l.idle - .15f * l.lifted;
        const float lit  = f_.panelLevel(l.session);
        const Col   dark = read(ink(.90f * dim, .84f * dim, .73f * dim, p), lit);
        const Col   mid  = read(ink(.74f * dim, .67f * dim, .57f * dim, p), lit, 1.2f);
        const Col   head = read(ink(.90f * dim, .84f * dim, .73f * dim, p), f_.level(l.session));
        // As light as red can be and still be red: it is read, not only seen.
        const Col   red    = ink(1.7f, .25f, .19f, p);
        const Col   orange = read(ink(1.25f, .56f, .11f, p), f_.level(l.session), 1.2f);
        const bool  asks = s.state == State::NeedsYou;
        const float row  = v[kRow], step = row * kStep;
        const float top  = l.place->y - l.place->hh;
        float       y    = top + v[kName] * .80f;
        const float most = roomAt(y), gap = row * 1.5f;
        // A long name in large letters gets smaller before it is cut.
        const float name = std::clamp(v[kName] * most / std::max(widthOf(Font::Head, v[kName], s.name), 1.f) * .99f,
                                      std::min(v[kName], 30.f), v[kName]);
        int         rows = static_cast<int>(v[kRows] + .5f);

        std::vector<Text> question;
        if (asks && !s.attention.empty() && rows > 0)
            question = wrap(g_.metrics(), Font::Body, row * kAsks, s.attention, roomAt(y + step * 2), std::min(rows, 2));
        const int questions = static_cast<int>(question.size());

        // The same file was changed by another session.
        Text file, both;
        int  more = -1;   // that are not named
        for (const Conflict& c : f_.scene.conflicts)
            if (c.sameFile && (c.a == l.session || c.b == l.session) && ++more == 0) {
                const Session& other = f_.scene.sessions[static_cast<std::size_t>(c.a == l.session ? c.b : c.a)];
                file = c.name;
                both = joined(joined(c.name, "  ", label(Label::AlsoChangedBy)), " ", other.name);
            }

        // Beside the name: the state, and what found no line of its own.
        struct Part {
            Text t;
            Col  c;
        };
        std::vector<Part> parts;
        parts.push_back({stateLine(s, f_.now), asks ? red : mid});
        if (v[kCounts] < .5f) {
            int runs = 0, rests = 0;
            for (const Agent& a : f_.scene.agents) {
                const Place* q = a.session == l.session && !a.life.goneMs ? f_.layout.panel(a.key) : nullptr;
                if (q && q->v[0] < .5f)
                    ++(a.running ? runs : rests);
            }
            // Those that run count as a number of the session, so all of them have to be hidden.
            if (runs > 0 && v[kLines] < .5f)
                parts.push_back({joined(countText(runs), " ", label(runs == 1 ? Label::AgentRuns : Label::AgentsRun)), mid});
            else
                rests += runs;
            if (rests > 0)
                parts.push_back({moreText(rests), mid});
        }
        const bool bothInline = !both.empty() && rows - questions < 1;
        if (bothInline)
            parts.push_back({file, orange});
        const std::size_t fileAt = bothInline ? parts.size() - 1 : 0;

        const float size = row * 1.04f;
        const Text  rest = more > 0 ? moreText(more) : Text{};
        const float restWide = more > 0 ? widthOf(Font::Mono, size, rest) + gap : 0;
        float       tail = 0, first = widthOf(Font::Mono, size, parts[0].t);
        const float full = widthOf(Font::Head, name, s.name);
        for (std::size_t i = 1; i < parts.size(); ++i) {
            float width = widthOf(Font::Mono, size, parts[i].t);
            // A long name of a file gives way, or it would take the place of the state.
            if (i == fileAt) {
                const float left = most - std::min(full, most * .42f) - first - tail - gap * 2 - restWide;
                width            = std::min(width, std::max(left, most * .19f)) + restWide;
            }
            tail += width + gap;
        }
        // The state stands beside the name, or below it where the name needs the width.
        // Never at the cost of the line that names a conflict.
        const int   taken = (asks ? std::max(questions, 1) : 0) +(!both.empty() && !bothInline ? 1 : 0);
        const bool  below = full + gap + first + tail > most && rows > taken;
        const float forName = below ? most : std::max(most - gap - first - tail, most * .42f);
        {
            const AtLevel level(g_, f_.level(l.session));
            const float   w = say(Font::Head, name, 0, y, head, s.name, forName, 1, holds);
            float         x = below ? 0 : w + gap;
            if (below) {
                y += step * (name > 40 ? 1.25f : 1.12f);
                --rows;
            }
            for (std::size_t i = 0; i < parts.size(); ++i) {
                const bool  isFile = i > 0 && i == fileAt;
                const float width  = i == 0 ? std::max(most - x - tail, 0.f) : most - x - (isFile ? restWide : 0);
                x += say(Font::Mono, size, x, y, parts[i].c, parts[i].t, width, 1, holds) + gap;
                if (isFile && more > 0)
                    say(Font::Mono, size, x, y, orange, rest, most - x + gap, 1, holds);
            }
            y += step * 1.12f;
            float typed = sinceWait(f_, l.session) / .5f;   // one line after the other
            for (const Text& t : question) {
                say(Font::Body, row * kAsks, 0, y, red, t, roomAt(y), std::max(typed, 0.f), holds);
                typed -= 1;
                y += step * 1.06f;
                --rows;
            }
            if (!both.empty() && !bothInline && rows > 0) {
                const float w2 = say(Font::Mono, row, 0, y, orange, both, roomAt(y) - restWide, 1, holds) + gap;
                if (more > 0)
                    say(Font::Mono, row, w2, y, orange, rest, restWide, 1, holds);
                y += step;
                --rows;
            }
        }

        const AtLevel           level(g_, f_.panelLevel(l.session));
        std::vector<const Row*> seen;
        for (const Row& r : s.rows)
            if (!r.text.empty())
                seen.push_back(&r);
        const int have = static_cast<int>(seen.size()), shown = std::clamp(rows, 0, have);
        float     wait = 0;
        for (int i = have - shown; i < have; ++i) {
            const Row& r = *seen[static_cast<std::size_t>(i)];
            // Lines that came together are typed one after the other.
            const bool same = i > have - shown && r.atMs != 0 && r.atMs == seen[static_cast<std::size_t>(i - 1)]->atMs;
            wait            = same ? std::min(wait + .07f, .35f) : 0;
            const float age   = r.atMs == 0 ? 1e6f : since(r.atMs) - wait;
            const float share = age / std::clamp(static_cast<float>(r.text.str().size()) / 260.f, .10f, .40f);
            say(Font::Mono, row, 0, y, r.tone == Tone::Quiet ? mid : dark, r.text, roomAt(y), share, holds);
            y += step;
        }
        g_.busy = false;
    }

    // ----------------------------------------------------------------- subagents
    void subagents(const Lane& l)
    {
        const auto& v      = l.place->v;
        const float size   = smallText(v[kRow]);
        const bool  holds  = !l.s->life.goneMs;
        int         hidden = 0, k = -1;
        float       last   = l.place->y - l.place->hh + v[kAgentsAt] + (v[kLines] - .45f) * v[kAgentStep];
        const MeshPtr sheet = s_.keep(1, 1, [](Form& f) {
            f.sheet(2, 2, [](float u, float w) { return V3{2 * u - 1, 0, 2 * w - 1}; });
        });
        for (const int i : agentsOf(f_.scene, l.session)) {
            const Agent& a = f_.scene.agents[static_cast<std::size_t>(i)];
            const Place* p = f_.layout.panel(a.key);
            if (!p)
                continue;
            hidden += p->v[0] < .5f && !a.life.goneMs;
            const float there = presence(a.life, f_.now) * p->v[0] * l.there;
            ++k;
            if (there <= .01f)
                continue;
            const bool  live = a.running && !a.life.goneMs;
            // From its birth, or from the oldest that is known of it.
            std::int64_t from = a.life.bornMs;
            for (const Row& r : a.rows)
                if (r.atMs != 0 && (from == 0 || r.atMs < from))
                    from = r.atMs;
            if (from == 0)
                from = a.lastCallMs;
            const float mins  = from == 0 ? .5f : std::clamp(since(from) / 60, .5f, 59.f);
            const float z     = rest_.zAt(text_, p->y), scale = v[kAgentStep] / 19, r = 7.4f * scale;
            const float ph    = 6.3f * h01(a.key);
            const float x     = l.x0 + l.r * 1.1f + (live ? 13 * scale * wave(f_.t, 3.6f + 1.1f * h01(a.key + 1), ph) : -26.f * scale);
            const float x0    = l.x0 - mins * l.fw, half = (x + 1 - x0) / 2;
            {
                const AtLevel level(g_, 1);   // the clay in it has the light of the lane
                Mat           m{.color = {.4f, .35f, .29f, 1}, .rough = .6f, .kind = 8, .shadow = false};
                m.p[0] = half, m.p[1] = 6.2f * scale, m.p[2] = there;
                s_.mesh(sheet, {(x0 + x + 1) / 2, -.35f, z}, Axes{}, {half + 6, 1, 15 * scale}, m);
            }
            const AtLevel level(g_, agentLevel(f_, i));
            const Axes    b   = Axes{kX, kZ, {0, -1, 0}}.turned(kZ, x / r).turned(kY, live ? 0.f : .5f);
            const float   lit = live ? 1.f : .4f, up = (1 - there) * 60;
            const V3      o{x, -r + 2 - up, z};
            s_.cylinder(o, b, r * there, 8.2f * scale, 2 * scale * there,
                        {.color = Col{.60f, .61f, .63f, 1} * lit, .rough = live ? .2f : .6f, .metal = 1, .kind = 4});
            s_.cylinder(o, b, r * .45f * there, 10.5f * scale, 2 * scale * there,
                        {.color = Col{.55f, .50f, .42f, 1} * lit, .rough = .3f, .metal = 1, .kind = 4, .shadow = false});
            g_.busy = live && l.s->state == State::Working && holds;
            const Col c = live ? read(ink(.80f, .73f, .62f, there), agentLevel(f_, i), 1.2f)
                               : read(ink(.60f, .54f, .46f, there), agentLevel(f_, i), 2.6f);
            say(Font::Mono, size, 0, p->y + size * .3f, c, joined(a.type, "  ", a.task), roomAt(p->y), 1, holds && !a.life.goneMs);
            g_.busy = false;
        }
        if (hidden > 0 && v[kCounts] >= .5f) {
            const AtLevel level(g_, f_.panelLevel(l.session));
            say(Font::Mono, size, 0, last + size * .3f, ink(.80f, .73f, .62f, l.there), moreText(hidden), 200, 1, holds);
        }
    }

    // ----------------------------------------------------------------- messages

    // A steel ball ploughs from one lane to the other, left of the seals where no words
    // are, and its own words lie in the furrow.
    void messages()
    {
        // Which way a message takes and where its words lie follow from the messages that
        // share its time, never from what is seen right now: nothing jumps when one ends.
        constexpr std::int64_t      kReach = 60'000;   // longer than many wait for each other
        std::vector<const Message*> all;
        for (const Message& m : f_.scene.messages)
            if (m.seenMs != 0 && m.seenMs <= f_.now && f_.now - m.seenMs < kReach && laneAt(m.from) && laneAt(m.to))
                all.push_back(&m);
        if (all.empty())
            return;
        std::stable_sort(all.begin(), all.end(), [](const Message* a, const Message* b) { return a->seenMs < b->seenMs; });

        std::vector<Way> ways;
        for (std::size_t i = 0; i < all.size(); ++i) {
            std::vector<const Way*> others;
            for (std::size_t j = 0; j < i; ++j)
                if (all[i]->seenMs < ways[j].until + kCloseMs)
                    others.push_back(&ways[j]);
            int slot = 0;
            while (std::any_of(others.begin(), others.end(), [&](const Way* w) { return w->slot == slot; }))
                ++slot;
            ways.push_back(wayOf(*all[i], *laneAt(all[i]->from), *laneAt(all[i]->to), slot, others));
        }
        for (const Flying& q : flying(f_, kReach / 1000.f))
            for (std::size_t i = 0; i < all.size(); ++i)
                if (all[i] == q.m && f_.now < ways[i].until + kCloseMs)
                    plough(q, ways[i], std::min(laneAt(q.q.from)->there, laneAt(q.q.to)->there));
    }

    const Lane* laneAt(int session) const
    {
        for (const Lane& l : lanes_)
            if (l.session == session)
                return &l;
        return nullptr;
    }

    static constexpr std::int64_t kCloseMs = 750;    // the clay closes after the words
    static constexpr std::int64_t kStayMs  = 1600;   // words stay after the ball has landed
    static constexpr std::int64_t kReadMs  = 2700;   // words that had to wait

    // The furrow of one message, and its words in it.
    struct Way {
        std::int64_t       from = 0, until = 0;   // when its words are there
        int                slot = 0;
        std::vector<V3>    fine;
        std::vector<float> far{0};
        float              all = 0, s0 = 0, wide = 0;   // its length, where the words begin, their width
        float              size = 0, room = 0;           // of its letters, and the width they can have
        std::vector<Text>  lines;

        V3 at(float s, V3* dir = nullptr) const
        {
            s            = std::clamp(s, 0.f, all);
            const auto n = static_cast<std::size_t>(std::upper_bound(far.begin(), far.end(), s) - far.begin());
            const auto i = std::clamp<std::size_t>(n, 1, fine.size() - 1);
            if (dir)
                *dir = norm(fine[i] - fine[i - 1]);
            return mix(fine[i - 1], fine[i], (s - far[i - 1]) / std::max(far[i] - far[i - 1], 1e-3f));
        }
        V3 along(float s) const
        {
            V3 d, e;
            at(s - 16, &d), at(s + 16, &e);
            return norm(d + e);
        }
    };

    Way wayOf(const Message& message, const Lane& a, const Lane& b, int slot, const std::vector<const Way*>& others) const
    {
        Way           w{.slot = slot};
        const int     n = slot;
        const float   m = std::clamp(rest_.m, .72f, 1.2f), size = 27 * m;
        const float   za = a.middle(), zb = b.middle();
        const float   span = std::min(a.x0, b.x0) - (a.x0 - 60 * a.fw);
        const V3      p0{a.xs - a.r - 10, 0, za}, p3{b.xs - b.r - 14, 0, zb};
        // Out of the way first, then a long leg from left to right that carries the words.
        // Between neighbours the way out swings wide, so that the legs keep apart.
        const float away = (zb < za ? 1.f : -1.f) * std::max(0.f, 300 * m - std::fabs(zb - za)) * .8f;
        const V3    turn{std::min(a.x0, b.x0) - span * (.60f - .13f * static_cast<float>(n % 4)), 0, lerp(za, zb, .42f) + away * .35f};
        const Curve k1{p0, p0 + V3{-span * .22f, 0, away}, {turn.x - span * .10f, 0, lerp(za, zb, .02f) + away}, turn};
        const Curve k2{turn, turn + (turn - k1.c) * .50f, p3 + V3{-span * .46f, 0, (za - zb) * .16f}, p3};
        // Points at even distances, so that the furrow has no corners.
        for (int i = 0; i <= 240; ++i) {
            const float v = static_cast<float>(i) / 120;
            w.fine.push_back(v < 1 ? k1.at(v) : k2.at(v - 1));
            if (i > 0)
                w.far.push_back(w.far.back() + len(w.fine[w.fine.size() - 1] - w.fine[w.fine.size() - 2]));
        }
        w.all = w.far.back();

        // On the leg that runs from left to right, in as many lines as it takes to end
        // before the receiver.
        w.s0 = w.all * .3f;
        while (w.s0 < w.all * .75f && w.along(w.s0).x < .62f)
            w.s0 += w.all * .01f;
        // Smaller and in three lines before anything is cut.
        w.room = w.all - w.s0 - 56 * m;
        for (const int most : {2, 3}) {
            w.size  = (most == 2 ? 27.f : 21.f) * m;
            w.lines = wrap(g_.metrics(), Font::Body, w.size, message.words, w.room, most);
            w.wide  = 0;
            for (const Text& t : w.lines)
                w.wide = std::max(w.wide, g_.width(Font::Body, w.size, t));
            if (w.wide <= w.room)
                break;
        }
        w.wide = std::min(w.wide, w.room);

        // Further along where the words of another message lie. Where no place is free, the
        // furrow stays open and its words come when the others have been read.
        const float               need = size * 3.6f, stride = 36 * m, first = w.s0;
        std::vector<const Way*>   near;
        std::vector<std::vector<V3>> texts;
        for (const Way* o : others) {
            texts.emplace_back();
            for (float j = 0; j < o->wide + stride; j += stride)
                texts.back().push_back(o->at(o->s0 + std::min(j, o->wide)));
        }
        w.from = std::numeric_limits<std::int64_t>::max();
        for (float s = first; s <= std::max(w.all - 56 * m - w.wide, first) && w.from > message.seenMs; s += stride) {
            near.clear();
            for (std::size_t k = 0; k < others.size(); ++k) {
                bool meets = false;
                for (float i = 0; i < w.wide + stride && !meets; i += stride) {
                    const V3 p = w.at(s + std::min(i, w.wide));
                    meets      = std::any_of(texts[k].begin(), texts[k].end(), [&](V3 t) { return len(t - p) < need; });
                }
                if (meets)
                    near.push_back(others[k]);
            }
            std::int64_t from = message.seenMs, until = from + kFlyMs + kStayMs;
            for (bool moved = true; moved;) {
                moved = false;
                for (const Way* o : near)
                    if (from < o->until && until > o->from) {
                        from = o->until, moved = true;
                        until = std::max(message.seenMs + kFlyMs + kStayMs, from + kReadMs);
                    }
            }
            if (from < w.from)
                w.from = from, w.until = until, w.s0 = s;
        }
        return w;
    }

    void plough(const Flying& q, const Way& w, float there)
    {
        const AtLevel level(g_, flightLevel(f_, q.q));
        const float   m = std::clamp(rest_.m, .72f, 1.2f), all = w.all, s0 = w.s0;
        const int     n = w.slot;
        const auto    at    = [&w](float s, V3* dir = nullptr) { return w.at(s, dir); };
        const auto    along = [&w](float s) { return w.along(s); };

        const FlightTime& t    = q.time;
        const float       head = t.launch < 0 ? 0 : t.landed >= 0 ? all : std::pow(t.head, .55f) * all;
        // The clay closes from both sides.
        const float read = static_cast<float>(f_.now - w.until) / 1000;   // seconds since its words are gone
        const float open = (1 - smooth(-.05f, kCloseMs / 1000.f, read)) * there;
        const float wide = 40 * m * (.25f + .75f * open);
        if (head > 4 && open > .01f) {
            const float   done = std::min(head + 8, all), reach = wide * 1.62f;
            const AtLevel full(g_, 1);
            Mat           mat{.color = {.4f, .35f, .29f, 1}, .rough = .6f, .kind = 6, .shadow = false};
            mat.p[0] = wide, mat.p[1] = open, mat.p[2] = t.landed >= 0 ? all + 60 : head, mat.p[3] = done;
            s_.sheet(5, 72, mat, [&](float u, float v) {
                const V3 d = along(v * done), p = at(v * done);
                return p + V3{-d.z, 0, d.x} * ((2 * u - 1) * reach) + V3{0, -.8f - .1f * static_cast<float>(n % 4), 0};
            });
        }

        V3          dir;
        const V3    p    = at(head, &dir);
        const float gone = (t.landed < 0 ? 1 : 1 - smooth(0, .5f, t.landed)) * there;
        const float up   = t.launch < 0 ? (1 - over(t.charge)) * 160 * m : 0, px = g_.scale();
        if (gone > .02f) {
            s_.ball({p.x, -18 * m - up, p.z}, 25 * m * gone * ease(t.charge * 3),
                    {.color = {.8f, .78f, .74f, 1}, .rough = .12f, .metal = 1, .emit = .25f, .kind = 5}, true);
            g_.light(V3{p.x, -46 * m, p.z} * px, 120 * m * px, Col{1.1f, .95f, .72f} * gone);
            if (t.launch >= 0 && t.landed < 0) {
                Emitter e;
                e.at       = {p.x, -10, p.z};
                e.spreadX  = kX * (16 * m);
                e.spreadY  = kZ * (16 * m);
                e.velocity = (dir * -120.f + V3{0, -120, 0}) * m;
                e.outward  = 90 * m;
                e.gravity  = {0, 420 * m, 0};
                e.count    = 60;
                e.life     = .6f;
                e.size     = 2.4f;
                e.sizeEnd  = 1;
                e.color    = {.8f, .7f, .52f};
                e.colorEnd = {.2f, .17f, .12f};
                e.seed     = q.m->key;
                g_.emit(e);
            }
        }

        // The words are gone before the furrow closes.
        const float late  = w.from > q.m->seenMs ? smooth(0, .3f, static_cast<float>(f_.now - w.from) / 1000) : 1;
        const float size  = w.size, shown = (1 - smooth(-.5f, 0, read)) * late * there;
        if (t.launch < 0 || shown <= 0)
            return;
        const std::vector<Text>& lines = w.lines;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const float drop = size * (.34f + 1.12f * (static_cast<float>(i) - static_cast<float>(lines.size() - 1) / 2));
            const Col   color = ink(1.10f, 1.04f, .92f, shown);
            const auto  lay   = [&](float pen, float adv, Canvas::Pen& c) {
                const float s = s0 + pen + adv / 2;
                if (s > head - 32 * m)
                    return false;
                // The direction over a stretch, so that no letter kinks at a joint.
                const V3 d = along(s), dn{d.z, 0, -d.x}, o = (at(s - 16) + at(s + 16)) * .5f;
                c.ux = d;
                c.uy = dn;
                c.o  = o - d * (adv / 2) + dn * drop + V3{0, -7, 0};
                return true;
            };
            const float dots = g_.metrics().advance(Font::Body, U'\u2026') * size;
            const bool  cut  = g_.width(Font::Body, size, lines[i]) > w.room + .5f;
            float       last = 0;
            g_.pathText(Font::Body, size, color, lines[i], [&](float pen, float adv, Canvas::Pen& c) {
                if (cut && pen + adv > w.room - dots)
                    return false;
                last = pen + adv;
                return lay(pen, adv, c);
            });
            // No letter has room in the width of the dots, so that only they are drawn.
            if (Canvas::Pen c; cut && lay(last, dots, c))
                g_.text(Font::Body, size, c.o, c.ux, c.uy, color, lines[i], dots * 1.01f);
        }
        // Area by area along the way, because it bends.
        if (lines.empty())
            return;
        const float end = std::min(s0 + w.wide, head - 32 * m), tall = size * (.40f + .52f * static_cast<float>(lines.size() - 1));
        for (float s = s0; s < end; s += 90 * m) {
            const float step = std::min(90 * m, end - s);
            const V3    d    = along(s + step / 2);
            g_.claim(at(s + step / 2) + V3{0, -7, 0}, d, {d.z, 0, -d.x}, step * .42f, tall);
        }
    }

    // ----------------------------------------------------------------- the air
    void air()
    {
        const float m = rest_.m;
        Emitter     dust;
        dust.at       = V3{150, -260, 0} * m;
        dust.spreadX  = kX * (1300 * m);
        dust.spreadY  = kY * (230 * m);
        dust.depth    = 900 * m;
        dust.velocity = {14, 4, -8};
        dust.wander   = 40;
        dust.count    = 420;
        dust.life     = 11;
        dust.size     = 1.7f;
        dust.sizeEnd  = 1.2f;
        dust.color    = {.20f, .175f, .14f};
        dust.colorEnd = {.10f, .09f, .07f};
        dust.twinkle  = .4f;
        dust.seed     = 1;
        g_.emit(dust);
        for (int i = 0; i < 4; ++i) {
            const float q = static_cast<float>(i) * 1.9f, p = 30 + 3 * q;
            const float x = -250 + 330 * wave(f_.t, p, q * 2.4f) + 170 * (q - 3);
            const float z = 620 - 215 * q + 90 * wave(f_.t, p + 5, q);
            g_.glow(V3{x, -210, z} * m, 620 * m, {.013f, .0145f, .016f}, 1.6f, .42f);
        }
    }

    Frame&            f_;
    Canvas&           g_;
    Solids&           s_;
    Rest              rest_;
    std::vector<Beat> beats_;
    std::vector<Lane> lanes_;
    V3                low_;
    float             middle_ = 0, text_ = 0;   // x of the seals and of the words
};

void draw(Frame& f) { Drawing(f).all(); }

} // namespace

const Look kIntaglio{"intaglio", L"Intaglio", kSize, layout, draw, kBg_intaglio,
                     {.solid = kSolid_intaglio, .glass = kGlass_intaglio, .bake = kBake_intaglio}};

} // namespace cx::wet
