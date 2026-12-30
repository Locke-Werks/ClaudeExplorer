// Each session is an open drawer in a card cabinet, and each card in it a minute.
#include "draw/kit.h"
#include "looks/looks.h"

#include <windows.h>

#include "kGlass_catalogue.h"
#include "kSolid_catalogue.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace cx::wet {
namespace {

// A look unit is a pixel of a picture of this size. Smaller pictures show the same
// cabinet, with letters that shrink less than it does.
constexpr float kWide = 2940, kTall = 1848;

constexpr float kPitch = .46f, kWall = 300;
// Half the width and the height of a drawer, in its own units.
constexpr float kHalf = 362, kHigh = 150;
// How far one stands out, by state.
constexpr float kOutWorks = 560, kOutWaits = 640, kOutAwaits = 410, kOutIdle = 370;
constexpr float kLean = .36f;

// The glow of the paper lies over thin letters, so all inks are darker than they look.
const Col kInk{.002f, .0015f, .001f, 1};
const Col kPaleInk{.009f, .006f, .004f, 1};
const Col kBlueInk{.001f, .005f, .045f, 1};
const Col kRedInk{.105f, .0003f, .0005f, 1};
const Col kAmberInk{.050f, .012f, .0003f, 1};
const Col kPaper{.66f, .585f, .455f, 1};
const Col kAmber{.95f, .47f, .05f, 1};

// Letters are not lit, so on a card in the shade they have to get darker with the card.
Col inShade(Col c, float dim) { return {c.r * dim, c.g * dim, c.b * dim, c.a}; }

// ------------------------------------------------------------------- places

// The camera at rest: what is apart there stays apart, with a margin for its swing.
struct Rest {
    float dist = 3600;

    // x and y in the picture, and in z the size of a unit there.
    V3 on(V3 p) const
    {
        const float cp = std::cos(kPitch), sp = std::sin(kPitch);
        const float k = dist / std::max(dist + p.y * sp + p.z * cp, 60.f);
        return {p.x * k, (p.y * cp - p.z * sp) * k, k};
    }
    // The point at depth z that is seen at (sx, sy).
    V3 at(float sx, float sy, float z) const
    {
        const float cp = std::cos(kPitch), sp = std::sin(kPitch);
        const float y = (z * sp + sy + sy * z * cp / dist) / (cp - sy * sp / dist);
        return {sx / on({0, y, z}).z, y, z};
    }
};
Rest restOf(float W) { return {std::max(3600.f, W * 1.225f)}; }

// Sizes of letters: they follow the drawer, down to what can be read on the monitor.
struct Letters {
    float f, mono, line, name, nameLine, small, smallLine, tab, tabStep, ask, askLine, pad;
};
Letters lettersOf(float px, float pixel)
{
    Letters     l{};
    const float f = px <= 1 ? px : 1 + (px - 1) * .55f;
    l.f           = f;
    l.mono        = std::max(15 * f, 14.2f * pixel);
    l.line        = l.mono * 1.33f;
    l.name        = std::max(25.5f * f, 17 * pixel);
    l.nameLine    = l.name * 1.07f;
    l.small       = std::max(17 * f, 13.5f * pixel);
    l.smallLine   = l.small * 1.22f;
    l.tab         = std::max(14 * f, 13 * pixel);
    l.tabStep     = l.tab * 1.9f;
    l.ask         = std::max(19 * f, 14 * pixel);
    l.askLine     = l.ask * 1.2f;
    l.pad         = std::max(13 * f, 7 * pixel);
    return l;
}

// The cabinet: columns and rows of equal drawers. y is the lower edge of a front.
struct Grid {
    float u = 1, step = 0, x0 = 0, y0 = 0, row = 0, pull = 1, columns = 0, rows = 0;

    float out(float open) const { return kWall - open * pull * u; }
    float x(float column) const { return x0 + step * column; }
    float y(float r) const { return y0 + row * r; }
};
std::array<float, 8> packed(const Grid& g) { return {g.u, g.step, g.x0, g.y0, g.row, g.pull, g.columns, g.rows}; }
Grid                 unpacked(const float* v) { return {v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]}; }

// The room in the picture, in look units.
struct Sheet {
    float W = 0, H = 0, top = 0;   // `top` is where the stream ends
    float pixel = 1;               // a pixel at 100 percent
    float gap() const { return std::max(36.f, 22 * pixel); }   // between rows, for messages
    float free() const { return top + 38; }                    // the swing of the camera tilts the rows
};

// The largest drawers for so many columns and rows with room for `lines` of a terminal in
// each, whatever the states of the sessions are. Nothing when there are none.
std::optional<Grid> fitted(const Sheet& s, int columns, int rows, int lines)
{
    const Rest  rest = restOf(s.W);
    const float left = -s.W / 2 + .082f * s.W, right = s.W / 2 - .026f * s.W;
    const auto  n = static_cast<float>(columns), m = static_cast<float>(rows);
    for (float u = 1.40f; u > .08f; u *= .98f) {
        Grid g;
        g.u       = u;
        g.columns = n;
        g.rows    = m;
        g.pull    = std::min(1.f, .98f / u);
        // One that is further out looks wider than its neighbour, the more the further from
        // the middle, and the camera swings.
        const float deep = (kOutWaits - kOutIdle) * g.pull * u;
        g.step           = (2 * kHalf * u + 10 + deep * .11f) / (1 - deep / rest.dist * std::max(n / 2 - 1, 0.f));

        const float zNear = g.out(kOutWaits), zFar = g.out(kOutIdle);
        const float yLast = rest.at(0, s.H / 2 - 56, zNear).y;

        const float   px  = u * rest.on({0, 0, g.out(kOutWorks)}).z;
        const Letters t   = lettersOf(px * .97f, s.pixel);
        const float   own = t.tabStep + 8 + static_cast<float>(lines) * t.line + (lines ? t.pad * 1.6f : 0);
        const float   ask = 2 * t.askLine + t.pad;
        const float   yTop = rest.at(0, s.free() + own, zFar).y + kHigh * u;
        g.row              = (yLast - yTop) / std::max(m - 1, 1.f);
        g.y0               = yTop;
        if (g.row < kHigh * u * 1.2f)
            continue;
        // Never so far apart that the drawers are lost on the wall.
        if (const float most = 505 * u; g.row > most) {
            const float spare = (g.row - most) * (m - 1);
            g.row             = most;
            g.y0 += spare * .62f;
        }
        // The upper rows are nearer to the camera.
        const float kTop = rest.on({0, g.y0, zNear}).z;
        if (((n - 1) * g.step + 2 * kHalf * u) * kTop > right - left)
            continue;
        g.x0 = (left + right) / 2 / kTop - (n - 1) / 2 * g.step;
        bool fits = 132 * u * rest.on({0, g.y0, zFar}).z > t.nameLine + t.smallLine + 6;
        fits      = fits && rest.on({0, g.y0 - kHigh * u, zNear}).y - s.free() > own + ask;
        for (int r = 1; r < rows && fits; ++r) {
            const auto  q     = static_cast<float>(r);
            const float above = rest.on({0, g.y(q - 1), zNear}).y + s.gap();
            fits = rest.on({0, g.y(q) - kHigh * u, zFar}).y - above > own &&
                   rest.on({0, g.y(q) - kHigh * u, zNear}).y - above > own + ask;
        }
        if (fits)
            return g;
    }
    return {};
}

