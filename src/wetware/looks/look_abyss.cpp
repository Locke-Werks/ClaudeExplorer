#include "draw/core.h"
#include "draw/motion.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBg_abyss.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <span>

// Abyss: every session is a medusa hanging in deep water. Each call of its last
// hour is a bead that sinks down its strands, its panels are plates of glass on
// tethers beside it, and its subagents are young ones next to their own plates.
// bg_abyss.hlsl paints the water and the flesh of the bells.
namespace cx::wet {
namespace {

constexpr Col kPearl{.86f, .95f, 1.0f};
constexpr Col kSea{.10f, .86f, .62f};
constexpr Col kBlue{.30f, .55f, 1.0f};
constexpr Col kCoral{1.0f, .40f, .62f};
constexpr Col kLilac{.52f, .56f, 1.0f};
constexpr Col kSlate{.34f, .46f, .56f};   // plates of a session that needs you
constexpr Col kAmber{1.0f, .50f, .10f};

// All depths and distances are for a picture 2940 pixels wide and grow with it,
// so that the perspective is the same on every monitor.
constexpr float kWide = 2940;
constexpr float kDist = 2600;   // of the camera

// The camera drifts on a circle at even speed, this far from its middle. The layout
// leaves as much room.
constexpr float  kDrift = 48;
constexpr double kRound = 25;   // seconds
constexpr Sway   kSway{0, 0, 0, kDrift, kDrift, 0};

constexpr PanelSize kSize{.terminalW    = 424,
                          .agentW       = 346,
                          .workW        = 368,
                          .tasksW       = 368,
                          .text         = 14.5f,
                          .line         = 19,
                          .head         = 34,
                          .terminalRows = 9,
                          .idleRows     = 5,
                          .agentRows    = 6,
                          .workRows     = 5,
                          .taskRows     = 12};

constexpr float kName  = 62;    // height of name and state above the first plate
constexpr float kGap   = 16;
constexpr float kYoung = 40;    // from a subagent's plate to the middle of its medusa

// How plates are turned: away from the animal, a little rolled, and a slow sway.
constexpr float kTiltSway = .015f, kRollSway = .003f, kBob = 3;
float tiltOf(Key k, float side) { return -side * (.07f + .06f * h01(k + 3)); }
float rollOf(Key k) { return .010f * (h01(k + 2) * 2 - 1); }

// Where a point of the picture plane has to be to look the same at depth z.
V3 deep(V3 p, float z, float dist)
{
    const float k = (dist + z) / dist;
    return {p.x * k, p.y * k, z};
}

// What a session's Place holds in v, all relative to the middle of its rim, which
// is at x and y.
enum { kR, kSide, kLaneX, kStrand, kLabelX, kLabelY, kLane };

// ------------------------------------------------------------------- places

struct Plate {
    std::size_t wanted = 0;
    float       hw = 0, hh = 0;   // on the picture plane, however it sways
    bool        agent = false;
    Key         key   = 0;
    float       x = 0, y = 0;
};

struct Animal {
    std::size_t        at = 0;   // into LayoutTask::sessions
    Key                key = 0;
    float              size = 1;   // of its bell, from its calls
    std::vector<Plate> plates;
};

// The picture in look units.
struct Water {
    float W = 0, H = 0;
    float view = 1;          // look units in a pixel of the picture 2940 wide
    float dist = 0;
    float swayX = 0, swayY = 0;   // what the camera moves things at the edge
    float stream = 0;        // height
    float top = 0, streamTop = 0, bottom = 0;   // where text may be
    float slot = 0;          // width that a plate takes with its gap
};

Water waterOf(const LayoutTask& task, float K)
{
    Water w;
    w.W         = task.W / K;
    w.H         = task.H / K;
    w.view      = task.W / kWide / K;
    w.dist      = kDist * w.view;
    w.swayX     = w.W * w.W * kSway.yaw / 4 / w.dist + kSway.x * w.view + w.W / 2 * kSway.z / kDist;
    w.swayY     = w.W * w.H * kSway.pitch / 4 / w.dist + kSway.y * w.view + w.H / 2 * kSway.z / kDist;
    w.stream    = task.streamH() / K;
    w.top       = -w.H / 2 + 12 + w.swayY;
    w.streamTop = -w.H / 2 + w.stream + 6 + w.swayY;
    w.bottom    = w.H / 2 - 12 - w.swayY;
    return w;
}

// Half the size of a plate on the picture plane wherever it is and however it
// sways: the edge turned to the viewer lands further out.
void sizeUp(Plate& p, const Wanted& w, const Water& in)
{
    const float tilt = std::sin(.13f + kTiltSway), roll = .010f + kRollSway;
    const float near = w.w / 2 * tilt / in.dist;
    p.hw = w.w / 2 * (1 + near) + near * in.W * .42f + w.h / 2 * roll + 2 * in.view;
    p.hh = w.h / 2 * (1 + near) + near * in.H * .36f + w.w / 2 * roll + kBob + in.view;
}

float bellSize(std::size_t calls)
{
    return .46f + .54f * std::min(1.f, std::log2(1.f + calls) / std::log2(301.f));
}

// One column of water. Each animal in it has a cell of the whole width: the bell
// and its strands on one side, up to `lanes` lanes of plates on the other.
struct Column {
    float              x0 = 0, x1 = 0, top = 0;
    int                lanes = 1;
    float              insetL = 0, insetR = 0;   // where plates may not go
    std::vector<int>   animals;
    float              used = 0;
};

struct Cell {
    float side = 1;
    int   lanes = 1;
    float lane = 0, laneX = 0;   // width and middle of the lane of the animal
    float R = 0, rimX = 0, rimY = 0;   // rimY and the rest from the top of the cell
    float labelX = 0, labelY = 0;
    float beside = 0;            // where the lanes further out start
    float bottom = 0;            // of the lowest plate
    float need   = 0;            // height
};

Cell cellFor(const Animal& a, const Column& c, float side, float big, const Water& in)
{
    Cell q;
    q.side  = side;
    q.lanes = std::clamp(static_cast<int>(a.plates.size()), 1, c.lanes);

    const float inset  = side > 0 ? c.insetR : c.insetL;
    const float plates = q.lanes * in.slot;
    q.lane             = c.x1 - c.x0 - inset - plates - 8;
    // It may hang over its first plate, but not over the whole name.
    q.R = std::min(big * a.size, (q.lane + .3f * in.slot) / 2.12f);

    // One with few plates in a wide column stays together, somewhere in it.
    float x0 = c.x0, x1 = c.x1;
    if (const float spare = q.lane - std::max(3.2f * q.R, 270 * in.view); spare > 0) {
        const float share = .3f + .4f * h01(a.key + 11);
        x0 += spare * share;
        x1 -= spare * (1 - share);
        q.lane -= spare;
    }
    if (side > 0) {
        q.laneX  = x0 + q.lane / 2 + 8 * in.view;
        q.rimX   = std::max(q.laneX, x0 + q.R * 1.06f + 8);
        q.labelX = x1 - inset - plates;
    } else {
        q.laneX  = x1 - q.lane / 2 - 8 * in.view;
        q.rimX   = std::min(q.laneX, x1 - q.R * 1.06f - 8);
        q.labelX = x0 + inset + (q.lanes - 1) * in.slot;
    }
    // It swims about its place, and the camera drifts: neither may cut it at the edge.
    const float most = in.W / 2 - in.swayX - q.R * 1.12f - 24 * in.view;
    q.rimX           = std::clamp(q.rimX, std::min(-most, 0.f), std::max(most, 0.f));

    // Beside the bell if there is room, else below its rim.
    const bool shoulder = q.R * 2.1f < q.lane;
    q.rimY              = 30 * in.view + q.R * 1.22f;
    q.labelY            = q.rimY + q.R * (shoulder ? -.72f : .22f);
    const float reach   = std::fabs(q.rimX - (side > 0 ? x0 : x1)) + q.R * 1.12f;
    q.beside            = reach < q.lane + in.slot ? 8 : q.labelY;
    return q;
}

// The side for the plates, `wish` unless that leaves the animal too little water.
float sideIn(const Column& c, float wish, const Water& in)
{
    const float room  = c.x1 - c.x0 - c.lanes * in.slot - 180 * in.view;
    const float here  = wish > 0 ? c.insetR : c.insetL;
    const float other = wish > 0 ? c.insetL : c.insetR;
    return here > room && other < here ? -wish : wish;
}

// Puts the plates into the lanes, each at the end of the shortest one. `open`
// spreads them by up to that much each, down to `floor`.
void stack(Cell& q, std::vector<Plate>& plates, const Water& in, float open = 0, float floor = 0)
{
    std::array<float, 4> y{};
    std::array<int, 4>   count{};
    std::vector<int>     lane(plates.size());
    y.fill(q.beside);
    y[0] = q.labelY + kName;
    for (std::size_t i = 0; i < plates.size(); ++i) {
        int best = 0;
        for (int l = 1; l < q.lanes; ++l)
            if (i > 0 && y[static_cast<std::size_t>(l)] < y[static_cast<std::size_t>(best)] - 1)
                best = l;
        lane[i] = best;
        y[static_cast<std::size_t>(best)] += 2 * plates[i].hh + kGap;
        ++count[static_cast<std::size_t>(best)];
    }
    q.bottom = *std::max_element(y.begin(), y.begin() + q.lanes) - kGap;
    if (floor <= 0)
        return;

    std::array<float, 4> more{};
    for (std::size_t l = 0; l < y.size(); ++l)
        more[l] = count[l] ? std::clamp((floor - y[l] + kGap) / count[l], 0.f, open) : 0;
    y.fill(q.beside);
    y[0] = q.labelY + kName;
    for (std::size_t i = 0; i < plates.size(); ++i) {
        Plate&      p    = plates[i];
        const auto  l    = static_cast<std::size_t>(lane[i]);
        const float left = q.labelX + q.side * lane[i] * in.slot;
        const float free = in.slot - kGap - 2 * p.hw;
        const float to   = p.agent ? (q.side > 0 ? 1.f : 0.f) : .15f + .7f * h01(p.key + 7);
        p.x              = left + p.hw + free * to;
        p.y              = y[l] + p.hh;
        y[l] += 2 * p.hh + kGap + more[l];
    }
}

struct Plan {
    float               score = -1;
    float               big   = 0;
    std::vector<Column> columns;
};

// Fills columns with these numbers of lanes, or leaves the score below 0.
Plan planFor(std::vector<Animal>& animals, const std::vector<int>& lanes, float bells, bool tight,
             const Water& in)
{
    Plan        p;
    const auto  m      = static_cast<float>(lanes.size());
    const float edge   = 22 * in.view;
    const float plates = std::accumulate(lanes.begin(), lanes.end(), 0) * in.slot;
    const float least  = (tight ? 165.f : 225.f) * in.view;
    const float lane   = std::min((in.W - 2 * edge - plates) / m, 760 * in.view);
    if (lane < least)
        return p;
    p.big = std::clamp((lane + in.slot) * .275f, 80 * in.view, 320 * in.view) * bells;

    const float right = in.W * .25f + 8;   // of the stream
    float       x     = -(lane * m + plates) / 2;
    for (const int l : lanes) {
        Column c;
        c.lanes = l;
        c.x0    = x;
        x += lane + l * in.slot;
        c.x1 = x;
        p.columns.push_back(c);
    }
    // An edge that is nearly clear of the stream moves clear of it.
    for (std::size_t j = 1; j < p.columns.size(); ++j) {
        const float by = right - p.columns[j].x0;
        if (std::fabs(by) < 90 * in.view && (std::fabs(by) < lane - least || by < 0)) {
            p.columns[j].x0 += by;
            p.columns[j - 1].x1 += by;
        }
    }
    for (Column& c : p.columns) {
        const bool clear = c.x0 >= right - 1;
        c.top            = clear ? in.top : in.streamTop;
        const float room = 12 + in.swayX;
        c.insetL = std::max({0.f, room - (c.x0 + in.W / 2), clear ? room - (c.x0 - right) : 0.f});
        c.insetR = std::max(0.f, room - (in.W / 2 - c.x1));
        if (c.x1 - c.x0 - std::min(c.insetL, c.insetR) - c.lanes * in.slot < least * .8f)
            return p;
    }

    // The tallest first, each into the column with the most water left.
    const auto need = [&](Animal& a, const Column& c) {
        // On the side with less room, so that either one fits later.
        Cell q = cellFor(a, c, sideIn(c, c.insetR > c.insetL ? 1.f : -1.f, in), p.big, in);
        stack(q, a.plates, in);
        return std::max(q.bottom, q.R * 1.45f + 190 * bells * in.view) + kGap + 6;
    };
    std::vector<std::pair<float, int>> order;
    for (std::size_t i = 0; i < animals.size(); ++i)
        order.push_back({need(animals[i], p.columns[0]), static_cast<int>(i)});
    std::stable_sort(order.begin(), order.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [unused, i] : order) {
        Column* best = nullptr;
        float   most = -1e9f, height = 0;
        for (Column& c : p.columns) {
            const float h    = need(animals[static_cast<std::size_t>(i)], c);
            const float left = in.bottom - c.top - c.used - h;
            if (left > most + 1) {
                most   = left;
                best   = &c;
                height = h;
            }
        }
        if (most < 0)
            return p;
        best->animals.push_back(i);
        best->used += height;
    }

    float slack = 1e9f;
    for (const Column& c : p.columns) {
        if (c.animals.empty())
            return p;
        slack = std::min(slack, in.bottom - c.top - c.used);
    }
    p.score = 1 + .8f * p.big / (200 * in.view) + std::min(slack / in.view, 300.f) / 2400;
    if (animals.size() > 3 && lane > 460 * in.view)
        p.score -= .4f;
    // Plates further out are harder to follow to their animal.
    p.score -= .22f * (std::accumulate(lanes.begin(), lanes.end(), 0) - m);
    p.score = std::max(p.score, .01f);
    return p;
}

// Every way to split the width: up to six columns with up to three lanes each,
// the wide ones on the right or on the left.
Plan bestPlan(std::vector<Animal>& animals, float K, const Water& in)
{
    Plan best;
    // Text keeps its size as long as it can: the bells shrink before it does.
    const float least = K > .98f ? .85f : K > .92f ? .7f : .5f;
    // One lane of plates for each is the picture. More are for one with many, for
    // few animals, and for when it would not fit otherwise.
    const bool many = std::any_of(animals.begin(), animals.end(),
                                  [](const Animal& a) { return a.plates.size() > 5; });
    const int  widest = many || animals.size() < 3 || K < .93f ? 3 : 1;
    for (const float bells : {1.f, .85f, .7f, .56f}) {
        if (bells < least)
            break;
        const int most = std::min<int>(6, static_cast<int>(animals.size()));
        for (int m = 1; m <= most; ++m) {
            std::vector<int> lanes(static_cast<std::size_t>(m), 1);
            for (;;) {
                for (int turn = 0; turn < 2; ++turn) {
                    if (turn == 1 && lanes.front() == lanes.back())
                        break;
                    std::vector<int> l = lanes;
                    if (turn == 1)
                        std::reverse(l.begin(), l.end());
                    Plan p = planFor(animals, l, bells, K < .93f, in);
                    if (p.score > best.score)
                        best = std::move(p);
                }
                // The next one of those that do not fall.
                int i = m - 1;
                while (i >= 0 && lanes[static_cast<std::size_t>(i)] == widest)
                    --i;
                if (i < 0)
                    break;
                const int v = lanes[static_cast<std::size_t>(i)] + 1;
                for (; i < m; ++i)
                    lanes[static_cast<std::size_t>(i)] = v;
            }
        }
    }
    return best;
}

Place placeOf(const Animal& a, const Cell& q, float top, float height, float slot, const Water& in)
{
    Place p;
    p.key        = a.key;
    p.x          = q.rimX;
    p.y          = top + q.rimY;
    p.z          = (60 + 200 * h01(a.key + 4)) * in.view;
    p.hw         = q.R * 1.1f;
    p.hh         = q.R;
    p.v[kR]      = q.R;
    p.v[kSide]   = q.side;
    p.v[kLaneX]  = q.laneX - q.rimX;
    p.v[kStrand] = std::clamp(height - 20 - q.rimY - q.R * .2f, q.R, q.R * 6.5f);
    p.v[kLabelX] = q.labelX - q.rimX;
    p.v[kLabelY] = q.labelY - q.rimY;
    p.v[kLane]   = std::min(q.lane, 3 * slot);
    return p;
}

void settle(Plan& plan, std::vector<Animal>& animals, const LayoutTask& task, const Water& in,
            Layout& out)
{
    const bool few = animals.size() < 4;
    out.sessions.resize(animals.size());
    for (std::size_t j = 0; j < plan.columns.size(); ++j) {
        Column& c = plan.columns[j];
        std::stable_sort(c.animals.begin(), c.animals.end(), [&](int a, int b) {
            return h01(animals[static_cast<std::size_t>(a)].key + 3) <
                   h01(animals[static_cast<std::size_t>(b)].key + 3);
        });

        const auto side = [&](std::size_t k) { return sideIn(c, (j + k) & 1 ? -1.f : 1.f, in); };

        // Neighbouring columns hang at different depths, and what is left goes to
        // the cells, more to the large ones.
        std::vector<Cell> cells;
        float             rest = in.bottom - c.top, y = c.top, shares = 0;
        for (std::size_t k = 0; k < c.animals.size(); ++k) {
            Animal& a = animals[static_cast<std::size_t>(c.animals[k])];
            Cell    q = cellFor(a, c, side(k), plan.big, in);
            stack(q, a.plates, in);
            q.need = std::max(q.bottom, q.R * 1.45f + 120 * in.view) + kGap + 6;
            rest -= q.need;
            shares += .5f + a.size;
            cells.push_back(q);
        }
        rest             = std::max(rest, 0.f);
        const float hang = std::min(rest * .34f, 210 * in.view) * (j & 1 ? 1.f : .12f);
        y += hang;
        rest -= hang;

        for (std::size_t k = 0; k < c.animals.size(); ++k) {
            Animal&     a      = animals[static_cast<std::size_t>(c.animals[k])];
            Cell&       q      = cells[k];
            const float height = q.need + rest * (.5f + a.size) / shares;
            const float floor  = height - kGap;
            q.labelY += std::min(70 * in.view, std::max(0.f, floor - q.bottom) * (few ? .9f : .45f));
            stack(q, a.plates, in, (few ? 130 : 52) * in.view, floor);

            out.sessions[a.at] = placeOf(a, q, y, height, in.slot, in);
            const float z      = (h01(a.key + 8) - .5f) * 90 * in.view;
            for (const Plate& t : a.plates) {
                Place p = placeFor(task.wanted[t.wanted]);
                p.x     = t.x;
                p.y     = y + t.y;
                p.z     = z;
                p.hw    = t.hw;
                p.hh    = t.hh;
                p.v[0]  = q.side;
                out.panels.push_back(p);
            }
            y += height;
        }
    }
}

// Everything keeps its place, and new plates look for one near their animal. They
// may hide strands, but no bell.
bool addTo(const Layout& previous, const std::vector<Animal>& animals, const LayoutTask& task,
           const Water& in, Layout& out)
{
    Room room;
    room.W      = in.W - 2 * in.swayX;
    room.H      = in.H;
    room.top    = in.streamTop + in.H / 2;
    room.margin = 12 + in.swayY;
    room.gap    = kGap;

    std::vector<Box> boxes;
    const auto       fixed = [&](float x, float y, float hw, float hh) {
        Box b;
        b.x     = x;
        b.y     = y;
        b.hw    = hw;
        b.hh    = hh;
        b.fixed = true;
        boxes.push_back(b);
    };
    std::vector<int> name(animals.size());
    for (const Animal& a : animals) {
        const Place& p = *previous.session(a.key);
        name[a.at]     = static_cast<int>(boxes.size());
        fixed(p.x + p.v[kLabelX] + kSize.terminalW / 2, p.y + p.v[kLabelY] + 26,
              kSize.terminalW / 2 + 4, 28);
        fixed(p.x, p.y - p.v[kR] * .45f, p.v[kR] * 1.05f, p.v[kR] * .75f);
        out.sessions.push_back(p);
    }

    struct Fresh {
        std::size_t box, panel;
        float       shift;
    };
    std::vector<Fresh> fresh;
    for (const Animal& a : animals) {
        const Place& s    = *previous.session(a.key);
        const float  side = s.v[kSide] < 0 ? -1.f : 1.f;
        float        low  = s.y + s.v[kLabelY] + kName;
        float        z    = (h01(a.key + 8) - .5f) * 90 * in.view;
        for (const Plate& t : a.plates)
            if (const Place* p = previous.panel(t.key)) {
                low = std::max(low, p->y + p->hh + kGap);
                z   = p->z;
            }
        for (const Plate& t : a.plates) {
            const Wanted& w = task.wanted[t.wanted];
            if (const Place* p = task.kept(w)) {
                const float young = t.agent ? kYoung * p->v[0] : 0;
                fixed(p->x - young * .9f, p->y, p->hw + std::fabs(young) * .9f, p->hh);
                out.panels.push_back(*p);
                continue;
            }
            Place p = placeFor(w);
            p.z     = z;
            p.hw    = t.hw;
            p.hh    = t.hh;
            p.v[0]  = side;
            p.x     = s.x + s.v[kLabelX] + kSize.terminalW / 2;
            p.y     = low + t.hh;
            // One that grew stays under its title.
            if (const Place* was = previous.panel(w.key)) {
                p.v[0] = was->v[0];
                p.x    = was->x;
                p.y    = was->y + (w.h - was->h) / 2;
            }
            const float young = t.agent ? kYoung * p.v[0] : 0;
            Box         b;
            b.x     = p.x - young * .9f;
            b.y     = p.y;
            b.hw    = p.hw + std::fabs(young) * .9f;
            b.hh    = p.hh;
            b.owner = name[a.at];
            fresh.push_back({boxes.size(), out.panels.size(), young * .9f});
            boxes.push_back(b);
            out.panels.push_back(p);
        }
    }
    const int homeless = pack(boxes, room);
    for (const Fresh& n : fresh) {
        out.panels[n.panel].x = boxes[n.box].x + n.shift;
        out.panels[n.panel].y = boxes[n.box].y;
    }
    return homeless == 0;
}

bool layout(LayoutTask& task, Layout& out)
{
    const std::size_t n = task.sessions.size();
    if (n == 0) {
        out.scale = task.fitScale(1, .5f, 1.16f);
        return true;
    }

    float area = 0;
    for (const Wanted& w : task.wanted)
        area += (w.w + 50) * (w.h + 26);
    area += n * 60'000.f;
    out.scale      = task.previous ? task.previous->scale
                                   : task.fitScale(area, .95f, n < 3 ? 1.42f : 1.16f);
    const float K  = out.scale;
    Water       in = waterOf(task, K);

    std::vector<Animal> animals(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto     index = task.sessions[i];
        const Session& s     = task.scene.sessions[static_cast<std::size_t>(index)];
        Animal&        a     = animals[i];
        a.at                 = i;
        a.key                = s.key;
        a.size               = bellSize(s.calls.size());

        const auto add = [&](std::size_t j) {
            Plate p;
            p.wanted = j;
            p.key    = task.wanted[j].key;
            p.agent  = task.wanted[j].kind == PanelKind::Agent;
            sizeUp(p, task.wanted[j], in);
            in.slot = std::max(in.slot, 2 * p.hw + (p.agent ? 2 * kYoung : 0) + kGap);
            a.plates.push_back(p);
        };
        // What a subagent runs comes right after it, the rest as it is.
        const auto theirs = [&](const Wanted& w) {
            return w.session == index && !(w.kind == PanelKind::Work && w.agent >= 0);
        };
        std::vector<bool> taken(task.wanted.size());
        for (std::size_t j = 0; j < task.wanted.size(); ++j) {
            if (!theirs(task.wanted[j]))
                continue;
            add(j);
            taken[j] = true;
            for (std::size_t k = 0; k < task.wanted.size(); ++k) {
                const Wanted& w = task.wanted[k];
                if (task.wanted[j].kind == PanelKind::Agent && w.kind == PanelKind::Work &&
                    w.session == index && w.agent == task.wanted[j].index) {
                    add(k);
                    taken[k] = true;
                }
            }
        }
        for (std::size_t j = 0; j < task.wanted.size(); ++j)
            if (task.wanted[j].session == index && !taken[j])
                add(j);
    }
    in.slot = std::max(in.slot, kSize.terminalW + kGap);

    if (task.previous)
        return addTo(*task.previous, animals, task, in, out);

    Plan       plan = bestPlan(animals, K / task.ui, in);
    const bool fits = plan.score > 0;
    if (!fits) {
        // Something to draw all the same: one column for each.
        plan.columns.clear();
        plan.big = 90 * in.view;
        for (std::size_t i = 0; i < n; ++i) {
            Column c;
            c.x0  = -in.W / 2 + in.W * i / n;
            c.x1  = -in.W / 2 + in.W * (i + 1) / n;
            c.top = in.streamTop;
            c.animals.push_back(static_cast<int>(i));
            plan.columns.push_back(c);
        }
    }
    settle(plan, animals, task, in, out);
    return fits;
}

// ------------------------------------------------------------------ anatomy

constexpr int   kStrands = 15;
constexpr float kLag     = 2.6f;    // seconds that the end of a strand is behind the bell
constexpr float kLip     = .20f;    // how far the rim is open to the viewer
constexpr float kCurl    = 1.8326f; // the dome curls in to 105 degrees
constexpr float kSqueeze = .30f;    // how much narrower a stroke makes the rim

// Phases of slow waves. The clock runs for weeks, so it is taken modulo a turn
// before it becomes a float.
struct Clock {
    double t = 0;
    float  operator()(double rate) const { return static_cast<float>(std::fmod(t * rate, 2 * 3.14159265358979)); }
    float  part(double period, float phase) const
    {
        const double x = t / period + phase;
        return static_cast<float>(x - std::floor(x));
    }
};

float fract(float x) { return x - std::floor(x); }

// A quick squeeze and a long glide, p from 0 to 1.
float stroke01(float p) { return p < .24f ? ease(p / .24f) : 1 - ease((p - .24f) / .76f); }

struct Bell {
    V3    c, side, up;     // the middle of the rim
    float R = 0, con = 0;  // how far it is contracted: 1 a hard stroke, below 0 slack

