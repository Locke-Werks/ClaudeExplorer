#include "draw/kit.h"
#include "looks/looks.h"

#include <windows.h>

#include "kGlass_counterpoise.h"
#include "kSolid_counterpoise.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

// Counterpoise: one mobile of painted sheet metal in a room with a tall window. Each session
// is a plate of its own shape, the hour is a row of 60 weights on the wire under it, and a
// ball that slides out on the small arm above it tilts that arm as the context fills.
//
// The tree is made from the number of sessions alone. Plates hang in rows, each row half a
// step beside the one above, so that every wire that goes further down has a gap between two
// plates to go through. See planFor() and Tree.
namespace cx::wet {
namespace {

enum Kind { Paint = 1, Wall, Wire, Paper };

constexpr std::int64_t kMinMs = 60'000;

// ------------------------------------------------------------------- places
// Look units, those of a picture of 2940 x 1848. The sizes of a plate are for size 1, and
// count from the point it hangs from.

constexpr float kFullW = 2940, kFullH = 1848;
constexpr float kDist  = 2700;
constexpr float kMid   = 210;   // the middle of the plate
constexpr float kHalf  = 136;   // half of its height
constexpr float kTextW = 372, kTextH = 226;
constexpr float kReach = 520;   // the end of the lowest disc on its thread
constexpr float kPitch = 528;   // from plate to plate, with the wire outline of one that waits
constexpr float kFall  = 606;   // from row to row
constexpr float kBand  = 186;   // for the arms above the first row
constexpr float kYoke  = 88;    // of an arm over a plate that carries others
constexpr float kLane  = 428;   // where a slip of paper begins, below the text

struct Slot {
    float x = 0, y = 0, z = 0;
    float pos = 0;   // in plates from the left, rows are half a one apart
    int   row = 0;
};

struct Plan {
    int               n = 0;
    float             W = 0, H = 0, top = 0;
    float             size = 1, pitch = kPitch;
    float             hook = 0, ball = 0, beam = 0;   // x of the hook and of the iron ball, y of the beam
    float             swing = .105f;
    std::vector<Slot> slots;