Grid gridFor(const Sheet& s, int sessions)
{
    // Up to four share one cabinet, so that nothing moves when the second one opens.
    const int   n    = std::max(sessions, 4);
    Grid        best;
    float       most = 0;
    for (int columns = 1; columns <= n; ++columns) {
        const int rows = (n + columns - 1) / columns;
        static constexpr std::array<float, 5> kWorth{.35f, .70f, .92f, 1, 1.04f};
        for (int lines = 0; lines < 5; ++lines) {
            const auto g = fitted(s, columns, rows, lines);
            if (!g)
                continue;
            // Large drawers with something to read, over the width of the picture.
            const float worth = g->u * kWorth[static_cast<std::size_t>(lines)] * std::sqrt(g->step * g->columns / s.W);
            if (worth > most) {
                most = worth;
                best = *g;
            }
        }
    }
    if (most == 0) {
        // More than can be read: still one drawer for each.
        const float c = std::ceil(std::sqrt(static_cast<float>(n) * 2)), r = std::ceil(static_cast<float>(n) / c);
        best          = {.8f * s.W / c / (2.3f * kHalf), .8f * s.W / c, -.36f * s.W, s.top + 90, .62f * s.H / r, .5f, c, r};
    }
    return best;
}

constexpr PanelSize kSize{420, 330, 310, 310, 14, 18, 33, 9, 4, 5, 4, 10};

Sheet sheetOf(float W, float H, float ui, float scale)
{
    return {W / scale, H / scale, (-H / 2 + LayoutTask::kStreamH * ui) / scale, std::max(ui, 1.f) / scale};
}

bool layout(LayoutTask& task, Layout& out)
{
    out.scale = std::min(task.W / kWide, task.H / kTall);
    if (task.previous) {
        out.scale = task.previous->scale;
        out.extra = task.previous->extra;
        for (const int i : task.sessions) {
            const Place* p = task.previous->session(task.scene.sessions[static_cast<std::size_t>(i)].key);
            if (!p)
                return false;
            out.sessions.push_back(*p);
        }
    } else {
        const Sheet sheet = sheetOf(task.W, task.H, task.ui, out.scale);
        const Grid  g     = gridFor(sheet, static_cast<int>(task.sessions.size()));
        const auto  v     = packed(g);
        out.extra.assign(v.begin(), v.end());

        // Each has a drawer of its own by its key and takes the next free one when that is
        // taken: then the others stay where they are when one comes, and mostly when one goes.
        const int         columns = static_cast<int>(g.columns), cells = columns * static_cast<int>(g.rows);
        std::vector<char> taken(static_cast<std::size_t>(cells));
        for (const int i : task.sessions) {
            const Session& s = task.scene.sessions[static_cast<std::size_t>(i)];
            int            c = static_cast<int>(hashOf(s.key * 3 + 1) % static_cast<std::uint32_t>(cells));
            while (taken[static_cast<std::size_t>(c)])
                c = (c + 1) % cells;
            taken[static_cast<std::size_t>(c)] = 1;
            Place p;
            p.key = s.key;
            p.x   = g.x(static_cast<float>(c % columns));
            p.y   = g.y(static_cast<float>(c / columns));
            p.hw  = kHalf * g.u;
            p.hh  = kHigh / 2 * g.u;
            p.v   = v;
            out.sessions.push_back(p);
        }
    }
    // Panels are cards in the drawer of their session.
    for (const Wanted& w : task.wanted) {
        Place        p = placeFor(w);
        const Place* s = out.session(task.scene.sessions[static_cast<std::size_t>(w.session)].key);
        if (s) {
            p.x  = s->x;
            p.y  = s->y;
            p.hw = s->hw;
            p.hh = s->hh;
        }
        out.panels.push_back(p);
    }
    return true;
}

// ------------------------------------------------------------------- drawers

struct Drawer {
    const Session* s     = nullptr;
    int            index = 0;
    float          column = 0, row = 0;
    V3             o;            // the middle of the lower edge of its front
    float          u     = 1;    // look units for one of the drawer
    float          px    = 1;    // the size of one of its units in the picture, at its front
    float          open  = 0;    // how far it stands out, in its own units
    float          still = 0;    // the same without what shakes it
    float          here  = 1;    // presence
    float          dim   = 1;    // the light on its paper
    float          red   = 0;    // how far the red card is out
    float          split = -76;  // where the cards end and the terminal begins
    float          room  = 0;    // free height above its front in the picture
    float          front = 0;    // where the upper edge of its front is there
    Block          words;        // all that is written on it, in the picture
    Letters        t{};

    V3    at(float x, float y, float z) const { return o + V3{x, y, z} * u; }
    float k() const { return u / px; }   // look units for one of the picture
    float half() const { return (kHalf - 38 - split) / 2; }
    float middle() const { return split + 14 + half(); }
};

Mat wood(float tone, float seed, float grain = 0)
{
    Mat m{.color = {tone, tone, tone, 1}, .rough = .4f, .kind = 1};
    m.p[0] = seed;
    m.p[1] = grain;
    return m;
}
Mat brass(float seed = 0)
{
    Mat m{.color = {.62f, .43f, .17f, 1}, .rough = .28f, .metal = 1, .kind = 3};
    m.p[0] = seed;
    return m;
}
// hx, hy are half the size of the card, so that its rim can be worn.
Mat paper(Col c, float hx, float hy, float seed, float scale, float kind = 2)
{
    Mat m{.color = c, .rough = .85f, .soft = .25f, .kind = kind, .scale = scale};
    m.p[0] = hx;
    m.p[1] = hy;
    m.p[2] = seed;
    return m;
}
Mat small(Mat m)
{
    m.shadow = false;
    return m;
}
// Of the cabinet and not of a drawer: it lies in the dark behind the stream.
Mat fixed(Mat m)
{
    m.p[3] = 1;
    return m;
}

// Ink cannot get darker than black, so paper with words on it loses less light than the
// drawer around it, and keeps some when all is dimmed.
float paperLight(const Frame& f, float dim)
{
    return std::max(std::pow(dim, .62f), .25f / std::max(f.g.level, .05f));
}

float outOf(State s)
{
    return s == State::Working ? kOutWorks : s == State::NeedsYou ? kOutWaits : s == State::Awaiting ? kOutAwaits : kOutIdle;
}
float lightOf(State s) { return s == State::Awaiting ? .36f : s == State::Idle ? .24f : 1.f; }

