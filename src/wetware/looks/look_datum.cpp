#include "draw/kit.h"
#include "looks/looks.h"

#include <windows.h>

#include "kGlass_datum.h"
#include "kSolid_datum.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// Datum: one plate per session over a reference sheet. How far a plate stands off the
// sheet is how much it wants from the user. Gray metal, one light, two colors that only
// appear when they mean something: red waits for the user, amber is a full context or a
// file that somebody else has changed too.
namespace cx::wet {
namespace {

// What a session shows is on its plate, so the panels of the core need no room of their
// own. They get an entry in the layout and nothing else.
constexpr PanelSize kSize{420, 330, 310, 310, 15, 19.5f, 33, 9, 5, 5, 4, 10};

// ------------------------------------------------------------------- the space
// A look unit is the same part of the picture at every size, so perspective, light and
// shadows are too. Text gets larger in units when the picture gets smaller.

constexpr float kUnitsW = 2940, kUnitsH = 1654;   // that fit into any picture
constexpr float kSheetZ = 430;
// The camera turns around this depth, so that the picture keeps its edges.
constexpr float kPivot = 150, kDist = 2600 + kPivot;
constexpr float kNear = -110, kFar = 310;         // of the plates
constexpr float kLaneZ = 100;                     // of messages
constexpr float kThick = 16;                      // half of a plate

// What a thing at depth z has to be multiplied by to look as large as at the pivot.
float flat(float z) { return (2600 + z) / kDist; }

constexpr float kYaw = .065f, kNodMid = .020f, kNod = .040f;   // turns of the camera

float depthOf(State s)
{
    return s == State::NeedsYou ? kNear : s == State::Working ? 40.f : s == State::Awaiting ? 220.f : kFar;
}

// ------------------------------------------------------------------- places

// Place::v of a session.
enum Slot : std::size_t { kScaleOf, kRow, kLaneBelow, kLaneAbove, kCalm };

struct Grid {
    int columns = 1, rows = 1;
};

Grid gridFor(int n, float aspect)
{
    if (aspect < 1.2f) {
        // An upright monitor.
        const int c = std::max(1, static_cast<int>(std::lround(std::sqrt(static_cast<float>(n) * aspect * .55f))));
        return {c, (n + c - 1) / c};
    }
    for (const Grid g : {Grid{1, 1}, Grid{2, 1}, Grid{3, 1}, Grid{2, 2}, Grid{3, 2}, Grid{3, 3}, Grid{4, 3}, Grid{4, 4}})
        if (n <= g.columns * g.rows)
            return g;
    const int c = static_cast<int>(std::ceil(std::sqrt(static_cast<float>(n))));
    return {c, (n + c - 1) / c};
}

// The size of the words of a message, and the height of the strip that carries them.
float wordsSize(float ui, float scale) { return std::max(20.f, 15 * ui / scale); }
float stripHeight(float ui, float scale) { return wordsSize(ui, scale) * 1.55f; }

bool layout(LayoutTask& task, Layout& out)
{
    out.scale = std::min(task.W / kUnitsW, task.H / kUnitsH);
    if (task.previous) {
        out.scale = task.previous->scale;
        for (const int i : task.sessions)
            if (const Place* p = task.previous->session(task.scene.sessions[static_cast<std::size_t>(i)].key))
                out.sessions.push_back(*p);
            else
                return false;
    } else if (const int n = static_cast<int>(task.sessions.size()); n > 0) {
        const float W = task.W / out.scale, H = task.H / out.scale;
        const Grid  g    = gridFor(n, task.W / task.H);
        const float lane = stripHeight(task.ui, out.scale) + 26;
        // Desktop icons stand at the left edge, and the camera swings toward it.
        const float left = -W / 2 + .073f * W, right = W / 2 - 60;
        const float top = -H / 2 + task.streamH() / out.scale + 26;
        // With one row all sessions together lie along the lower edge.
        const float bottom = H / 2 - (g.rows == 1 ? 330.f : 4.f);

        const float px = (right - left) / static_cast<float>(g.columns);
        const float py = (bottom - top) / static_cast<float>(g.rows);
        // Low grids are pressed for room, so their plates differ less in height.
        const float calm = std::clamp(py / 500, .55f, 1.f);
        // The nearest plate looks largest and has to fit into its field as well.
        const float grown = 1 / flat(kPivot + (kNear - 34 - kPivot) * calm) + .012f;
        Place       p;
        p.w = std::min((px - 44) / grown, 1560.f);
        p.h = std::min((py - lane) / grown, p.w * .59f);
        // Words of a terminal have 15 units of the plate, and 14 pixels at least where
        // the plate is far and turned away.
        const float least = 14.6f * task.ui / (kSize.text * out.scale) * flat(kFar) * 1.02f;
        p.v[kScaleOf]     = std::max(std::min(p.w / 868, p.h / 474), least);
        p.hw              = p.w * grown / 2;
        p.hh              = p.h * grown / 2;
        p.v[kCalm]        = calm;
        for (int k = 0; k < n; ++k) {
            const int   r = k / g.columns;
            const float y = top + (static_cast<float>(r) + .5f) * py - lane / 2;
            const int which = task.sessions[static_cast<std::size_t>(k)];
            p.key         = task.scene.sessions[static_cast<std::size_t>(which)].key;
            p.x           = left + (static_cast<float>(k % g.columns) + .5f) * px;
            p.y           = y;
            p.v[kRow]       = static_cast<float>(r);
            p.v[kLaneBelow] = y + p.hh + lane / 2;
            p.v[kLaneAbove] = r > 0 ? y - py + p.hh + lane / 2 : p.v[kLaneBelow];
            out.sessions.push_back(p);
        }
    }

    for (const Wanted& w : task.wanted) {
        Place p = placeFor(w);
        if (const Place* s = out.session(task.scene.sessions[static_cast<std::size_t>(w.session)].key)) {
            p.x  = s->x;
            p.y  = s->y;
            p.hw = s->hw;
            p.hh = s->hh;
        }
        out.panels.push_back(p);
    }
    return true;
}

// ------------------------------------------------------------------- the hour

constexpr std::int64_t kMinute = 60'000, kHour = 60 * kMinute;

// Calls of the last hour by the minute of the clock. They move with the time and do not
// jump from bar to bar, so there are 61: the first grows and the last one leaves.
constexpr int kBars = 61;
struct Hour {
    std::array<float, kBars> v{};
    int                      calls = 0;
};

Hour hourOf(const Session& s, std::int64_t now)
{
    Hour               h;
    const std::int64_t minute = now / kMinute;
    for (const std::int64_t at : s.calls) {
        const std::int64_t age = now - at;
        if (age < 0 || age >= kHour)
            continue;
        ++h.calls;
        const auto k = static_cast<std::size_t>(std::clamp<std::int64_t>(minute - at / kMinute, 0, kBars - 1));
        h.v[k] += std::min(ease(static_cast<float>(age) / 350), sat(static_cast<float>(kHour - age) / 20'000));
    }
    return h;
}

// Where bar k lies, in minutes back from now, and how wide it is.
struct Span {
    float at = 0, wide = 1;
};
Span spanOf(int k, std::int64_t now)
{
    const float gone = static_cast<float>(now % kMinute) / kMinute;
    const float a = std::max(static_cast<float>(k) - 1 + gone, 0.f), b = std::min(static_cast<float>(k) + gone, 60.f);
    return {a, b - a};
}

// ------------------------------------------------------------------- a plate

// What the state of a session does to its plate, all of it eased from one to the other.
struct Mood {
    float z = 0, light = 1, open = 0, red = 0;
    Col   face;
};
Mood moodOf(State s)
{
    const bool idle = s == State::Idle, open = s == State::Awaiting;
    return {depthOf(s), idle ? .64f : open ? .74f : 1.f, open ? 1.f : 0.f, s == State::NeedsYou ? 1.f : 0.f,
            idle ? hex(0x3c3e40) : hex(0x45494c)};
}

struct Shared {
    std::vector<Beat>  beats;
    std::vector<Hour>  hours;
    std::vector<float> landed;   // by session, how strong a message still knocks
    float              most = 6;
};

struct Plate {
    const Place* place = nullptr;
    V3           centre;
    Axes         a;
    float        k = 1, w = 0, h = 0;   // look units in one of the plate, and its size in those
    float        body  = 0;             // depth of the metal: it stays below when only the rim rises
    float        here  = 1;             // 0 is still in the sheet
    float        words = 1;             // how much of the text is there
    float        knock = 0;
    Mood         m;

    // From the top left corner, z out of the face.
    V3 at(float x, float y, float z = 0) const
    {
        return a.at(centre, (x - w / 2) * k, (y - h / 2) * k, -(kThick + z * k));
    }
};

Plate plateOf(const Frame& f, const Shared& all, int i)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(i)];
    Plate          p;
    p.place = f.layout.session(s.key);
    if (!p.place)
        return p;
    p.k = p.place->v[kScaleOf];
    p.w = p.place->w / p.k;
    p.h = p.place->h / p.k;

    p.m = moodOf(s.state);
    if (s.state != s.before && s.stateMs != 0) {
        const float u = static_cast<float>(f.now - s.stateMs) / 1000;
        const float e = s.state == State::NeedsYou ? ease((u - .10f) / .75f) : ease(u / 1.4f);
        const Mood  b = moodOf(s.before);
        p.m = {lerp(b.z, p.m.z, e), lerp(b.light, p.m.light, e), lerp(b.open, p.m.open, e), lerp(b.red, p.m.red, e),
               mix(b.face, p.m.face, e)};
    }
    const float calm = p.place->v[kCalm];
    float       z    = kPivot + (p.m.z - kPivot) * calm;
    // One that waits rises again and again, slow and heavy.
    if (s.state == State::NeedsYou)
        z -= 24 * calm * p.m.red *
             hit(std::fmod(static_cast<float>(f.t) + static_cast<float>(i) * .37f, 2.5f), .18f, 2.6f);
    p.knock = std::max(callHit(all.beats, i, 1.1f), all.landed[static_cast<std::size_t>(i)]);
    z += 34 * calm * p.knock;
    const float lively = lerp(.15f, 1.f, sat((p.m.light - .5f) * 2));
    z += 10 * lively * wave(f.t, 9 + static_cast<float>(i % 7) * .7f, static_cast<float>(i) * 1.9f);

    // It comes up out of the sheet and goes back into it.
    if (s.life.bornMs)
        p.here = ease(static_cast<float>(f.now - s.life.bornMs) / 900);
    if (s.life.goneMs)
        p.here = std::min(p.here, 1 - ease(static_cast<float>(f.now - s.life.goneMs) / 900));
    p.words = std::min(presence(s.life, f.now), smooth(.55f, 1, p.here));
    if (s.life.goneMs)
        p.words = presence(s.life, f.now);
    constexpr float kSunk = kSheetZ + kThick + 4;
    z      = lerp(kSunk, z, p.here);
    p.body = lerp(z, kSunk, p.m.open);

    // So that it covers its own field from the front, at any height.
    p.centre = {p.place->x * flat(z), p.place->y * flat(z), z};
    p.a      = Axes{}
              .turned(kX, lively * .008f * wave(f.t, 11, static_cast<float>(i) * 2.1f) + .030f * p.knock)
              .turned(kY, lively * .010f * wave(f.t, 13, static_cast<float>(i) * 1.3f));
    return p;
}

// Light ink on dark metal. What is dimmed gets the lightest there is, so that it can be
// read with a fifth of its light.
struct Pens {
    Col white, soft, dim, amber;
};
Pens pensFor(const Plate& p, float level)
{
    const float deep = sat((1 - level) / .8f), l = p.m.light, r = p.m.red;
    const auto  pen  = [&](Col c, float up) {
        return fade(ink(lerp(c.r, up, deep), lerp(c.g, up, deep), lerp(c.b, up * .98f, deep)), p.words);
    };
    Pens q;
    // The weakest of them still has to stand 4.5 to 1 against the metal in full light.
    q.white = pen({l, l, .98f * l, 1}, 1);
    q.soft  = pen({lerp(.80f * l, .92f, r), lerp(.81f * l, .82f, r), lerp(.81f * l, .79f, r), 1}, .88f);
    q.dim   = pen({lerp(.71f * l, .88f, r), lerp(.72f * l, .73f, r), lerp(.73f * l, .70f, r), 1}, .78f);
    q.amber = fade(ink(1.0f, .68f, .13f), p.words);
    return q;
}

// Draws on one plate, in its own units.
class Hand {
public:
    Hand(Frame& frame, Solids& solids, const Plate& plate) : f(frame), s(solids), p(plate) {}