    V3 rest(int i) const
    {
        const Slot& s = slots[static_cast<std::size_t>(i)];
        return {s.x, s.y, s.z};
    }
    // The whole mobile turns about its hook.
    V3 turned(V3 p, float by) const
    {
        const float dx = p.x - hook;
        return {hook + dx * std::cos(by), p.y, p.z + dx * std::sin(by)};
    }
};

// How many plates each row has when there are `rows` of them, and how wide that is in plates.
struct Rows {
    std::vector<int> count;
    float            wide  = 0;
    bool             shift = false;   // every second row is as long as the first, and sticks out
};
Rows rowsOf(int n, int rows)
{
    // Either every second row is one shorter than the first, or it is as long and sticks out.
    int narrow = 1;
    while (narrow * rows - rows / 2 < n)
        ++narrow;
    const int full = (n + rows - 1) / rows;
    Rows      r;
    r.shift = rows > 1 && static_cast<float>(full) + .5f < static_cast<float>(narrow);
    r.wide  = r.shift ? static_cast<float>(full) + .5f : static_cast<float>(narrow);
    int left = n;
    for (int i = 0; i < rows; ++i) {
        const int most = r.shift ? full : narrow - i % 2;
        r.count.push_back(std::min(left, most));
        left -= r.count.back();
    }
    return r;
}

// `top` is what the stream leaves free.
Plan planFor(int n, float W, float H, float top)
{
    Plan p;
    p.n    = n;
    p.W    = W;
    p.H    = H;
    p.top  = top;
    p.beam = top + 34;
    p.ball = W / 2 - 134;
    p.hook = W * .274f;

    if (n == 0) {
        // Only the ball is left, and pulls its side down.
        p.hook = W * .13f;
        p.ball = W * .33f;
        return p;
    }

    // The left edge belongs to the icons of the desktop.
    const float x0 = -W / 2 + .096f * W, x1 = W / 2 - 100;
    const float first = top + kBand, last = H / 2 - 52;

    int  rows = 1;
    Rows best;
    p.size = 0;
    for (int r = n == 4 ? 2 : 1; r <= std::max(1, n / 2) && r <= 8; ++r) {
        const Rows  q    = rowsOf(n, r);
        const float high = static_cast<float>(r - 1) * kFall + kReach + 26;
        const float k    = std::min({(x1 - x0) / q.wide / kPitch, (last - first) / high, n == 1 ? 1.85f : n == 2 ? 1.72f : 1.55f});
        // Another row only for a clear gain: fewer long wires are calmer.
        if (k > p.size * 1.12f) {
            p.size = k;
            rows   = r;
            best   = q;
        }
    }
    const float k = p.size;
    p.pitch       = std::min((x1 - x0) / best.wide, 1.5f * kPitch * k);
    if (n <= 2)
        p.pitch = std::min((x1 - x0) / 2, 1340.f);
    p.swing = std::min(.105f, .105f * k + .004f);

    const float slack = std::max(last - first - kReach * k - static_cast<float>(rows - 1) * kFall * k, 0.f);
    const float fall  = rows > 1 ? kFall * k + std::min(slack * .5f / static_cast<float>(rows - 1), 90.f) : 0;
    const float start = first + (rows > 1 ? std::min(slack * .2f, 60.f) : 0);
    const float left  = (x0 + x1) / 2 - best.wide * p.pitch / 2 + p.pitch / 2;
    // Not one line of plates, but never the same step twice in a row.
    static constexpr float kStep[] = {.10f, .92f, .35f, 0, 1, .22f, .78f};
    for (int r = 0; r < rows; ++r) {
        const int   have = best.count[static_cast<std::size_t>(r)];
        const int   most = best.shift ? best.count[0] : best.count[0] - r % 2;
        const float from = r % 2 * .5f + static_cast<float>((most - have) / 2);
        for (int i = 0; i < have; ++i) {
            Slot s;
            s.row              = r;
            s.pos              = from + static_cast<float>(i);
            const float step = kStep[static_cast<std::size_t>(i + 3 * r) % std::size(kStep)];
            s.x = left + s.pos * p.pitch;
            s.y = start + static_cast<float>(r) * fall + step * (rows > 1 ? 26 * k + slack * .06f : std::min(slack * .5f, 250.f));
            s.z = r % 2 ? 105 + 25 * step : r ? 50 : -15 + 25 * step;
            p.slots.push_back(s);
        }
    }
    if (n == 1) {
        p.slots[0].x = -W * .085f;
        p.slots[0].y = first + slack * .30f;
    }
    if (n == 2) {
        p.slots[0].y = first + slack * .28f;
        p.slots[1].y = first + slack * .72f;
    }
    // From left to right, so that a session that comes moves the others by little.
    std::stable_sort(p.slots.begin(), p.slots.end(), [](const Slot& a, const Slot& b) { return a.pos < b.pos; });
    return p;
}

// How much higher the plate in this slot gets while its session waits for an answer, so that
// the question has room where words cannot be small enough for the plate. It grows downward,
// as far as the wall or the arms of the next row allow. `least` is the smallest size of words.
float tallOf(const Plan& p, int i, float least)
{
    const float k    = p.size;
    const Slot& s    = p.slots[static_cast<std::size_t>(i)];
    const float want = std::max(27 * k, least * 1.12f) * 1.08f + std::max(18 * k, least) * 1.26f +
                       5 * std::max(20 * k, least) * 1.15f;
    float       room = p.H / 2 - 60 - s.y - kReach * k;
    for (const Slot& o : p.slots)
        if (o.row == s.row + 1)
            room = std::min(room, o.y - s.y - kReach * k - (kYoke + 20) * k);
    return 1 + std::clamp((want / (kTextH * .92f * k) - 1), 0.f, std::max(room, 0.f) / (2 * kHalf * k));
}

float streamEnd(const Layout& l) { return (-l.H / 2 + LayoutTask::kStreamH * l.ui) / l.scale; }

constexpr PanelSize kSize{372, 200, 200, 200, 15.4f, 18.6f, 60, 6, 6, 0, 0, 0};

// A line of a terminal has 14 pixels, also where the mobile turns away.
float leastSize(float ui, float scale) { return 14 * 1.075f * ui / scale; }

// What is in a Place of a session: `rows` is its slot, v[0] its size, v[1] its tallOf(), and
// v[6] and v[7] the number of slots and its square, from which glideOf() finds out what is
// blended.
bool layout(LayoutTask& task, Layout& out)
{
    out.scale = std::min(task.W / kFullW, task.H / kFullH);
    if (task.previous) {
        // The places follow from the number of sessions, so nothing has a reason to move.
        out.scale = task.previous->scale;
        out.extra = task.previous->extra;
        for (const int i : task.sessions)
            if (const Place* p = task.previous->session(task.scene.sessions[static_cast<std::size_t>(i)].key))
                out.sessions.push_back(*p);
    } else {
        const int  n = static_cast<int>(task.sessions.size());
        const Plan p = planFor(n, task.W / out.scale, task.H / out.scale, streamEnd(out));
        out.extra    = {static_cast<float>(n)};
        for (int i = 0; i < n; ++i) {
            const V3 at = p.rest(i);
            Place    q;
            q.key  = task.scene.sessions[static_cast<std::size_t>(task.sessions[static_cast<std::size_t>(i)])].key;
            q.rows = i;
            q.x    = at.x;
            q.y    = at.y;
            q.z    = at.z;
            q.w    = kTextW * p.size;
            q.h    = kTextH * p.size;
            q.hw   = q.w / 2;
            q.hh   = q.h / 2;
            q.v[0] = p.size;
            q.v[1] = tallOf(p, i, leastSize(task.ui, out.scale));
            q.v[6] = static_cast<float>(n);
            q.v[7] = static_cast<float>(n * n);
            out.sessions.push_back(q);
        }
    }
    // All that belongs to a session hangs on its plate.
    for (const Wanted& w : task.wanted) {
        Place p = placeFor(w);
        if (const Place* s = out.session(task.scene.sessions[static_cast<std::size_t>(w.session)].key)) {
            p.x = s->x;
            p.y = s->y;
            p.z = s->z;
        }
        out.panels.push_back(p);
    }
    return true;
}

// While the places glide from one number of sessions to another: which one it was, and how
// far they are. The old tree gets thin while the new one grows.
struct Glide {
    int   from = 0;
    float u    = 1;
};
Glide glideOf(const Layout& l, int n)
{
    const float now = static_cast<float>(n);
    for (const Place& p : l.sessions) {
        const float a = p.v[6] - now, b = p.v[7] - now * now;
        if (std::fabs(a) < 1e-3f)
            continue;
        const int was = static_cast<int>(std::lround(b / a - now));
        if (was >= 0 && was != n && was < 400)
            return {was, sat(1 - a / static_cast<float>(was - n))};
    }
    return {n, 1};
}

// ------------------------------------------------------------------- plates

const Mat kWire{.color = hex(0x3c3f45), .rough = .38f, .metal = .85f, .kind = Wire};
// Dull, because a highlight on something so thin breaks up into dashes.
const Mat kThread{.color = hex(0x2b2d32), .rough = .85f, .metal = .1f, .kind = Wire};
const Mat kIron{.color = hex(0x34373d), .rough = .42f, .metal = .55f, .kind = Wire};

// The outline of a plate: each corner has its own roundness, and one or two fins.
struct Outline {
    float a, b;                 // half sizes
    float tl, tr, bl, br;       // 2 is round, 8 is nearly square
    float at1, up1, wide1;      // a fin: angle, length, width
    float at2, up2, wide2;
};
constexpr Outline kShapes[] = {
    {226, 136, 3.0f, 7.5f, 8.0f, 3.1f, -.50f, 46, .30f, 2.75f, 52, .26f},
    {226, 138, 8.0f, 3.2f, 3.2f, 8.0f, .62f, 40, .30f, -2.55f, 44, .30f},
    {224, 137, 4.4f, 4.4f, 4.4f, 4.4f, 0, 0, 1, 0, 0, 1},
    {224, 128, 3.0f, 3.0f, 8.5f, 8.5f, -1.57f, 24, .55f, 0, 0, 1},
    {230, 134, 8.5f, 3.1f, 3.4f, 3.4f, -2.62f, 58, .24f, .55f, 26, .5f},
    {226, 136, 3.1f, 3.1f, 3.1f, 9.0f, .52f, 60, .22f, -2.9f, 24, .5f},
    {228, 138, 3.2f, 9.0f, 3.1f, 3.6f, -.62f, 34, .26f, 2.2f, 40, .40f},
    {228, 132, 6.0f, 6.0f, 3.0f, 3.0f, 3.14f, 24, .42f, 0, 20, .42f},
    {226, 136, 9.0f, 9.0f, 3.1f, 3.1f, 2.2f, 40, .30f, -.60f, 24, .30f},
};
constexpr int kLooks = static_cast<int>(std::size(kShapes));

float radiusAt(const Outline& s, float t)
{
    const float c = std::cos(t), n = std::sin(t);
    const float R = .5f + .5f * c, L = 1 - R, B = .5f + .5f * n, T = 1 - B;
    const float p = s.tl * L * T + s.tr * R * T + s.bl * L * B + s.br * R * B;
    const float r = .965f * std::pow(std::pow(std::fabs(c) / s.a, p) + std::pow(std::fabs(n) / s.b, p), -1 / p);
    const auto  fin = [&](float at, float up, float wide) {
        const float d = std::remainder(t - at, kTau);
        return up * std::exp(-d * d / (wide * wide));
    };
    return r + fin(s.at1, s.up1, s.wide1) + fin(s.at2, s.up2, s.wide2);
}

// A little bent, as sheet metal is.
V3 onPlate(const Outline& s, float x, float y) { return {x, y, x * x / (s.a * s.a) * 13 + y * y / (s.b * s.b) * 3}; }

std::vector<V3> rim(const Outline& s, float by, float back)
{
    std::vector<V3> pts;
    for (int j = 0; j <= 160; ++j) {
        const float t = static_cast<float>(j) / 160 * kTau, r = radiusAt(s, t) * by;
        pts.push_back(onPlate(s, r * std::cos(t), r * std::sin(t)) + V3{0, 0, back});
    }
    return pts;
}

// Where the words stand on a plate, so that its corners take nothing of them: how far from
// its middle, and how much narrower and lower than they would like.
struct Field {
    float x = 0, y = 0, w = kTextW, h = kTextH;
};
Field fieldOf(const Outline& s)
{
    const auto margin = [&](const Field& q) {
        float least = 1e9f;
        for (int i = 0; i <= 8; ++i)
            for (const float side : {-1.f, 1.f}) {
                // The ends of the lines, the corners a little less because letters are not
                // as high as their lines.
                const float x = q.x + side * q.w / 2, y = q.y + (static_cast<float>(i) / 4 - 1) * (q.h / 2 - 5);
                least = std::min(least, radiusAt(s, std::atan2(y, x)) - std::hypot(x, y));
            }
        return least;
    };
    Field best;
    for (float k = 1; k > .8f; k -= .02f) {
        float most = -1e9f;
        for (float x = -24; x <= 24; x += 4)
            for (float y = -16; y <= 16; y += 4) {
                const Field q{x, y, kTextW * k, kTextH * std::min(1.f, k + .06f)};
                if (const float m = margin(q) - .05f * (std::fabs(x) + std::fabs(y)); m > most) {
                    most = m;
                    best = q;
                }
            }
        if (most > 7)
            break;
    }
    return best;
}
const Field& fieldAt(int shape)
{
    static const std::array<Field, kLooks> all = [] {
        std::array<Field, kLooks> r;
        for (std::size_t i = 0; i < r.size(); ++i)
            r[i] = fieldOf(kShapes[i]);
        return r;
    }();
    return all[static_cast<std::size_t>(shape)];
}

void makePlate(Form& f, const Outline& s)
{
    f.sheet(161, 5, [&](float u, float w) {
        const float t = u * kTau, r = radiusAt(s, t) * std::max(w, .002f);
        return onPlate(s, r * std::cos(t), r * std::sin(t));
    });
    f.tube(rim(s, 1, 0), 6, [](float) { return 2.3f; });
}

// Of a session that waits for its background work: the rest of the plate, only in wire.
constexpr float kFrame = 1.17f;
void makeFrame(Form& f, const Outline& s)
{
    f.tube(rim(s, kFrame, 6), 7, [](float) { return 3.6f; });
    for (const float t : {.62f, 2.52f, 3.76f, 5.66f}) {
        const float           r0 = radiusAt(s, t) * .94f, r1 = radiusAt(s, t) * kFrame;
        const std::array<V3, 2> way{onPlate(s, r0 * std::cos(t), r0 * std::sin(t)) + V3{0, 0, 5},
                                    onPlate(s, r1 * std::cos(t), r1 * std::sin(t)) + V3{0, 0, 6}};
        f.tube(way, 6, [](float) { return 2.f; });
    }
}

// The wire that carries the weights, u from -1 to 1, from the middle of its two ends.
constexpr float kSpan = 186, kSag = 46;
V3   bow(float u) { return {u * kSpan, kSag * (1 - u * u), 14}; }
void makeBow(Form& f)
{
    std::vector<V3> pts{{-kSpan * .93f, -62, 24}};
    for (int j = 0; j <= 30; ++j)
        pts.push_back(bow(static_cast<float>(j) / 15 - 1));
    pts.push_back({kSpan * .93f, -62, 24});
    f.tube(pts, 6, [](float) { return 1.7f; });
}

// The small arm, u from -1 to 1.
constexpr float kArm = 150;
V3   onArm(float u) { return {u * kArm, 12 * u * u, 0}; }
void makeArm(Form& f)
{
    std::vector<V3> pts;
    for (int j = 0; j <= 24; ++j)
        pts.push_back(onArm(static_cast<float>(j) / 12 - 1));
    f.tube(pts, 8, [](float) { return 2.6f; });
}

const std::array<Col, kLooks>& paints()
{
    static const std::array<Col, kLooks> all{hex(0x2c549e), hex(0xd6d0c2), hex(0x385970), hex(0x704e2d), hex(0xe6e1d4),
                                             hex(0x5a3a67), hex(0xbccbd0), hex(0x1f6058), hex(0x4c5a30)};
    return all;
}
float lightOf(Col c) { return .21f * c.r + .72f * c.g + .07f * c.b; }

// Paint and shape follow from the session itself, so that it keeps both when others come and
// go. Of two that want the same the later one takes the next that is free.
struct Dress {
    int paint = 0, shape = 0;
};
std::vector<Dress> dressed(const Scene& s)
{
    std::vector<Dress>      out;
    std::array<int, kLooks> used{};
    for (const Session& q : s.sessions) {
        const int least = *std::min_element(used.begin(), used.end());
        int       k     = static_cast<int>(hashOf(q.key + 5) % kLooks);
        while (used[static_cast<std::size_t>(k)] > least)
            k = (k + 1) % kLooks;
        ++used[static_cast<std::size_t>(k)];
        out.push_back({k, (k + 4 * least) % kLooks});
    }
    return out;
}

// ------------------------------------------------------------------- the tree

// A bent wire that carries two things; what it hangs from is above `pivot`.
struct Arm {
    V3    a, b, pivot;
    float f = .5f, rise = 20;
    V3    at(float u) const
    {
        const float g = u < f ? std::sin(u / f * kPi / 2) : std::sin((1 - u) / (1 - f) * kPi / 2);
        return mix(a, b, u) + V3{0, -rise * g, 0};
    }
};
Arm armOf(V3 a, V3 b, float f, float rise)
{
    Arm k{a, b, {}, f, rise};
    k.pivot = k.at(f);
    return k;
}

void hang(Solids& s, V3 from, V3 to, float r) { s.rod(from, to, r, .5f, kThread); }

class Tree {
public:
    // `at` is where each slot of the plan is now, `thick` below 1 while a tree comes or goes.
    // `full` is 0 for a slot whose plate has gone: its wire goes with it. A wire is never
    // thinner than `fine`, or it breaks up into dots on a small screen.
    Tree(Solids& s, const Plan& p, const std::vector<V3>& at, const std::vector<float>& full, float thick, float fine)
        : s_(s), p_(p), at_(at), full_(full), thick_(thick), fine_(fine)
    {
        if (thick_ <= .02f)
            return;
        if (p.n == 0) {
            bare();
            return;
        }
        for (int i = 0; i < p.n; ++i)
            if (slot(i).row == 0)
                first_.push_back(i);
        root();
        yokes();
    }

private:
    const Slot& slot(int i) const { return p_.slots[static_cast<std::size_t>(i)]; }
    V3          at(int i) const { return at_[static_cast<std::size_t>(i)]; }
    void        wire(V3 from, V3 to, float r = 1.5f) { hang(s_, from, to, std::max(r, fine_) * thick_); }
    void        wireTo(int i, V3 from)
    {
        const float r = full_[static_cast<std::size_t>(i)];
        if (r > .05f)
            wire(from, mix(from, at(i), .5f + .5f * r), 1.5f * std::sqrt(r));
    }
    // Which one hangs at that place of its row, or -1.
    int find(int row, float pos) const
    {
        for (int i = 0; i < p_.n; ++i)
            if (slot(i).row == row && std::fabs(slot(i).pos - pos) < .1f)
                return i;
        return -1;
    }