std::vector<Drawer> drawersOf(const Frame& f, const Rest& rest, const Sheet& sheet, const Grid& grid,
                              const std::vector<Beat>& all)
{
    std::vector<Drawer> out;
    const Scene&        s = f.scene;
    for (std::size_t i = 0; i < s.sessions.size(); ++i) {
        const Session& q = s.sessions[i];
        const Place*   p = f.layout.session(q.key);
        const float    here = presence(q.life, f.now);
        if (!p || here <= .001f)
            continue;
        Drawer d;
        d.s     = &q;
        d.index = static_cast<int>(i);
        d.here  = here;

        const float w = q.stateMs == 0 ? 1e6f : std::max(static_cast<float>(f.now - q.stateMs) / 1000, 0.f);
        const bool  waits = q.state == State::NeedsYou;
        const float turn  = waits ? over(w / .75f, 2.2f) : ease(w / .9f);
        d.still           = lerp(outOf(q.before), outOf(q.state), w > 5 ? 1 : turn) * here;
        d.dim             = lerp(lightOf(q.before), lightOf(q.state), w > 5 ? 1 : ease(w / .9f));
        d.red             = waits                         ? std::max(over((w - .25f) / .6f, 1.6f), 0.f)
                            : q.before == State::NeedsYou ? 1 - ease(w / .5f)
                                                          : 0;
        float out_ = d.still;
        for (const Beat& b : all) {
            if (b.session != d.index)
                continue;
            if (b.kind == EventKind::CallStarts)
                out_ += 7 * b.room * b.flash * ringing(b.age, 2.2f, 2.6f);
            if (b.kind == EventKind::MessageLands)
                out_ -= 22 * b.room * ringing(b.age, 1.3f, 2.4f);
        }
        if (q.state == State::Working)
            out_ += 4 * wave(f.t, 6.5f, h01(q.key) * 6) * here;
        d.open = std::max(out_, 0.f);

        const Grid g = unpacked(p->v.data());
        d.u          = g.u;
        d.o          = {p->x, p->y, g.out(d.open)};
        d.column     = (p->x - grid.x0) / std::max(grid.step, 1.f);
        d.row        = (p->y - grid.y0) / std::max(grid.row, 1.f);
        const V3 rim = rest.on({p->x, p->y - kHigh * d.u, g.out(d.still) + 18 * d.u});   // the inner edge
        d.px         = d.u * rim.z;
        d.front      = rim.y;
        d.t          = lettersOf(d.px, sheet.pixel);
        // Where drawers are small the words get more of the front.
        d.split = lerp(-150, -76, smooth(.45f, .85f, d.px / sheet.pixel));
        out.push_back(d);
    }

    // Free is what lies between the drawer above and this one. That one may stand further
    // out, and then it hangs lower in the picture.
    for (Drawer& d : out) {
        float top = sheet.free();
        for (const Drawer& o : out)
            if (o.row < d.row - .3f && std::fabs(o.column - d.column) < .9f)
                top = std::max(top, rest.on({o.o.x, o.o.y, unpacked(f.layout.session(o.s->key)->v.data()).out(o.still)}).y +
                                        sheet.gap());
        d.room = std::max(d.front - top, 0.f);
    }
    return out;
}

void drawBody(Frame& f, const Drawer& d)
{
    Solids&     s = f.g.solids;
    const float u = d.u, seed = h01(d.s->key), L = d.open, tone = lerp(1, d.dim, .8f);
    s.box(d.at(0, -kHigh / 2, 9), Axes{}, kHalf * u, kHigh / 2 * u, 9 * u, 5 * u, wood(.95f * tone, seed), true);
    // A bead around the front.
    for (const float y : {-kHigh + 5.f, -5.f})
        s.box(d.at(0, y, -2), Axes{}, (kHalf - 5) * u, 3.4f * u, 4 * u, 3 * u, small(wood(1.3f * tone, seed + .3f)));
    for (const float x : {-kHalf + 5.f, kHalf - 5.f})
        s.box(d.at(x, -kHigh / 2, -2), Axes{}, 3.4f * u, (kHigh / 2 - 5) * u, 4 * u, 3 * u,
              small(wood(1.3f * tone, seed + .4f, 1)));
    const float mid = L / 2 + 16;
    for (const float x : {-kHalf + 12.f, d.split, kHalf - 12.f})
        s.box(d.at(x, -64, mid), Axes{}, (x == d.split ? 4.f : 7.f) * u, 62 * u, (L / 2 + 20) * u, 3 * u,
              wood(tone, seed + x * .01f, 2));
    s.box(d.at(0, -10, mid), Axes{}, (kHalf - 10) * u, 4 * u, (L / 2 + 20) * u, 2 * u, wood(.5f * tone, seed + .7f, 2));

    // The pull: a cup of brass under the cards.
    const float left = (d.split - kHalf) / 2, wide = (d.split + kHalf) / 286;
    const V3    p    = d.at(left, -92, -6);
    const Mat   b    = brass(seed);
    s.box(p + kZ * (2 * u), Axes{}, 62 * wide * u, 25 * u, 2.5f * u, 2 * u, small(b));
    s.cylinder(p - kZ * (10 * u) - kY * (3 * u), Axes{}.turned(kZ, kPi / 2), 17 * u, 50 * wide * u, 16 * u, b, true);
    for (const float x : {-54.f, 54.f})
        s.ball(p + V3{x * wide * u, 16 * u, -1.5f * u}, 4 * u, small(b));

    // Context: a slider on a rail.
    const float x0 = -kHalf + 40, x1 = d.split - 40, y = -33;
    s.box(d.at((x0 + x1) / 2, y, -2), Axes{}, ((x1 - x0) / 2 + 8) * u, 6 * u, 3 * u, 3 * u,
          small({.color = {.016f, .013f, .011f, 1}, .rough = .5f}), true);
    if (d.s->context >= 0) {
        const float q    = sat(d.s->context), x = lerp(x0, x1, q);
        const bool  warn = d.s->context > .8f;
        Mat         fill = brass(seed);
        if (warn)
            fill = {.color = kAmber, .rough = .35f, .emit = .55f * lerp(.45f, 1, d.dim)};
        s.rod(d.at(x0 - 3, y, -6), d.at(x, y, -6), 3.6f * u, 3 * u, small(fill));
        s.box(d.at(x, y, -9), Axes{}, 6 * u, 13 * u, 6 * u, 4 * u, warn ? fill : b, true);
    }
}