    // A circle around the axis, from the crown (0) to the rim (1).
    struct Ring {
        float r = 0, h = 0;
    };
    Ring ring(float s) const
    {
        const float th = s * kCurl;
        return {R * std::pow(std::max(std::sin(th), 1e-4f), .9f) * (1 - kSqueeze * con * s * s),
                R * 1.02f * (1 + .22f * con) * (std::cos(th) + .2588f) / 1.2588f};
    }
    // On it, by sine and cosine of the angle. 0 faces the viewer.
    V3 at(const Ring& q, float sn, float cs) const
    {
        return c + side * (q.r * sn) + up * (q.h - q.r * cs * kLip);
    }
    V3 at(float a, float s) const { return at(ring(s), std::sin(a), std::cos(a)); }
};

Bell bellAt(V3 c, float R, float lean, float con)
{
    return {c, {std::cos(lean), std::sin(lean), 0}, {std::sin(lean), -std::cos(lean), 0}, R, con};
}

// Something struck the animal. Light starts at one place of the bell and runs on
// through ribs, membrane and strands: what is hit shows what it is made of.
struct Strike {
    float h = 0, v = 1;   // where, along its side and up its axis, in radii of the bell
    float age = 0, power = 1;
    int   strand = -1;    // the one it runs on into, below 0 for all of them

    float at(float x, float y) const
    {
        const float dx = x - h, dy = y - v;
        const float d = std::sqrt(dx * dx + dy * dy), f = (d - 3.4f * age) / .30f;
        return power * (std::exp(-f * f - 1.9f * age) + .5f * std::exp(-6 * age - 1.3f * d));
    }
    float down(float u, int j) const
    {
        const float f = (u - 1.5f * (age - .16f)) / .09f;
        if (f > 3 || f < -3)
            return 0;
        return power * std::exp(-f * f - 1.3f * age) * (strand < 0 || strand == j ? 1.f : .12f);
    }
};

// Red comes over an animal from the rim, and its own color comes back from the crown.
// Both distances are 1 for the height of the bell.
struct Alarm {
    float red = 0, back = 0;

    float at(float fromRim, float fromCrown) const
    {
        return sat((red - fromRim) / .18f) * (1 - sat((back - fromCrown) / .18f));
    }
};

// How a bell is lit.
struct Flesh {
    Col   body, edge;    // without the red
    float light = 1;
    float organ = 0;
    float rim   = -1;    // share of the rim that glows, below 0 for none
    float need  = 0;     // 1 when it is red, and no other color may play
    float dots  = 0;     // 1 when the rim is dotted
    bool  young = false;
    Alarm alarm;
    float flow = 0;      // light that runs down the ribs of one that works
    float gone = 0;      // share of it that has come apart
    std::span<const Strike> strikes;