    void draw(const Arm& k, float r)
    {
        std::vector<V3> pts;
        for (int i = 0; i <= 32; ++i)
            pts.push_back(k.at(static_cast<float>(i) / 32));
        s_.tube(pts, 8, kWire, [&](float) { return r * thick_; });
        for (const V3& e : {k.a, k.b, k.pivot})
            ring(e, r);
    }
    void ring(V3 e, float r)
    {
        s_.torus(e + V3{0, r * 1.6f, 0}, Axes{{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}, r * 2.6f, r * .62f * thick_, kWire);
    }

    // The wire to a plate of the second row, from the arm above the gap that it goes through.
    void drop(const Arm& k, int i)
    {
        const float u = std::clamp((at(i).x - k.a.x) / (k.b.x - k.a.x), .04f, .96f);
        wireTo(i, k.at(u));
    }
    // The one that hangs between two neighbours of the first row, or -1.
    int between(int left) const { return find(1, slot(first_[static_cast<std::size_t>(left)]).pos + .5f); }

    // Joins the plates lo..hi of the first row and says where they hang together. The arm
    // that joins two neighbours is the lowest one over the gap between them, so nothing is
    // in the way of a wire from there.
    V3 join(int lo, int hi)
    {
        if (lo == hi)
            return at(first_[static_cast<std::size_t>(lo)]);
        const int mid = (lo + hi) / 2;
        V3        a = join(lo, mid), b = join(mid + 1, hi);
        const auto lift = [&](V3& p, float to) {
            if (p.y - to < 4)
                return;
            const V3 up{p.x, to, p.z};
            wire(up, p);
            p = up;
        };
        // An arm above another one keeps clear of it, and none stands steeper than this.
        const float lean = .09f * std::fabs(b.x - a.x);
        if (mid > lo)
            lift(a, a.y - 34);
        if (hi > mid + 1)
            lift(b, b.y - 34);
        lift(a, std::min(a.y, b.y + lean));
        lift(b, std::min(b.y, a.y + lean));
        const float one = static_cast<float>(mid - lo + 1), two = static_cast<float>(hi - mid);
        // Nearer to the side that has more to carry.
        const float f = std::clamp(.5f + .22f * (two - one) / (one + two) + .04f * static_cast<float>(lo % 3 - 1), .3f, .7f);
        const Arm   k = armOf(a, b, f, 10 + .03f * std::fabs(b.x - a.x));
        draw(k, 3.4f);
        if (const int i = between(mid); i >= 0)
            drop(k, i);
        return k.pivot;
    }

    // From the left group over the hook to the iron ball. The right group hangs in between.
    void root()
    {
        const int c = static_cast<int>(first_.size()), left = c <= 2 ? 1 : (c * 3 + 4) / 5;
        V3        a = join(0, left - 1);
        const V3  up{a.x, p_.beam + 14, a.z};
        if (a.y - up.y > 4)
            wire(up, a);
        a = up;
        std::optional<V3> b;
        if (left < c)
            b = join(left, c - 1);
        const float hook = b && std::fabs(p_.hook - b->x) < 90 ? b->x - 90 : p_.hook;
        const V3    ball{p_.ball, a.y + (c <= 2 ? 40.f : 14.f), b ? b->z : at(first_.back()).z * .5f};
        const Arm   k = armOf(a, ball, (hook - a.x) / (ball.x - a.x), 31);
        draw(k, 5.2f);
        wire({k.pivot.x, -p_.H, k.pivot.z}, k.pivot, 2.2f);
        weight(ball, 62);
        if (b)
            wire(k.at(std::clamp((b->x - a.x) / (ball.x - a.x), .02f, .98f)), *b);
        for (const int gap : {left - 1, c - 1})
            if (const int i = between(gap); i >= 0 && (gap == c - 1 || left < c))
                drop(k, i);
    }

    void weight(V3 end, float r)
    {
        s_.ball(end + V3{0, r + 12, 0}, r * thick_, kIron, true);
        s_.cylinder(end + V3{0, 9, 0}, Axes{}, 9 * thick_, 9, 3, kWire, true);
    }

    // From the second row on a plate carries those half a step beside it in the next row, on
    // an arm over itself. Where only one side has something, a small weight is on the other.
    void yokes()
    {
        const float k = p_.size, half = p_.pitch / 2;
        for (int i = 0; i < p_.n; ++i) {
            const Slot& q = slot(i);
            if (q.row == 0)
                continue;
            const int right = find(q.row + 1, q.pos + .5f);
            int       left  = find(q.row + 1, q.pos - .5f);
            // The one to the left has it already.
            if (left >= 0 && find(q.row, q.pos - 1) >= 0)
                left = -1;
            if (left < 0 && right < 0)
                continue;
            const V3    o  = at(i) + V3{0, -kYoke * k, 0};
            const float in = left >= 0 && right >= 0 ? 1.f : .42f;
            // The end with the weight stays high, clear of the small arm when that is tilted.
            const V3    a  = left >= 0 ? V3{at(left).x, o.y + 12, mix(o, at(left), .5f).z} : o + V3{-half * in, 3, 0};
            const V3    b  = right >= 0 ? V3{at(right).x, o.y + 12, mix(o, at(right), .5f).z} : o + V3{half * in, 3, 0};
            // Its top is on the wire of the plate.
            const float f = (o.x - a.x) / (b.x - a.x);
            Arm         y = armOf(a, b, f, 0);
            y.rise        = y.pivot.y - o.y;
            y.pivot       = o;
            draw(y, 3.0f);
            if (left >= 0)
                wireTo(left, a);
            else
                s_.ball(a + V3{0, 13, 0}, 12 * thick_, kIron);
            if (right >= 0)
                wireTo(right, b);
            else
                s_.ball(b + V3{0, 13, 0}, 12 * thick_, kIron);
        }
    }

    // Without a session: the beam has only the ball to carry, and a second arm with nothing.
    void bare()
    {
        const V3  hook = at_[0], ball = at_[1], end = at_[2];
        const Arm k = armOf(end, ball, (hook.x - end.x) / (ball.x - end.x), 44);
        draw(k, 5.2f);
        wire({k.pivot.x, -p_.H, k.pivot.z}, k.pivot, 2.2f);
        weight(ball, 70);
        const V3 low = at_[3];
        wire(end, low);
        const V3  d = (at_[4] - low) * .5f;
        const Arm e = armOf(low - d * .8f + V3{0, 26, 0}, low + d * 1.2f + V3{0, 40, 0}, .4f, 0);
        Arm       m = e;
        m.rise      = e.pivot.y - low.y;
        m.pivot     = low;
        draw(m, 3.6f);
    }

    Solids&                   s_;
    const Plan&               p_;
    const std::vector<V3>&    at_;
    const std::vector<float>& full_;
    float                     thick_, fine_;
    std::vector<int>          first_;
};

// Where the parts of the bare mobile are: hook, ball, end of the beam, the arm under it.
std::vector<V3> bareAt(const Plan& p, double t, float turn)
{
    const float tip = 10 * wave(t, 17.f, .6f), spin = .55f * wave(t, 41.f, 1.f);
    const auto  at  = [&](float x, float y) { return p.turned({x, y, 60}, turn * 2.4f); };
    const V3    end = at(-p.W * .235f, p.top + 74 - tip);
    const V3    low = end + V3{0, 250, 0};
    return {at(p.hook, p.top + 230), at(p.ball, p.top + 428 + tip), end, low,
            low + V3{440 * std::cos(spin), 0, 440 * std::sin(spin)}};
}

// ------------------------------------------------------------------- one plate

struct Leaf {
    int         session = 0;
    V3          at;          // where it hangs from
    float       size = 1;
    float       there = 1;
    float       yaw = 0, nod = 0, roll = 0;
    float       red = 0;     // how far a waiting one has come forward
    float       open = 0;    // how much of it is only wire
    float       still = 0;   // how idle
    float       since = 0;   // seconds in its state
    float       tall = 1;    // how much higher it is than others
    float       grown() const { return 2 * kHalf * (tall - 1); }   // in sizes
};

// How much a session is in a state, through its last change.
float inState(const Session& s, State which, float since, float seconds)
{
    const float u = ease(since / seconds);
    return (s.state == which ? u : 0) + (s.before == which ? 1 - u : 0);
}

// Pushes add up, but never beyond this: the neighbour is not far.
float within(float x, float most) { return x / (1 + std::fabs(x) / most); }

class Mobile {
public:
    explicit Mobile(Frame& f) : f_(f), s_(solids(f)), g_(f.g), all_(beats(f.scene, f.now)), dress_(dressed(f.scene))
    {
        const Layout& l = f.layout;
        const int     n = l.extra.empty() ? 0 : static_cast<int>(l.extra[0]);
        plan_           = planFor(n, f.W, f.H, streamEnd(l));
        least_ = leastSize(l.ui, l.scale);
        fine_  = .8f / l.scale;
    }