void drawDeck(Frame& f, const Drawer& d, const std::vector<Beat>& all)
{
    const float        u   = d.u;
    const double       min = static_cast<double>(f.now) / 60'000.0;
    const std::int64_t top = f.now / 60'000;
    std::array<int, 62> n{};
    for (const std::int64_t at : d.s->calls) {
        const std::int64_t k = top - at / 60'000;
        if (at <= f.now && k >= 0 && k < 62)
            ++n[static_cast<std::size_t>(k)];
    }
    const float depth  = std::max(d.open - 74, 10.f);
    const float breath = d.s->state == State::Working ? 1.f : d.s->state == State::Idle ? .12f : .45f;
    const float free = d.split + kHalf - 30, half = .297f * free, fan = .406f * free;
    const float zoom = 2 * h01(d.s->key * 13) * kPi;
    for (int i = 0; i <= 60; ++i) {
        // It moves back with the clock: a new card comes up at the front, the oldest sinks.
        const float age  = static_cast<float>(min - static_cast<double>(top - i));
        const float come = ease(age * 6), go = 1 - ease((age - 60) * 4);
        const float a    = std::min(age, 60.6f) / 60;
        float       lift = 0, glow = 0, tip = 0;
        for (const Beat& b : all) {
            const bool call = b.kind == EventKind::CallStarts, lands = b.kind == EventKind::MessageLands;
            if ((!call && !lands) || b.session != d.index || b.age > 3)
                continue;
            // The card of this minute jumps up, and a wave runs back through the others.
            const float much = b.room * b.flash, r = (static_cast<float>(i) - b.age * 34) / 2.6f;
            const float w    = std::exp(-r * r) * std::exp(-b.age * .75f) * sat(b.age / .06f) * much;
            lift += w * 26;
            glow += w * .30f;
            if (i == 0) {
                const float j = hit(b.age, .06f, 1.5f) * (1 - in3(b.age / 3)) * much;
                lift += j * 58;
                glow += j * .35f;
                tip += .20f * much * ringing(b.age, 1.6f, 1.6f);
            }
        }
        lift             = std::min(lift, 84.f);
        const float busy = 1 - std::exp(-static_cast<float>(n[static_cast<std::size_t>(i)]) / 6.5f);
        const float high = ((12 + 96 * busy) * come * go + lift) * d.here;
        const float hy   = (112 + high) / 2;
        const float x    = -kHalf + 28 + half + fan * a;
        const float z    = 36 + depth * a;
        const auto  id   = static_cast<std::uint64_t>(top - i) * 31 + d.s->key;
        const float sway = breath * .020f * wave(f.t, 4.6f, a * 9 + zoom) + (h01(id) - .5f) * .03f;
        const Axes  ax   = Axes{}.turned(kX, -.10f - sway - tip).turned(kZ, (h01(id * 7) - .5f) * .012f);
        const V3    foot = d.at(x + (h01(id * 3) - .5f) * 3, -16, z);
        const float tone = (.86f + .20f * h01(id * 5)) * lerp(1.f, .80f, a) * d.dim;
        Mat         m    = paper({kPaper.r * tone, kPaper.g * tone, kPaper.b * tone, 1}, half * u, hy * u, h01(id), u);
        m.emit           = std::min(glow, .8f);
        // Between two others a card throws no shadow that anyone could tell.
        m.shadow = i % 2 == 0 || lift > 2;
        f.g.solids.box(foot - ax.y * (hy * u), ax, half * u, hy * u, 1.5f * u, 1.2f * u, m);
    }
}

// The file that this session and another one both changed. `more` counts the other
// sessions it shares files with, each of them once.
Text sharedFile(const Frame& f, int session, int& more)
{
    Text             out;
    std::vector<int> others;
    for (const Conflict& c : f.scene.conflicts) {
        if (!c.sameFile || (c.a != session && c.b != session))
            continue;
        const int      i     = c.a == session ? c.b : c.a;
        const Session& other = f.scene.sessions[static_cast<std::size_t>(i)];
        if (other.life.goneMs || std::find(others.begin(), others.end(), i) != others.end())
            continue;
        if (others.empty())
            out = joined(c.name, " ", joined(label(Label::AlsoChangedBy), " ", other.name));
        others.push_back(i);
    }
    more = std::max(static_cast<int>(others.size()) - 1, 0);
    return out;
}

// The slip in the brass holder: name, state, share of the context.
void drawLabel(Frame& f, const Drawer& d)
{
    const Session& s = *d.s;
    Canvas&        g = f.g;
    const Letters& t = d.t;
    const float    u = d.u, x0 = d.split + 14, x1 = 350, y0 = -143, y1 = -8, seed = h01(s.key);
    const V3       mid = d.at((x0 + x1) / 2, (y0 + y1) / 2, -2);
    const float    hx = (x1 - x0) / 2, hy = (y1 - y0) / 2;
    const Mat      b    = small(brass(seed + .5f));
    const float    tone = 1.05f * paperLight(f, d.dim);
    g.solids.box(mid, Axes{}, (hx - 5) * u, (hy - 5) * u, 2 * u, 1 * u,
                 small(paper({kPaper.r * tone, kPaper.g * tone, kPaper.b * tone, 1}, hx * u, hy * u, seed, u)));
    for (const float q : {-1.f, 1.f}) {
        g.solids.box(mid + V3{0, q * (hy - 3) * u, -3 * u}, Axes{}, hx * u, 4 * u, 4 * u, 2.5f * u, b);
        g.solids.box(mid + V3{q * (hx - 3) * u, 0, -3 * u}, Axes{}, 4 * u, hy * u, 4 * u, 2.5f * u, b);
    }

    // The face is seen from above and so looks lower than it is: letters are made taller.
    constexpr float kUp = 1.10f;
    const float     k = d.k(), w = hx * 2 * d.px, h = hy * 2 * d.px / kUp - 14 * t.f;
    const float     pad = 16 * t.f, in = w - 2 * pad;
    const bool      waits = s.state == State::NeedsYou, awaits = s.state == State::Awaiting;
    const Metrics&  mt    = g.metrics();
    const Text      pc    = s.context >= 0 ? percentText(s.context) : Text();
    const float     share = pc.empty() ? 0 : g.width(Font::SlabBold, t.small, pc) + t.small * .7f;
    int             more  = 0;
    const Text      file  = sharedFile(f, d.index, more);

    // What does not fit is cut: first the second line of the state, then that of the name.
    const float extra = file.empty() ? 0 : t.smallLine;
    int         names = 2, states = 2;
    if (h < 2 * t.nameLine + 2 * t.smallLine + extra)
        states = 1;
    std::vector<Text> name = wrap(mt, Font::SlabBold, t.name, s.name, in, names);
    if (static_cast<float>(name.size()) * t.nameLine + t.smallLine + extra > h)
        name = wrap(mt, Font::SlabBold, t.name, s.name, in, names = 1);
    if (name.size() == 1 && h >= t.nameLine + 2 * t.smallLine + extra)
        states = 2;
    Text line = stateLine(s, f.now, !awaits);
    if ((states == 1 || !awaits) && g.width(Font::SlabBold, t.small, line) > in - share)
        line = stateLine(s, f.now, false);
    if (g.width(Font::SlabBold, t.small, line) > (in - share) * static_cast<float>(states))
        line = stateWord(s);
    const std::vector<Text> state = wrap(mt, Font::SlabBold, t.small, line, in - share, states);

    const Text  rest  = more > 0 ? moreText(more) : Text();
    const float after = rest.empty() ? 0 : g.width(Font::Slab, t.small, rest) + t.small * .6f, bar = t.small * .42f;
    const float above = t.nameLine * static_cast<float>(name.size()) + t.smallLine * static_cast<float>(state.size());
    const std::vector<Text> files =
        file.empty() ? std::vector<Text>{}
                     : wrap(mt, Font::Slab, t.small, file, in - bar * 2 - after, above + 2 * t.smallLine <= h ? 2 : 1);
    const float tall = above + t.smallLine * static_cast<float>(files.size());
    const V3    o = mid - kZ * (4.6f * u), ux = kX * k, uy = kY * (k * kUp);
    const auto  at = [&](float x, float y) { return o + ux * x + uy * y; };
    if (d.here > .6f)
        g.claim(o, kX, kY, w / 2 * k, hy * u);
    const float show = smooth(.5f, .95f, d.here);
    if (show <= 0)
        return;
    const auto ink_ = [&](Col c) { return fade(inShade(c, d.dim), show); };
    float      y    = -tall / 2;
    for (const Text& q : name) {
        y += t.nameLine;
        g.text(Font::SlabBold, t.name, at(-in / 2, y - t.nameLine * .24f), ux, uy, ink_(kInk), q, in);
    }
    for (std::size_t i = 0; i < state.size(); ++i) {
        y += t.smallLine;
        g.text(Font::SlabBold, t.small, at(-in / 2, y - t.smallLine * .24f), ux, uy,
               waits ? fade(kRedInk, show) : ink_(kPaleInk), state[i], in - share);
        if (i + 1 == state.size() && share > 0)
            g.text(Font::SlabBold, t.small, at(in / 2 - g.width(Font::SlabBold, t.small, pc), y - t.smallLine * .24f), ux,
                   uy, ink_(s.context > .8f ? kAmberInk : kPaleInk), pc);
    }
    for (std::size_t i = 0; i < files.size(); ++i) {
        y += t.smallLine;
        // Orange beside it, as on the other drawer that it is about.
        g.rect(at(-in / 2 + bar / 2, y - t.smallLine * .5f), ux, uy, bar / 2, t.smallLine * .5f, 0, 0,
               ink_({.62f, .17f, .012f, 1}), 1, show);
        g.text(Font::Slab, t.small, at(-in / 2 + bar * 2, y - t.smallLine * .24f), ux, uy, ink_(kInk), files[i],
               in - bar * 2 - after);
        if (i == 0 && after > 0)
            g.text(Font::Slab, t.small, at(in / 2 - after + t.small * .6f, y - t.smallLine * .24f), ux, uy, ink_(kInk), rest);
    }
}