    Col bodyAt(float s) const { return mix(body, kRed, alarm.at(1 - s, s)); }
    Col edgeAt(float s) const { return mix(edge, Col{1, .10f, .08f}, alarm.at(1 - s, s)); }
    float struck(float h, float v) const
    {
        float sum = 0;
        for (const Strike& q : strikes)
            sum += q.at(h, v);
        return std::min(sum, 1.4f);
    }
    // Its pieces go one by one.
    float whole(int piece) const
    {
        return gone <= 0 ? 1.f : sat((h01(static_cast<std::uint64_t>(piece) + 77) - gone * 1.2f) / .15f + 1);
    }
};

void drawBell(Canvas& g, const Bell& b, const Flesh& k, const Clock& ck, float view, float px)
{
    const float w     = std::clamp(b.R / 150 / view, .45f, 1.7f) * view;
    const int   ribs  = k.young ? 9 : 26;
    const int   steps = std::clamp(static_cast<int>(px / 15), 4, 11);

    std::array<Bell::Ring, 12> down;
    std::array<Col, 12>        inner, outer;
    for (int j = 0; j <= steps; ++j) {
        const auto  i = static_cast<std::size_t>(j);
        const float s = .10f + .90f * j / steps;
        down[i]  = b.ring(s);
        inner[i] = k.bodyAt(s);
        outer[i] = k.edgeAt(s);
    }
    const float run = ck(2.1) / kTau;
    for (int i = 0; i < ribs; ++i) {
        const float a = kTau * (i + .5f) / ribs, sn = std::sin(a), cs = std::cos(a);
        const float out = std::fabs(sn);
        const float f = k.light * (cs > 0 ? .26f : .08f) * (.40f + .9f * out * out);
        // Light at a joint: its own, what runs down the rib, and what struck.
        const auto light = [&](int j, float& hot) {
            const Bell::Ring& q = down[static_cast<std::size_t>(j)];
            const float       s = static_cast<float>(j) / steps;
            float             l = f * (.25f + .75f * s);
            if (k.flow > 0)
                l *= 1 + 2.6f * k.flow * std::max(0.f, 1 - 5 * std::fabs(fract(run - .8f * s + (i % 3) * .06f) - .5f));
            hot = k.strikes.empty() ? 0 : k.struck(q.r * sn / b.R, (q.h - q.r * cs * kLip) / b.R) * (cs > 0 ? 1.f : .4f);
            return l + .85f * hot;
        };
        float hot0 = 0, l0 = light(0, hot0);
        V3    p = b.at(down[0], sn, cs);
        for (int j = 1; j <= steps; ++j) {
            const auto  t = static_cast<std::size_t>(j);
            const V3    q = b.at(down[t], sn, cs);
            float       hot1 = 0;
            const float l1 = light(j, hot1), on = k.whole(i * 12 + j);
            const Col   c = mix(mix(inner[t], outer[t], out), mix(outer[t], kPearl, .25f), sat(hot1));
            g.line(p, q, (1.5f + 1.3f * hot0) * w, (1.5f + 1.3f * hot1) * w, c, l0 * on, l1 * on);
            p    = q;
            l0   = l1;
            hot0 = hot1;
        }
    }

    // The outline of the dome, with a soft halo.
    const int around = std::clamp(static_cast<int>(px / 7), 8, 20);
    for (const float side : {-1.f, 1.f}) {
        V3 p = b.at(b.ring(0), side, 0);
        for (int j = 1; j <= around; ++j) {
            const float      s = static_cast<float>(j) / around;
            const Bell::Ring r = b.ring(s);
            const V3         q = b.at(r, side, 0);
            const float hot = k.strikes.empty() ? 0 : k.struck(side * r.r / b.R, r.h / b.R);
            const float on  = k.whole(j + (side > 0 ? 400 : 440)), l = (k.light * .80f + .7f * hot) * on;
            g.line(p, q, (2.2f + hot) * w, (2.2f + hot) * w, k.edgeAt(s), l, l);
            const float halo = (k.light + .8f * hot) * .055f * on;
            g.line(p, q, 13 * w, 13 * w, k.bodyAt(s), halo, halo);
            p = q;
        }
    }

    // Four soft lobes lying flat under the crown. They only rock: turned by an
    // eighth they would line up as two eyes. The young have none for that reason.
    const Col organ = mix(mix(k.body, kCoral, .75f), kRed, k.alarm.at(.5f, .5f));
    const V3  mid   = b.c + b.up * (b.R * .50f);
    if (!k.young) {
        for (int i = 0; i < 4; ++i) {
            const float a = kTau * i / 4 + .24f * std::sin(ck(.23) + 1);
            const float r = b.R * .36f * (1 - .22f * b.con);
            const float near = .75f + .25f * std::cos(a);
            const V3    o = mid + b.side * (r * std::sin(a)) - b.up * (r * std::cos(a) * .42f);
            g.glow(o, b.R * .27f, organ * (k.organ * .55f * near), 1.5f, .62f);
            g.glow(o, b.R * .12f, mix(organ, kPearl, .35f * (1 - k.need)) * (k.organ * .45f * near),
                   1.4f, .62f);
        }
    }
    g.glow(mid - b.up * (b.R * .22f), b.R * .42f, organ * (k.organ * .22f), 2, 1.2f);

    // The rim. Light fills it from left to right, front and back together.
    const Bell::Ring lip = b.ring(1);
    const auto       rim = [&](float u, bool front) {
        const float a    = -kPi / 2 + kPi * u;
        const float wave = b.R * (front ? .035f : .02f) * std::fabs(std::sin(u * kPi * 9));
        return b.at(lip, std::sin(a), front ? std::cos(a) : -std::cos(a)) - b.up * wave;
    };
    const int parts = k.young ? 18 : std::clamp(static_cast<int>(px / 3.2f) & ~1, 28, 54);
    const Col body  = k.bodyAt(1), edge = k.edgeAt(1);
    const Col hot   = mix(mix(edge, kPearl, .6f * (1 - k.need)), kAmber,
                          (1 - k.need) * ease((k.rim - .78f) / .04f));
    const float bright = std::max(k.light, .5f * std::min(1.f, k.light * 3)) * (1 - sat(k.gone * 2));
    for (const bool front : {false, true}) {
        const float far = front ? 1.f : .32f;
        V3          p   = rim(0, front);
        for (int j = 0; j < parts; ++j) {
            const float u0 = static_cast<float>(j) / parts;
            const V3    q  = rim((j + 1.f) / parts, front);
            // The dots come one after the other, from the left.
            const float on = far * (j & 1 ? 1 - sat(k.dots * 2 - u0) : 1.f) * k.whole(j + 500);
            if (on > .01f) {
                const float struck =
                    k.strikes.empty() ? 0 : k.struck(std::sin(-kPi / 2 + kPi * u0) * lip.r / b.R, front ? -.1f : .1f);
                g.line(p, q, (1.3f + 1.6f * struck) * w, (1.3f + 1.6f * struck) * w, edge,
                       (k.light * (.26f + .22f * k.dots) + .8f * struck) * on);
                if (k.rim > u0) {
                    const V3 r = mix(p, q, std::min(1.f, (k.rim - u0) * parts));
                    g.line(p, r, 3.4f * w, 3.4f * w, hot, .95f * bright * on);
                    if (front) {
                        g.glow(r, 15 * w, body * (.28f * bright * on), 2);
                        g.glow(r, 4.6f * w, hot * (1.1f * bright * on), 1.2f);
                    }
                }
            }
            p = q;
        }
    }
    if (k.rim >= 0)
        g.glow(rim(std::min(k.rim, 1.f), true), 17 * w, edge * bright, 2.4f);

    // Fine hairs along the front of the rim.
    const int   hairs = k.young ? 10 : 52, joints = px > 90 ? 4 : 2;
    const float fuzz  = k.light * .30f * (1 - k.gone);
    for (int j = 0; j < hairs; ++j) {
        const float u    = (j + .5f) / hairs;
        const float l    = b.R * (.20f + .10f * std::sin(j * 2.4f));
        const V3    root = rim(u, true);
        V3          p    = root;
        for (int i = 1; i <= joints; ++i) {
            const float v = static_cast<float>(i) / joints;
            const V3    q = root + V3{b.R * .05f * v * std::sin(ck(1.1) - v * 2.2f + u * 9), l * v, 0};
            g.line(p, q, 1.1f * w, 1.1f * w, body, fuzz * (1 - (i - 1.f) / joints), fuzz * (1 - v));
            p = q;
        }
    }
}

// Moves what was drawn since `from` away from the viewer without changing where
// it is on the screen at rest.
void sink(Canvas& g, std::size_t from, float z, float dist)
{
    const float k = (dist + z) / dist;
    z *= g.scale();
    for (std::size_t j = from; j < g.inst.size(); ++j) {
        Inst& i = g.inst[j];
        i.o     = i.o * k;
        i.o.z += z;
        i.u = i.u * k;
        if (i.type == static_cast<float>(Shape::Line)) {
            i.u.z += z;
            i.v.x *= k;
            i.v.y *= k;
        } else {
            i.v = i.v * k;
        }
    }
}

// ------------------------------------------------------------------ animals

// A hard stroke of the bell, and a blow that throws the whole animal.
struct Stroke {
    float age = 0, power = 1;
};
struct Knock {
    V3    by;        // units
    float age = 0;
    float whirl = 0;   // how much it stirs up the strands
};

// The moments of the big events, in seconds since they began.
constexpr float kUnfolds = 1.6f;    // a new one is a closed bud until then
constexpr float kLetsGo  = 1.4f;    // one that ends falls apart from here on
constexpr float kDrawnIn = .75f, kOpens = 1.55f;   // compaction
constexpr float kBeat1 = .95f, kBeat2 = 1.55f, kPulse = 2.5f;   // waiting for the user

struct Medusa {
    const Session* s     = nullptr;
    const Place*   place = nullptr;
    Key            key   = 0;
    float          there = 0;   // its presence
    float          card  = 1;   // that of its name and its plates
    // How much it is in each state. They add up to 1 and blend when it changes.
    float work = 0, need = 0, wait = 0, idle = 0;

    float R = 0, lane = 0, laneX = 0, strand = 0, z = 0;
    float heat = 0, light = 0, organ = 0, beat = 1;
    Col   body, edge;           // with the red of waiting
    Col   calm, calmEdge;       // without it
    Alarm alarm;

    // Seconds since its big moments, below 0 for none, and the room of each.
    float born = -1, gone = -1, needs = -1, wake = -1, compact = -1, rest = -1;
    float bornRoom = 1, goneRoom = 1, needsRoom = 1, wakeRoom = 1, compactRoom = 1;
    bool  wasRed = false;       // it wakes from waiting for the user
    float since = 0;            // seconds since its state changed
    float charge = 0;           // light of a message that gathers in it
    float stiff = 0, shut = 0, apart = 0;
    float lit = 2;              // how far down the strands there is light, 1 is the end

    std::vector<Stroke> strokes;
    std::vector<Knock>  knocks;
    std::vector<Strike> strikes;

    int               steps = 0;
    std::vector<Bell> bell;    // now, and what the strands still follow
    std::vector<V3>   path;    // of each strand, steps + 1 points