    void draw()
    {
        stage();
        room();
        findLeaves();
        trees();
        for (const Leaf& q : leaves_)
            plate(q);
        slips();
        dust();
        stream(f_, {.55f, .78f, .95f, 0}, {.80f, .80f, .80f, 0});
    }

private:
    const Session& session(int i) const { return f_.scene.sessions[static_cast<std::size_t>(i)]; }
    float          turn() const { return plan_.swing * wave(f_.t, 33); }

    void stage()
    {
        const double t = f_.t;
        camera(f_, kDist, {45 * wave(t, 31, 1.3f), 0, 0}, .075f * wave(t, 31, .4f), -.035f + .022f * wave(t, 37, 1.2f));
        Style& v   = f_.style;
        v.vignette = .35f;
        v.bloom    = .02f;
        v.aberration = 0;   // thin wires before a bright wall would get colored edges

        Studio& l   = s_.studio;
        l.sun       = {-.46f, -.43f, -.78f};
        l.sunColor  = {2.35f, 2.18f, 1.92f};
        l.sunSize   = 8.5f;
        l.shadow    = .88f;
        l.sky       = {.15f, .175f, .215f};
        l.ground    = {.10f, .095f, .09f};
        l.box[0]    = {{-.62f, -.35f, -.70f}, .30f, {1.5f, 1.45f, 1.35f, 0}, .22f};
        l.box[1]    = {{.80f, -.25f, -.45f}, .16f, {.45f, .52f, .62f, 0}, .25f};
        l.centre    = {200, 40, 330};
        l.radius    = 1900 * std::max(f_.W / kFullW, f_.H / kFullH);
        l.aoRadius  = 70;
        l.shadowTaps = 9;
        l.shadowSize = 3072;
        // Where the dark corner for the stream and for the icons ends.
        l.p[0] = plan_.top - (-kFullH / 2 + LayoutTask::kStreamH);
        l.p[1] = (kFullW - f_.W) / 2;
    }

    void room()
    {
        constexpr float kWallZ = 720;
        Mat             wall{.color = hex(0xd3d2cd), .rough = .95f, .kind = Wall};
        wall.shadow = false;
        s_.box({200, 0, kWallZ + 20}, Axes{}, f_.W * 1.1f, f_.H * 1.2f, 20, 2, wall, true);

        // Light from the window in the air behind the plates.
        for (int i = 0; i < 3; ++i) {
            const float q = static_cast<float>(i), e = .016f + .007f * wave(f_.t, 13 + 3 * q, q * 2);
            const V3    o{-900 + 640 * q + 50 * wave(f_.t, 39, q), -1500, 430}, d{1500, 2700, 0}, w{170 + 40 * q, 0, 0};
            g_.quad(o, w, d, {e, e * .95f, e * .86f, 0}, 0, 1, 0, .2f, 0);
            g_.quad(o + w, w, d, {e, e * .95f, e * .86f, 0}, 1, 0, .2f, 0, 0);
        }
    }

    void findLeaves()
    {
        for (int i = 0; i < static_cast<int>(f_.scene.sessions.size()); ++i) {
            const Session& s = session(i);
            const Place*   p = f_.layout.session(s.key);
            if (!p)
                continue;
            Leaf q;
            q.session = i;
            q.there   = presence(s.life, f_.now);
            q.size    = p->v[0];
            q.since   = s.stateMs == 0 ? 1e5f : static_cast<float>(f_.now - s.stateMs) / 1000;
            q.red     = inState(s, State::NeedsYou, q.since, 1.2f);
            q.open    = inState(s, State::Awaiting, q.since, .8f);
            q.still   = inState(s, State::Idle, q.since, 1.6f);
            q.tall    = 1 + (p->v[1] - 1) * q.red;
            sway(q, *p);
            leaves_.push_back(q);
        }
    }