// A subagent on its tab. `place` counts those before it, and is not whole while one of
// them goes.
struct Tab {
    int   agent = -1;   // -1 for the one that counts the rest
    float place = 0, here = 1;
};

std::vector<Tab> tabsOf(const Frame& f, int session, std::size_t most, int& left)
{
    std::vector<int> all;
    for (const int i : agentsOf(f.scene, session))
        if (presence(f.scene.agents[static_cast<std::size_t>(i)].life, f.now) > .002f)
            all.push_back(i);
    left = 0;
    if (all.size() > most) {
        // Those at work stay.
        std::vector<int> kept;
        for (const bool runs : {true, false})
            for (const int i : all)
                if (f.scene.agents[static_cast<std::size_t>(i)].running == runs && kept.size() + 1 < most)
                    kept.push_back(i);
        left = static_cast<int>(all.size() - kept.size());
        std::sort(kept.begin(), kept.end());
        all = kept;
    }
    std::vector<Tab> out;
    float            place = 0;
    for (const int i : all) {
        const float here = presence(f.scene.agents[static_cast<std::size_t>(i)].life, f.now);
        out.push_back({i, place, here});
        place += here;
    }
    if (left > 0)
        out.push_back({-1, place, 1});
    return out;
}

// Terminal, question and subagents: cards that lean to the viewer. Returns how far they
// stand above the front in the picture.
float drawCards(Frame& f, const Rest& rest, const Drawer& d)
{
    const Session& s = *d.s;
    Canvas&        g = f.g;
    const Letters& t = d.t;
    const float    u = d.u, k = d.k(), hx = d.half(), w = hx * 2 * d.px, in = w - 2 * t.pad, xm = d.middle();
    const Axes     a = Axes{}.turned(kX, -kLean);
    const V3       ux = a.x * k, uy = a.y * k;
    const float    show = smooth(.5f, .95f, d.here), rise = ease(d.here);

    const std::vector<Text> asks = d.red > 0 ? wrap(g.metrics(), Font::SlabBold, t.ask, s.attention, in, 2)
                                             : std::vector<Text>{};
    const float full = asks.empty() ? 0 : t.askLine * static_cast<float>(asks.size()) + t.pad * .9f;

    // How the free height is shared out.
    const float       pads = t.pad * 1.6f;
    const auto        perRow = static_cast<std::size_t>(std::clamp(static_cast<int>(w / (t.tab * 5.2f)), 1, 3));
    const float       spare  = d.room - full - pads - 2 * t.line - 6;
    const auto        tabRows = static_cast<std::size_t>(std::clamp(static_cast<int>(spare / t.tabStep), 1, 4));
    int               left    = 0;
    const auto        tabs    = tabsOf(f, d.index, perRow * tabRows, left);
    float             used    = 0;   // rows of tabs
    for (const Tab& q : tabs)
        used = std::max(used, std::min(std::floor(q.place / static_cast<float>(perRow) + 1e-3f) + q.here,
                                       static_cast<float>(tabRows)));
    const float tabsHigh = used > 0 ? used * t.tabStep + 5 : 0;

    const bool        works = s.state == State::Working, large = t.f > 1.1f;
    const int         most  = (works ? 6 : 5) + (large ? 2 : 0);
    const std::int64_t last = s.rows.empty() ? 0 : s.rows.back().atMs;
    const float       fresh = last == 0 ? 1 : out3(static_cast<float>(f.now - last) / 180);
    const float       have  = s.rows.empty() ? 0 : static_cast<float>(s.rows.size()) - 1 + fresh;
    const float       free  = d.room - full * std::min(d.red, 1.f) - tabsHigh - pads;
    const float       lines = std::min({have, static_cast<float>(most), free / t.line});
    const bool        shows = lines >= .98f || (have > 0 && have < 1 && free > t.line);
    const float       high  = shows ? (lines * t.line + pads) * rise : 0;

    const auto card = [&](float above, float z, float half, float x, Mat m, float thick) {
        // Its foot is hidden in the drawer. It is as long as it takes to be seen `above` over
        // the front, however far back it stands.
        const V3    foot = d.at(x, -kHigh + 78 * std::cos(kLean) + 6, z);
        const float cp = std::cos(kPitch), sp = std::sin(kPitch), at = d.front - above;
        const float y0 = foot.y * cp - foot.z * sp, y1 = a.y.z * sp - a.y.y * cp;
        const float z0 = rest.dist + foot.y * sp + foot.z * cp, z1 = -(a.y.y * sp + a.y.z * cp);
        const float hy = std::max((at * z0 - y0 * rest.dist) / (y1 * rest.dist - at * z1) / 2 / u, 4.f);
        const V3    mid  = foot - a.y * (hy * u);
        m.p[0]           = half * u;
        m.p[1]           = hy * u;
        g.solids.box(mid, a, half * u, hy * u, thick * u, 2 * u, m, true);
        return mid - a.y * (hy * u) - a.z * ((thick + 1.2f) * u);   // the middle of its upper edge
    };

    // Subagents: tabs that stand up behind everything else.
    static constexpr std::array<Col, 5> kTab{{{.006f, .036f, .085f, 1},
                                              {.010f, .044f, .012f, 1},
                                              {.050f, .016f, .085f, 1},
                                              {.001f, .038f, .036f, 1},
                                              {.038f, .032f, .024f, 1}}};
    const float behind = high + full * d.red * rise;
    const float each   = w / static_cast<float>(perRow);
    for (auto q = tabs.rbegin(); q != tabs.rend(); ++q) {
        const Agent*  one  = q->agent < 0 ? nullptr : &f.scene.agents[static_cast<std::size_t>(q->agent)];
        const bool    runs = one && one->running;
        const AtLevel level(g, one ? agentLevel(f, q->agent) : f.panelLevel(d.index));
        const auto    whole = static_cast<int>(q->place + 1e-3f);
        const float   on    = ease(q->place - static_cast<float>(whole));
        const auto    seat  = [&](int i) {
            return std::pair{static_cast<float>(i % static_cast<int>(perRow)), static_cast<float>(i / static_cast<int>(perRow))};
        };
        const auto [c0, r0] = seat(whole);
        const auto [c1, r1] = seat(whole + 1);
        const float column = lerp(c0, c1, on), row = std::min(lerp(r0, r1, on), static_cast<float>(tabRows) - 1);
        // One that is done has sunk and lost its color.
        const std::uint64_t key  = one ? one->key : s.key;
        const float         sway = runs ? 1.6f * t.f * wave(f.t, 2.8f + h01(key), h01(key) * 6) : 0;
        const float tall = behind + (t.tabStep * (row + 1) * q->here + sway - (runs ? 0 : 5 * t.f)) * rise;
        const Col   hue  = runs ? kTab[static_cast<std::size_t>(h01(keyOf(one->type.str()) * 11 + 3) * 4.99f)]
                                : Col{.020f, .019f, .018f, 1};
        const float light = one ? d.dim : 1.f, tone = std::max(light, .5f);
        const V3    edge  = card(tall, 104 + 14 * row, (each / 2 - 3 * t.f) * k / u, xm + (-w / 2 + each * (column + .5f)) * k / u,
                                 small(paper({hue.r * tone, hue.g * tone, hue.b * tone, 1}, 0, 0, h01(key), u, 5)), 1.6f);
        const float most_ = each - 14 * t.f;
        const Text  said  = one ? one->type : moreText(left);
        const float tw    = std::min(g.width(Font::Slab, t.tab, said), most_);
        const float lit   = (runs || !one ? 1.f : .85f) * smooth(.4f, 1, q->here) * show;
        g.text(Font::Slab, t.tab, edge - ux * (tw / 2) + uy * (t.tabStep * .66f), ux, uy, ink(1, .98f, .92f, lit), said,
               most_ + .5f);
    }

    // What it asks, on the one red card in the drawer.
    if (d.red > .01f && !asks.empty()) {
        // The place of the question keeps its light when panels of waiting sessions do not.
        const AtLevel level(g, f.level(d.index));
        Mat           m = paper({.125f, .0002f, .0005f, 1}, 0, 0, .3f, u, 5);
        m.emit = .05f + .05f * breathe(f.t, 2.4f, h01(s.key) * 6) + .8f * hit(sinceWait(f, d.index) - .3f, .1f, 1.4f);
        const V3 edge = card(high + full * d.red * rise, 82, hx, xm, m, 2.2f);
        for (std::size_t i = 0; i < asks.size(); ++i)
            g.text(Font::SlabBold, t.ask, edge - ux * (in / 2) + uy * (t.askLine * (static_cast<float>(i) + .82f) + t.pad * .2f),
                   ux, uy, ink(1, 1, .97f, show * sat(d.red)), asks[i], in);
    }

    const float all = behind + tabsHigh * rise;
    // The upper edge of the terminal, also where it has none.
    V3 edge = d.at(xm, -kHigh, 58);
    if (shows) {
        const float light = 1.02f * paperLight(f, d.dim);
        edge = card(high, 58, hx, xm, paper({kPaper.r * light, kPaper.g * light, kPaper.b * light, 1}, 0, 0, h01(s.key * 3), u), 2);
        // The newest row keeps its place at the lower edge, the card grows at the upper one.
        const int  n = std::max(static_cast<int>(lines + .02f), 1);
        const auto tone = [&](Col c) { return fade(inShade(c, d.dim), show); };
        const float y   = high - t.pad * .72f - t.line * .26f - (static_cast<float>(n - 1) - (1 - fresh)) * t.line;
        terminal(f, s.rows, edge - ux * (in / 2) + uy * y, ux, uy, in, t.mono, t.line, n,
                 {tone(kBlueInk), tone(kInk), tone(kPaleInk)});
    }
    // Down to the last row: below it the paper goes on into the drawer.
    if (const float ends = t.pad * (shows ? .45f : 0.f); d.here > .6f && all > ends + 1)
        g.claim(edge + uy * (high - (all + ends) / 2), a.x, a.y, w / 2 * k, (all - ends) / 2 * k);
    return all;
}