    float width(Font font, float size, const Text& t) const { return f.g.widthOf(font, size, t.str()); }

    float text(Font font, float size, float x, float y, Col c, const Text& t, float maxW = 1e6f)
    {
        if (t.empty() || maxW < size || c.a <= .003f)
            return 0;
        const float w = f.g.text(font, size * p.k, p.at(x, y, 1.5f), p.a.x, p.a.y, c, t, maxW * p.k) / p.k;
        grow(x, y - size * .74f, x + w, y + size * .22f);
        return w;
    }
    float textRight(Font font, float size, float right, float y, Col c, const Text& t, float maxW = 1e6f)
    {
        const float w = std::min(width(font, size, t), maxW);
        text(font, size, right - w, y, c, t, maxW);
        return w;
    }
    // Stands on the face, from the top left of the block.
    void block(float x, float y, float w, float h, float up, Mat m, float round = 1.2f, bool shadow = true)
    {
        up *= p.here;
        if (w <= 0 || h <= 0)
            return;
        m.shadow = shadow;
        s.box(p.at(x + w / 2, y + h / 2, up / 2 - 2), p.a, w / 2 * p.k, h / 2 * p.k, (up / 2 + 2) * p.k, round * p.k, m);
    }

    // The area of all text since the last call.
    void claim()
    {
        if (x1_ > x0_ && p.words > .02f)
            f.g.claim(p.at((x0_ + x1_) / 2, (y0_ + y1_) / 2, 1.5f), p.a.x, p.a.y, (x1_ - x0_) / 2 * p.k,
                      (y1_ - y0_) / 2 * p.k);
        x0_ = y0_ = 1e9f;
        x1_ = y1_ = -1e9f;
    }
    void grow(float x0, float y0, float x1, float y1)
    {
        x0_ = std::min(x0_, x0);
        y0_ = std::min(y0_, y0);
        x1_ = std::max(x1_, x1);
        y1_ = std::max(y1_, y1);
    }