    void sway(Leaf& q, const Place& p)
    {
        const Session& s    = session(q.session);
        const double   t    = f_.t;
        const float    k    = std::min(q.size, 1.f);
        const float    ph   = h01(s.key) * kTau;
        const float    live = 1 - .75f * q.still - .4f * q.open;

        q.at = plan_.turned({p.x, p.y, p.z}, turn());
        q.at = q.at + V3{7 * wave(t, 8.3f, ph), 6 * wave(t, 9.9f, ph * 2.3f), 30 * wave(t, 12.7f, ph * 1.7f)} * (live * k);
        const float free = .20f * wave(t, 10.5f + 3 * h01(s.key + 1), ph), aside = .40f * (1 + .06f * wave(t, 15, ph));
        q.yaw  = lerp(lerp(free, aside, q.still), .05f * wave(t, 7, ph), q.red);
        q.nod  = .035f * live * wave(t, 6.7f, ph * 3);
        q.roll = .012f * live * wave(t, 7.9f, ph);

        // A call taps its plate. The swing goes on through the arms, later and weaker.
        V3    push, spin;
        for (const Beat& b : all_) {
            const bool call = b.kind == EventKind::CallStarts, lands = b.kind == EventKind::MessageLands;
            if ((!call && !lands && b.kind != EventKind::SessionWaits) || b.session < 0)
                continue;
            float far = 0;
            if (b.session != q.session) {
                const Place* o = f_.layout.session(session(b.session).key);
                if (!o)
                    continue;
                far = 1 + (std::fabs(o->x - p.x) + .6f * std::fabs(o->y - p.y)) / 700;
            }
            const float age = b.age - .16f * far;
            if (age <= 0 || age > 6)
                continue;
            const float hard = b.room * (call ? .55f + .45f * b.flash : 1.5f) * std::pow(.36f, far) * (1 - .4f * q.still);
            spin.y += hard * .20f * ringing(age, .72f, 1.15f);
            spin.x += hard * (.17f * ringing(age, 1.25f, 1.7f) + (far == 0 ? .05f : .035f) * ringing(age, 5, 5));
            spin.z += hard * .035f * ringing(age, 1.6f, 1.6f);
            push.y += hard * 15 * ringing(age, 1.05f, 1.3f);
            push.z += hard * 34 * ringing(age, .8f, 1.2f);
        }
        q.yaw += within(spin.y, .22f);
        q.nod += within(spin.x, .17f);
        q.roll += within(spin.z, .04f);
        q.at.y += within(push.y, 16) * k;
        q.at.z += within(push.z, 40) * k;

        // Forward, and no larger step to the side than the lens makes of it.
        const float z0 = q.at.z;
        q.at.z -= (q.size > 1.3f ? 150 : 120) * (q.red + .12f * std::sin(q.red * kPi));
        const float keep = (kDist + q.at.z) / (kDist + z0);
        q.at.x *= keep;
        q.at.y = lerp(q.at.y, q.at.y * keep, .6f);
        q.size *= lerp(.35f, 1, q.there);
    }

    void trees()
    {
        // Where the slots of a plan are now: at their plates, or where these would hang.
        const auto places = [&](const Plan& p, bool own) {
            if (p.n == 0)
                return bareAt(p, f_.t, turn());
            std::vector<V3> at;
            for (int i = 0; i < p.n; ++i)
                at.push_back(p.turned(p.rest(i), turn()));
            if (own)
                for (const Leaf& q : leaves_) {
                    const Place* l = f_.layout.session(session(q.session).key);
                    // One that left before the others moved has no slot in this plan.
                    if (l->rows < p.n && (session(q.session).life.goneMs == 0 || std::lround(l->v[6]) == p.n))
                        at[static_cast<std::size_t>(l->rows)] = q.at;
                }
            return at;
        };
        Glide k = glideOf(f_.layout, plan_.n);
        // The first one comes and the last one goes without anything that could glide.
        if (plan_.n == 1 && k.u >= 1 && leaves_.size() == 1) {
            const Life& life = session(leaves_[0].session).life;
            float       u    = 1;
            if (life.bornMs)
                u = ease(static_cast<float>(f_.now - life.bornMs) / 1000);
            if (life.goneMs)
                u = std::min(u, 1 - ease(static_cast<float>(f_.now - life.goneMs - kLeaveMs) / 3000));
            if (u < 1)
                k = {0, u};
        }
        // The thickness of a wire seems to change evenly this way, and one is always there.
        std::vector<float> full(static_cast<std::size_t>(plan_.n), 1.f);
        for (const Leaf& q : leaves_) {
            const Life&  life = session(q.session).life;
            const Place* l    = f_.layout.session(session(q.session).key);
            if (life.goneMs && l->rows < plan_.n && std::lround(l->v[6]) == plan_.n)
                full[static_cast<std::size_t>(l->rows)] = 1 - ease(static_cast<float>(f_.now - life.goneMs - kLeaveMs) / 1200);
        }
        Tree(s_, plan_, places(plan_, true), full, std::sqrt(k.u), fine_);
        if (k.u >= 1)
            return;

        const Plan was = planFor(k.from, plan_.W, plan_.H, plan_.top);
        // The slot of one that left was empty already. Each plate says where it came from.
        full.assign(static_cast<std::size_t>(was.n), plan_.n > 0 && was.n > 0 && k.u < .97f ? 0.f : 1.f);
        if (k.u < .97f)
            for (const Leaf& q : leaves_) {
                const Place& l = *f_.layout.session(session(q.session).key);
                if (l.rows >= plan_.n)
                    continue;
                const V3 to = plan_.rest(l.rows);
                const float x = (l.x - to.x * k.u) / (1 - k.u), y = (l.y - to.y * k.u) / (1 - k.u);
                for (int i = 0; i < was.n; ++i)
                    if (std::fabs(was.rest(i).x - x) < 30 && std::fabs(was.rest(i).y - y) < 30)
                        full[static_cast<std::size_t>(i)] = 1;
            }
        Tree(s_, was, places(was, false), full, std::sqrt(1 - k.u), fine_);
    }

    // --------------------------------------------------------------- one plate

    struct Inks {
        Col strong, plain, faint, amber;
    };

    void plate(const Leaf& q)
    {
        if (q.there <= .01f)
            return;
        const Session&     s     = session(q.session);
        const Dress        d     = dress_[static_cast<std::size_t>(q.session)];
        const auto         shape = static_cast<std::size_t>(d.shape);
        const Outline&     sh    = kShapes[shape];
        const float        k     = q.size, b = sh.b * k * q.tall;
        const AtLevel      level(g_, f_.level(q.session));
        const std::uint64_t id   = shape + 1;

        // The small arm above: the ball runs out as the context fills, and it tilts.
        const float share = std::clamp(s.context, 0.f, 1.f);
        const float tilt  = share * .37f + .012f * wave(f_.t, 5.3f, h01(s.key) * 9) + q.nod * .2f;
        const V3    yoke  = q.at + V3{0, 12 * k, 0};
        const Axes  ya    = Axes{}.turned(kY, q.yaw * .5f).turned(kZ, tilt);
        hang(s_, q.at, yoke, std::max(1.5f, fine_));
        s_.mesh(s_.keep(100, 1, makeArm), yoke, ya, {k, k, k}, kWire);
        const auto arm = [&](float u) {
            const V3 p = onArm(u) * k;
            return ya.at(yoke, p.x, p.y, 0);
        };
        s_.ball(arm(-1), 5 * k, kWire);
        s_.ball(arm(1), 4 * k, kWire);
        if (s.context >= 0) {
            const float warn = smooth(.79f, .81f, share);
            const Col   ball = mix(hex(0xe9e4d8), hex(0xf0a01c), warn) * (1 - .5f * q.still - .45f * q.open);
            s_.ball(arm(.10f + .84f * share), (13 + 2 * warn) * k, {.color = ball, .rough = .3f, .kind = Wire}, true);
        }

        const Axes a   = Axes{}.turned(kX, q.nod - .02f).turned(kY, q.yaw).turned(kZ, q.roll);
        const V3   mid = q.at + V3{0, 74 * k, 0} + a.y * (kHalf * k * q.tall);
        for (const float side : {-1.f, 1.f})
            hang(s_, yoke, a.at(mid, side * 62 * k, -b * .93f, 4 * k), std::max(1.3f * k, fine_));

        // One that waits for something is painted dark, so that its words are light and can
        // still be read when the picture is dimmed.
        const Col   own  = paints()[static_cast<std::size_t>(d.paint)];
        const Col   shut = own * std::min(.5f, .085f / lightOf(own));
        const Col   base = mix(mix(own, shut, q.open), hex(0x424549), q.still);
        const float run  = s.state == State::NeedsYou ? ease(q.since / .5f)
                           : s.before == State::NeedsYou ? 1 - ease(q.since / .6f) : 0;
        Mat m{.color = base, .rough = .46f, .kind = Paint};
        m.p[0] = run > 0 ? -1.05f + 2.2f * run : -1;
        m.p[1] = b;
        m.p[2] = h01(s.key + 9) * 40 + 1;
        m.p[3] = mid.y;
        const float in = k * lerp(1, .97f, q.open);
        s_.mesh(s_.keep(200 + id, 1, [&](Form& f) { makePlate(f, sh); }), mid, a, {in, in * q.tall, in}, m);
        if (q.open > .02f) {
            const float out = k * lerp(.86f, 1, q.open);
            s_.mesh(s_.keep(300 + id, 1, [&](Form& f) { makeFrame(f, sh); }), mid, a, {out, out * q.tall, out}, kWire);
        }

        const V3   low = a.at(mid, 0, b * lerp(.90f, 1.13f, q.open) + 40 * k, 0);
        const auto on  = [&](float u) {
            const V3 p = bow(u) * k;
            return a.at(low, p.x, p.y, p.z);
        };
        s_.mesh(s_.keep(400, 1, makeBow), low, a, {k, k, k}, kThread);
        weights(q, on);
        discs(q, on, mix(base, hex(0x9fc0d0), q.open * .8f));
        if (session(q.session).life.goneMs == 0 || q.there > .5f)
            words(q, a, mid, base, run);
    }