// ------------------------------------------------------------------- cabinet

void drawCabinet(Frame& f, const Rest& rest, const Sheet& sheet, const Grid& gr, const std::vector<Drawer>& all)
{
    Solids&     s    = f.g.solids;
    const float wide = 1.3f * f.W + 200, u = gr.u;
    Mat         m    = fixed(wood(.62f, .2f));
    m.kind           = 4;
    m.shadow         = false;
    s.box({0, 0, kWall + 34}, Axes{}, wide, 3000, 30, 2, m, true);
    Mat rail = fixed(wood(.95f, .6f)), stile = fixed(wood(.95f, .8f, 1));
    rail.kind = stile.kind = 4;

    const int columns = static_cast<int>(gr.columns + .5f), rows = static_cast<int>(gr.rows + .5f);
    const int beside = static_cast<int>(f.W * .75f / std::max(gr.step, 60.f)) + 1;
    const int from = columns / 2 - beside, to = columns / 2 + beside;
    for (int i = from; i <= to + 1; ++i)
        s.box({gr.x(static_cast<float>(i) - .5f), 0, kWall - 8}, Axes{}, 9 * u, 3000, 14, 6, stile, true);
    for (int r = -4; r <= rows + 3; ++r) {
        const float y = gr.y(static_cast<float>(r));
        if (std::fabs(rest.on({0, y, kWall}).y) > f.H * .62f)
            continue;
        s.box({0, y + 46 * u, kWall - 10}, Axes{}, wide, 13 * u, 18, 8, rail, true);
        s.box({0, y + 70 * u, kWall - 4}, Axes{}, wide, 5 * u, 9, 4, small(rail), true);
        // Shut drawers around the open ones. They have a pull and no label.
        for (int i = from; i <= to; ++i) {
            const V3 q{gr.x(static_cast<float>(i)), y - kHigh / 2 * u, kWall};
            if (std::any_of(all.begin(), all.end(), [&](const Drawer& d) {
                    return std::fabs(d.o.x - q.x) < .5f * gr.step && std::fabs(d.o.y - y) < .3f * gr.row;
                }))
                continue;
            const V3 seen = rest.on(q);
            if (std::fabs(seen.x) > f.W / 2 + kHalf * u * 1.2f)
                continue;
            Mat w  = fixed(wood(.80f, h01(static_cast<std::uint64_t>(r * 7 + i + 90))));
            w.kind = 4;
            s.box(q - kZ * 4, Axes{}, kHalf * u, kHigh / 2 * u, 12, 6, w, true);
            // None behind the stream of calls, and nothing that shines among the icons.
            const float reach = 90 * u;
            if ((seen.y < sheet.top + reach && seen.x < f.W * .27f + reach) || seen.x - reach < -f.W * .425f)
                continue;
            const Mat b = fixed(brass(.3f));
            s.box(q - kZ * 18, Axes{}, 62 * u, 25 * u, 2.5f * u, 2 * u, small(b));
            s.cylinder(q - kZ * 30 - kY * (3 * u), Axes{}.turned(kZ, kPi / 2), 17 * u, 50 * u, 16 * u, b, true);
        }
    }
    // The dark gap and the frame around each opening.
    for (const Drawer& d : all) {
        const float v = d.u, e = 12;
        const V3    q{d.o.x, d.o.y - kHigh / 2 * v, kWall};
        s.box(q + kZ * 2, Axes{}, (kHalf + 7) * v, (kHigh / 2 + 7) * v, 4, 1,
              small({.color = {.004f, .003f, .003f, 1}, .rough = 1}));
        for (const float side : {-1.f, 1.f}) {
            s.box(q + V3{0, side * (kHigh / 2 + 7 + e / 2) * v, -4}, Axes{}, (kHalf + 7 + e) * v, e / 2 * v, 9, 4,
                  small(fixed(wood(1.15f, .1f * side + .5f))));
            s.box(q + V3{side * (kHalf + 7 + e / 2) * v, 0, -4}, Axes{}, e / 2 * v, (kHigh / 2 + 7) * v, 9, 4,
                  small(fixed(wood(1.15f, .2f * side + .7f, 1))));
        }
    }
}