    Frame&       f;
    Solids&      s;
    const Plate& p;

private:
    float x0_ = 1e9f, y0_ = 1e9f, x1_ = -1e9f, y1_ = -1e9f;
};

// How a plate is divided. It follows from its size alone.
struct Plan {
    enum Kind { Name, Low, Compact, Full } kind = Full;
    float pad = 26, name = 33, line = 19, nameY = 47, lineY = 76, rule = 89;
    float first = 112;    // baseline of the first row
    float last  = 0;      // and the lowest there may be
    int   rows  = 0;
};
constexpr float kPitch = 19.5f;

void countRows(Plan& q)
{
    q.rows = q.kind == Plan::Name || q.last < q.first ? 0 : static_cast<int>((q.last - q.first) / kPitch) + 1;
}

Plan planFor(float h)
{
    Plan q;
    float foot = 172;
    if (h < 385) {
        q      = {Plan::Compact, 18, 25, 16.5f, 31, 53, 63, 82, 0, 0};
        foot   = 97;
        if (h < 200) {
            q.kind = Plan::Low;
            foot   = 46;
        }
        if (h < 128)
            q.kind = Plan::Name;
    }
    q.last = h - foot;
    countRows(q);
    return q;
}

void bars(Hand& d, const Hour& hour, float most, float x0, float R, float base, float high, float up, float now)
{
    const Plate& p    = d.p;
    const float  cw   = (R - x0) / 60;
    const float  glow = lerp(p.m.light * .92f, .8f, p.m.red * .5f);
    for (int k = 0; k < kBars; ++k) {
        const float n = hour.v[static_cast<std::size_t>(k)];
        if (n < .01f)
            continue;
        const Span  q = spanOf(k, d.f.now);
        const float v = std::sqrt(n / most), in = sat(n);
        const float push = k == 0 || (k == 1 && q.at < .3f) ? now : 0;
        const float g    = lerp(.80f, .34f, static_cast<float>(k) / 60) * glow;
        const float w    = std::max(cw * .70f * q.wide, std::min(cw * .25f, 1.f));
        d.block(R - q.at * cw - cw * .15f * q.wide - w, base - (high * .07f + high * .93f * v) * in, w,
                (high * .07f + high * .93f * v) * in, (6 + up * v + up * .8f * push) * in,
                {.color = {g, g, g * .98f, 1}, .rough = .5f, .emit = .8f * push}, 1);
    }
    // The minutes without a call, and a longer mark every ten.
    d.block(x0, base - 1, R - x0, 1.4f, .8f,
            {.color = hex(0x303234), .rough = .6f, .kind = 3, .scale = cw * p.k * 2}, .4f, false);
    for (int m = 0; m <= 60; m += 10)
        d.block(R - static_cast<float>(m) * cw - .8f, base + 4, 1.6f, 6, 1.5f, {.color = hex(0x9a9da0)}, .5f, false);
}

void tasksRow(Hand& d, const TaskList& t, float x, float y, float room, const Pens& pen, float size)
{
    // One small block per task: done stands out, open is flush.
    const Text  done = doneText(t);
    const float tail = d.width(Font::DinLight, size, done) + 6;
    const int   n    = std::min(static_cast<int>(t.items.size()), 24);
    const float step = std::min(12.f, (room - tail) / static_cast<float>(n));
    const float here = presence(t.life, d.f.now);
    if (step >= 5)
        for (int q = 0; q < n; ++q) {
            const TodoState st = t.items[static_cast<std::size_t>(q)].state;
            const bool      isDone = st == TodoState::Done, active = st == TodoState::Active;
            const float     l = lerp(.6f, 1.f, sat((d.p.m.light - .5f) * 2));
            const Col       c = isDone ? hex(0xe6e6e2) : active ? hex(0x9c9fa2) : hex(0x36383a);
            d.block(x + static_cast<float>(q) * step, y - 9, step - 3, 9, (isDone ? 9.f : active ? 5.f : .6f) * here,
                    {.color = c * (isDone || active ? l : 1.f), .rough = .5f}, .8f, isDone || active);
        }
    d.text(Font::DinLight, size, step >= 5 ? x + static_cast<float>(n) * step + 6 : x, y, fade(pen.dim, here), done);
}

void plate(Frame& f, Solids& s, const Shared& all, int i)
{
    const Session& q = f.scene.sessions[static_cast<std::size_t>(i)];
    const Plate    p = plateOf(f, all, i);
    if (!p.place || p.here <= .001f)
        return;
    f.g.busy = q.state == State::Working;
    Hand        d(f, s, p);
    Plan        plan = planFor(p.h);
    const float R = p.w - plan.pad, L = plan.pad;
    const float red = p.m.red;
    const bool  full = plan.kind == Plan::Full, compact = plan.kind == Plan::Compact, low = plan.kind == Plan::Low;
    const float small = full ? 15.f : 14.5f;

    const AtLevel body(f.g, f.level(i));
    const Pens    head = pensFor(p, f.level(i)), pen = pensFor(p, f.panelLevel(i));

    // ---- the metal
    if (p.m.open < .995f) {
        const Col face{lerp(p.m.face.r, .29f, red), lerp(p.m.face.g, .012f, red), lerp(p.m.face.b, .010f, red), 1};
        const V3  c{p.place->x * flat(p.body), p.place->y * flat(p.body), p.body};
        s.box(c, p.a, p.w / 2 * p.k, p.h / 2 * p.k, kThick, 5, {.color = face, .rough = .55f, .kind = 1}, true);
    }
    if (p.m.open > .005f) {
        // Not a plate now: only its rim, cut open, and the sheet behind it.
        const Mat   rim{.color = hex(0x7b7e81), .rough = .5f, .kind = 1};
        const float up = 8 * p.m.open, wide = 5 * p.m.open;
        const int   nx = std::max(4, static_cast<int>(p.w / 62)), ny = std::max(3, static_cast<int>(p.h / 60));
        const float sx = p.w / static_cast<float>(nx), sy = p.h / static_cast<float>(ny);
        for (int side = 0; side < 2; ++side) {
            for (int k = 0; k < nx; ++k)
                d.block(static_cast<float>(k) * sx + 8, side ? p.h - wide : 0.f, sx - 16, wide, up, rim);
            for (int k = 0; k < ny; ++k)
                d.block(side ? p.w - wide : 0.f, static_cast<float>(k) * sy + 8, wide, sy - 16, up, rim);
        }
    }

    const Conflict* shared = nullptr;
    int             others = 0;
    const auto      across = [&](const Conflict& c) -> const Session& {
        return f.scene.sessions[static_cast<std::size_t>(c.a == i ? c.b : c.a)];
    };
    for (const Conflict& c : f.scene.conflicts) {
        if (!c.sameFile || (c.a != i && c.b != i) || across(c).life.goneMs)
            continue;
        if (shared)
            ++others;
        else
            shared = &c;
    }

    // The lowest plates have room for one line below the name. A question that needs more
    // gets two smaller ones, and the note about a shared file moves up beside the name.
    const bool asks = q.state == State::NeedsYou && !q.attention.empty();
    const bool squeezed =
        asks && plan.kind == Plan::Name && p.h < 108 &&
        d.width(Font::DinLight, plan.line, q.attention) > (R - L) * (shared ? .40f : 1.f) - (shared ? 27.f : 2.f);
    if (squeezed) {
        plan.name  = 19;
        plan.line  = 14.5f;
        plan.nameY = 22;
        plan.lineY = 39;
        plan.rule  = 46;
    }

    // ---- head: name, state, since when. Nothing beside the state while it works.
    const bool  rests = q.state == State::NeedsYou || q.state == State::Idle;
    const bool  told  = q.state == State::Awaiting && !q.awaits.empty() && p.w < 640;   // the line below says it
    const float big   = full ? 20.f : 17.f;
    const Text  since = rests && q.lastMs ? agoText(f.now - q.lastMs) : Text{};
    const float w0    = d.width(Font::Din, big, since), gap = w0 > 0 ? 9.f : 0.f;
    // The red plate says by itself that it waits, so there the words give way to the name.
    const float spare = R - L - w0 - gap - 22 - d.width(Font::DinLight, big, stateWord(q));
    const bool  tight = squeezed || (q.state == State::NeedsYou && d.width(Font::Din, plan.name, q.name) > spare);
    const Text  word  = told || tight ? Text{} : stateWord(q);
    const float w1    = d.width(Font::DinLight, big, word);

    float taken = 0;
    // What a session asks is the most important text there is. It takes as many lines as it
    // needs: the rows of the terminal give way first, then the figures below them.
    std::vector<Text> asked;
    float             noteY = plan.lineY;
    bool              bare  = false;
    const float       below = plan.line * (squeezed ? 1.12f : 1.25f);
    if (asks) {
        const float room = R - L;
        const bool  own  = shared && !squeezed && d.width(Font::DinLight, plan.line, q.attention) > room * .40f - 27;
        const auto  fit  = [&](float bottom) {
            return std::max(1, 1 + static_cast<int>((bottom - plan.rule) / below)) - (own ? 1 : 0);
        };
        const int need = static_cast<int>(
            wrap(f.g.metrics(), Font::DinLight, plan.line, q.attention, room - 2, 99).size());
        int       most = fit(p.h - (full ? 172.f : compact ? 94.f : low ? 48.f : 18.f));
        if (low && need > most) {
            bare = true;
            most = fit(p.h - 18);
        }
        asked = wrap(f.g.metrics(), Font::DinLight, plan.line, q.attention, room - 2, std::max(most, 2));
        const float down = below *static_cast<float>(static_cast<int>(asked.size()) - 1 + (own ? 1 : 0));
        noteY += down;
        plan.rule += down;
        plan.first += down;
        countRows(plan);
        if (bare)
            plan.rows = 0;
    }
    if (shared) {
        const Text who = joined(label(Label::AlsoChangedBy), " ", across(*shared).name);
        // On a narrow plate only who it was.
        const bool  slim = p.w < 600;
        const float size = full ? 17.f : 15.5f;
        // The count has its room first: names may be shortened, a number may not.
        const Text  rest = others > 0 ? moreText(others) : Text{};
        const float w3   = others > 0 ? d.width(Font::Din, size, rest) + 8 : 0.f;
        const float end  = squeezed ? R - w0 - gap : R;
        const float most = (R - L) * (squeezed ? .46f : slim ? .60f : .52f) - w3;
        if (squeezed)
            noteY = plan.nameY - 1;
        const float w2   = slim ? 0 : std::min(d.width(Font::Din, size, shared->name), most * .45f);
        const float w    = std::min(d.width(Font::DinLight, size, who), most - w2 - 7);
        if (!slim)
            d.text(Font::Din, size, end - w3 - w - w2 - 7, noteY, head.amber, shared->name, w2 + 1);
        d.text(Font::DinLight, size, end - w3 - w, noteY, head.amber, who, w + 1);
        if (others > 0)
            d.textRight(Font::Din, size, end, noteY, head.amber, rest);
        taken = noteY > plan.lineY ? 0 : w3 + w + w2 + 27;
    }
    d.text(Font::Din, plan.name, L, plan.nameY, head.white, q.name,
           R - L - w0 - gap - w1 - (squeezed && shared ? taken - 12 : 22));
    d.text(Font::DinLight, big, R - w0 - gap - w1, plan.nameY - 1, red > .5f ? head.white : head.soft, word);
    d.text(Font::Din, big, R - w0, plan.nameY - 1, head.white, since);
    const Text& line = q.state == State::NeedsYou   ? q.attention
                       : q.state == State::Awaiting ? q.awaits
                       : q.activity.empty()         ? q.prompt
                                                    : q.activity;
    const Col   lineInk = red > .5f ? head.white : head.soft;
    if (asked.empty())
        d.text(Font::DinLight, plan.line, L, plan.lineY, lineInk, line, R - L - taken);
    for (std::size_t k = 0; k < asked.size(); ++k)
        d.text(Font::DinLight, plan.line, L, plan.lineY + static_cast<float>(k) * below, lineInk, asked[k],
               R - L - (asked.size() == 1 ? taken : 0));
    d.claim();
    // On a low plate the last line of a question comes so close to the rail that no rule fits between.
    if (!asks || plan.rule < p.h - 14)
        d.block(L, plan.rule, R - L, 1.6f, 2,
                {.color = mix(hex(0x8b8e91), hex(0xc98078), red), .rough = .5f}, .5f, false);

    const AtLevel panels(f.g, f.panelLevel(i));
    const bool    fullContext = q.context > .8f;

    // ---- terminal on the left, subagents on the right
    std::vector<int> agents = agentsOf(f.scene, i);
    const bool       side   = !agents.empty() && p.w >= 500 && plan.rows > 0;
    const float      ax     = L + (R - L) * (p.w > 700 ? .635f : .61f);
    const float      tw     = side ? ax - L - 24 : R - L;
    if (plan.rows > 0 && !q.rows.empty() && p.words > .003f) {
        const int n = terminal(f, q.rows, p.at(L, plan.first, 1.5f), p.a.x, p.a.y, tw * p.k, kSize.text * p.k,
                               kPitch * p.k, plan.rows, {pen.white, pen.soft, pen.dim});
        if (n > 0) {
            d.grow(L, plan.first - 12, L + tw, plan.first + static_cast<float>(n - 1) * kPitch + 4);
            d.claim();
        }
    }
    int running = 0;
    for (const int a : agents)
        running += f.scene.agents[static_cast<std::size_t>(a)].running &&
                   !f.scene.agents[static_cast<std::size_t>(a)].life.goneMs;
    if (side) {
        // Those that run come first. A line that goes closes, the ones below move up.
        std::stable_partition(agents.begin(), agents.end(), [&](int a) {
            return f.scene.agents[static_cast<std::size_t>(a)].running ||
                   f.scene.agents[static_cast<std::size_t>(a)].life.goneMs;
        });
        float all_ = 0;
        for (const int a : agents)
            all_ += presence(f.scene.agents[static_cast<std::size_t>(a)].life, f.now);
        const float pitch = full ? 22.f : kPitch;
        const int   lines = std::max(1, static_cast<int>((plan.last - plan.first) / pitch) + 1);
        const float room  = static_cast<float>(all_ > static_cast<float>(lines) + .01f ? lines - 1 : lines);
        float       at    = 0;
        int         more  = 0;
        for (const int a : agents) {
            const Agent& g    = f.scene.agents[static_cast<std::size_t>(a)];
            const float  here = presence(g.life, f.now), seen = here * sat(room - at);
            if (seen < .5f && !g.life.goneMs)
                ++more;
            if (seen >= .5f || (here < 1 && seen > .01f)) {
                const float   level = agentLevel(f, a), y = plan.first + at * pitch;
                const AtLevel own(f.g, level);
                Pens          c   = pensFor(p, level);
                const float   now = g.lastCallMs ? hit(static_cast<float>(f.now - g.lastCallMs) / 1000, .06f, 2.5f) : 0;
                d.block(ax, y - 10, 9, 9, (g.running ? 11 + 13 * now : 1.f) * seen,
                        {.color = g.running ? hex(0xe6e6e2) : hex(0x3a3c3e), .rough = .45f});
                const float w = d.textRight(Font::DinLight, small, R, y, fade(c.dim, seen),
                                            g.lastCallMs ? agoText(f.now - g.lastCallMs) : Text{});
                d.text(Font::DinLight, small, ax + 18, y, fade(g.running ? c.soft : c.dim, seen),
                       g.task.empty() ? g.type : g.task, R - ax - 18 - w - 12);
            }
            at += here;
        }
        if (more > 0)
            d.text(Font::Din, small, ax + 18, plan.first + room * pitch, pen.soft, moreText(more));
        d.claim();
    }

    // ---- numbers
    int shells = 0;
    for (const int w : workOf(f.scene, i)) {
        const Work& k = f.scene.work[static_cast<std::size_t>(w)];
        shells += k.kind != WorkKind::Tool && !k.life.goneMs;
    }
    const TaskList* tasks = tasksOf(f.scene, i);
    const Hour&     hour  = all.hours[static_cast<std::size_t>(i)];
    const Text      calls = countText(hour.calls);
    const Text      share = q.context >= 0 ? percentText(q.context) : Text{};
    const Col       shareInk = fullContext ? pen.amber : pen.white;
    const float     now  = callHit(all.beats, i, .9f);
    const float     H    = p.h;

    // "6 agents run  2 in background", as far as there is room. Returns where it ends.
    const auto counts = [&](float x, float y, float to, float size) {
        const auto one = [&](int n, Label l) {
            if (n <= 0)
                return;
            const float a = d.width(Font::Din, size, countText(n)), b = d.width(Font::DinLight, small, label(l));
            if (x + a + 5 + b > to)
                return;
            d.text(Font::Din, size, x, y, pen.white, countText(n));
            d.text(Font::DinLight, small, x + a + 5, y, pen.dim, label(l));
            x += a + b + 21;
        };
        one(running, running == 1 ? Label::AgentRuns : Label::AgentsRun);
        one(shells, Label::InBackground);
        return x;
    };

    if (full) {
        const float x2 = L + std::max(148.f, d.width(Font::Din, 56, calls) + 26);
        d.text(Font::Din, 56, L - 2, H - 122, pen.white, calls);
        d.text(Font::DinLight, small, L, H - 100, pen.dim, label(Label::CallsLastHour));
        float end = x2;
        if (q.context >= 0) {
            end += d.text(Font::Din, 56, x2, H - 122, shareInk, share);
            d.text(Font::DinLight, small, x2 + 2, H - 100, pen.dim, joined(label(Label::Context), " ", contextText(q)));
        }
        const float x0 = std::max({L + 300, p.w * .39f, end + 34});
        counts(L, H - 67, x0 - 14, 22);
        d.claim();
        if (tasks)
            tasksRow(d, *tasks, L, H - 38, std::min(x0 - 24 - L, 270.f), pen, small);
        d.claim();
        const float base = H - 59;
        d.text(Font::DinLight, 13.5f, x0, base + 27, pen.dim, label(Label::HourAgo));
        d.claim();
        d.textRight(Font::DinLight, 13.5f, R, base + 27, pen.dim, label(Label::Now));
        d.claim();
        bars(d, hour, all.most, x0, R, base, 92, 40, now);
    } else if (compact) {
        const float x2 = L + 20 + std::max(d.width(Font::DinLight, small, label(Label::CallsLastHour)),
                                           d.width(Font::Din, 34, calls));
        d.text(Font::Din, 34, L - 1, H - 58, pen.white, calls);
        d.text(Font::DinLight, small, L, H - 41, pen.dim, label(Label::CallsLastHour));
        float end = x2;
        if (q.context >= 0) {
            const Text c = joined(label(Label::Context), " ", contextText(q));
            d.text(Font::Din, 34, x2 - 1, H - 58, shareInk, share);
            d.text(Font::DinLight, small, x2, H - 41, pen.dim, c);
            end += std::max(d.width(Font::DinLight, small, c), d.width(Font::Din, 34, share));
        }
        d.claim();
        const float x = counts(L, H - 20, R, 17);
        d.claim();
        if (tasks && R - x > 60)
            tasksRow(d, *tasks, x, H - 20, std::min(R - x, 200.f), pen, small);
        d.claim();
        bars(d, hour, all.most, end + 26, R, H - 44, 42, 26, now);
    } else if (low && !bare) {
        float x = L + d.text(Font::Din, 24, L, H - 21, pen.white, calls) + 5;
        // The name of the number gives way where the subagents need its room.
        const auto one = [&](int n, Label l) {
            return n ? d.width(Font::Din, 17, countText(n)) + d.width(Font::DinLight, small, label(l)) + 26 : 0.f;
        };
        const float more = one(running, Label::AgentsRun) + one(shells, Label::InBackground), most = p.w * .70f;
        const float name = d.width(Font::DinLight, small, label(Label::CallsLastHour)) + 16;
        const float tall = q.context >= 0 ? d.width(Font::Din, 24, share) + 16 : 0;
        x += x + name + tall + more < most
                 ? d.text(Font::DinLight, small, x, H - 21, pen.dim, label(Label::CallsLastHour)) + 16
                 : 9;
        if (q.context >= 0)
            x += d.text(Font::Din, 24, x, H - 21, shareInk, share) + 16;
        x = counts(x, H - 21, most + 21, 17);
        const float to = std::max(x, p.w * .60f);
        d.claim();
        bars(d, hour, all.most, to + 8, R, H - 20, 25, 18, now);
    }

    // ---- context: a rail along the lower edge
    if (q.context >= 0 && p.m.open < .995f) {
        const float shut = 1 - p.m.open, y = full ? H - 14 : H - 10, h = full ? 7.f : 5.f;
        const float l = lerp(.6f, 1.f, sat((p.m.light - .5f) * 2));
        d.block(L, y + 1, R - L, h - 2, .6f,
                {.color = mix(hex(0x2c2e30), hex(0x5a1410), red), .rough = .6f}, .5f, false);
        d.block(L, y, (R - L) * sat(q.context), h, 10 * shut,
                {.color = fullContext ? hex(0xf29a1c) : hex(0xd8d8d4) * l, .rough = .4f}, 1.5f);
    }
    f.g.busy = false;
}

// ------------------------------------------------------------------- messages

constexpr float kOpenFor = 4.4f;   // seconds from the landing until its strip is gone

struct Strip {
    Flying q;
    float  x = 0, y = 0, hw = 0, fromY = 0;
    bool   found = false;
    float  start = 0;   // seconds since it landed
};

// Every message gets a free piece of the lane below or above its receiver. It follows
// from those before it alone, so that a later one moves none that can be read already.
std::vector<Strip> strips(const Frame& f)
{
    const float        size = wordsSize(f.layout.ui, f.g.scale());
    std::vector<Flying> all  = flying(f, 3 * kOpenFor);
    std::stable_sort(all.begin(), all.end(), [](const Flying& a, const Flying& b) { return a.q.age > b.q.age; });
    std::vector<Strip> out;
    const float        edgeL = -f.W / 2 + .073f * f.W, edgeR = f.W / 2 - 70;
    for (const Flying& q : all) {
        const Place* a = f.layout.session(f.scene.sessions[static_cast<std::size_t>(q.m->from)].key);
        const Place* b = f.layout.session(f.scene.sessions[static_cast<std::size_t>(q.m->to)].key);
        if (!a || !b)
            continue;
        Strip s{q};
        s.start = static_cast<float>(q.q.age - kFlyMs) / 1000;
        s.hw    = std::min(f.g.widthOf(Font::Din, size, q.m->words.str()) / 2 + size * 1.2f, (edgeR - edgeL) / 2);
        const bool  up = a->v[kRow] < b->v[kRow];
        s.fromY        = a->v[kRow] > b->v[kRow] ? a->v[kLaneAbove] : a->v[kLaneBelow];
        const float ys[2]{up ? b->v[kLaneAbove] : b->v[kLaneBelow], up ? b->v[kLaneBelow] : b->v[kLaneAbove]};
        const auto  held = [&](float x, float y) {
            return std::any_of(out.begin(), out.end(), [&](const Strip& o) {
                return o.found && std::fabs(o.y - y) < 4 && std::fabs(o.start - s.start) < kOpenFor &&
                       std::fabs(o.x - x) < o.hw + s.hw + 13;
            });
        };
        const auto within = [&](float x) { return std::clamp(x, edgeL + s.hw, edgeR - s.hw); };
        for (const float y : ys) {
            std::vector<float> xs{within(b->x)};
            for (const Strip& o : out)
                if (o.found && std::fabs(o.y - y) < 4) {
                    xs.push_back(within(o.x - o.hw - s.hw - 14));
                    xs.push_back(within(o.x + o.hw + s.hw + 14));
                }
            std::stable_sort(xs.begin(), xs.end(),
                             [&](float p, float r) { return std::fabs(p - b->x) < std::fabs(r - b->x); });
            for (const float x : xs)
                if (!s.found && !held(x, y)) {
                    s.x     = x;
                    s.y     = y;
                    s.found = true;
                }
        }
        if (!s.found) {
            s.x = b->x;
            s.y = ys[0];
        }
        out.push_back(s);
    }
    return out;
}

// A block slides out from under one plate, runs through the gaps between the plates and
// unfolds beside the other into a strip with the words.
void messages(Frame& f, Solids& s)
{
    const std::vector<Strip> all = strips(f);
    const float size = wordsSize(f.layout.ui, f.g.scale()), hh = stripHeight(f.layout.ui, f.g.scale()) / 2;
    constexpr float kSlug = 15;   // half its width while it runs
    std::vector<Block> plates;
    int                lost = 0;
    const Strip*       last = nullptr;
    for (const Strip& q : all) {
        if (q.start > kOpenFor)
            continue;
        const AtLevel level(f.g, 1);   // it happens now, so nothing dims it
        const Place*  a = f.layout.session(f.scene.sessions[static_cast<std::size_t>(q.q.m->from)].key);
        const Place*  b = f.layout.session(f.scene.sessions[static_cast<std::size_t>(q.q.m->to)].key);
        const Mat     paper{.color = hex(0xe9e8e2), .rough = .4f};
        const float   deep = kSheetZ - 14;
        if (q.start < 0) {
            const float out = ease(q.q.time.charge);
            if (out <= 0)
                continue;
            if (plates.empty())
                for (const Place& p : f.layout.sessions)
                    plates.push_back({p.x, p.y, p.hw, p.hh});
            const float edge = -f.W / 2 + .073f * f.W + 20;
            const float x0   = std::max(a->x, edge);
            const Way   way  = wayAround(plates, {x0, q.fromY, 0}, {q.x, q.y, 0}, 3, 16);
            const float u    = q.q.time.head;
            const V3    on   = way.at(u);
            const float hide = q.fromY > a->y ? -1.f : 1.f;
            const float z    = lerp(deep, kLaneZ + 22, out);
            const V3    c{on.x * flat(z), (on.y + hide * 60 * (1 - out)) * flat(z), z};
            s.box(c, Axes{}, kSlug * out, std::min(hh, 13.f) * out, 5 * out, 4 * out, paper);
            // What it has just passed, for a moment.
            constexpr int kTail = 14;
            const float   tail  = std::min(u, 420 / std::max(way.length, 1.f));
            for (int k = 0; k < kTail && u > .002f && u < 1; ++k) {
                const float v0 = u - tail * static_cast<float>(k) / kTail;
                const float v1 = u - tail * static_cast<float>(k + 1) / kTail;
                const float l0 = 1 - static_cast<float>(k) / kTail, l1 = 1 - static_cast<float>(k + 1) / kTail;
                const V3    p0 = way.at(v0), p1 = way.at(v1);
                const float t = flat(z);
                f.g.line({p0.x * t, p0.y * t, z}, {p1.x * t, p1.y * t, z}, 2.2f * l0 + .4f, 2.2f * l1 + .4f,
                         Col{.8f, .8f, .77f} * .7f, l0 * l0, l1 * l1);
            }
            continue;
        }
        if (!q.found) {
            ++lost;
            last = &q;
        }
        const float open = q.found ? ease(q.start / .4f) * (1 - ease((q.start - 3.6f) / .4f)) : 0.f;
        const float sink = ease((q.start - (q.found ? 3.95f : .1f)) / .45f);
        if (sink >= 1)
            continue;
        const float hw = lerp(kSlug, q.hw, open) * (1 - .6f * sink);
        const float z  = lerp(lerp(kLaneZ + 22, kLaneZ, sat(q.start / .2f)), deep, sink);
        const float home = q.y > b->y ? -1.f : 1.f, t = flat(z);
        const V3    c{q.x * t, (q.y + home * 60 * sink) * t, z};
        s.box(c, Axes{}, hw, lerp(std::min(hh, 13.f), hh, open), 5, 4, paper, true);
        if (open > .5f)
            f.g.claim(c + V3{0, 0, -5.5f}, kX, kY, hw, hh);
        if (open > .6f)
            f.g.text(Font::Din, size, c + V3{-q.hw + size * 1.2f, size * .35f, -6.5f}, kX, kY,
                     ink(0, 0, 0, smooth(.8f, 1, open)), q.q.m->words, 2 * q.hw - 2.3f * size);
    }
    if (lost && last) {
        // No free piece of a lane: their number stands on the block.
        const float z = kLaneZ + 10;
        const V3    c{last->x * flat(z), last->y * flat(z), z};
        const float in = ease(last->start / .2f) * (1 - ease((last->start - 2) / .4f));
        if (in > .5f)
            f.g.text(Font::Din, size, c, kX, kY, ink(.9f, .9f, .88f, in), moreText(lost));
    }
}

// ------------------------------------------------------------------- all sessions

// Pressed out of the sheet itself, at the top right or along the whole lower edge.
void whole(Frame& f, Solids& s, const Shared& all)
{
    int  calls = 0, waiting = 0, sessions = 0;
    Hour sum;
    int  rows = 1;
    for (const Place& p : f.layout.sessions)
        rows = std::max(rows, static_cast<int>(std::lround(p.v[kRow])) + 1);
    for (std::size_t i = 0; i < f.scene.sessions.size(); ++i) {
        const Session& q = f.scene.sessions[i];
        for (std::size_t k = 0; k < kBars; ++k)
            sum.v[k] += all.hours[i].v[k];
        calls += all.hours[i].calls;
        sessions += !q.life.goneMs;
        waiting += !q.life.goneMs && q.state == State::NeedsYou;
    }
    const float most = std::max(6.f, *std::max_element(sum.v.begin(), sum.v.end()));
    const bool  wide = rows == 1;
    const float t = flat(kSheetZ), unit = f.g.scale(), ui = f.layout.ui;
    const float R    = (f.W / 2 - (wide ? 160.f : 132.f)) * t;
    const float base = (wide ? f.H / 2 - 122 : -f.H / 2 + std::min(208.f, LayoutTask::kStreamH * ui / unit - 24)) * t;
    const float cw   = wide ? (f.W - 760) / 60 * t : 5.6f;
    const float big  = wide ? 1.75f : 1.f;
    const float now  = [&] {
        float m = 0;
        for (std::size_t i = 0; i < f.scene.sessions.size(); ++i)
            m = std::max(m, callHit(all.beats, static_cast<int>(i), .9f));
        return m;
    }();
    // This belongs to no session, so it dims with the sheet.
    for (int k = 0; k < kBars; ++k) {
        const Span  q = spanOf(k, f.now);
        const float n = sum.v[static_cast<std::size_t>(k)], v = std::sqrt(n / most), in = sat(n);
        const float h = 3 + 112 * big * v * in, up = 3 + (76 * big * v + (k == 0 ? 14 * now : 0)) * in;
        const float g = lerp(.62f, .22f, static_cast<float>(k) / 60);
        const float w = std::max(cw * .34f * q.wide, .5f);
        s.box({R - (q.at + q.wide / 2) * cw, base - h / 2, kSheetZ - up / 2}, Axes{}, w, h / 2, up / 2, 1,
              {.color = {g, g, g, 1}, .rough = .5f, .shadow = n > .01f});
    }

    const float deep = sat((1 - f.quiet) / .8f);
    const Col   white = ink(.9f, .9f, .88f);
    const Col   dim   = ink(lerp(.60f, .8f, deep), lerp(.61f, .8f, deep), lerp(.62f, .8f, deep));
    const float z    = kSheetZ - 3;
    const float mid  = std::max(wide ? 23.f : 19.f, 13.5f * ui / unit), num = mid * 1.26f, top = wide ? 92.f : 74.f;
    const Font  N = Font::Din, B = Font::DinLight;
    const auto  width = [&](Font a, float size, const Text& x) { return f.g.widthOf(a, size, x.str()); };
    const Text& word = label(sessions == 1 ? Label::Session : Label::Sessions);
    const Text& asks = label(waiting == 1 ? Label::Waits : Label::Wait);
    const float ws = width(N, num, countText(sessions)) + 7 + width(B, mid, word);
    const float wr = waiting ? 18 + width(N, num, countText(waiting)) + 7 + width(B, mid, asks) : 0.f;
    const float w  = std::max({ws + wr, width(B, mid, label(Label::CallsAllSessions)),
                               width(N, top, countText(calls))});
    // Clear of the stream, which may reach to three quarters of the width.
    const float x = wide ? R - 60 * cw - w - 70 : std::max(R - 60 * cw - w - 26, (f.W / 4 + 26) * t);
    f.g.text(N, top, {x - 3, base - num - mid * .55f - mid, z}, kX, kY, white, countText(calls));
    f.g.text(B, mid, {x, base - num - mid * .55f + mid * .15f, z}, kX, kY, dim, label(Label::CallsAllSessions));
    f.g.text(N, num, {x, base, z}, kX, kY, white, countText(sessions));
    f.g.text(B, mid, {x + width(N, num, countText(sessions)) + 7, base, z}, kX, kY, dim, word);
    if (waiting) {
        const AtLevel lit(f.g, 1);
        // Red words are too dark for this sheet, so they are light ones on a red tag.
        const Col     red = ink(1, .95f, .93f);
        const float   xr  = x + ws + 18, wide_ = wr - 18;
        s.box({xr + wide_ / 2, base - num * .34f, kSheetZ + 1}, Axes{}, wide_ / 2 + 7, num * .52f, 3, 2,
              {.color = {.34f, .012f, .010f, 1}, .rough = .55f, .shadow = false});
        f.g.text(N, num, {xr, base, z}, kX, kY, red, countText(waiting));
        f.g.text(B, mid, {xr + width(N, num, countText(waiting)) + 7, base, z}, kX, kY, red, asks);
    }
    const float high = num + mid * 1.55f + top * .74f + mid * .25f;
    f.g.claim({x + w / 2, base + mid * .25f - high / 2, z}, kX, kY, w / 2 + 2, high / 2);
}

// ------------------------------------------------------------------- the picture

void draw(Frame& f)
{
    Solids& s = solids(f);
    // What a turn does to the edges grows with the square of their distance, so a very wide
    // or a tall picture turns less, or its edges would leave it.
    const float wide = std::min(1.f, 2940 / f.W), high = std::min(1.f, 1850 / f.H);
    camera(f, kDist, {0, 0, kPivot}, wide * wide * kYaw * wave(f.t, 31),
           high * high * (kNodMid + kNod * wave(f.t, 31, kPi / 2)));
    f.style.vignette   = .22f;
    f.style.bloom      = .03f;
    f.style.aberration = 0;

    Studio&     l    = s.studio;
    const float turn = .35f * wave(f.t, 37);
    l.sun      = {-.52f + .3f * turn, -.50f, -.80f};
    l.sunColor = {1.75f, 1.72f, 1.66f};
    l.sunSize  = 13;
    l.shadow   = .82f;
    l.sky      = {.17f, .175f, .185f};
    l.ground   = {.07f, .07f, .072f};
    l.box[0]   = {{-.5f, -.5f, -.7f}, .5f, {.5f, .5f, .5f}, .3f};
    l.centre   = {0, 0, 200};
    l.radius   = 1850 * std::max(1.f, std::hypot(f.W, f.H) / 3480);
    l.aoRadius = 80;

    // Where the light falls on the sheet, half the width of that, and how much more there is.
    l.p[0] = (-.22f + .16f * wave(f.t, 53)) * f.W;
    l.p[1] = (-.10f + .10f * wave(f.t, 71)) * f.H;
    l.p[2] = .42f * f.W;
    l.p[3] = .55f;

    // The sheet that all heights are measured from.
    s.box({0, 0, kSheetZ + 30}, Axes{}, f.W * .9f, f.H, 30, 2,
          {.color = hex(0x393b3d), .rough = .7f, .kind = 2, .shadow = false}, true);

    Shared all;
    all.beats = beats(f.scene, f.now);
    for (const Session& q : f.scene.sessions) {
        all.hours.push_back(hourOf(q, f.now));
        all.most = std::max(all.most, *std::max_element(all.hours.back().v.begin(), all.hours.back().v.end()));
    }
    all.landed.resize(f.scene.sessions.size());
    for (const Flying& q : flying(f))
        if (q.time.landed >= 0) {
            float& k = all.landed[static_cast<std::size_t>(q.m->to)];
            k        = std::max(k, .8f * hit(q.time.landed, .07f, 2.8f));
        }

    for (int i = 0; i < static_cast<int>(f.scene.sessions.size()); ++i)
        plate(f, s, all, i);
    whole(f, s, all);
    messages(f, s);
    stream(f, ink(.95f, .95f, .93f), ink(.86f, .87f, .87f), true);
}

} // namespace

const Look kDatum{"datum", L"Datum", kSize, layout, draw, {}, {.solid = kSolid_datum, .glass = kGlass_datum}};

} // namespace cx::wet