    // The hour: 60 weights on a wire, the newest at the right.
    template <class F> void weights(const Leaf& q, F on)
    {
        const Session&     s = session(q.session);
        const float        k = q.size;
        float              count[61] = {};
        const std::int64_t nowMin    = f_.now / kMinMs;
        for (const std::int64_t at : s.calls) {
            const std::int64_t j = nowMin - at / kMinMs;
            if (at <= f_.now && j >= 0 && j <= 60)
                count[j] += sat(static_cast<float>(f_.now - at) / 250);
        }
        const Mat   weight{.color = hex(0xd9d3c6) * (.9f - .52f * q.still - .4f * q.open), .rough = .34f, .metal = .25f, .kind = Wire};
        const float bump = callHit(all_, q.session, .9f);
        for (int j = 0; j <= 60; ++j) {
            const float from = static_cast<float>(f_.now - (nowMin - j) * kMinMs) / kMinMs;   // minutes
            const float age  = (from + std::max(from - 1, 0.f)) / 2;
            if (age > 60)
                continue;
            const float u = 1 - 2 * age / 60 * .985f - .012f;
            const float r = (2.9f + std::min(3.9f * std::sqrt(count[j]), 17.f)) * k + (j == 0 ? 7 * k * bump : 0);
            const V3    p = on(u), d = norm(on(u + .02f) - on(u - .02f));
            s_.rod(p - d * (2.25f * k), p + d * (2.25f * k), r * std::min((60 - age) * 1.5f, 1.f), 1.2f * k, weight, r > 9 * k);
        }
    }

    // Subagents: small discs on threads under the weights, a ring when one has finished.
    template <class F> void discs(const Leaf& q, F on, Col paint)
    {
        constexpr int          kMost = 14;
        const std::vector<int> subs  = agentsOf(f_.scene, q.session);
        const float            k     = q.size;
        // Those that come and go make room slowly.
        std::vector<float> room;
        float              all = 0;
        int                more = 0, shown = 0;
        for (const int i : subs) {
            const Life& life = f_.scene.agents[static_cast<std::size_t>(i)].life;
            float       r    = life.bornMs ? ease(static_cast<float>(f_.now - life.bornMs) / 700) : 1;
            if (life.goneMs)
                r = std::min(r, 1 - ease(static_cast<float>(f_.now - life.goneMs - 200) / 1600));
            if (shown == kMost) {
                more += life.goneMs == 0;
                r = 0;
            } else {
                ++shown;
            }
            room.push_back(r);
            all += r;
        }
        const float wide = sat(all - 1);
        float       sum  = 0;
        for (std::size_t j = 0; j < subs.size(); ++j) {
            const Agent& ag = f_.scene.agents[static_cast<std::size_t>(subs[j])];
            const float  u  = lerp(.25f, .78f * (2 * sum / std::max(all - 1, .01f) - 1), wide);
            sum += room[j];
            const float there = std::min(presence(ag.life, f_.now), room[j]) * q.there;
            if (there <= .02f)
                continue;
            float tap = 0;
            for (const Beat& e : all_)
                if (e.kind == EventKind::CallStarts && e.agent == subs[j])
                    tap += ringing(e.age, 1.5f, 1.4f) * e.room;
            const Beat* end = newest(all_, ag.running ? EventKind::AgentBorn : EventKind::AgentFinishes, q.session, ag.key);
            const float to  = end ? ease(end->age / .7f) : 1, full = ag.running ? 1.f : 1 - to;
            const V3    from  = on(std::clamp(u, -.8f, .8f));
            const float swing = .06f * wave(f_.t, 3.7f + h01(ag.key) * 2, h01(ag.key + 1) * 6) + q.nod * .8f + .4f * within(tap, 1);
            const V3    at    = from + V3{std::sin(swing), std::cos(swing), 0} * ((38 + 16 * static_cast<float>(j % 3)) * k * there);
            const AtLevel level(g_, agentLevel(f_, subs[j]));
            hang(s_, from, at, std::max(k, fine_));
            const Axes f = Axes{{1, 0, 0}, {0, 0, 1}, {0, -1, 0}}.turned(
                kY, lerp(.3f, .85f, full) * wave(f_.t, 6 + 4 * h01(ag.key + 2), h01(ag.key + 3) * 6));
            const V3 o = at + V3{0, 13 * k * there, 0};
            if (full > .02f) {
                const Col pc = lightOf(paint) < .16f ? mix(paint, hex(0xb9c6d6), .35f) : paint;
                s_.cylinder(o, f, 14 * k * there * full, 1.6f * k, 1.2f * k, {.color = pc, .rough = .45f, .kind = Wire}, true);
            }
            if (full < .98f)
                s_.torus(o, f, 12 * k * there, 1.6f * k, kWire);
        }
        if (more > 0) {
            const float size = std::max(16 * k, least_);
            const V3    o    = on(0) + V3{0, 104 * k, -20};
            const Text  t    = moreText(more);
            const float w    = g_.width(Font::GillBold, size, t);
            g_.text(Font::GillBold, size, o - kX * (w / 2), kX, kY, ink(.85f, .83f, .78f, 1), t);
            g_.claim(o - kY * (size * .33f), kX, kY, w / 2 + 3, size * .55f);
        }
    }

    // The files that others change as well, one line for the first and a count of the rest.
    struct Shared {
        Text what, who;
        bool file = false;
        int  more = 0;
    };
    Shared sharedBy(int i) const
    {
        Shared r;
        int    n = 0;
        for (const bool file : {true, false})
            for (const Conflict& c : f_.scene.conflicts) {
                if (c.sameFile != file || (c.a != i && c.b != i))
                    continue;
                if (session(c.a).life.goneMs != 0 || session(c.b).life.goneMs != 0)
                    continue;
                if (n++ == 0)
                    r = {c.name, session(c.a == i ? c.b : c.a).name, file, 0};
            }
        r.more = std::max(n - 1, 0);
        return r;
    }