// ------------------------------------------------------------------- messages

const Drawer* drawerOf(const std::vector<Drawer>& all, int session)
{
    for (const Drawer& d : all)
        if (d.index == session)
            return &d;
    return nullptr;
}

// A card with a blue rim. It comes up out of the cards of the sender, folds to a slip that
// fits between the rows, and opens again over those of the receiver. Nothing is written
// on either of the places, nor on its way.
void drawMessage(Frame& f, const Rest& rest, const Sheet& sheet, const std::vector<Drawer>& all,
                 const std::vector<Block>& blocks, const Flying& fl, float before, bool newest)
{
    const Drawer *from = drawerOf(all, fl.q.from), *to = drawerOf(all, fl.q.to);
    if (!from || !to)
        return;
    const float gone = std::max(fl.time.landed > 4.8f ? in3((fl.time.landed - 4.8f) / 1.1f) : 0, before);
    if (gone >= 1)
        return;
    const float rise = fl.time.launch < 0 ? over(fl.time.charge) : 1, u = fl.time.head;

    // Its size over a deck, in the picture.
    struct Size {
        float w, h, letter, line;
    };
    const auto sizeAt = [&](const Drawer& d, std::vector<Text>& words) {
        Size q{};
        q.letter       = std::max(18.5f * d.t.f, 14.5f * sheet.pixel);
        q.line         = q.letter * 1.24f;
        q.w            = std::min(std::max(276 * d.t.f, 150 * sheet.pixel), (d.split + kHalf - 6) * d.px);
        const int most = std::clamp(static_cast<int>((d.room - 22 * d.t.f) / q.line), 1, 5);
        words          = wrap(f.g.metrics(), Font::SlabBold, q.letter, fl.m->words, q.w - 1.6f * q.letter, most);
        q.h            = q.line * static_cast<float>(words.size()) + 1.1f * q.letter;
        return q;
    };
    std::vector<Text> words;
    const Drawer&     near_ = u < .5f ? *from : *to;
    const Size        open  = sizeAt(near_, words);
    const float       slipH = sheet.gap() - 14, slipW = std::min(150 * near_.t.f, open.w);
    const float       fold  = smooth(0, .10f, u) * (1 - smooth(.90f, 1, u));
    const float       w = lerp(open.w, slipW, fold), h = lerp(open.h, slipH, fold);

    // Up over the cards of the drawers, in the picture.
    const auto over_ = [&](const Drawer& d, float high) {
        return V3{rest.on(d.at((d.split - kHalf) / 2, 0, 14)).x, d.front - high / 2 - 4 * d.t.f, 0};
    };
    const V3 a = over_(*from, open.h), b = over_(*to, open.h);
    V3       seen = u <= 0 ? a : b;
    if (u > 0 && u < 1) {
        std::vector<Block> wide = blocks;
        for (Block& q : wide) {
            q.hw += slipW / 2 + 22;   // it is nearer than what it passes, and the camera swings
            q.hh += slipH / 2;
        }
        seen = wayAround(wide, a, b, 2, 26 * near_.t.f).at(u);
    }
    // It sinks into the drawer at both ends.
    const float down = fl.time.launch < 0 ? 1 - rise : gone;
    seen.y += down * (open.h + 26 * near_.t.f);

    // In front of all drawers while it is on its way.
    float front = from->at(0, 0, 0).z;
    for (const Drawer& d : all)
        front = std::min(front, d.o.z);
    const float base = lerp(from->at(0, 0, 16).z, to->at(0, 0, 16).z, u);
    const float z    = lerp(base, front - 30, smooth(0, .06f, u) * (1 - smooth(.94f, 1, u)));
    const V3    at   = rest.at(seen.x, seen.y, z);
    const float k    = 1 / rest.on(at).z;

    const float tumble  = std::sin(u * kPi) * fold;
    const float knock   = fl.time.landed >= 0 ? ringing(fl.time.landed, 2.6f, 2.8f) : 0;
    const float flutter = tumble * wave(f.t, .9f, h01(fl.m->key) * 6);
    const Axes  x       = Axes{}.turned(kX, -kLean + .10f * flutter + .12f * knock).turned(kY, .10f * flutter);
    const float lit     = .18f + .22f * std::max(tumble, fl.time.launch < 0 ? fl.time.charge : 0.f);
    const float edge    = std::max(6 * near_.t.f, 3 * sheet.pixel) * lerp(1, .6f, fold);
    Mat rim  = paper({.10f, .20f, .30f, 1}, w / 2 * k, h / 2 * k, .8f, k, 5);
    Mat face = paper({.70f, .66f, .57f, 1}, w / 2 * k, h / 2 * k, .6f, k);
    rim.emit = face.emit = lit;
    const AtLevel level(f.g, 1);
    f.g.solids.box(at, x, w / 2 * k, h / 2 * k, 2 * k, 2 * k, rim, true);
    f.g.solids.box(at - x.z * (1.6f * k), x, (w / 2 - edge) * k, (h / 2 - edge) * k, 1.4f * k, 1 * k, small(face), true);

    // Its words need the whole card.
    const float show = 1 - smooth(.0f, .35f, fold);
    if (show <= 0)
        return;
    const V3 o = at - x.z * (4.4f * k);
    for (std::size_t i = 0; i < words.size(); ++i)
        f.g.text(Font::SlabBold, open.letter,
                 o + x.x * ((-open.w / 2 + open.letter * .8f) * k) +
                     x.y * ((-open.h / 2 + open.letter * .55f + open.line * (static_cast<float>(i) + .76f)) * k),
                 x.x * k, x.y * k, fade(kInk, show), words[i], open.w - 1.6f * open.letter);
    if (newest && fl.time.landed >= 0 && gone < .05f)
        f.g.claim(o, x.x, x.y, w / 2 * k, h / 2 * k);
}

