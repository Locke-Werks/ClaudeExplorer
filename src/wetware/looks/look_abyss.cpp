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

// The room that the layout leaves for the camera, in the same measure.
constexpr Sway kSway{.032f, .014f, 0, 70, 16, 26};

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
    float R = 0, con = 0;  // how far it is contracted

    // A circle around the axis, from the crown (0) to the rim (1).
    struct Ring {
        float r = 0, h = 0;
    };
    Ring ring(float s) const
    {
        const float th = s * kCurl;
        return {R * std::pow(std::max(std::sin(th), 1e-4f), .9f) * (1 - .22f * con * s * s),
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

// How a bell is lit.
struct Flesh {
    Col   body, edge;
    float light = 1;
    float organ = 0;
    float rim   = -1;    // share of the rim that glows, below 0 for none
    float need  = 0;     // 1 when it is red, and no other color may play
    float dots  = 0;     // 1 when the rim is dotted
    bool  young = false;
};

void drawBell(Canvas& g, const Bell& b, const Flesh& k, const Clock& ck, float view, float px)
{
    const float w     = std::clamp(b.R / 150 / view, .45f, 1.7f) * view;
    const int   ribs  = k.young ? 9 : 26;
    const int   steps = std::clamp(static_cast<int>(px / 15), 4, 11);

    std::array<Bell::Ring, 12> down;
    for (int j = 0; j <= steps; ++j)
        down[static_cast<std::size_t>(j)] = b.ring(.10f + .90f * j / steps);
    for (int i = 0; i < ribs; ++i) {
        const float a = kTau * (i + .5f) / ribs, sn = std::sin(a), cs = std::cos(a);
        const float out = std::fabs(sn);
        const float f = k.light * (cs > 0 ? .26f : .08f) * (.40f + .9f * out * out);
        const Col   c = mix(k.body, k.edge, out);
        V3          p = b.at(down[0], sn, cs);
        for (int j = 1; j <= steps; ++j) {
            const V3 q = b.at(down[static_cast<std::size_t>(j)], sn, cs);
            g.line(p, q, 1.5f * w, 1.5f * w, c, f * (.25f + .75f * (j - 1) / steps),
                   f * (.25f + .75f * j / steps));
            p = q;
        }
    }

    // The outline of the dome, with a soft halo.
    const int around = std::clamp(static_cast<int>(px / 7), 8, 20);
    for (const float side : {-1.f, 1.f}) {
        V3 p = b.at(b.ring(0), side, 0);
        for (int j = 1; j <= around; ++j) {
            const V3 q = b.at(b.ring(static_cast<float>(j) / around), side, 0);
            g.line(p, q, 2.2f * w, 2.2f * w, k.edge, k.light * .80f, k.light * .80f);
            g.line(p, q, 13 * w, 13 * w, k.body, k.light * .055f, k.light * .055f);
            p = q;
        }
    }

    // Four soft lobes lying flat under the crown. They only rock: turned by an
    // eighth they would line up as two eyes. The young have none for that reason.
    const Col organ = mix(mix(k.body, kCoral, .75f), k.body, k.need);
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
    const Col hot   = mix(mix(k.edge, kPearl, .6f * (1 - k.need)), kAmber,
                          (1 - k.need) * ease((k.rim - .78f) / .04f));
    const float bright = std::max(k.light, .5f * std::min(1.f, k.light * 3));
    for (const bool front : {false, true}) {
        const float far = front ? 1.f : .32f;
        V3          p   = rim(0, front);
        for (int j = 0; j < parts; ++j) {
            const float u0 = static_cast<float>(j) / parts;
            const V3    q  = rim((j + 1.f) / parts, front);
            const float on = far * (j & 1 ? 1 - k.dots : 1.f);
            if (on > .01f) {
                g.line(p, q, 1.3f * w, 1.3f * w, k.edge, k.light * (.26f + .22f * k.dots) * on);
                if (k.rim > u0) {
                    const V3 r = mix(p, q, std::min(1.f, (k.rim - u0) * parts));
                    g.line(p, r, 3.4f * w, 3.4f * w, hot, .95f * bright * on);
                    if (front) {
                        g.glow(r, 15 * w, k.body * (.28f * bright * on), 2);
                        g.glow(r, 4.6f * w, hot * (1.1f * bright * on), 1.2f);
                    }
                }
            }
            p = q;
        }
    }
    if (k.rim >= 0)
        g.glow(rim(std::min(k.rim, 1.f), true), 17 * w, k.edge * bright, 2.4f);

    // Fine hairs along the front of the rim.
    const int hairs = k.young ? 10 : 52, joints = px > 90 ? 4 : 2;
    for (int j = 0; j < hairs; ++j) {
        const float u    = (j + .5f) / hairs;
        const float l    = b.R * (.20f + .10f * std::sin(j * 2.4f));
        const V3    root = rim(u, true);
        V3          p    = root;
        for (int i = 1; i <= joints; ++i) {
            const float v = static_cast<float>(i) / joints;
            const V3    q = root + V3{b.R * .05f * v * std::sin(ck(1.1) - v * 2.2f + u * 9), l * v, 0};
            g.line(p, q, 1.1f * w, 1.1f * w, k.body, k.light * .30f * (1 - (i - 1.f) / joints),
                   k.light * .30f * (1 - v));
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

struct Medusa {
    const Session* s     = nullptr;
    const Place*   place = nullptr;
    Key            key   = 0;
    float          there = 0;   // its presence
    // How much it is in each state. They add up to 1 and blend when it changes.
    float work = 0, need = 0, wait = 0, idle = 0;

    float R = 0, lane = 0, laneX = 0, strand = 0, z = 0;
    float heat = 0, light = 0, organ = 0, beat = 1;
    Col   body, edge;
    std::vector<float> hits;   // seconds since its last calls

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

void setMood(const Frame& f, Medusa& m)
{
    const float u  = ease(sinceSeen(f.scene, m.s->stateMs, f.now) / 900.f);
    const auto  is = [&](State q) {
        return (m.s->before == q ? 1 - u : 0.f) + (m.s->state == q ? u : 0.f);
    };
    m.work = is(State::Working);
    m.need = is(State::NeedsYou);
    m.wait = is(State::Awaiting);
    m.idle = is(State::Idle);
}

// How far the bell was contracted `ago` seconds before now: its own slow stroke,
// and a hard one for each call.
float squeeze(const Medusa& m, const Clock& ck, float ago)
{
    const float phase = h01(m.key + 2);
    const auto  own   = [&](double period) {
        return stroke01(fract(ck.part(period, phase) - ago / static_cast<float>(period) + 1));
    };
    float c = .55f * (m.work * own(4.4 + 1.2 * h01(m.key + 1)) + m.need * own(6.5) + m.idle * own(8.5)) +
              .20f * m.wait * own(12);
    for (const float h : m.hits) {
        const float a = h - ago;
        if (a > 0 && a < 1.7f)
            c = std::max(c, a < .2f ? ease(a / .2f) : 1 - ease((a - .2f) / 1.5f));
    }
    return c;
}

// A stroke lifts the animal, and it sinks back.
float rise(const Medusa& m, const Clock& ck, float ago)
{
    float k = 0;
    for (const float h : m.hits) {
        const float a = h - ago;
        if (a > 0 && a < 4)
            k = std::max(k, ease(a / .6f) * (1 - ease((a - .6f) / 3.4f)));
    }
    const float phase = h01(m.key + 2);
    return -m.R * (.055f * std::sin(ck(1.05) - ago * 1.05f + phase * kTau - 1.5f) + .10f * k);
}

Medusa medusaOf(const Frame& f, const Session& s, const Place& p, const Clock& ck, float view)
{
    Medusa m;
    m.s     = &s;
    m.place = &p;
    m.key   = s.key;
    m.there = presence(s.life, f.now);
    m.R     = p.v[kR] * (.7f + .3f * m.there);
    m.lane  = p.v[kLane];
    m.laneX = p.x + p.v[kLaneX];
    m.strand = p.v[kStrand];
    m.z     = p.z;
    setMood(f, m);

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
        if (m.hits.size() < 24 && sinceSeen(f.scene, h, f.now) < 7000)
            m.hits.push_back(age);
    }
    m.heat = std::min(1.f, warm / 26);

    const auto warmth = [&](Col a, Col b, Col c) {
        return m.heat < .5f ? mix(a, b, m.heat * 2) : mix(b, c, m.heat * 2 - 1);
    };
    m.body = mix(warmth(kSea, kBlue, kCoral * .95f), kRed, m.need);
    m.edge = mix(warmth(mix(kSea, kPearl, .42f), mix(kLilac, kPearl, .45f), mix(kCoral, kPearl, .35f)),
                 Col{1, .10f, .08f}, m.need);

    m.light = m.there * (m.work + .85f * m.need + .52f * m.wait + .42f * m.idle);
    m.organ = m.there * (m.work * (.45f + .85f * m.heat) + .5f * m.need + .26f * m.wait + .18f * m.idle);

    const auto sessions = f.scene.sessions.size();
    m.steps             = sessions <= 4 ? 44 : sessions <= 9 ? 20 : 13;
    const auto points   = static_cast<std::size_t>(m.steps) + 1;
    m.bell.resize(points);
    m.path.resize(points * kStrands);

    const float phase = h01(m.key + 2);
    std::array<float, kStrands> sn{}, cs{}, wave{}, shorter{};
    for (std::size_t j = 0; j < kStrands; ++j) {
        const float a = kTau * (j + .37f) / kStrands;
        sn[j]         = std::sin(a);
        cs[j]         = std::cos(a);
        wave[j]       = j * 1.7f + phase * 20;
        shorter[j]    = .05f * (1 + std::sin(wave[j] * 3.1f));
    }
    const float hang = std::clamp(m.lane * .5f - 40 * view, m.R * .35f, m.R * .85f);
    const float room = std::min({1.6f, m.lane / 330 / view, m.strand / 260 / view}) * view;
    const float w95 = ck(.95), w15 = ck(1.5), w17 = ck(.17), w31 = ck(.31), w27 = ck(.27);
    for (int k = 0; k <= m.steps; ++k) {
        // The strands follow what the bell did, so a stroke travels down them.
        const float u = static_cast<float>(k) / m.steps, ago = kLag * u;
        const V3    c{p.x + 9 * view * std::sin(w31 - ago * .31f + phase * kTau),
                   p.y + rise(m, ck, ago), 0};
        Bell&       b = m.bell[static_cast<std::size_t>(k)];
        b = bellAt(c, m.R, .10f * std::sin(w27 - ago * .27f + phase * 9) * (1 - .3f * u),
                   squeeze(m, ck, ago));

        const Bell::Ring rim    = b.ring(1);
        const float      loose  = ease(u * 2.6f), swing = room * std::min(1.f, u * 2.2f);
        // The slow current is the same for all of them.
        const float      drift  = 26 * room * u * std::sin(w17 + p.x / view * .0012f + u * 2.6f);
        for (std::size_t j = 0; j < kStrands; ++j) {
            const V3    r  = b.at(rim, sn[j], cs[j]);
            const float to = m.laneX + hang * sn[j] * (1 - .15f * u);
            const float x  = r.x + (to - r.x) * loose + drift +
                            swing * (13 * std::sin(u * 8.5f - w95 + wave[j]) +
                                     6 * std::sin(u * 17 - w15 + wave[j] * 2));
            m.path[j * points + static_cast<std::size_t>(k)] = {
                x, r.y + m.strand * u * (1 - shorter[j]), 0};
        }
    }
    const float own = stroke01(ck.part(6.5, phase));
    m.beat          = 1 - m.need * .42f * (1 - own);
    return m;
}

// Lean and contraction for the shader, see bg_abyss.hlsl.
float packed(const Bell& b)
{
    const float lean = std::atan2(b.side.y, b.side.x);
    return std::floor(2000 + 8000 * lean) + .9f * std::clamp(b.con, 0.f, .99f);
}

// Rings of light through the water, one for each call.
void callRings(Canvas& g, const Medusa& m, float view)
{
    int left = 5;
    for (const float age : m.hits) {
        if (age <= 0 || age > 2.2f || left-- == 0)
            continue;
        const float u = age / 2.2f;
        const float f = (1 - u) * (1 - u) * std::min(1.f, age * 12) * m.there;
        const V3    c = m.bell[0].c + V3{0, m.R * .35f * u, 0};
        const float r = m.R * (1 + 1.7f * std::sqrt(u));
        g.arc(c, kX, kY * .36f, r, (2.4f * (1 - u) + .5f) * view, 0, kTau, m.edge * (1.1f * f));
        g.arc(c, kX, kY * .36f, r * .92f, m.R * .06f, 0, kTau, m.body * (.10f * f));
        g.arc(c - V3{0, m.R * .4f, 0}, kX, kY, r * 1.02f, 1.2f * view, 0, kTau, m.edge * (.22f * f));
    }
}

void strands(Canvas& g, const Medusa& m, float bw)
{
    const float dark   = m.there * (m.work + .20f * m.need + .55f * m.wait + .5f * m.idle);
    const auto  points = static_cast<std::size_t>(m.steps) + 1;
    std::array<float, 46> fade{};
    for (int k = 0; k <= m.steps; ++k)
        fade[static_cast<std::size_t>(k)] = std::pow(1 - static_cast<float>(k) / m.steps, 1.1f);

    // The far half first.
    for (const bool far : {true, false}) {
        for (std::size_t j = 0; j < kStrands; ++j) {
            if ((std::cos(kTau * (j + .37f) / kStrands) < 0) != far)
                continue;
            const float f = dark * (far ? .15f : .27f);
            for (std::size_t k = 0; k + 1 < points; ++k) {
                const float u = static_cast<float>(k) / m.steps, v = (k + 1.f) / m.steps;
                g.line(m.path[j * points + k], m.path[j * points + k + 1], (2.2f - 1.5f * u) * bw,
                       (2.2f - 1.5f * v) * bw, m.body, f * fade[k], f * fade[k + 1]);
            }
        }
    }
}

// Four frilled ribbons from under the crown.
void arms(Canvas& g, const Medusa& m, const Clock& ck, float bw)
{
    const float reach = std::min(.62f, m.R * 2.7f / std::max(m.strand, 1.f));
    const Col   c     = mix(mix(kCoral, kPearl, .18f), kRed * .55f, m.need);
    const float e     = (.20f * m.light + .24f * m.organ) * (1 - m.need) + .26f * m.beat * m.need * m.there;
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
    const std::uint64_t k   = m.key ^ (static_cast<std::uint64_t>(atMs) * 2654435761u);
    const float         age = std::clamp((now - atMs) / 3'600'000.f, 0.f, 1.f);
    return m.on(std::min(kStrands - 1, static_cast<int>(h01(k) * kStrands)),
                .015f + .975f * std::pow(age, .72f));
}

// One for each call of the last hour. `share` is below 1 when all animals
// together have more than can be drawn, and then some of the old ones are left out.
void beads(Frame& f, const Medusa& m, float bw, float share)
{
    const float calm = m.work + .55f * (1 - m.work);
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
        const V3    p = beadOf(m, h, f.now);
        const float r = (2.3f + 2.3f * y) * bw * small;
        const Col   c = mix(mix(m.body, kPearl, .12f + .55f * y * y), Col{1, .09f, .07f}, m.need);
        // The halo of an old one cannot be seen.
        if (y > .25f)
            f.g.glow(p, r * 4.2f, m.body * (.26f * light * crowd), 2.6f);
        f.g.glow(p, r * 1.2f, c * (1.25f * light * small), .8f);
    }
}

void drawMedusa(Frame& f, const Medusa& m, const Clock& ck, float view, float share)
{
    Canvas&           g    = f.g;
    const std::size_t from = g.inst.size();
    const float       bw   = std::clamp(m.R / 150 / view, .75f, 1.6f) * view;

    callRings(g, m, view);
    strands(g, m, bw);
    arms(g, m, ck, bw);
    beads(f, m, bw, share);

    Flesh k;
    k.body  = m.body;
    k.edge  = m.edge;
    k.light = m.light * m.beat;
    k.organ = m.organ * m.beat * (1 + .5f * m.bell[0].con);
    k.rim   = m.s->context < 0 ? -1.f : std::min(m.s->context, 1.f);
    k.need  = m.need;
    k.dots  = m.wait;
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

// A subagent as a young medusa beside its plate.
struct Young {
    bool  here = false;
    Bell  bell;            // in the plane of its plate
    float light = 0, strand = 0, there = 0;
    std::vector<std::int64_t> calls;   // its own, newest first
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

Young youngOf(const Frame& f, const Drawable& d, const Pose& q, const Clock& ck, float dist,
              std::vector<std::int64_t> calls)
{
    const Place& p    = *d.place;
    const float  id   = h01(p.key);
    const float  side = p.v[0];

    Young y;
    y.here   = true;
    y.there  = d.presence;
    y.calls  = std::move(calls);
    y.light  = d.presence * (.35f + .65f * runningOf(f, d.index));
    y.strand = std::max(24.f, p.h - 46);

    float con = .5f * stroke01(ck.part(3.1, id));
    for (const std::int64_t h : y.calls) {
        const float a = sinceSeen(f.scene, h, f.now) / 1000.f;
        if (a < 1.5f)
            con = std::max(con, a < .2f ? ease(a / .2f) : 1 - ease((a - .2f) / 1.3f));
    }
    const float R = std::clamp(p.h * .45f, 20.f, 27.f) * (.5f + .5f * d.presence);
    const V3    c{q.flat.x - side * (p.w / 2 + kYoung) + 3 * std::sin(ck(.5) + id * 9),
               q.flat.y - p.h / 2 + 22 + R * .55f - 3 * std::sin(ck(2.03) + id * kTau), 0};
    y.bell = bellAt(deep(c, p.z, dist), R, .12f * std::sin(ck(.4) + id * 7), con);
    return y;
}

void drawYoung(Frame& f, const Young& y, const Clock& ck)
{
    Canvas&   g    = f.g;
    const Col body = mix(kSea, kLilac, .6f);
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

void tether(Frame& f, const Medusa& m, const Drawable& d, const Curve& c, float view)
{
    const Col k = mix(d.kind == PanelKind::Work    ? kCoral
                      : d.kind == PanelKind::Agent ? kLilac
                                                   : kSea,
                      kRed * .45f, m.need);
    const bool  going = d.kind == PanelKind::Agent || d.kind == PanelKind::Work;
    const float e     = d.presence * (m.light + (going ? .45f * m.wait * m.there : 0));
    const int   parts = std::clamp(static_cast<int>(len(c.d - c.a) * f.layout.scale / 22), 14, 40);
    stroke(f.g, c, parts, 2 * view, 1.2f * view, k * (.55f * e), 1, .7f, 0, d.presence);
    stroke(f.g, c, parts / 2, 12 * view, 8 * view, k * (.045f * e), 1, .6f, 0, d.presence);

    // Light runs down it when the session, or that subagent, calls a tool.
    if (d.kind != PanelKind::Terminal && d.kind != PanelKind::Agent)
        return;
    const std::int64_t last = d.kind == PanelKind::Agent
                                  ? f.scene.agents[static_cast<std::size_t>(d.index)].lastCallMs
                                  : m.s->lastCallMs;
    const std::int64_t age  = sinceSeen(f.scene, last, f.now);
    if (age >= 1500)
        return;
    const float u    = ease(age / 1500.f);
    const float fade = d.presence * std::min(1.f, (1500 - age) / 250.f);
    stroke(f.g, c, 10, view, 5 * view, kPearl * (1.5f * fade), 0, 1, std::max(0.f, u - .3f), u);
    f.g.glow(c.at(u), 26 * view, k * fade, 2.6f);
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
    if (m.there < .004f)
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
        g.glow(c, w * .74f, {0, 0, 0, .85f * m.there}, .7f, 44 / (w * .74f));
    g.glow(c - V3{0, 8, 0}, w * .75f, m.body * (.10f * m.light * m.beat), 1.8f, .22f);

    const float loud = m.work + (1 - m.work) * .55f;
    const Col   head = mix(mix(m.edge, kPearl, .6f) * (.36f + .89f * m.work + .24f * m.wait + .19f * m.idle),
                           Col{1, .07f, .05f} * (1.5f * m.beat), m.need);
    const Col   sub  = mix(m.edge * (.72f * loud), Col{1, .16f, .12f} * .75f, m.need);
    g.busy           = s.state == State::Working;
    g.text(Font::Head, kHead, {x, y + 27, 0}, kX, kY, head * m.there, s.name, most);
    g.text(Font::Mono, kLine, {x, y + 47, 0}, kX, kY, sub * m.there, line, most);
    g.busy = false;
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

void messages(Frame& f, const std::vector<Medusa>& all, float view, float dist)
{
    // Many messages, few pairs.
    constexpr float    kUnknown = 9;
    std::vector<float> bends(all.size() * all.size(), kUnknown);
    const auto         path = [&](const Flight& m) {
        const Medusa &a = all[static_cast<std::size_t>(m.from)], &b = all[static_cast<std::size_t>(m.to)];
        float&        bend = bends[static_cast<std::size_t>(m.from) * all.size() + static_cast<std::size_t>(m.to)];
        if (bend == kUnknown)
            bend = bendFor(f, *a.place, *b.place);
        const Key key = f.scene.messages[static_cast<std::size_t>(m.index)].key;
        return swimPath(heartOf(a, dist), heartOf(b, dist), bend * (.9f + .2f * h01(key + 1)));
    };
    for (const Flight& m : flightsOf(f)) {
        const Medusa &a = all[static_cast<std::size_t>(m.from)], &b = all[static_cast<std::size_t>(m.to)];
        if (m.flies && a.s && b.s)
            wake(f.g, path(m), m.age, std::min(a.there, b.there), view);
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
    st.dist       = kDist * f.layout.W / kWide;
    st.yaw        = .016f * std::sin(ck(.11));
    st.pitch      = .010f * std::sin(ck(.083) + 1);
    st.fogLen     = 1700 * f.layout.W / kWide;
    st.blur       = .0005f * kWide / f.layout.W;
    st.haze0      = {.0010f, .0050f, .0085f};
    st.haze1      = {.012f, .046f, .062f};
    st.bloom      = .24f;
    st.aberration = .0016f;
    st.vignette   = .62f;
}

void draw(Frame& f)
{
    const Clock ck{f.t};
    setStyle(f, ck);
    Canvas&     g    = f.g;
    const float K    = f.layout.scale;
    const float dist = f.style.dist / K;
    const float view = f.layout.W / kWide / K;

    std::vector<Medusa> all(f.scene.sessions.size());
    std::size_t         calls = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Session& s = f.scene.sessions[i];
        const Place*   p = f.layout.session(s.key);
        if (!p)
            continue;
        all[i] = medusaOf(f, s, *p, ck, view);
        calls += s.calls.size();

        const Medusa& m    = all[i];
        const float   near = (dist + m.z) / dist;
        Light         l;
        l.p   = deep(m.bell[0].c, m.z, dist) * K;
        l.r   = m.R * near * K;
        l.c   = m.body * (m.light * m.beat * (.40f + m.work * (.22f + .30f * m.bell[0].con)));
        l.c.a = packed(m.bell[0]);
        g.lights.push_back(l);
    }

    // Plates with their poses, and the young beside those of subagents.
    std::vector<Drawable> panels = drawables(f);
    std::erase_if(panels, [&](const Drawable& d) { return !all[static_cast<std::size_t>(d.session)].s; });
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
    for (std::size_t i = 0; i < panels.size(); ++i)
        if (panels[i].kind == PanelKind::Agent) {
            const auto a = static_cast<std::size_t>(panels[i].index);
            young[a]     = youngOf(f, panels[i], poses[i], ck, dist, std::move(own[a]));
        }

    sharedLines(f, all, view, dist);
    for (std::size_t i = 0; i < panels.size(); ++i) {
        const Drawable& d = panels[i];
        const Medusa&   m = all[static_cast<std::size_t>(d.session)];
        // A cord ends in the young one's crown, a tether at the plate. It starts at
        // the subagent that owns the thing, or at the session.
        const V3 to = d.kind == PanelKind::Agent
                          ? [&] {
                                const Bell& b = young[static_cast<std::size_t>(d.index)].bell;
                                return b.c + b.up * b.R;
                            }()
                          : holdOf(d, poses[i]);
        const Young* from = d.agent >= 0 ? &young[static_cast<std::size_t>(d.agent)] : nullptr;
        const V3     a    = from && from->here ? from->bell.c : rimAnchor(m, *d.place, dist);
        const float  sway = 7 * view * std::sin(ck(.6) + h01(d.place->key + 5) * kTau);
        tether(f, m, d, tetherPath(a, to, d.place->v[0], sway), view);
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
    for (const Medusa* m : order)
        drawMedusa(f, *m, ck, view, share);

    messages(f, all, view, dist);

    for (const Young& y : young)
        if (y.here && y.there > .004f)
            drawYoung(f, y, ck);
    for (std::size_t i = 0; i < panels.size(); ++i)
        plate(f, all[static_cast<std::size_t>(panels[i].session)], panels[i], poses[i]);
    for (const Medusa& m : all)
        if (m.s)
            label(f, m);
    sharedNames(f, all, view);

    stream(f, mix(kSea, kPearl, .25f), Col{.60f, .76f, .82f} * .85f);
}

} // namespace

const Look kAbyss{"abyss", L"Abyss", kSize, layout, draw, kBg_abyss};

} // namespace cx::wet