    // Painted on. Light on dark paint, dark on light paint.
    void words(const Leaf& q, const Axes& a, V3 mid, Col base, float run)
    {
        const Session& s      = session(q.session);
        const float    k      = q.size;
        const float    lit    = f_.level(q.session);
        const float    bright = lerp(lightOf(base), .06f, smooth(.4f, .7f, run));
        const float    light  = 1 - smooth(.17f, .25f, bright);   // 1 for light words
        // In a dimmed picture words lose less than the plate they stand on.
        const float raise = std::min(1 + 1.2f * (1 - lit), 1 / std::max(lit, .01f)) * lerp(1, .93f, q.still);
        const float cover = q.there;
        const auto  ik    = [&](float bright_, float dark_) {
            // Brighter than white paint would be, for at least 4.5:1 on all dark paints.
            const Col w = Col{1.46f * bright_, 1.43f * bright_, 1.36f * bright_, 1} * raise, d{dark_, dark_, dark_ * 1.1f, 1};
            const Col c = mix(d, w, light);
            return ink(c.r, c.g, c.b, cover);
        };

        const Metrics& m    = g_.metrics();
        const Field&   area = fieldAt(dress_[static_cast<std::size_t>(q.session)].shape);
        const float    w    = area.w * lerp(1, .95f, q.open) * k, h = area.h * k * q.tall;
        mid                 = a.at(mid, area.x * k, area.y * k * q.tall, 0);
        const float    name = std::max(27 * k, least_ * 1.12f), state = std::max(18 * k, least_), ask = std::max(20 * k, least_);
        const float    side = std::max(16.5f * k, least_), mono = std::max(15.4f * k, least_);
        const float    nameL = name * 1.08f, stateL = state * 1.26f, askL = ask * 1.15f, sideL = side * 1.21f, monoL = mono * 1.21f;

        std::vector<Text> types;
        for (const int i : agentsOf(f_.scene, q.session)) {
            const Agent& ag = f_.scene.agents[static_cast<std::size_t>(i)];
            if (ag.running && ag.life.goneMs == 0 && !ag.type.empty())
                types.push_back(ag.type);
        }
        const Shared    shared = sharedBy(q.session);
        const TaskList* tasks  = tasksOf(f_.scene, q.session);
        std::vector<Row> rows;
        for (const Row& r : s.rows)
            if (!r.text.empty())
                rows.push_back(r);
        const auto have   = static_cast<int>(rows.size());
        const auto names  = wrap(m, Font::GillBold, name, s.name, w, 2);
        const bool asks   = s.state == State::NeedsYou && !s.attention.empty();

        // What finds room, the most important first.
        float      left = h - nameL;
        const auto take = [&](bool wanted, float high) {
            if (!wanted || left < high)
                return false;
            left -= high;
            return true;
        };
        const bool hasState = take(true, stateL);
        // The question whole if it can be: what the terminal says gives way to it.
        std::vector<Text> wants;
        if (asks && left >= askL)
            wants = wrap(m, Font::GillBold, ask, s.attention, w, std::min(static_cast<int>(left / askL), 6));
        left -= askL * static_cast<float>(wants.size());
        const bool hasFile  = take(!shared.what.empty() && shared.file, sideL);
        int        nRows    = 0;
        while (nRows < std::min(have, 2) && take(true, monoL))
            ++nRows;
        const bool hasTypes = take(!types.empty(), sideL);
        const bool two      = take(names.size() > 1, nameL);
        while (nRows < std::min(have, 3) && take(true, monoL))
            ++nRows;
        const bool hasRepo  = take(!shared.what.empty() && !shared.file, sideL);
        const Text doing    = tasks ? activeTask(*tasks) : Text();
        const bool hasTasks = take(!doing.empty(), sideL);
        while (nRows < std::min(have, 7) && take(true, monoL))
            ++nRows;

        g_.busy        = s.state == State::Working;
        const auto at  = [&](float x, float y) { return a.at(mid, x - w / 2, y - h / 2, -4.5f * k); };
        float      y   = left / 2;
        const auto put = [&](Font f, float size, float line, Col c, const Text& t, float x = 0, float most = 1e9f) {
            g_.text(f, size, at(x, y + line - size * .24f), a.x, a.y, c, t, std::min(w - x, most));
        };
        const std::vector<Text> one = two ? names : wrap(m, Font::GillBold, name, s.name, w, 1);
        for (const Text& t : one) {
            put(Font::GillBold, name, nameL, ik(1, .004f), t);
            y += nameL;
        }
        if (hasState) {
            // That it waits matters more than its share, which the ball on the arm shows too.
            const Text  p     = s.context >= 0 ? percentText(s.context) : Text();
            const float full  = p.empty() ? 0 : g_.width(Font::GillBold, state, p) + 12 * k;
            const bool  tight = s.state == State::NeedsYou &&
                                g_.width(Font::GillBold, state, stateLine(s, f_.now, false)) > w - full;
            const float used  = tight ? 0 : full;
            if (used > 0) {
                const Col warn = light > .5f ? ink(1.7f, .95f, .16f, cover) * raise : ink(.14f, .024f, .0f, cover);
                g_.text(Font::GillBold, state, at(w - used + 12 * k, y + stateL - state * .24f), a.x, a.y,
                        s.context > .8f ? warn : ik(.88f, .02f), p);
            }
            const Font f    = s.state == State::NeedsYou ? Font::GillBold : Font::Gill;
            Text       line = stateLine(s, f_.now);
            if (g_.width(f, state, line) > w - used)
                line = stateLine(s, f_.now, false);
            if (g_.width(f, state, line) > w - used && s.state == State::Awaiting)
                line = s.awaits.empty() ? stateWord(s) : s.awaits;
            if (g_.width(f, state, line) > w - used && s.state == State::NeedsYou)
                line = stateWord(s);
            put(f, state, stateL, ik(.88f, .02f), line, 0, w - used);
            y += stateL;
        }
        for (const Text& t : wants) {
            put(Font::GillBold, ask, askL, ik(1, .004f), t);
            y += askL;
        }
        const AtLevel panels(g_, f_.panelLevel(q.session));
        if (hasFile || hasRepo) {
            const Col c = !hasFile        ? ik(.70f, .035f)
                          : light > .5f ? ink(1.6f, .95f, .24f, cover) * raise
                                          : ink(.12f, .018f, .0f, cover);
            const Font  f    = hasFile ? Font::GillSemi : Font::Gill;
            const Text  tail = shared.more > 0 ? moreText(shared.more) : Text();
            const float end  = tail.empty() ? 0 : g_.width(f, side, tail) + side * .5f;
            const Text& by   = label(Label::AlsoChangedBy);
            const float gap = side * .3f, byW = g_.width(f, side, by) + gap;
            const float whoW = g_.width(f, side, shared.who), whatW = g_.width(f, side, shared.what);
            // Both names get their share of what the fixed words leave.
            const float room  = std::max(w - end - byW - gap, 0.f);
            const float whatM = std::min(whatW, std::max(room - whoW, room * .5f));
            if (room < side * 9) {
                // On a small plate the name alone. The other one shows the same in the same color.
                put(f, side, sideL, c, shared.what, 0, w - end);
            } else {
                put(f, side, sideL, c, shared.what, 0, whatM + .5f);
                put(f, side, sideL, c, by, whatM + gap, byW);
                put(f, side, sideL, c, shared.who, whatM + gap + byW, room - whatM + .5f);
            }
            if (!tail.empty())
                put(f, side, sideL, c, tail, w - end + side * .5f);
            y += sideL;
        }
        if (hasTypes) {
            float x = 0;
            for (const Text& t : types) {
                if (x > 0 && w - x < side * 3)
                    break;
                put(Font::Gill, side, sideL, ik(.72f, .03f), t, x);
                x += g_.width(Font::Gill, side, t) + side * .8f;
            }
            y += sideL;
        }
        if (hasTasks) {
            const Text done = doneText(*tasks);
            put(Font::Gill, side, sideL, ik(.88f, .02f), done);
            put(Font::Gill, side, sideL, ik(.72f, .03f), doing, g_.width(Font::Gill, side, done) + side * .5f);
            y += sideL;
        }
        if (nRows > 0)
            terminal(f_, rows, at(0, y + monoL - mono * .30f), a.x, a.y, w, mono, monoL, nRows,
                     {ik(.97f, .006f), ik(.77f, .02f), ik(.56f, .036f)});
        g_.busy = false;
        g_.claim(mid, a.x, a.y, w / 2 + 6 * k, (h - left) / 2 + 2 * k);
    }

    static Text activeTask(const TaskList& t)
    {
        if (t.life.goneMs)
            return {};
        for (const Todo& q : t.items)
            if (q.state == TodoState::Active)
                return q.text;
        return {};
    }

    // --------------------------------------------------------------- messages
    // A slip of paper. It opens on a clip under the sender, and folds up on its way through
    // the gaps between the plates, because the words of other plates are to stay free. In
    // the lane under a row nothing is in its way: there it sails open.

    const Leaf* leafOf(int i) const
    {
        for (const Leaf& q : leaves_)
            if (q.session == i)
                return &q;
        return nullptr;
    }
    int rowOf(const Leaf& q) const
    {
        const int slot = f_.layout.session(session(q.session).key)->rows;
        return slot < plan_.n ? plan_.slots[static_cast<std::size_t>(slot)].row : 0;
    }