void drawMessages(Frame& f, const Rest& rest, const Sheet& sheet, const std::vector<Drawer>& all)
{
    const std::vector<Flying> flies = flying(f, 5.9f);
    if (flies.empty())
        return;
    std::vector<Block> blocks{{-f.W / 8, sheet.top - 100, f.W * 3 / 8, 100}};
    for (const Drawer& d : all)
        blocks.push_back(d.words);
    for (std::size_t i = 0; i < flies.size(); ++i) {
        // One that lands on a card that lies there takes its place.
        float before = 0;
        bool  newest = true;
        for (std::size_t j = 0; j < flies.size(); ++j) {
            if (j == i)
                continue;
            const bool later = flies[j].q.age < flies[i].q.age || (flies[j].q.age == flies[i].q.age && j > i);
            const bool here  = flies[j].q.to == flies[i].q.to && later;
            // Once it has made way it stays away, or it would come back under the slip.
            const bool leaves = flies[j].q.from == flies[i].q.to && later;
            if (flies[i].time.landed >= 0 && here)
                before = std::max(before, ease((flies[j].time.launch - .9f) / .4f));
            if (flies[i].time.landed >= 0 && leaves)
                before = std::max(before, ease(static_cast<float>(flies[j].q.age) / 300));
            newest = newest && !(here && flies[j].time.launch > .8f) && !leaves;
        }
        drawMessage(f, rest, sheet, all, blocks, flies[i], before, newest);
    }
}

// ------------------------------------------------------------------- the picture

void lightRoom(Frame& f)
{
    Solids&     s = solids(f);
    const float wide = std::max(f.W / kWide, f.H / kTall);
    // A lamp that hangs in front of the cabinet, up and to the right, and swings a little.
    Studio& l   = s.studio;
    l.sun       = {.13f + .035f * wave(f.t, 7.5f), -.56f, -.78f + .03f * wave(f.t, 7.5f, 1.2f)};
    l.sun       = norm(l.sun);
    l.sunColor  = {2.75f, 2.30f, 1.72f};
    l.sunSize   = 3;
    l.sky       = {.085f, .105f, .135f};
    l.ground    = {.030f, .026f, .024f};
    l.centre    = {120, 0, 0};
    l.radius    = 1900 * wide;
    l.aoRadius  = 46;
    l.box[0]    = {norm({.40f, -.62f, -.70f}), .26f, {4.6f, 3.6f, 2.4f, 0}, .08f};
    l.box[1]    = {norm({-.75f, -.10f, -.65f}), .28f, {.30f, .42f, .60f, 0}, .25f};
    l.p[0]      = f.W / 2 + 30;    // where its light ends on the wall
    l.p[1]      = f.H / 2 + 226;
    l.p[2]      = LayoutTask::kStreamH * f.layout.ui;

    // The cone of the lamp, and dust in it.
    for (int i = 0; i < 3; ++i) {
        const V3    foot{lerp(-500, 1100, static_cast<float>(i) / 2) * wide, 700, 250};
        const V3    top = foot + l.sun * 2300.f;
        const float on  = .010f * (.75f + .25f * wave(f.t, 11, static_cast<float>(i) * 2.1f));
        for (const float side : {-1.f, 1.f})
            f.g.quad(foot, top - foot, {side * 620 * wide, 0, 0}, {on, on * .8f, on * .55f, 0}, 0, 1, 0, 0, 0);
    }
    Emitter e;
    e.at       = {200, 0, 40};
    e.spreadX  = {1400 * wide, 0, 0};
    e.spreadY  = {0, 760 * wide, 0};
    e.depth    = 330;
    e.velocity = {-7, 6, 0};
    e.wander   = 24;
    e.count    = 300;
    e.life     = 9;
    e.size     = 1.6f;
    e.sizeEnd  = 1.3f;
    e.color    = {.30f, .25f, .18f, 0};
    e.colorEnd = {.2f, .17f, .12f, 0};
    e.twinkle  = .6f;
    e.seed     = 5;
    f.g.emit(e);
}

void draw(Frame& f)
{
    const Rest  rest = restOf(f.W);
    const float turn = .060f * wave(f.t, 26), zp = 120;
    camera(f, rest.dist, {zp * std::sin(turn), 0, zp * (1 - std::cos(turn))}, turn, kPitch + .016f * wave(f.t, 26, 1.4f));
    f.style.vignette = .60f;
    f.style.bloom    = .035f;
    f.style.blur     = 0;
    lightRoom(f);

    const Sheet sheet = sheetOf(f.layout.W, f.layout.H, f.layout.ui, f.g.scale());
    // The cabinet glides with its drawers.
    std::array<float, 8> v{};
    if (f.layout.extra.size() >= 8)
        std::copy_n(f.layout.extra.begin(), 8, v.begin());
    if (!f.layout.sessions.empty())
        v = f.layout.sessions.front().v;
    const Grid grid = unpacked(v.data());

    const std::vector<Beat> all = beats(f.scene, f.now);
    std::vector<Drawer>     drawers = drawersOf(f, rest, sheet, grid, all);
    drawCabinet(f, rest, sheet, grid, drawers);

    for (Drawer& d : drawers) {
        f.g.busy = d.s->state == State::Working && !d.s->life.goneMs;
        float high = 0;
        {
            const AtLevel level(f.g, f.level(d.index));
            drawBody(f, d);
            drawDeck(f, d, all);
            drawLabel(f, d);
            if (d.red > .01f)
                f.g.light(d.at(150, -kHigh - 190, 40) * f.g.scale(), 300 * d.u * f.g.scale(),
                          Col{.75f, .016f, .012f, 0} * (d.red * d.here));
        }
        {
            const AtLevel level(f.g, f.panelLevel(d.index));
            high = drawCards(f, rest, d);
        }
        f.g.busy = false;

        const float x0 = rest.on(d.at(d.split + 4, 0, 0)).x, x1 = rest.on(d.at(kHalf - 6, 0, 0)).x;
        const float y0 = d.front - high, y1 = rest.on(d.at(0, 0, 0)).y;
        d.words        = {(x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2};
    }
    drawMessages(f, rest, sheet, drawers);

    stream(f, {.86f, .62f, .28f, 1}, {.70f, .66f, .58f, 1});
}

} // namespace

const Look kCatalogue{"catalogue", L"Catalogue", kSize, layout, draw, {}, {.solid = kSolid_catalogue, .glass = kGlass_catalogue}};

} // namespace cx::wet