    V3 on(int strand_, float u) const
    {
        const float x = std::clamp(u, 0.f, 1.f) * steps;
        const int   k = std::min(steps - 1, static_cast<int>(x));
        const auto  i = static_cast<std::size_t>(strand_ * (steps + 1) + k);
        return mix(path[i], path[i + 1], x - k);
    }
};

// The strand on which the bead of a call sinks.
int strandOf(Key session, std::int64_t atMs)
{
    const std::uint64_t k = session ^ (static_cast<std::uint64_t>(atMs) * 2654435761u);
    return std::min(kStrands - 1, static_cast<int>(h01(k) * kStrands));
}
float strandAngle(int j) { return kTau * (j + .37f) / kStrands; }

// The root of a strand as a place on the bell, see Strike.
void rootOf(int strand, Strike& q)
{
    const float a = strandAngle(strand);
    q.h      = .95f * std::sin(a);
    q.v      = -.19f * std::cos(a);
    q.strand = strand;
}

// What has happened to it, from the events of the scene.
void setStory(const Frame& f, const std::vector<Beat>& all, int index, float view, Medusa& m)
{
    const Session& s = *m.s;
    m.since          = std::min<std::int64_t>(sinceSeen(f.scene, s.stateMs, f.now), 1'000'000'000) / 1000.f;

    const auto room = [](const Beat* b) { return b ? b->room : 1.f; };
    const Beat* waits = newest(all, EventKind::SessionWaits, index);
    const Beat* wakes = newest(all, EventKind::SessionWakes, index);
    // A turn that has to wait for another big moment has not begun yet.
    if (s.state == State::NeedsYou) {
        m.needs     = waits ? waits->age : m.since < 1.5f ? -1 : m.since;
        m.needsRoom = room(waits);
    } else if (s.state == State::Working && m.since < 8) {
        m.wake     = wakes ? wakes->age : m.since < 1.5f ? -1 : m.since;
        m.wakeRoom = room(wakes);
        m.wasRed   = s.before == State::NeedsYou;
    } else if (m.since < 9) {
        m.rest = m.since;
    }
    if (m.needs >= 0) {
        m.alarm.red = 1.5f * sat((m.needs - .15f) / .75f);
        m.stiff     = ease(m.needs / .12f) * (1 - .45f * ease((m.needs - 1) / 2));
        m.strokes.push_back({m.needs - kBeat1, 1.0f});
        m.strokes.push_back({m.needs - kBeat2, .8f});
        for (const float at : {kBeat1, kBeat2})
            if (m.needs >= at && m.needs < at + 3)
                m.strikes.push_back({0, -.1f, m.needs - at, .9f * m.needsRoom, -1});
    }
    if (s.state != State::NeedsYou && s.before == State::NeedsYou && m.since < 4) {
        const float w = s.state == State::Working ? m.wake : m.since;
        m.alarm.red   = 1.5f;
        m.alarm.back  = w < 0 ? 0 : 2.6f * sat((w - .06f) / 1.1f);
    }
    if (m.wake >= 0 && m.wake < 6) {
        m.strokes.push_back({m.wake - .10f, 1.2f});
        if (m.wake >= .10f)
            m.strikes.push_back({0, 1, m.wake - .10f, m.wakeRoom, -1});
    }

    if (const Beat* b = newest(all, EventKind::SessionAppears, index); b && b->age < 6) {
        m.born     = b->age;
        m.bornRoom = b->room;
        m.card     = ease((b->age - 1.95f) / .45f);
        if (b->age >= kUnfolds)
            m.strikes.push_back({0, 1, b->age - kUnfolds, 1.3f * b->room, -1});
    }
    if (s.life.goneMs && f.now >= s.life.goneMs) {
        const Beat* b = newest(all, EventKind::SessionEnds, index);
        m.gone        = b ? b->age : (f.now - s.life.goneMs) / 1000.f;
        m.goneRoom    = room(b);
        m.card        = 1 - ease(m.gone / .35f);
        m.lit         = 1.15f * (1 - ease((m.gone - .15f) / 1.15f));
        m.apart       = sat((m.gone - kLetsGo + .05f) / 1.1f);
        if (m.gone >= kLetsGo)
            m.strikes.push_back({0, .5f, m.gone - kLetsGo, m.goneRoom, -1});
    }
    if (const Beat* b = newest(all, EventKind::SessionCompacts, index); b && b->age < 8) {
        m.compact     = b->age;
        m.compactRoom = b->room;
        if (b->age >= kDrawnIn)
            m.strikes.push_back({0, -.2f, b->age - kDrawnIn, .8f * b->room, -1});
        if (b->age >= kOpens)
            m.strikes.push_back({0, 1, b->age - kOpens, 1.1f * b->room, -1});
    }

    // Calls and results, the youngest first. The call of a subagent comes up its cord.
    int left = 3;
    for (auto b = all.rbegin(); b != all.rend(); ++b) {
        if (b->session != index)
            continue;
        if (b->kind == EventKind::CallStarts) {
            const float age = b->age - (b->agent >= 0 ? .20f : 0.f);
            if (b->front)
                m.strokes.push_back({age, (b->flash == 1 ? 1.f : .4f) * (b->agent >= 0 ? .6f : 1.f)});
            if (age < 0 || age > 1.5f || left <= 0)
                continue;
            Strike q;
            rootOf(strandOf(m.key, b->atMs), q);
            q.age   = age;
            q.power = (b->agent >= 0 ? .50f : .85f) * b->room * b->flash;
            m.strikes.push_back(q);
            --left;
        } else if (b->kind == EventKind::AgentFinishes && b->age > 1.1f && b->age < 3) {
            const float side = m.place->v[kSide] < 0 ? -1.f : 1.f;
            m.strikes.push_back({.9f * side, -.05f, b->age - 1.1f, 1.1f * b->room, -1});
            m.strokes.push_back({b->age - 1.1f, .8f});
        }
    }

    // One that was asked to send and has no answer yet holds its light.
    for (const Beat& b : all) {
        if (b.kind != EventKind::MessageCharges || b.session != index || b.age > 9)
            continue;
        const Beat* sent   = newest(all, EventKind::MessageLaunches, index, b.subject);
        const Beat* failed = newest(all, EventKind::MessageFails, index, b.subject);
        if (!sent)
            m.charge = std::max(m.charge, .45f * ease(b.age / .5f) *
                                              (1 - ease((b.age - 7) / 2)) *
                                              (failed ? 1 - ease(failed->age / .8f) : 1.f));
    }
    if (m.strokes.size() > 24)
        m.strokes.resize(24);
    if (m.gone >= 0)
        m.knocks.push_back({V3{0, .25f * m.place->v[kR], 0}, m.gone - kLetsGo, 0});
    if (m.born >= kUnfolds)
        m.knocks.push_back({V3{0, -46 * view, 0}, m.born - kUnfolds, .6f});
}

void setMood(const Frame& f, Medusa& m)
{
    // Waking is quick, coming to rest takes its time.
    const float age = m.s->state == State::NeedsYou  ? m.needs - .2f
                      : m.s->state == State::Working ? (m.wake >= 0 ? m.wake : m.since < 1.5f ? 0.f : m.since) * 1.6f
                                                     : m.since * .65f;
    const float u  = f.scene.quietBeforeMs && m.s->stateMs == 0 ? 1.f : ease(age / .9f);
    const auto  is = [&](State q) {
        return (m.s->before == q ? 1 - u : 0.f) + (m.s->state == q ? u : 0.f);
    };
    m.work = is(State::Working);
    m.need = is(State::NeedsYou);
    m.wait = is(State::Awaiting);
    m.idle = is(State::Idle);
}

// The strokes that one swims with. No two of them are equally strong.
struct Swim {
    double period = 1;
    double turns  = 0;   // since the clock began
    Key    key    = 0;

    float power(double n) const { return .45f + .55f * h01(key + static_cast<std::uint64_t>(n) * 7 + 5); }
    // Seconds since the last one began `ago` seconds before now, and its strength.
    Stroke last(float ago) const
    {
        const double x = turns - ago / period, n = std::floor(x);
        return {static_cast<float>((x - n) * period), power(n)};
    }
    float squeeze(float ago) const
    {
        const Stroke q = last(ago);
        return q.power * stroke01(q.age / static_cast<float>(period));
    }
    float lift(float ago) const
    {
        const Stroke q = last(ago);
        const float  u = q.age / static_cast<float>(period);
        return q.power * ease(u / .38f) * (1 - ease((u - .38f) / .62f));
    }
};

Swim swimOf(const Medusa& m, const Clock& ck, double period)
{
    return {period, ck.t / period + h01(m.key + 2), m.key};
}
double strokeSeconds(const Medusa& m) { return 2.5 + .8 * h01(m.key + 1); }

// The slow pulse of one that waits for the user, 0 to 1, after the two heavy beats.
float slowPulse(const Medusa& m, float ago)
{
    if (m.needs - ago < kBeat2 + .6f || m.since - ago < 0)
        return 0;
    // By the time of its state, which does not change when the event is over.
    return hit(std::fmod(m.since - ago + 1.2f, kPulse), .16f, 1.7f);
}

// How far it is closed: as a bud before it unfolds, and while it is compacted. Below 0
// when it opens wider than at rest.
float closed(const Medusa& m, float ago)
{
    float c = 0;
    if (m.born >= 0) {
        const float a = m.born - ago;
        c = a < kUnfolds ? 1.5f : 1.5f * (1 - over((a - kUnfolds) / .6f, 2.6f));
    }
    if (m.compact >= 0) {
        const float a = m.compact - ago;
        c += a < kOpens ? 1.8f * ease(a / kDrawnIn) : 1.8f * (1 - over((a - kOpens) / .55f, 2.4f));
    }
    return c;
}

struct Swims {
    Swim work, idle, wait;
};

// How far the bell was contracted `ago` seconds before now: its own strokes, the hard
// ones of what happened to it, and what else opens and closes it.
float squeeze(const Medusa& m, const Swims& own, float ago)
{
    float c = m.idle > 0 ? .45f * m.idle * own.idle.squeeze(ago) : 0;
    if (m.work > 0)
        c += .85f * m.work * own.work.squeeze(ago);
    if (m.wait > 0)
        c += .20f * m.wait * own.wait.squeeze(ago);
    if (m.need > 0)
        c += m.need * (.10f + .50f * slowPulse(m, ago));
    if (m.gone >= 0)
        c *= 1 - ease((m.gone - ago) / 1.3f);
    for (const Stroke& q : m.strokes) {
        const float a = q.age - ago;
        if (a > 0 && a < 1.7f)
            c = std::max(c, q.power * (a < .07f ? ease(a / .07f) : 1 - ease((a - .07f) / 1.6f)));
    }
    c = std::max(c, 1.1f * m.charge * (1 - sat(ago)));
    // A long breath out when its turn is over.
    if (m.rest - ago > 0)
        c -= .45f * ease((m.rest - ago) / .7f) * (1 - ease((m.rest - ago - .9f) / 2.4f));
    const float shut = closed(m, ago);
    return std::clamp(std::max(c, shut) + std::min(shut, 0.f), -.6f, 1.9f);
}

// Where it was, away from its place. A stroke lifts it and it sinks back, a blow
// throws it and it swings out.
V3 swimming(const Medusa& m, const Swims& own, const Clock& ck, float ago, float view)
{
    const float phase = h01(m.key + 2) * kTau, calm = 1 - .7f * m.stiff;
    const float a     = ck(.42) - ago * .42f + phase;
    const float wide  = (9 + 15 * m.work) * view * calm;
    V3          p{wide * std::sin(a), wide * .6f * std::cos(a), 0};
    float       up = .030f * std::sin(ck(1.05) - ago * 1.05f + phase - 1.5f) * calm;
    if (m.work > 0)
        up += .13f * m.work * own.work.lift(ago);
    for (const Stroke& q : m.strokes) {
        const float b = q.age - ago;
        if (b > 0 && b < 3.4f)
            up += .07f * q.power * ease(b / .35f) * (1 - ease((b - .35f) / 3));
    }
    if (m.rest - ago > 0)
        up -= .16f * ease((m.rest - ago) / 1.4f) * (1 - ease((m.rest - ago - 1.6f) / 6));
    p.y -= m.R * std::min(up, .34f);
    for (const Knock& q : m.knocks)
        if (const float b = q.age - ago; b > 0 && b < 5)
            // Further down the strands the jerk is softer, or they would break in two.
            p = p + q.by * (ease(b / (.10f + .55f * std::min(ago, 1.f))) * std::exp(-1.4f * b) * std::cos(2.6f * b));
    // It shakes the red off, or its sleep.
    if (m.wake - ago > 0)
        p.x += 15 * view * m.wakeRoom * ringing(m.wake - ago, 4.6f, 3.2f);
    // Held closed, it trembles.
    if (const float c = m.compact - ago; c > kDrawnIn && c < kOpens)
        p.x += 2.2f * view * std::sin(c * 70);
    return p;
}

float whirlOf(const Medusa& m, float ago)
{
    float w = 0;
    for (const Knock& q : m.knocks)
        if (const float b = q.age - ago; b > 0)
            w += q.whirl * ease(b / .6f) * std::exp(-1.1f * b);
    return w;
}

// How long its strands are, as a share.
float grownOf(const Medusa& m)
{
    float k = 1;
    if (m.born >= 0)
        k = .03f + .97f * out3((m.born - kUnfolds) / 2.2f);
    // Short ones first after a compaction, and they grow back.
    if (const float a = m.compact; a >= 0)
        k *= a < kOpens ? 1 - .92f * ease(a / kDrawnIn)
                        : .08f + .37f * out3((a - kOpens) / .5f) + .55f * ease((a - kOpens - .3f) / 4);
    return k;
}

// `m` has its session, its place and what messages do to it.
void setBody(const Frame& f, const std::vector<Beat>& all, int index, const Clock& ck, float view, Medusa& m)
{
    const Session& s = *m.s;
    const Place&   p = *m.place;
    m.key            = s.key;
    m.there          = presence(s.life, f.now);
    m.lane           = p.v[kLane];
    m.laneX          = p.x + p.v[kLaneX];
    m.z              = p.z;
    setStory(f, all, index, view, m);
    setMood(f, m);
    if (m.born >= 0)
        m.there = ease((m.born - 1.15f) / .3f);
    if (m.gone >= 0)
        m.there = 1 - ease((m.gone - kLetsGo) / 1.2f);
    m.shut   = std::max(0.f, closed(m, 0));
    m.strand = p.v[kStrand] * grownOf(m);
    m.R      = p.v[kR];
    if (m.born >= 0)
        m.R *= .16f + .26f * ease((m.born - 1.1f) / .45f) + .58f * over((m.born - kUnfolds) / .6f);
    if (m.compact >= 0)
        m.R *= 1 - .13f * m.shut;

    // Calls of the last ten minutes warm it from green over blue to coral. Each
    // one fades in over a second.
    float warm = 0;
    for (std::size_t i = s.calls.size(); i-- > 0;) {
        const std::int64_t h = s.calls[i];
        if (h > f.now)
            continue;
        const float age = (f.now - h) / 1000.f;
        if (age > 600)
            break;
        warm += (1 - age / 600) * std::min(1.f, age);
    }
    m.heat = std::min(1.f, warm / 26);

    const auto warmth = [&](Col a, Col b, Col c) {
        return m.heat < .5f ? mix(a, b, m.heat * 2) : mix(b, c, m.heat * 2 - 1);
    };
    m.calm     = warmth(kSea, kBlue, kCoral * .95f);
    m.calmEdge = warmth(mix(kSea, kPearl, .42f), mix(kLilac, kPearl, .45f), mix(kCoral, kPearl, .35f));
    m.body     = mix(m.calm, kRed, m.need);
    m.edge     = mix(m.calmEdge, Col{1, .10f, .08f}, m.need);

    m.light = m.there * (m.work + .85f * m.need + .52f * m.wait + .42f * m.idle);
    m.organ = m.there * (m.work * (.45f + .85f * m.heat) + .5f * m.need + .26f * m.wait + .18f * m.idle);
    if (m.gone >= 0) {
        // The light goes to the middle before it lets go.
        const float u = ease(m.gone / 1.2f);
        m.light *= 1 - .6f * u;
        m.organ += .8f * u * m.there * m.goneRoom;
    }
    if (m.born >= 0)
        m.organ += .4f * m.there * (1 - ease((m.born - kUnfolds) / 1.5f)) * m.bornRoom;
    m.light += m.there * .22f * m.charge;
    m.organ += m.there * .35f * m.charge;
    // Closed, all of its light lies on a small spot: the ribs and the muscle show it then,
    // not one white ball.
    const float tight = std::min(m.shut, 1.f);
    m.organ *= 1 - .82f * tight;
    m.light *= 1 - .38f * tight;

    const auto sessions = f.scene.sessions.size();
    m.steps             = sessions <= 4 ? 44 : sessions <= 9 ? 20 : 13;
    const auto points   = static_cast<std::size_t>(m.steps) + 1;
    m.bell.resize(points);
    m.path.resize(points * kStrands);

    const float phase = h01(m.key + 2);
    std::array<float, kStrands> sn{}, cs{}, wave{}, shorter{};
    for (std::size_t j = 0; j < kStrands; ++j) {
        const float a = strandAngle(static_cast<int>(j));
        sn[j]         = std::sin(a);
        cs[j]         = std::cos(a);
        wave[j]       = j * 1.7f + phase * 20;
        shorter[j]    = .05f * (1 + std::sin(wave[j] * 3.1f));
    }
    const float hang = std::clamp(m.lane * .5f - 40 * view, m.R * .35f, m.R * .85f);
    const float room = std::min({1.6f, m.lane / 330 / view, m.strand / 260 / view}) * view;
    const float w95 = ck(1.5), w15 = ck(2.3), w17 = ck(.23), w27 = ck(.35), w90 = ck(9);
    const float grown = m.strand / std::max(p.v[kStrand], 1.f);
    const float space = std::max(5 * view, f.layout.W / f.layout.scale / 2 - kDrift * view - p.v[kR] * 1.04f -
                                               std::fabs(p.x));
    const Swims own{swimOf(m, ck, strokeSeconds(m)), swimOf(m, ck, 7), swimOf(m, ck, 11)};
    for (int k = 0; k <= m.steps; ++k) {
        // The strands follow what the bell did, so a stroke travels down them.
        const float u = static_cast<float>(k) / m.steps, ago = kLag * u * std::min(1.f, .25f + grown);
        V3          off = swimming(m, own, ck, ago, view);
        // However hard it is struck, it stays on the screen.
        if (off.x * p.x > 0)
            off.x = space * std::tanh(off.x / space);
        const V3    c = V3{p.x, p.y, 0} + off;
        const float whirl = whirlOf(m, ago);
        Bell&       b = m.bell[static_cast<std::size_t>(k)];
        b = bellAt(c, m.R,
                   .12f * std::sin(w27 - ago * .35f + phase * 9) * (1 - .3f * u) * (1 - .6f * m.stiff) +
                       .16f * whirl * std::sin(5 * ago - w90 * .3f),
                   squeeze(m, own, ago));

        const Bell::Ring rim    = b.ring(1);
        const float      loose  = ease(u * 2.6f) * ease(grown * 2.2f);
        const float      swing  = room * std::min(1.f, u * 2.2f) * (1 - .75f * m.stiff) * (1 + 1.6f * whirl);
        // The slow current is the same for all of them.
        const float      drift  = 34 * room * u * std::sin(w17 + p.x / view * .0012f + u * 2.6f);
        const float      stir   = 26 * room * whirl * std::min(1.f, u * 3);
        for (std::size_t j = 0; j < kStrands; ++j) {
            const V3    r  = b.at(rim, sn[j], cs[j]);
            const float to = m.laneX + hang * sn[j] * (1 - .15f * u);
            const float x  = r.x + (to - r.x) * loose + drift +
                            swing * (15 * std::sin(u * 8.5f - w95 + wave[j]) +
                                     7 * std::sin(u * 17 - w15 + wave[j] * 2)) +
                            (stir > .1f ? stir * std::sin(u * 7 - w90 + wave[j] * 3) : 0.f);
            m.path[j * points + static_cast<std::size_t>(k)] = {
                x, r.y + m.strand * u * (1 - shorter[j]), 0};
        }
    }
    m.beat = 1 - m.need * .34f * (1 - slowPulse(m, 0)) * ease((m.needs - kBeat2) / .8f);
}

void strands(Canvas& g, const Medusa& m, const Clock& ck, float bw)
{
    const float dark   = m.there * (m.work + .20f * m.need + .55f * m.wait + .5f * m.idle);
    const auto  points = static_cast<std::size_t>(m.steps) + 1;
    std::array<float, 46> fade{};
    std::array<Col, 46>   tone{};
    for (int k = 0; k <= m.steps; ++k) {
        const auto  i = static_cast<std::size_t>(k);
        const float u = static_cast<float>(k) / m.steps;
        fade[i] = std::pow(1 - u, 1.1f) * sat((m.lit - u) / .15f) * (1 - m.apart) *
                  (1 - .6f * std::min(m.shut, 1.f));
        tone[i] = mix(m.calm, kRed, m.alarm.at(.1f + u, 1 + u));
    }
    // Light sinks down the strands of one that works, and what struck it runs into them.
    const float run  = ck(2.4) / kTau, flow = 2.2f * m.work * (1 - m.stiff);
    const auto  more = [&](float u, int j) {
        return flow * std::max(0.f, 1 - 6 * std::fabs(fract(run - 1.6f * u + j * .381f) - .5f));
    };
    const auto struck = [&](float u, int j) {
        float sum = 0;
        for (const Strike& q : m.strikes)
            sum += q.down(u, j);
        return std::min(sum, 1.2f) * m.there * (1 - u);
    };

    // The far half first.
    for (const bool far : {true, false}) {
        for (std::size_t j = 0; j < kStrands; ++j) {
            if ((std::cos(kTau * (j + .37f) / kStrands) < 0) != far)
                continue;
            const float f = dark * (far ? .15f : .27f);
            const int   i = static_cast<int>(j);
            float       hot = struck(0, i), a = f * fade[0] * (1 + more(0, i)) + hot;
            for (std::size_t k = 0; k + 1 < points; ++k) {
                const float u = static_cast<float>(k) / m.steps, v = (k + 1.f) / m.steps;
                const float next = struck(v, i), b = f * fade[k + 1] * (1 + more(v, i)) + next;
                g.line(m.path[j * points + k], m.path[j * points + k + 1],
                       (2.2f - 1.5f * u + 1.4f * hot) * bw, (2.2f - 1.5f * v + 1.4f * next) * bw,
                       mix(tone[k], m.edge, sat(hot)), a, b);
                a   = b;
                hot = next;
            }
        }
    }
}

// Four frilled ribbons from under the crown.
void arms(Canvas& g, const Medusa& m, const Clock& ck, float bw)
{
    const float reach = std::min(.62f, m.R * 2.7f / std::max(m.strand, 1.f));
    const Col   c     = mix(mix(kCoral, kPearl, .18f), kRed * .55f, m.need);
    // Drawn together their light would add up.
    const float e     = ((.20f * m.light + .24f * m.organ) * (1 - m.need) + .26f * m.beat * m.need * m.there) *
                    (1 - .75f * std::min(m.shut, 1.f)) * (1 - m.apart);
    const int   parts = std::clamp(m.steps * 5 / 4, 21, 54);
    const float w9 = ck(.9), w16 = ck(1.6), w21 = ck(2.1), w14 = ck(1.4), w19 = ck(1.9);

    for (int j = 0; j < 4; ++j) {
        const float side = (j - 1.5f) / 1.5f;
        V3          was[3];
        for (int k = 0; k <= parts; ++k) {
            const float u  = static_cast<float>(k) / parts;
            // Between two of the bells it follows, or it would move in steps.
            const float at = u * reach * m.steps;
            const auto  i  = static_cast<std::size_t>(std::min(m.steps - 1, static_cast<int>(at)));
            const V3    q  = mix(m.bell[i].c, m.bell[i + 1].c, at - i);
            const float x  = q.x + (m.laneX - q.x) * ease(u * reach * 1.6f) +
                            m.R * (.13f + .20f * u) * side +
                            m.R * .10f * u * std::sin(u * 5 - w9 + j * 1.9f);
            const V3    p{x, q.y - m.R * .30f + (m.strand * reach + m.R * .3f) * u, 0};
            const float frill = m.R * .095f * (1 - u * .75f) * std::min(1.f, u * 6);
            const float turn  = 5.5f * kTau * u;
            const V3    now[3] = {
                p,
                p + V3{frill * (1 + .60f * std::sin(turn - w16 + j) + .25f * std::sin(turn * 1.9f - w21)), 0, 0},
                p - V3{frill * (1 + .60f * std::sin(turn * .93f - w14 + j * 2) + .25f * std::sin(turn * 2.1f - w19)), 0, 0}};
            if (k > 0) {
                const float a0 = e * (1 - (k - 1.f) / parts), a1 = e * (1 - u);
                g.line(was[0], now[0], frill * 2.6f, frill * 2.6f, c, a0 * .22f, a1 * .22f);
                g.line(was[1], now[1], 1.6f * bw, 1.6f * bw, c, a0 * .9f, a1 * .9f);
                g.line(was[2], now[2], 1.6f * bw, 1.6f * bw, c, a0 * .9f, a1 * .9f);
            }
            std::copy(std::begin(now), std::end(now), std::begin(was));
        }
    }
}

// Where the bead of a call hangs: its own time picks the strand, its age how far
// down it is.
V3 beadOf(const Medusa& m, std::int64_t atMs, std::int64_t now)
{
    const float age = std::clamp((now - atMs) / 3'600'000.f, 0.f, 1.f);
    return m.on(strandOf(m.key, atMs), .015f + .975f * std::pow(age, .72f));
}

// One for each call of the last hour. `share` is below 1 when all animals
// together have more than can be drawn, and then some of the old ones are left out.
void beads(Frame& f, const Medusa& m, float bw, float share)
{
    // While the strands are drawn in, the beads lie on top of each other.
    const float grown = std::min(1.f, .06f + m.strand / std::max(m.place->v[kStrand], 1.f));
    const float calm  = (m.work + .55f * (1 - m.work)) * grown * (1 - m.apart);
    if (m.there * calm < .01f)
        return;
    // After a busy hour they touch each other and their light adds up to plain
    // white. Smaller and dimmer ones stay beads.
    const float crowd =
        std::min(1.f, std::pow(200.f / std::max<std::size_t>(m.s->calls.size(), 1), .6f));
    const float small = .55f + .45f * crowd;
    for (const std::int64_t h : m.s->calls) {
        const float age = (f.now - h) / 3'600'000.f;
        if (h > f.now || age >= 1)
            continue;
        const float y     = std::pow(1 - age, 1.5f);
        float       light = m.need * (.17f + .14f * y) + (1 - m.need) * calm * (.30f + .95f * y);
        light *= m.there * std::min(1.f, (1 - age) / .05f) * ease(sinceSeen(f.scene, h, f.now) / 500.f);
        if (share < 1 && age > .1f)
            light *= std::clamp((share - h01(static_cast<std::uint64_t>(h) + 9)) * 12, 0.f, 1.f);
        if (light < .01f)
            continue;
        const float down = .015f + .975f * std::pow(std::clamp(age, 0.f, 1.f), .72f);
        light *= sat((m.lit - down) / .15f);
        const float red = m.alarm.at(.1f + down, 1 + down);
        // One lights up when what struck the animal runs past it.
        float hot = 0;
        if (!m.strikes.empty()) {
            const int strand = strandOf(m.key, h);
            for (const Strike& q : m.strikes)
                hot += q.down(down, strand);
            hot = std::min(hot, 1.f);
        }
        const V3    p = beadOf(m, h, f.now);
        const float r = (2.3f + 2.3f * y) * bw * small * (1 + .4f * hot);
        const Col   c = mix(mix(m.calm, kPearl, .12f + .55f * y * y), Col{1, .09f, .07f}, red);
        light *= 1 + .5f * hot;
        // The halo of an old one cannot be seen.
        if (y > .25f)
            f.g.glow(p, r * 4.2f, mix(m.calm, kRed, red) * (.26f * light * crowd), 2.6f);
        f.g.glow(p, r * 1.2f, c * (1.25f * light * small), .8f);
    }
}

void drawMedusa(Frame& f, const Medusa& m, const Clock& ck, float view, float share)
{
    Canvas&           g    = f.g;
    const std::size_t from = g.inst.size();
    const float       bw   = std::clamp(m.R / 150 / view, .75f, 1.6f) * view;

    strands(g, m, ck, bw);
    arms(g, m, ck, bw);
    beads(f, m, bw, share);

    Flesh k;
    k.body  = m.calm;
    k.edge  = m.calmEdge;
    k.light = m.light * m.beat;
    k.organ = m.organ * m.beat * (1 + .5f * std::clamp(m.bell[0].con, 0.f, 1.f));
    k.rim   = m.s->context < 0 ? -1.f : std::min(m.s->context, 1.f) * (m.born < 0 ? 1.f : out3((m.born - 1.9f) / .7f));
    k.need  = m.need;
    k.dots  = m.wait;
    k.alarm = m.alarm;
    k.flow  = m.work;
    k.gone  = m.apart;
    k.strikes = m.strikes;
    drawBell(g, m.bell[0], k, ck, view, m.R * f.layout.scale);
    sink(g, from, m.z, f.style.dist / f.layout.scale);
}

// ---------------------------------------------------------- plates and young

struct Pose {
    V3 p, ux, uy;   // in space
    V3 flat;        // its middle on the picture plane
};

Pose poseOf(const Drawable& d, const Clock& ck, float dist)
{
    const Place& p    = *d.place;
    const float  sway = std::sin(ck(.33) + h01(p.key + 1) * kTau);
    const float  tilt = tiltOf(p.key, p.v[0]) + kTiltSway * sway;
    const float  roll = rollOf(p.key) + kRollSway * sway;
    Pose         q;
    q.flat = {p.x, p.y + kBob * sway, 0};
    q.p    = deep(q.flat, p.z, dist);
    q.ux   = {std::cos(roll) * std::cos(tilt), std::sin(roll), std::sin(tilt)};
    q.uy   = {-std::sin(roll), std::cos(roll), 0};
    return q;
}

// How tall a plate is right now: it opens from its title, as panel() does.
float heightOf(const Drawable& d)
{
    return kSize.head + (d.place->h - kSize.head) * ease(d.presence);
}

// Where the tether holds a plate, on the edge towards the animal.
V3 holdOf(const Drawable& d, const Pose& q)
{
    const float side = d.place->v[0] < 0 ? -1.f : 1.f;
    return q.p - q.ux * (side * d.place->w / 2) - q.uy * (d.place->h / 2 - 14);
}

// How a subagent comes and goes. It swells as a bud on the rim of its parent, tears off
// and swims home in three quick strokes on its cord, and its plate opens when it is
// there. When it is done the plate shuts and it is reeled in.
constexpr float kTears = .45f, kHome = 1.20f, kReeled = 1.10f;

struct Trip {
    float at    = 1;   // on its cord, 0 at the parent
    float there = 1;
    float plate = 1;
    float con   = 0;
    float born = 1e6f, gone = -1;
    float room = 1;
};

Trip tripOf(const Frame& f, const std::vector<Beat>& all, const Drawable& d)
{
    const Agent& a = f.scene.agents[static_cast<std::size_t>(d.index)];
    const Beat*  b = newest(all, EventKind::AgentBorn, d.session, a.key);
    const Beat*  e = newest(all, EventKind::AgentFinishes, d.session, a.key);
    Trip         t;
    if (b) {
        t.born = b->age;
        t.room = b->room;
        if (b->age < kTears) {
            t.at = 0;
        } else if (b->age < kHome) {
            const float x = (b->age - kTears) / (kHome - kTears) * 3, n = std::floor(x);
            t.at  = (n + out3(x - n)) / 3;
            t.con = 1 - ease(x - n);
        }
        t.there = ease(b->age / kTears);
        t.plate = sat((b->age - kHome + .05f) / .35f);
    }
    if (a.life.goneMs && f.now >= a.life.goneMs) {
        t.gone = e ? e->age : (f.now - a.life.goneMs) / 1000.f;
        t.room = e ? e->room : 1;
        t.at *= 1 - in3((t.gone - .30f) / (kReeled - .30f));
        t.con = std::max(t.con, ease((t.gone - .25f) / .2f));
        t.plate *= 1 - sat(t.gone / .32f);
        t.there *= 1 - sat((t.gone - kReeled) / .12f);
    }
    return t;
}

// A subagent as a young medusa beside its plate.
struct Young {
    Trip  trip;
    Curve way;            // from its parent to its place
    bool  here = false;
    Bell  bell;            // in the plane of its plate
    float light = 0, strand = 0, there = 0;
    std::vector<std::int64_t> calls;   // its own, newest first
    std::vector<Strike>       strikes;
};

// 1 while it runs, less when it is done. The change is eased by its event.
float runningOf(const Frame& f, int agent)
{
    const Agent& a = f.scene.agents[static_cast<std::size_t>(agent)];
    if (a.running)
        return 1;
    for (const Event& e : f.scene.events)
        if (e.kind == EventKind::AgentFinishes && e.subject == a.key && e.atMs <= f.now)
            return 1 - ease((f.now - e.atMs) / 900.f);
    return 0;
}

V3 youngStrand(const Young& y, int k, float u, const Clock& ck)
{
    const V3 root = y.bell.at(kTau * (k + .5f) / 6, 1);
    return root + V3{u * 7 * std::sin(u * 6 - ck(1.2) + k * 2), y.strand * u, 0};
}

Curve tetherPath(V3 a, V3 e, float side, float sway);

// `from` is where its cord leaves its parent.
Young youngOf(const Frame& f, const Drawable& d, const Trip& trip, const Pose& q, V3 from, const Clock& ck,
              float dist, std::vector<std::int64_t> calls)
{
    const Place& p    = *d.place;
    const float  id   = h01(p.key);
    const float  side = p.v[0];

    Young y;
    y.here   = true;
    y.trip   = trip;
    y.there  = trip.there;
    y.calls  = std::move(calls);
    // On its way it is brighter than at work.
    y.light  = y.there * (.35f + .65f * runningOf(f, d.index) + (trip.at < 1 ? .5f * trip.room : 0));
    y.strand = std::max(24.f, p.h - 46) * (.15f + .85f * trip.plate);

    float con = std::max(trip.con, .6f * stroke01(ck.part(2.3 + id, id)));
    for (const std::int64_t h : y.calls) {
        const float a = sinceSeen(f.scene, h, f.now) / 1000.f;
        if (a < 1.5f)
            con = std::max(con, a < .06f ? ease(a / .06f) : 1 - ease((a - .06f) / 1.3f));
    }
    const float R = std::clamp(p.h * .45f, 20.f, 27.f) * (.25f + .75f * y.there);
    const V3    c{q.flat.x - side * (p.w / 2 + kYoung) + 5 * std::sin(ck(.7) + id * 9),
               q.flat.y - p.h / 2 + 22 + R * .55f - 4 * std::sin(ck(2.03) + id * kTau), 0};
    V3    at   = deep(c, p.z, dist);
    float lean = .16f * std::sin(ck(.6) + id * 7);
    y.way      = tetherPath(from, at, side, 0);
    if (trip.at < 1) {
        // It swims with its crown ahead.
        const V3    way  = norm(y.way.at(std::min(1.f, trip.at + .02f)) - y.way.at(std::max(0.f, trip.at - .02f)));
        const float back = trip.gone >= 0 ? -1.f : 1.f;
        const float turn = std::clamp(std::atan2(way.x * back, -way.y * back), -1.5f, 1.5f);
        lean += turn * ease(trip.at * 8) * ease((1 - trip.at) * 8);
        at = y.way.at(trip.at);
    }
    y.bell = bellAt(at, R, lean, con);
    return y;
}

void drawYoung(Frame& f, const Young& y, int agent, const Clock& ck, float view)
{
    Canvas&   g    = f.g;
    const Col body = mix(kSea, kLilac, .6f);
    // Drops stay behind on its way, and it shakes some off where it arrives.
    const Trip& t = y.trip;
    const Key   key = f.scene.agents[static_cast<std::size_t>(agent)].key;
    Emitter     e;
    e.color    = mix(body, kPearl, .4f) * (.9f * t.room);
    e.colorEnd = body * (.25f * t.room);
    e.size     = 2.6f * view;
    e.sizeEnd  = 1.2f * view;
    e.seed     = key + 5;
    if (t.at > 0 && t.at < 1) {
        const bool home = t.gone >= 0;
        e.along   = true;
        e.curve   = y.way;
        e.from    = home ? std::min(1.f, t.at + .30f) : std::max(0.f, t.at - .30f);
        e.to      = t.at;
        e.width   = 9 * view;
        e.outward = 34 * view;
        e.wander  = 14 * view;
        e.count   = static_cast<int>(130 * t.room);
        e.life    = .6f;
        g.emit(e);
    }
    const float tore = t.born - kTears, came = t.born - kHome;
    for (const float age : {tore, came}) {
        if (age < 0 || age > 1.4f || t.gone >= 0)
            continue;
        const bool here = age == came;
        g.shock({here ? y.bell.c : y.way.a, age, (here ? 7.f : 5.f) * t.room * view, 1100 * view, 80 * view, 3});
        e.along    = false;
        e.at       = here ? y.bell.c : y.way.a;
        e.ball     = 12 * view;
        e.outward  = 170 * view;
        e.velocity = kY * (here ? 150 * view : 40 * view);
        e.drag     = 3;
        e.wander   = 10 * view;
        e.stretch  = .03f;
        e.count    = static_cast<int>(70 * t.room);
        e.life     = 1.2f;
        e.age      = age;
        e.seed     = key + (here ? 7 : 6);
        g.emit(e);
    }
    g.glow(y.bell.c - V3{0, y.bell.R * .4f, 0}, y.bell.R * 2.4f, body * (.22f * y.light), 2.2f);

    constexpr int kParts = 8;
    for (int k = 0; k < 6; ++k) {
        V3 p = youngStrand(y, k, 0, ck);
        for (int i = 1; i <= kParts; ++i) {
            const float u = static_cast<float>(i) / kParts;
            const V3    q = youngStrand(y, k, u, ck);
            g.line(p, q, 1.5f, 1, body, .4f * y.light * (1 - (i - 1.f) / kParts), .4f * y.light * (1 - u));
            p = q;
        }
    }
    for (const std::int64_t h : y.calls) {
        const float age = (f.now - h) / 3'600'000.f;
        const V3    p   = youngStrand(y, static_cast<int>(h01(static_cast<std::uint64_t>(h)) * 6),
                                      .03f + .95f * std::pow(age, .72f), ck);
        const float on  = y.light * ease(sinceSeen(f.scene, h, f.now) / 500.f);
        g.glow(p, 9, body * (.7f * on), 2.4f);
        g.glow(p, 3.6f, kPearl * (1.6f * on * (1 - .6f * age)), .8f);
    }

    Flesh k;
    k.body  = body;
    k.edge  = mix(body, kPearl, .6f);
    k.light = 1.1f * y.light;
    k.organ = .7f * y.light;
    k.young = true;
    k.flow  = .8f * runningOf(f, agent);
    k.strikes = y.strikes;
    drawBell(g, y.bell, k, ck, 1, y.bell.R * f.layout.scale);
}

// ------------------------------------------------------------------ anchors

// The heart of a session, under its crown. Messages start and land here.
V3 heartOf(const Medusa& m, float dist)
{
    return deep(m.bell[0].c + V3{0, -m.R * .3f, 0}, m.z, dist);
}

// Where the tether of a plate leaves the rim.
V3 rimAnchor(const Medusa& m, const Place& plate, float dist)
{
    const float side = plate.v[0] < 0 ? -1.f : 1.f;
    return deep(m.bell[0].at(side * (kPi / 2 - .35f - .26f * h01(plate.key + 6)), 1), m.z, dist);
}

// The path of a tether, 0 at the animal or the young one, 1 at the plate.
Curve tetherPath(V3 a, V3 e, float side, float sway)
{
    const float d = len(e - a);
    // It hangs down first, less when the plate is higher up.
    const float hang = d * (.14f + .28f * ease((e.y - a.y) / std::max(d, 1.f) + .4f));
    return {a, a + V3{-side * 10 + sway, hang, 0},
            e + V3{-side * (18 + d * .10f), -d * .18f + sway, 0}, e};
}

// The bent path a message swims from one animal to the other. `bend` is how far it
// leaves the straight line, as a part of that, and to which side.
Curve swimPath(V3 p, V3 q, float bend)
{
    const V3 d = q - p;
    const V3 s = norm(V3{-d.y, d.x, 0}) * (len(d) * bend);
    return {p, p + d * .28f + s, p + d * .72f - s * .55f, q};
}

// The bend that hides the least of the way behind names and terminals. Those stay
// where they are while other plates come and go, so the path does too. All bends
// are weighed instead of one being picked: while the layout glides, the path then
// glides with it and never jumps.
float bendFor(const Frame& f, const Place& a, const Place& b)
{
    constexpr int   kLooks = 12;
    constexpr float kSoft  = 40;
    const auto cover = [](V3 at, float x, float y, float hw, float hh) {
        const float in = std::min(hw - std::fabs(at.x - x), hh - std::fabs(at.y - y));
        return in <= -kSoft ? 0.f : ease(in / kSoft + 1);
    };
    const Key   pair = a.key ^ (b.key * 3);
    const float hand = hashOf(pair) & 1 ? -1.f : 1.f;
    const V3    p{a.x, a.y - a.v[kR] * .3f, 0}, q{b.x, b.y - b.v[kR] * .3f, 0};
    float       sum = 0, all = 0;
    for (const float bend : {.18f, -.18f, .10f, -.10f, .30f, -.30f}) {
        const Curve c      = swimPath(p, q, bend * hand);
        float       hidden = 2 * std::fabs(bend) + (bend < 0 ? .4f : 0.f);
        for (int i = 1; i < kLooks; ++i) {
            const V3 at = c.at(static_cast<float>(i) / kLooks);
            hidden += 2 * (1 - cover(at, 0, 0, f.W / 2, f.H / 2));
            for (const Place& t : f.layout.panels) {
                if (t.kind == PanelKind::Terminal)
                    hidden += cover(at, t.x, t.y, t.hw, t.hh);
            }
            for (const Place& t : f.layout.sessions)
                hidden += cover(at, t.x + t.v[kLabelX] + 150, t.y + t.v[kLabelY] + 26, 150, 26);
        }
        const float weight = std::exp(-4 * hidden) + 1e-30f;
        sum += weight * bend * hand;
        all += weight;
    }
    return sum / all;
}

// --------------------------------------------------------------- the picture

Col inkOf(const Drawable& d, float need)
{
    const Col c = d.kind == PanelKind::Agent  ? mix(kLilac, kPearl, .2f)
                  : d.kind == PanelKind::Work ? mix(kCoral, kPearl, .12f)
                                              : mix(kSea, kPearl, .18f);
    return mix(c, kSlate, need);
}

float brightOf(const Frame& f, const Medusa& m, const Drawable& d)
{
    // What a session waits for stays bright while the session itself is dim.
    const bool  going = d.kind == PanelKind::Agent || d.kind == PanelKind::Work;
    const float b     = m.work + .62f * m.need + .6f * m.idle + (going ? .95f : .6f) * m.wait;
    return d.kind == PanelKind::Agent ? b * (.55f + .45f * runningOf(f, d.index)) : b;
}

// A light that runs along a cord, u from 0 to 1. `back` runs to the animal.
void runner(Canvas& g, const Curve& c, float u, Col k, float power, bool back, float view)
{
    if (u <= 0 || u >= 1 || power <= .01f)
        return;
    const float at = back ? 1 - u : u, tail = back ? std::min(1.f, at + .34f) : std::max(0.f, at - .34f);
    const float on = power * std::min(1.f, (1 - u) * 8);
    if (back)
        stroke(g, c, 12, 5.5f * view, view, mix(k, kPearl, .5f) * (1.3f * on), 1, 0, at, tail);
    else
        stroke(g, c, 12, view, 5.5f * view, mix(k, kPearl, .5f) * (1.3f * on), 0, 1, tail, at);
    g.glow(c.at(at), 30 * view, k * (.8f * on), 2.6f);
    g.glow(c.at(at), 7 * view, kPearl * (1.2f * on), 1.4f);
}

void tether(Frame& f, const std::vector<Beat>& all, const Medusa& m, const Drawable& d, const Curve& c,
            float there, float view)
{
    const Col k = mix(d.kind == PanelKind::Work    ? kCoral
                      : d.kind == PanelKind::Agent ? kLilac
                                                   : kSea,
                      kRed * .45f, m.need);
    const bool  going = d.kind == PanelKind::Agent || d.kind == PanelKind::Work;
    const float e     = there * (std::min(m.light, 1.f) + (going ? .45f * m.wait * m.there : 0));
    const int   parts = std::clamp(static_cast<int>(len(c.d - c.a) * f.layout.scale / 22), 14, 40);
    const AtLevel level(f.g, d.level);
    stroke(f.g, c, parts, 2 * view, 1.2f * view, k * (.55f * e), 1, .7f, 0, there);
    stroke(f.g, c, parts / 2, 12 * view, 8 * view, k * (.045f * e), 1, .6f, 0, there);

    // A call runs out to the box it opens and its result runs back, and the call of a
    // subagent comes to its parent.
    for (const Beat& b : all) {
        const bool call = b.kind == EventKind::CallStarts, answer = b.kind == EventKind::ResultArrives;
        if ((!call && !answer) || b.age > .6f || b.session != d.session)
            continue;
        const float power = there * b.room * (.5f + .5f * b.flash);
        // It is new, however quiet the cord is.
        const AtLevel fresh(f.g, callLevel(f, d.session, b.age));
        if (d.kind == PanelKind::Work && b.subject == d.place->key)
            runner(f.g, c, b.age / (call ? .22f : .40f), k, power * (call ? 1.f : .8f), answer, view);
        else if (d.kind == PanelKind::Agent && b.agent == d.index)
            runner(f.g, c, call ? b.age / .20f : (b.age - .15f) / .40f, k, power * (call ? 1.f : .7f), call, view);
        else if (d.kind == PanelKind::Terminal && b.agent < 0 && call)
            runner(f.g, c, (b.age - .04f) / .24f, k, .8f * power, false, view);
    }
}

void plate(Frame& f, const Medusa& m, const Drawable& d, const Pose& q)
{
    Canvas&     g      = f.g;
    const Col   c      = inkOf(d, m.need);
    const float w      = d.place->w, h = heightOf(d);
    PanelInk    k;
    k.frame   = c * .85f;
    k.command = mix(c, kPearl, .35f);
    k.prose   = Col{.60f, .74f, .78f} * .82f;
    k.quiet   = Col{.36f, .50f, .56f} * .62f;
    k.fill    = .030f;
    k.occ     = .955f;
    k.radius  = 9;
    k.border  = 1.2f;
    k.header  = .075f;
    k.bright  = brightOf(f, m, d);

    const float on = k.bright * d.presence;
    if (on < .004f)
        return;
    const AtLevel level(g, d.level);
    g.glow(q.p, w * .72f, c * (.045f * on), 1.8f, h / w * 1.2f);
    panel(f, d, q.p, q.ux, q.uy, k);

    // Glass: a slanting sheen, a bright upper edge, and a light where it is held.
    const V3    tl = q.p - q.ux * (w / 2) - q.uy * (d.place->h / 2);
    const float sheen = w * .16f;
    g.quad(tl + q.ux * (w * .58f), q.ux * sheen, q.uy * h - q.ux * std::min(w * .30f, h * .5f), c,
           .055f * on, 0, .012f * on, 0, 0);
    const bool left = d.place->v[0] > 0;
    g.line(tl + q.ux * 9.f, tl + q.ux * (w - 9), 2.2f, 2.2f, mix(c, kPearl, .4f), left ? on : .15f * on,
           left ? .15f * on : on);
    if (d.kind != PanelKind::Agent) {
        const V3 e = holdOf(d, q);
        g.glow(e, 24, c * (.9f * on), 2.4f);
        g.glow(e, 6, kPearl * on, 1.2f);
    }
}

// Name and state beside the bell, above the plates.
void label(Frame& f, const Medusa& m)
{
    const float there = std::min(m.card, m.born >= 0 || m.gone >= 0 ? 1.f : m.there);
    if (there < .004f)
        return;
    constexpr float kHead = 26, kLine = 14.5f;

    Canvas&        g = f.g;
    const Session& s = *m.s;
    const float    x = m.place->x + m.place->v[kLabelX] + 6, y = m.place->y + m.place->v[kLabelY];
    const float    most = kSize.terminalW - 14;
    const Text     line = s.state == State::NeedsYou && !s.attention.empty() ? s.attention
                                                                             : stateLine(s, f.now);
    const float w = std::max(std::min(most, g.width(Font::Head, kHead, s.name)),
                             std::min(most, g.width(Font::Mono, kLine, line)));
    const V3    c{x + w / 2, y + 26, 0};
    if (!s.life.goneMs)
        g.claim(c, kX, kY, w / 2 + 2, 24);

    // Dark water behind the letters, so that no strand runs through them.
    for (int k = 0; k < 2; ++k)
        g.glow(c, w * .74f, {0, 0, 0, .85f * there}, .7f, 44 / (w * .74f));
    g.glow(c - V3{0, 8, 0}, w * .75f, m.body * (.10f * std::min(m.light, 1.f) * m.beat * there), 1.8f, .22f);

    const float loud = m.work + (1 - m.work) * .55f;
    const Col   head = mix(mix(m.edge, kPearl, .6f) * (.36f + .89f * m.work + .24f * m.wait + .19f * m.idle),
                           Col{1, .07f, .05f} * (1.5f * m.beat), m.need);
    const Col   sub  = mix(m.edge * (.72f * loud), Col{1, .16f, .12f} * .75f, m.need);
    g.busy           = s.state == State::Working && !s.life.goneMs;
    g.still          = true;
    g.text(Font::Head, kHead, {x, y + 27, 0}, kX, kY, head * there, s.name, most);
    g.text(Font::Mono, kLine, {x, y + 47, 0}, kX, kY, sub * there, line, most);
    g.still = false;
    g.busy  = false;
}

// A slack broken line between two animals on the same file or in the same
// repository, and its name where the line crosses open water.
void sharedLines(Frame& f, const std::vector<Medusa>& all, float view, float dist)
{
    constexpr int kDashes = 46;
    const auto    run     = static_cast<float>(std::fmod(f.t * .4, 1.0));
    for (const Conflict& x : f.scene.conflicts) {
        const Medusa &a = all[static_cast<std::size_t>(x.a)], &b = all[static_cast<std::size_t>(x.b)];
        if (!a.s || !b.s)
            continue;
        const float there = std::min(a.there, b.there);
        const Col   k     = (x.sameFile ? kConflict : kPearl * .25f) * there;
        const AtLevel level(f.g, std::max(f.level(x.a), f.level(x.b)));
        const V3    p = heartOf(a, dist), q = heartOf(b, dist), sag{0, 150 * view, 0};
        const Curve c{p, mix(p, q, .3f) + sag, mix(p, q, .7f) + sag, q};
        for (int i = 0; i < kDashes; ++i) {
            const float u = (i + run) / kDashes;
            stroke(f.g, c, 1, 2.2f * view, 2.2f * view, k * .8f, 1, 1, u, std::min(1.f, u + .010f));
        }
    }
}

void sharedNames(Frame& f, const std::vector<Medusa>& all, float view)
{
    struct Taken {
        float x, y, hw, hh;
    };
    std::vector<Taken> taken;
    for (const Place& p : f.layout.panels)
        taken.push_back({p.x, p.y, p.hw, p.hh});
    for (const Medusa& m : all)
        if (m.s)
            taken.push_back({m.place->x + m.place->v[kLabelX] + kSize.terminalW / 2,
                             m.place->y + m.place->v[kLabelY] + 26, kSize.terminalW / 2, 26});

    const float W = f.W, H = f.H, stream = LayoutTask::kStreamH * f.layout.ui / f.layout.scale;
    for (const Conflict& x : f.scene.conflicts) {
        const Medusa &a = all[static_cast<std::size_t>(x.a)], &b = all[static_cast<std::size_t>(x.b)];
        if (!a.s || !b.s || x.name.empty())
            continue;
        const float w = std::min(260.f, f.g.width(Font::Mono, 15, x.name)) / 2 + 6;
        // From where the animals rest, so that it stays put.
        const V3    p{a.place->x, a.place->y - a.R * .3f, 0}, q{b.place->x, b.place->y - b.R * .3f, 0};
        const V3    sag{0, 150 * view, 0};
        const Curve c{p, mix(p, q, .3f) + sag, mix(p, q, .7f) + sag, q};
        for (const float u : {.5f, .42f, .58f, .34f, .66f, .27f, .73f, .2f, .8f}) {
            const V3   m    = c.at(u) - V3{0, 18, 0};
            const bool hits = m.y < -H / 2 + stream + 40 || m.y > H / 2 - 50 ||
                              std::fabs(m.x) > W / 2 - w - 60 ||
                              std::any_of(taken.begin(), taken.end(), [&](const Taken& t) {
                                  return std::fabs(m.x - t.x) < t.hw + w + 14 &&
                                         std::fabs(m.y - t.y) < t.hh + 11 + 14;
                              });
            if (hits)
                continue;
            const float there = std::min(a.there, b.there);
            const Col   k     = (x.sameFile ? kConflict * 1.1f : kPearl * .4f) * there;
            const AtLevel level(f.g, std::max(f.level(x.a), f.level(x.b)));
            f.g.claim(m, kX, kY, w, 11);
            f.g.glow(m, w * 1.5f, {0, 0, 0, .8f * there}, .8f, .22f);
            f.g.text(Font::Mono, 15, m + V3{6 - w, 5, 0}, kX, kY, k, x.name, 260);
            taken.push_back({m.x, m.y, w, 11});
            break;
        }
    }
}

// Behind the head of a message the water opens and closes again.
void wake(Canvas& g, const Curve& c, std::int64_t ageMs, float there, float view)
{
    constexpr int kArms = 13, kParts = 6;
    const float   life = ageMs / 1000.f;
    const float   head = flightTime(ageMs).head;
    const float   gone = (1 - ease((life - 2.0f) / 1.4f)) * there;
    for (int k = 0; k < kArms; ++k) {
        const float behind = .018f + .026f * k + .008f * fract(life * 1.4f);
        const float u      = head - behind;
        if (u < .01f)
            break;
        const V3    q = c.at(u), d = norm(c.at(u + .01f) - c.at(u - .01f)), s{-d.y, d.x, 0};
        const float w = (12 + 210 * behind) * view, f = .55f * std::exp(-behind * 8.5f) * gone;
        for (const float side : {-1.f, 1.f}) {
            V3 p = q;
            for (int j = 1; j <= kParts; ++j) {
                const float v = static_cast<float>(j) / kParts;
                const V3    r = q + s * (side * w * v) - d * (w * .75f * v * v);
                g.line(p, r, 2.4f * view, 2.4f * view, mix(kCoral, kPearl, .3f),
                       f * std::sin(kPi * (v - 1.f / kParts)), f * std::sin(kPi * v));
                p = r;
            }
        }
    }
}

// The bends of the paths. Many messages, few pairs.
class Ways {
public:
    Ways(const Frame& f, const std::vector<Medusa>& all) : f_(f), all_(all), bends_(all.size() * all.size(), kUnknown) {}

    float bend(const Flight& m)
    {
        const auto a = static_cast<std::size_t>(m.from), b = static_cast<std::size_t>(m.to);
        float&     k = bends_[a * all_.size() + b];
        if (k == kUnknown)
            k = bendFor(f_, *all_[a].place, *all_[b].place);
        const Key key = f_.scene.messages[static_cast<std::size_t>(m.index)].key;
        return k * (.9f + .2f * h01(key + 1));
    }

private:
    static constexpr float     kUnknown = 9;
    const Frame&               f_;
    const std::vector<Medusa>& all_;
    std::vector<float>         bends_;
};

// What a message does to the two animals: it fills one with light and makes it recoil,
// and throws the other one back. Returns how much the rest of the water holds its breath.
float struckByMessages(const Frame& f, const std::vector<Beat>& beats_, std::vector<Medusa>& all, Ways& ways,
                       float view)
{
    float hush = 0;
    for (const Flight& q : flightsOf(f)) {
        if (!q.flies)
            continue;
        Medusa &a = all[static_cast<std::size_t>(q.from)], &b = all[static_cast<std::size_t>(q.to)];
        if (!a.s || !b.s)
            continue;
        const FlightTime t    = flightTime(q.age);
        const float      room = roomOf(beats_, f.scene.messages[static_cast<std::size_t>(q.index)].key);
        const Place &    p = *a.place, &r = *b.place;
        const Curve      c = swimPath({p.x, p.y - p.v[kR] * .3f, 0}, {r.x, r.y - r.v[kR] * .3f, 0}, ways.bend(q));
        const V3         off = norm(c.at(.05f) - c.a), in = norm(c.d - c.at(.93f));

        a.charge = std::max(a.charge, room * (t.launch < 0 ? ease(t.charge) : 1 - ease(t.launch / .22f)));
        if (t.launch >= 0 && t.launch < 3) {
            a.strokes.push_back({t.launch, 1.2f});
            a.knocks.push_back({off * (-26 * view * room), t.launch, .35f * room});
            a.strikes.push_back({off.x * .9f, .35f - off.y * .7f, t.launch, .9f * room, -1});
        }
        if (t.landed >= 0 && t.landed < 4) {
            b.knocks.push_back({in * (58 * view * room), t.landed, 1.3f * room});
            b.strikes.push_back({-in.x * .95f, std::clamp(.35f + in.y * .8f, -.2f, 1.f), t.landed, 1.4f * room, -1});
        }
        const float age = q.age / 1000.f;
        hush = std::max(hush, room * sat((age - .3f) / .5f) * (1 - sat(t.landed / .35f)));
    }
    return hush;
}

void messages(Frame& f, const std::vector<Beat>& beats_, const std::vector<Medusa>& all, Ways& ways, float view,
              float dist)
{
    const float K    = f.layout.scale;
    const auto  path = [&](const Flight& m) {
        const Medusa &a = all[static_cast<std::size_t>(m.from)], &b = all[static_cast<std::size_t>(m.to)];
        return swimPath(heartOf(a, dist), heartOf(b, dist), ways.bend(m));
    };
    for (const Flight& m : flightsOf(f)) {
        const Medusa &a = all[static_cast<std::size_t>(m.from)], &b = all[static_cast<std::size_t>(m.to)];
        if (!m.flies || !a.s || !b.s)
            continue;
        const Key        key  = f.scene.messages[static_cast<std::size_t>(m.index)].key;
        const float      room = roomOf(beats_, key) * std::min(a.there, b.there);
        const Curve      c    = path(m);
        const FlightTime t    = flightTime(m.age);
        const AtLevel    level(f.g, 1);
        wake(f.g, c, m.age, room, view);

        if (t.launch >= 0 && t.landed < 0) {
            // Bubbles from the hollow behind it, and the water it lights up.
            Emitter e;
            e.along    = true;
            e.curve    = c;
            e.from     = std::max(0.f, t.head - .42f);
            e.to       = std::max(0.f, t.head - .02f);
            e.width    = 15 * view;
            e.outward  = 24 * view;
            e.gravity  = kY * (-190 * view);
            e.wander   = 20 * view;
            e.count    = static_cast<int>(150 * room);
            e.life     = 1.3f;
            e.size     = 4.6f * view;
            e.sizeEnd  = 2.2f * view;
            e.color    = mix(kLilac, kPearl, .6f) * .5f;
            e.colorEnd = kLilac * .2f;
            e.seed     = key + 31;
            f.g.emit(e);
            f.g.light(c.at(t.head) * K, 150 * view * K, mix(kCoral, kPearl, .3f) * (.55f * room));
        }
        if (t.landed >= 0 && t.landed < 3) {
            // Plankton all around lights up as the blow passes, near first.
            constexpr std::array<float, 4> kShells{.95f, 1.45f, 2.0f, 2.6f};
            for (std::size_t i = 0; i < kShells.size(); ++i) {
                const float r = kShells[i] * b.R, late = r / (1500 * view);
                if (t.landed < late)
                    continue;
                Emitter e;
                e.at       = c.d;
                e.ball     = r;
                e.velocity = norm(c.d - c.at(.93f)) * (70 * view);
                e.outward  = 90 * view;
                e.drag     = 2.4f;
                e.wander   = 26 * view;
                e.count    = static_cast<int>((90 + 60 * static_cast<float>(i)) * room);
                e.life     = 1.9f - .2f * static_cast<float>(i);
                e.vary     = .6f;
                e.age      = t.landed - late;
                e.stagger  = .10f;
                e.size     = 3.0f * view;
                e.sizeEnd  = 1.6f * view;
                e.twinkle  = .6f;
                e.color    = mix(b.edge, kPearl, .3f) * (.85f - .12f * static_cast<float>(i));
                e.colorEnd = b.body * .15f;
                e.seed     = key + 40 + i;
                f.g.emit(e);
            }
        }
    }
    FlightInk ink;
    ink.hot   = mix(kCoral, kPearl, .45f) * 2.2f;
    ink.cold  = kLilac * .55f;
    ink.link  = kLilac * .06f;
    ink.width = 3.6f * view;
    flights(f, ink, path);
}

void setStyle(Frame& f, const Clock& ck)
{
    Style& st     = f.style;
    st            = {};
    const float px = f.layout.W / kWide;
    st.dist       = kDist * px;
    st.camX       = kDrift * px * std::sin(ck(2 * 3.14159265358979 / kRound));
    st.camY       = kDrift * px * std::cos(ck(2 * 3.14159265358979 / kRound));
    st.fogLen     = 1700 * px;
    st.blur       = .0005f / px;
    st.dof        = .004f;
    st.dofMost    = 26 * px;
    st.haze0      = {.0010f, .0050f, .0085f};
    st.haze1      = {.012f, .046f, .062f};
    st.shafts      = .16f;
    st.shaftLength = .5f;
    st.bloom      = .24f;
    st.aberration = .0016f;
    st.vignette   = .62f;
}

// What drifts in the water. `lit` takes its light from the animals, so that it glows
// where one swims by.
void plankton(Canvas& g, float z, float depth, int count, float size, Col c, V3 way, float life, float wander,
              bool lit, float view, Key seed)
{
    const float k = (kDist + z) / kDist;
    Emitter     e;
    e.at       = {0, 0, z * view};
    e.spreadX  = kX * (1650 * k * view);
    e.spreadY  = kY * (1080 * k * view);
    e.depth    = depth * view;
    e.count    = count;
    e.life     = life;
    e.velocity = way * view;
    e.wander   = wander * view;
    e.size     = size * view;
    e.sizeEnd  = size * 1.1f * view;
    e.color    = c;
    e.colorEnd = c;
    e.twinkle  = lit ? .5f : .7f;
    e.lit      = lit;
    e.seed     = seed;
    g.emit(e);
}

void farWater(Canvas& g, float view)
{
    plankton(g, 700, 500, 1500, 2.6f, Col{.55f, .95f, 1.0f} * 1.1f, {38, 16, 0}, 19, 40, true, view, 11);
    plankton(g, 120, 260, 900, 2.0f, Col{.60f, 1.0f, .95f} * 1.0f, {52, 24, 0}, 14, 46, true, view, 12);
    plankton(g, 500, 400, 420, 2.4f, Col{.10f, .34f, .42f} * .55f, {44, 14, 0}, 17, 40, false, view, 13);
}

// Between the eye and the animals: few large ones out of focus, many fine ones.
void nearWater(Canvas& g, float view)
{
    plankton(g, -1500, 240, 16, 30, Col{.06f, .24f, .30f} * .050f, {62, 20, 0}, 17, 50, false, view, 21);
    plankton(g, -1150, 240, 46, 9, Col{.08f, .34f, .40f} * .14f, {80, 28, 0}, 13, 50, false, view, 22);
    plankton(g, -620, 260, 210, 2.6f, Col{.12f, .46f, .50f} * .50f, {72, 26, 0}, 10, 46, false, view, 23);
}

// The water that each stroke of the bell drives out below it.
void jet(Canvas& g, const Medusa& m, V3 rim, float age, float power, Key seed, float view)
{
    if (age < 0 || age > 2.2f || power * m.there < .1f)
        return;
    Emitter e;
    e.at       = rim;
    e.spreadX  = m.bell[0].side * (m.R * .8f);
    e.spreadY  = kY * (m.R * .10f);
    e.depth    = m.R * .4f;
    e.velocity = m.bell[0].up * (-330 * view * (.5f + .5f * power));
    e.outward  = 70 * view;
    e.drag     = 2.2f;
    e.wander   = 22 * view;
    e.count    = static_cast<int>(60 * power);
    e.life     = 2.0f;
    e.vary     = .5f;
    e.age      = age;
    e.stagger  = .12f;
    e.size     = 2.2f * view;
    e.sizeEnd  = 1.4f * view;
    e.stretch  = .02f;
    e.color    = m.edge * (.55f * power * m.there * m.light);
    e.colorEnd = m.body * (.12f * power * m.there * m.light);
    e.seed     = seed;
    g.emit(e);
}

// Sparks of a call at the root of its strand, and the light that shoots down into it. The
// result climbs back up.
void callsOf(Frame& f, const std::vector<Beat>& beats_, const Medusa& m, int index, float view, float dist)
{
    Canvas& g    = f.g;
    int     left = 6;
    for (auto b = beats_.rbegin(); b != beats_.rend() && left > 0; ++b) {
        if (b->session != index || b->age > 1.6f)
            continue;
        const bool call = b->kind == EventKind::CallStarts;
        if (!call && b->kind != EventKind::ResultArrives)
            continue;
        --left;
        const float age = b->age - (b->agent >= 0 ? .20f : 0.f);
        if (age < 0)
            continue;
        const AtLevel level(g, callLevel(f, index, age));
        std::int64_t made = b->atMs;
        if (!call)
            if (const Beat* c = newest(beats_, EventKind::CallStarts, index, b->subject))
                made = c->atMs;
        const int   strand = strandOf(m.key, made);
        const float power  = b->room * (.45f + .55f * b->flash) * (b->agent >= 0 ? .6f : 1.f) * m.there;
        const auto  on     = [&](float u) { return deep(m.on(strand, u), m.z, dist); };

        const float u = call ? .52f * out3(age / .42f) : .5f * (1 - ease((age - .05f) / .42f));
        const float life = call ? 1 - ease((age - .22f) / .30f) : sat(age * 14) * (1 - ease((age - .38f) / .16f));
        if (life > .01f) {
            // A trail over a few pieces of the strand.
            const float to = call ? std::max(0.f, u - .22f) : std::min(1.f, u + .16f);
            V3          p  = on(u);
            const Col   c  = call ? mix(m.edge, kPearl, .35f) : mix(kSea, kPearl, .55f);
            g.glow(p, 30 * view, m.body * (.7f * power * life), 2.5f);
            g.glow(p, 7.5f * view, c * (1.8f * power * life), 1.4f);
            for (int i = 1; i <= 6; ++i) {
                const V3 q = on(u + (to - u) * i / 6.f);
                g.line(p, q, (6 - .8f * (i - 1)) * view, (6 - .8f * i) * view, c, 1.2f * power * life * (1 - (i - 1) / 6.f),
                       1.2f * power * life * (1 - i / 6.f));
                p = q;
            }
        }
        if (!call)
            continue;
        const V3 root = on(0);
        if (b->front)
            g.shock({root, age, 8 * power * view, 1000 * view, 65 * view, 4, true});
        if (age < .08f)
            g.glow(root, 9 * view, kPearl * (1.8f * power), 1.5f);
        Emitter e;
        e.at       = root;
        e.ball     = 6 * view;
        e.velocity = kY * (260 * view);
        e.outward  = 250 * view;
        e.drag     = 3;
        e.gravity  = kY * (90 * view);
        e.count    = static_cast<int>(46 * power);
        e.life     = .9f;
        e.vary     = .6f;
        e.age      = age;
        e.size     = 2.3f * view;
        e.sizeEnd  = view;
        e.stretch  = .05f;
        e.color    = mix(m.edge, kPearl, .4f) * 1.2f;
        e.colorEnd = m.body * .4f;
        e.seed     = b->subject + 3;
        g.emit(e);
    }
}

// The rest of what the big events do around an animal, apart from the light in it.
void moments(Frame& f, const Medusa& m, const Clock& ck, float view, float dist)
{
    Canvas&     g   = f.g;
    const Bell& b   = m.bell[0];
    const V3    rim = deep(b.c, m.z, dist), mid = deep(b.c + b.up * (m.R * .42f), m.z, dist);
    const V3    side = b.side * m.R;

    // Its own strokes, while it works, and the hard ones.
    if (m.work > .3f && m.gone < 0) {
        const Stroke q = swimOf(m, ck, strokeSeconds(m)).last(0);
        jet(g, m, rim, q.age - .1f, .7f * q.power * m.work,
            m.key + static_cast<Key>(std::floor(ck.t / strokeSeconds(m) + h01(m.key + 2))), view);
    }

    Emitter e;
    if (m.born >= 0) {
        const float room = m.bornRoom;
        const V3    home = deep({m.place->x, m.place->y - m.place->v[kR] * .25f, 0}, m.z, dist);
        if (m.born < 1.5f) {
            // Plankton streams together from the water around it, in swarms that bend
            // toward it, and then it is dark.
            for (int i = 0; i < 4; ++i) {
                constexpr std::array<V3, 4> kFrom{V3{-430, 190, 0}, V3{390, 260, 0}, V3{330, -150, 0}, V3{-250, -130, 0}};
                const V3 from = kFrom[static_cast<std::size_t>(i)] * view;
                e          = {};
                e.at       = home + from;
                e.spreadX  = kX * ((230 - 25.f * i) * view);
                e.spreadY  = kY * ((120 + 20.f * i) * view);
                e.depth    = 160 * view;
                e.velocity = V3{-from.y, from.x, 0} * 1.3f;
                e.target   = home;
                e.pull     = 1.0f;
                e.wander   = 80 * view;
                e.count    = static_cast<int>((230 - 30.f * i) * room);
                e.life     = .95f + .06f * i;
                e.vary     = .25f;
                e.age      = m.born - .05f * i;
                e.stagger  = .36f;
                if (e.age < 0)
                    continue;
                e.size     = 2.6f * view;
                e.sizeEnd  = 2.0f * view;
                e.stretch  = .045f;
                e.color    = m.calm * .35f;
                e.colorEnd = mix(m.calmEdge, kPearl, .3f) * .9f;
                e.seed     = m.key + 61 + static_cast<Key>(i);
                g.emit(e);
            }
            const float ball = in3(m.born / 1.05f) * (1 - sat((m.born - 1.05f) / .10f));
            g.glow(home, 34 * view, m.calmEdge * (1.0f * ball * room), 1.6f);
            g.glow(home, 120 * view, m.calm * (.35f * ball * room), 2.4f);
        }
        if (m.born >= kUnfolds) {
            const float a = m.born - kUnfolds;
            g.shock({home, a, 15 * room * view, 1300 * view, 150 * view, 1.8f});
            jet(g, m, rim, a, 1.6f * room, m.key + 65, view);
            // What it was made of is thrown aside from the crown and the shoulders.
            // Each place throws at its own speed, so that no arc of it stays together.
            for (int i = -5; i <= 5; ++i) {
                const float w = i * .26f, fast = .35f + .65f * h01(m.key + 300 + static_cast<Key>(i + 5));
                e          = {};
                e.at       = mid + b.side * (m.R * .8f * std::sin(w)) + b.up * (m.R * .5f * std::cos(w));
                e.spreadX  = (b.side * std::cos(w) - b.up * std::sin(w)) * (m.R * .22f);
                e.spreadY  = (b.side * std::sin(w) + b.up * std::cos(w)) * (m.R * .30f * fast);
                e.velocity = (b.side * std::sin(w) + b.up * std::cos(w)) * (640 * fast * view);
                e.outward  = 30 * view;
                e.drag     = 2.4f;
                e.gravity  = kY * (60 * view);
                e.wander   = 60 * view;
                e.count    = static_cast<int>(34 * room);
                e.life     = 1.9f;
                e.vary     = .6f;
                e.age      = a;
                e.size     = 2.7f * view;
                e.sizeEnd  = 1.2f * view;
                e.stretch  = .03f;
                e.color    = mix(m.calmEdge, kPearl, .3f) * 1.1f;
                e.colorEnd = m.calm * .25f;
                e.seed     = m.key + 200 + static_cast<Key>(i + 5);
                g.emit(e);
            }
        }
    }

    if (const float a = m.gone - (kLetsGo - .05f); m.gone >= 0 && a >= 0) {
        g.shock({mid, a, 11 * m.goneRoom * view, 900 * view, 140 * view, 2});
        // It comes apart: flakes of the bell and of the strands sink into the dark.
        const auto flakes = [&](V3 at, V3 x, V3 y, int count, float late, Key seed) {
            if (a < late)
                return;
            e          = {};
            e.at       = at;
            e.spreadX  = x;
            e.spreadY  = y;
            e.velocity = kY * (26 * view);
            e.outward  = 7 * view;
            e.drag     = .8f;
            e.gravity  = kY * (110 * view);
            e.wander   = 48 * view;
            e.count    = count;
            e.life     = 2.55f - late;
            e.vary     = .45f;
            e.age      = a - late;
            e.stagger  = .25f;
            e.size     = 4.2f * view;
            e.sizeEnd  = 1.6f * view;
            e.twinkle  = .75f;
            e.color    = mix(m.calmEdge, kPearl, .2f) * 1.0f;
            e.colorEnd = m.calm * .28f;
            e.seed     = m.key + seed;
            g.emit(e);
        };
        flakes(rim + b.up * (m.R * .86f), side * .42f, kY * (m.R * .12f), 90, .02f, 80);
        flakes(rim + b.up * (m.R * .55f), side * .82f, kY * (m.R * .20f), 170, .08f, 81);
        flakes(rim + b.up * (m.R * .12f), side * .95f, kY * (m.R * .20f), 170, .16f, 82);
        flakes(deep(mix(m.on(7, .1f), m.on(7, .5f), .5f), m.z, dist), side * .75f, kY * (m.strand * .22f), 150, .24f, 83);
    }

    if (m.wake >= .05f && m.wake < 3) {
        // Red scales come off, or the silt of a long rest.
        const Col c = m.wasRed ? kRed : mix(kSlate, m.calm, .35f);
        const float a = m.wake - .05f;
        g.shock({mid, a, 11 * m.wakeRoom * view, 1200 * view, 120 * view, 2.2f});
        for (const float h : {-.62f, 0.f, .62f}) {
            e          = {};
            e.at       = mid + side * h + b.up * (m.R * (h == 0 ? .42f : .1f));
            e.spreadX  = side * .30f;
            e.spreadY  = kY * (m.R * .28f);
            e.velocity = V3{h * 420, -120, 0} * view;
            e.outward  = 130 * view;
            e.drag     = 2;
            e.gravity  = kY * (210 * view);
            e.wander   = 34 * view;
            e.count    = static_cast<int>((m.wasRed ? 110 : 70) * m.wakeRoom);
            e.life     = 2.2f;
            e.vary     = .5f;
            e.age      = a;
            e.stagger  = .30f;
            e.size     = 5.0f * view;
            e.sizeEnd  = 2.0f * view;
            e.twinkle  = .8f;
            e.color    = c * (m.wasRed ? 1.0f : .7f);
            e.colorEnd = c * .15f;
            e.seed     = m.key + 90 + static_cast<Key>((h + 1) * 10);
            g.emit(e);
        }
    }

    if (m.needs >= 0 && m.needs < 6)
        for (const float at : {kBeat1, kBeat2})
            if (const float a = m.needs - at; a >= 0) {
                g.shock({mid, a, (at == kBeat1 ? 15.f : 11.f) * m.needsRoom * view, 850 * view, 170 * view, 1.6f});
                jet(g, m, rim, a, 1.2f * m.needsRoom, m.key + (at == kBeat1 ? 95 : 96), view);
            }

    if (m.compact >= 0) {
        if (m.compact < kDrawnIn + .3f) {
            // The water below is sucked in with the strands.
            e          = {};
            e.at       = rim + kY * (m.place->v[kStrand] * .40f);
            e.spreadX  = side * .9f;
            e.spreadY  = kY * (m.place->v[kStrand] * .38f);
            e.target   = mid;
            e.pull     = 1;
            e.count    = static_cast<int>(320 * m.compactRoom);
            e.life     = .72f;
            e.vary     = .2f;
            e.age      = m.compact;
            e.stagger  = .22f;
            e.size     = 2.6f * view;
            e.sizeEnd  = 1.6f * view;
            e.stretch  = .05f;
            e.color    = m.calmEdge * .5f;
            e.colorEnd = mix(m.calmEdge, kPearl, .3f) * .8f;
            e.seed     = m.key + 100;
            g.emit(e);
        }
        if (const float a = m.compact - kOpens; a >= 0) {
            g.shock({mid, a, 12 * m.compactRoom * view, 620 * view, 200 * view, 1.7f});
            jet(g, m, rim, a, 1.8f * m.compactRoom, m.key + 101, view);
        }
    }

    // When its turn is over the last light drips from the ends of the strands.
    if (m.rest >= .5f && m.rest < 4)
        for (int j = 1; j < kStrands; j += 3) {
            e          = {};
            e.at       = deep(m.on(j, .72f), m.z, dist);
            e.ball     = 8 * view;
            e.velocity = kY * (30 * view);
            e.gravity  = kY * (40 * view);
            e.wander   = 18 * view;
            e.count    = 9;
            e.life     = 2.3f;
            e.age      = m.rest - .5f;
            e.stagger  = .9f;
            e.size     = 3 * view;
            e.sizeEnd  = 1.4f * view;
            e.color    = m.edge * .8f;
            e.colorEnd = m.body * .15f;
            e.seed     = m.key + 110 + static_cast<Key>(j);
            g.emit(e);
        }
}

// What bg_abyss.hlsl needs to paint the bells. The rows are described there.
constexpr std::size_t kMostBells = 40, kRowsOfBell = 3;

void flesh(Frame& f, const Medusa& m, float level, std::size_t row)
{
    const Bell& b    = m.bell[0];
    float*      u    = f.style.user + 4 * (1 + kRowsOfBell * row);
    const float lean = std::atan2(b.side.y, b.side.x);
    const Strike* most = nullptr;
    float         loud = .02f;
    for (const Strike& q : m.strikes)
        if (const float l = q.power * std::exp(-1.9f * q.age); l > loud) {
            loud = l;
            most = &q;
        }
    // No component is free, so the level shares one with the number below 1: it is the
    // whole part, in steps of 1/128 above 1.
    const float lift = std::round(128 * (f.inBackground(level) - 1));
    const float rows[4 * kRowsOfBell] = {lean, b.con, m.alarm.red, m.alarm.back, most ? most->h : 0,
                                         most ? most->v : 0, most ? most->age : 0, most ? most->power * m.there : 0,
                                         m.charge, m.apart, m.shut, h01(m.key + 9) + lift};
    std::copy(std::begin(rows), std::end(rows), u);
}

void draw(Frame& f)
{
    const Clock ck{f.t};
    setStyle(f, ck);
    Canvas&     g    = f.g;
    const float K    = f.layout.scale;
    const float dist = f.style.dist / K;
    const float view = f.layout.W / kWide / K;

    const std::vector<Beat> events = beats(f.scene, f.now);
    std::vector<Medusa>     all(f.scene.sessions.size());
    std::size_t             calls = 0, bells = 0;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (const Place* p = f.layout.session(f.scene.sessions[i].key)) {
            all[i].s     = &f.scene.sessions[i];
            all[i].place = p;
        }
    Ways        ways(f, all);
    const float hush = struckByMessages(f, events, all, ways, view);
    for (std::size_t i = 0; i < all.size(); ++i) {
        Medusa& m = all[i];
        if (!m.s)
            continue;
        setBody(f, events, static_cast<int>(i), ck, view, m);
        // While a message crosses, whoever has no part in it is dimmer.
        const float quiet = 1 - .22f * hush * (m.charge > .05f || !m.knocks.empty() ? 0.f : 1.f);
        m.light *= quiet;
        m.organ *= quiet;
        calls += m.s->calls.size();
        if (bells == kMostBells)
            continue;

        const float near = (dist + m.z) / dist;
        Light       l;
        l.p = deep(m.bell[0].c, m.z, dist) * K;
        l.r = m.R * near * K;
        l.c = m.calm * (m.light * m.beat * (.40f + m.work * (.22f + .30f * std::clamp(m.bell[0].con, 0.f, 1.f))));
        const float   level = f.level(static_cast<int>(i));
        const AtLevel at(g, level);
        g.light(l.p, l.r, l.c);
        flesh(f, m, level, bells++);
    }
    f.style.user[0] = static_cast<float>(bells);
    f.style.user[1] = hush;

    // Plates with their poses, and the young beside those of subagents.
    std::vector<Drawable> panels = drawables(f);
    std::erase_if(panels, [&](const Drawable& d) { return !all[static_cast<std::size_t>(d.session)].s; });
    std::vector<Trip> trips(panels.size());
    for (std::size_t i = 0; i < panels.size(); ++i) {
        Drawable&     d = panels[i];
        const Medusa& m = all[static_cast<std::size_t>(d.session)];
        if (d.kind == PanelKind::Agent) {
            trips[i]   = tripOf(f, events, d);
            d.presence = trips[i].plate;
            trips[i].there *= m.card;
        }
        // Those of a session come after it and go before it.
        d.presence = m.born >= 0 ? std::min(d.kind == PanelKind::Agent ? d.presence : 1.f, ease((m.born - 2.25f) / .4f))
                     : m.gone >= 0 ? std::min(d.presence, m.card)
                                   : d.presence;
    }
    std::vector<Pose> poses;
    for (const Drawable& d : panels)
        poses.push_back(poseOf(d, ck, dist));

    constexpr std::size_t                  kMostOwn = 40;
    std::vector<std::vector<std::int64_t>> own(f.scene.agents.size());
    for (std::size_t i = f.scene.calls.size(); i-- > 0;) {
        const Call& c = f.scene.calls[i];
        if (c.agent < 0 || c.atMs > f.now || f.now - c.atMs >= 3'600'000)
            continue;
        auto& o = own[static_cast<std::size_t>(c.agent)];
        if (o.size() < kMostOwn)
            o.push_back(c.atMs);
    }
    std::vector<Young> young(f.scene.agents.size());
    // Where the cord of a thing starts: at the subagent that owns it, or at the session.
    const auto rootFor = [&](const Drawable& d) {
        const Young* from = d.agent >= 0 ? &young[static_cast<std::size_t>(d.agent)] : nullptr;
        return from && from->here && from->there > .1f
                   ? from->bell.c
                   : rimAnchor(all[static_cast<std::size_t>(d.session)], *d.place, dist);
    };
    for (std::size_t i = 0; i < panels.size(); ++i)
        if (panels[i].kind == PanelKind::Agent) {
            const auto a = static_cast<std::size_t>(panels[i].index);
            young[a] = youngOf(f, panels[i], trips[i], poses[i], rootFor(panels[i]), ck, dist, std::move(own[a]));
            for (const Beat& b : events)
                if (b.kind == EventKind::CallStarts && b.agent == panels[i].index && b.age < 1.2f)
                    young[a].strikes.push_back({0, 1, b.age * 1.4f, .8f * b.room * b.flash, -1});
            if (trips[i].born >= kHome && trips[i].born < kHome + 1.5f)
                young[a].strikes.push_back({0, 1, trips[i].born - kHome, trips[i].room, -1});
            // It lights the water on its way.
            const AtLevel level(g, panels[i].level);
            if (trips[i].at < 1 && trips[i].there > .05f)
                g.light(young[a].bell.c * K, 60 * view * K,
                        mix(kSea, kLilac, .6f) * (.5f * trips[i].there * trips[i].room));
        }

    farWater(g, view);
    sharedLines(f, all, view, dist);
    for (std::size_t i = 0; i < panels.size(); ++i) {
        const Drawable& d = panels[i];
        const Medusa&   m = all[static_cast<std::size_t>(d.session)];
        // A cord ends in the young one's crown, a tether at the plate.
        const V3 to = d.kind == PanelKind::Agent
                          ? [&] {
                                const Bell& b = young[static_cast<std::size_t>(d.index)].bell;
                                return b.c + b.up * b.R;
                            }()
                          : holdOf(d, poses[i]);
        const float sway = 10 * view * std::sin(ck(.9) + h01(d.place->key + 5) * kTau);
        tether(f, events, m, d, tetherPath(rootFor(d), to, d.place->v[0], sway),
               d.kind == PanelKind::Agent ? trips[i].there : d.presence, view);
    }

    // The animals, far to near.
    std::vector<const Medusa*> order;
    for (const Medusa& m : all)
        if (m.s)
            order.push_back(&m);
    std::stable_sort(order.begin(), order.end(),
                     [](const Medusa* a, const Medusa* b) { return a->z > b->z; });
    constexpr float kMostBeads = 4000;
    const float     share      = std::min(1.f, kMostBeads / std::max<std::size_t>(calls, 1));
    for (const Medusa* m : order) {
        const AtLevel level(g, f.level(static_cast<int>(m - all.data())));
        moments(f, *m, ck, view, dist);
        if (m->there > .004f)
            drawMedusa(f, *m, ck, view, share);
        if (m->gone < 0 && (m->born < 0 || m->born > kUnfolds))
            callsOf(f, events, *m, static_cast<int>(m - all.data()), view, dist);
    }

    messages(f, events, all, ways, view, dist);

    for (std::size_t i = 0; i < young.size(); ++i)
        if (young[i].here && young[i].there > .004f) {
            const AtLevel level(g, agentLevel(f, static_cast<int>(i)));
            drawYoung(f, young[i], static_cast<int>(i), ck, view);
        }
    nearWater(g, view);
    for (std::size_t i = 0; i < panels.size(); ++i)
        plate(f, all[static_cast<std::size_t>(panels[i].session)], panels[i], poses[i]);
    for (const Medusa& m : all)
        if (m.s) {
            const AtLevel level(g, f.level(static_cast<int>(&m - all.data())));
            label(f, m);
        }
    sharedNames(f, all, view);

    stream(f, mix(kSea, kPearl, .25f), Col{.60f, .76f, .82f} * .85f);
}

} // namespace

const Look kAbyss{"abyss", L"Abyss", kSize, layout, draw, kBg_abyss};

} // namespace cx::wet