    void slips()
    {
        const std::vector<Flying> all = flying(f_, 2.8f);
        if (all.empty())
            return;
        // At rest, so that the way is the same from frame to frame.
        std::vector<Block> blocks;
        for (const Leaf& q : leaves_) {
            const Place& p = *f_.layout.session(session(q.session).key);
            const float  more = q.grown() / 2;
            blocks.push_back({p.x, p.y + (kMid + more) * p.v[0], (kTextW / 2 + 14) * p.v[0] + 8,
                              (kTextH / 2 + 8 + more) * p.v[0] + 8});
        }
        for (std::size_t i = 0; i < all.size(); ++i)
            slip(all, i, blocks);
    }

    void slip(const std::vector<Flying>& all, std::size_t index, const std::vector<Block>& blocks)
    {
        const Flying& v  = all[index];
        const Leaf *  qa = leafOf(v.q.from), *qb = leafOf(v.q.to);
        if (!qa || !qb)
            return;
        const auto seconds = [](const Flying& o) { return static_cast<float>(o.q.age) / 1000; };
        const float age    = seconds(v), landed = age - kFlyMs / 1000.f;
        const float there  = std::min(qa->there, qb->there);

        // One slip at a place: the older one makes room for the newer one.
        float shut = 0, crowd = rowOf(*qa) == rowOf(*qb) ? 0.f : 1.f;
        for (std::size_t j = 0; j < all.size(); ++j) {
            const Flying& o = all[j];
            if (j == index || !leafOf(o.q.from) || !leafOf(o.q.to))
                continue;
            const bool  newer = o.q.age < v.q.age || (o.q.age == v.q.age && j > index);
            const float old   = seconds(o);
            if (newer && o.q.to == v.q.to)
                shut = std::max(shut, ease((old - kFlyMs / 1000.f + .35f) / .3f));
            if (newer && (o.q.from == v.q.to && landed > -.3f))
                shut = std::max(shut, ease(old / .25f));
            if (newer && o.q.from == v.q.from && landed < -.3f)
                shut = std::max(shut, ease(old / .2f));
            for (const int x : {o.q.from, o.q.to})
                if (rowOf(*leafOf(x)) == rowOf(*qa))
                    crowd = std::max(crowd, newer ? ease(old / .3f) : 1.f);
        }
        const float leave = in3((landed - 2.2f) / .55f);
        const float grown = over(v.time.charge, 1.3f) * (1 - leave) * there * (landed > 0 ? 1 - shut : 1);
        if (grown <= .03f)
            return;

        // In front of everything, also of a plate that has come forward. What is nearer looks
        // larger, so the slip is made smaller by as much.
        constexpr float kNear = -270, kLens = (kDist + kNear) / kDist;

        const float k    = plan_.size, big = std::clamp(k, .92f, 1.5f);
        const float size = std::max(22 * big, least_ * 1.1f), line = size * 1.18f;
        float       w    = std::min(486 * std::max(big, size / 22), std::max(plan_.pitch - 34, 260.f));
        const int   most = std::clamp(static_cast<int>((205 * k - 24) / line), 1, 3);
        // Of one whose words are not known the slip says who sent it.
        const bool  known = !v.m->words.empty();
        const Font  font  = known ? Font::Gill : Font::GillBold;
        const auto  words = wrap(g_.metrics(), font, size, known ? v.m->words : session(v.q.from).name, w - size * 2, most);
        const float h     = size * 1.15f + line * std::max(static_cast<float>(words.size()), 1.f);
        if (words.size() < 2)
            w = std::min(w, std::max(words.empty() ? 0.f : g_.width(font, size, words[0]) + size * 2.1f, size * 7));

        const auto spot = [&](const Leaf& q) {
            const Place& p = *f_.layout.session(session(q.session).key);
            const float  x = std::clamp(p.x, -f_.W / 2 + w / 2 + 130, f_.W / 2 - w / 2 - 96);
            const float  y = std::min(p.y + (kLane + 26 * q.open + q.grown()) * p.v[0], f_.H / 2 - h - 40);
            return V3{x, y + h / 2, 0};
        };
        const V3    a = spot(*qa), b = spot(*qb);
        // Along one row it may stay open all the way, and needs its whole size free.
        std::vector<Block> round = blocks;
        if (rowOf(*qa) == rowOf(*qb))
            for (Block& o : round) {
                o.hw += w / 2;
                o.hh += h / 2 - 8;
            }
        const Way   way = wayAround(round, a, b, 26, 90);
        const float u   = v.time.head;
        // Folded where the way leaves the lanes.
        const float edge = std::min(.30f, 260 / std::max(way.length, 1.f));
        const float mid  = std::min(smooth(0, edge, u), smooth(1, 1 - edge, u));
        const float wide = (1 - std::max(crowd * mid, landed < 0 ? shut : 0.f)) * lerp(.2f, 1, sat(grown));

        V3          p    = plan_.turned(way.at(u), turn());
        const float lens = (kDist + kNear) / (kDist + p.z);
        p                = {p.x * lens, p.y * lens, kNear};

        const float side = b.x > a.x ? 1.f : -1.f;
        const float fly  = std::sin(sat(v.time.launch / 1.5f) * kPi) * (landed < 0 ? 1.f : 0.f);
        const Axes  q    = Axes{{kLens, 0, 0}, {0, kLens, 0}, {0, 0, kLens}}
                            .turned(kX, 1.4f * (1 - sat(grown)) + .16f * fly * wave(f_.t, .9f) + .22f * ringing(landed, 1.6f, 2.2f))
                            .turned(kY, -side * .22f * fly)
                            .turned(kZ, side * (.05f * fly - .035f * ringing(landed, 1.3f, 1.8f)));
        const AtLevel level(g_, 1);
        const float   thin  = lerp(.12f, 1, wide), deep = std::sqrt(std::max(1 - thin * thin, 0.f)) * 34;
        const Mat     paper{.color = hex(0xf4f0e6), .rough = .9f, .soft = .3f, .kind = Paper};
        s_.sheet(33, 3, paper, [&](float x, float y) {
            const float s = x - .5f, fold = std::fabs(std::remainder(x * 4, 2.f));
            return q.at(p, s * w * thin, (y - .5f) * h, 3 + 26 * s * s * (.4f + fly) * wide + deep * fold);
        });
        const float held = landed >= 0 ? 1 : 1 - sat(v.time.launch / .15f);
        if (held > .05f) {
            const Leaf& o = landed >= 0 ? *qb : *qa;
            hang(s_, o.at + V3{0, (404 + 26 * o.open + o.grown()) * o.size, -8}, q.at(p, 0, -h / 2 + 5, 1), std::max(1.4f, fine_) * held);
        }
        const float read = smooth(.86f, 1, wide);
        if (read > .01f) {
            for (std::size_t j = 0; j < words.size(); ++j)
                g_.text(font, size, q.at(p, size - w / 2, -h / 2 + size * 1.32f + line * static_cast<float>(j), -4 - 4 * fly),
                        q.x, q.y, ink(.004f, .004f, .006f, read), words[j], w - size * 2);
            g_.claim(q.at(p, 0, 0, -4 - 4 * fly), q.x, q.y, w / 2 - size * .8f, h / 2 - size * .2f);
        }
    }

    void dust()
    {
        Emitter e;
        e.at       = {500, 0, 150};
        e.spreadX  = {1200, 0, 0};
        e.spreadY  = {0, 900, 0};
        e.depth    = 700;
        e.velocity = {-6, 7, 0};
        e.wander   = 70;
        e.count    = 260;
        e.life     = 17;
        e.size     = 1.5f;
        e.sizeEnd  = 1.2f;
        e.color    = {.30f, .28f, .25f, 0};
        e.colorEnd = {.2f, .19f, .17f, 0};
        g_.emit(e);
    }

    Frame&                  f_;
    Solids&                 s_;
    Canvas&                 g_;
    const std::vector<Beat> all_;
    const std::vector<Dress> dress_;
    Plan                    plan_;
    float                   least_ = 14, fine_ = 1;
    std::vector<Leaf>       leaves_;
};

void draw(Frame& f) { Mobile(f).draw(); }

} // namespace

const Look kCounterpoise{"counterpoise", L"Counterpoise", kSize, layout, draw, {}, {.solid = kSolid_counterpoise, .glass = kGlass_counterpoise}};

} // namespace cx::wet
