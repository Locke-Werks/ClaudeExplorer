#include "draw/core.h"
#include "draw/motion.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBg_substrate.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

// Substrate: a circuit board in amber, seen at an angle. Every session is a chip,
// its subagents, tools and tasks are parts mounted on it, and messages run as
// light through traces in the board. bg_substrate.hlsl draws the board with its copper
// and the haze above. This file decides what lights them.
//
// A chip and a part keep the place of their top left corner, so that a chip can
// grow to the right and down without anything on it moving. In this look x and y
// of a Place are that corner, and w and h the size, all in the plane of the board.
namespace cx::wet {
namespace {

constexpr Col kAmber{1.0f, .38f, .045f};
constexpr Col kPale{1.0f, .74f, .36f};
constexpr Col kWhite{1.0f, .90f, .75f};
constexpr Col kFull{1.0f, .27f, .02f};   // a context that is nearly used up

// All depths and distances are for a picture 2940 pixels wide and grow with it.
constexpr float kWide  = 2940;
constexpr float kDist  = 2600;    // of the camera
constexpr float kPitch = -.30f;   // the board leans away at the top
constexpr float kYaw   = -.06f;
constexpr float kLift  = -50;

// What the camera may move around that, to either side.
constexpr Sway kSway{0, 0, 0, 50, 50, 0};

constexpr float kColumn = 500;   // of a chip
constexpr float kIndent = 24;    // of a part in its column
constexpr float kPart   = 462;
constexpr float kRail   = 11;    // the wire that the parts of a column hang on
constexpr float kJoint  = 17;    // below the top of a part
constexpr float kHeader = 46;
constexpr float kStrip  = 53;    // the hour of calls, to kStrip + 21
constexpr float kNote   = 97;    // baseline of the line that says what it is about
constexpr float kBody   = 115;   // what comes after that
constexpr float kApart  = 8;     // between parts
constexpr float kFoot   = 12;
constexpr float kRise   = -14;   // depth of the parts, above the chip
constexpr float kBuried = 44;    // depth of the traces, below it

constexpr PanelSize kSize{kColumn, kPart, kPart, kPart, 14.5f, 19, 34, 10, 6, 5, 5, 14};

// ------------------------------------------------------------------- ground

// The part of the board that stays in the picture and clear of the stream
// wherever the camera drifts. The board leans, so this is no rectangle: it gets
// narrower towards the viewer.
class Ground {
public:
    Ground(const LayoutTask& task, float scale)
        : W_(task.W / scale), H_(task.H / scale), unit_(task.W / kWide / scale),
          margin_(14 * task.ui / scale), stream_((task.streamH() + 12 * task.ui) / scale)
    {
        for (int i = 0; i < 32; ++i) {
            const auto side = [i](int bit) { return i & bit ? 1.f : -1.f; };
            Camera     c;
            const float yaw = kYaw + side(1) * kSway.yaw, pitch = kPitch + side(2) * kSway.pitch;
            c.cy = std::cos(yaw);
            c.sy = std::sin(yaw);
            c.cp = std::cos(pitch);
            c.sp = std::sin(pitch);
            c.at = V3{side(4) * kSway.x, side(8) * kSway.y, side(16) * kSway.z} * unit_;
            cameras_[static_cast<std::size_t>(i)] = c;
        }

        // The yaw tilts the upper and lower limit, so a little height is given up
        // for the full width: the largest area counts.
        const float y0 = edge(0, 0, 0, -1) * .999f, y1 = edge(0, 0, 0, 1) * .999f;
        float       top = y0, bottom = y1, most = 0;
        for (int i = 0; i < kRows; ++i) {
            const float y    = y0 * (1 - i / static_cast<float>(kRows));
            const float area = (right(y) - left(y)) * (y1 - y);
            if (area > most) {
                most = area;
                top  = y;
            }
        }
        most = 0;
        for (int i = 0; i < kRows; ++i) {
            const float y    = y1 * (1 - i / static_cast<float>(kRows));
            const float area = (right(y) - left(y)) * (y - top);
            if (area > most) {
                most   = area;
                bottom = y;
            }
        }
        const float x0 = left(top), x1 = right(top);
        middle_     = {(x0 + x1) / 2, (top + bottom) / 2, 0};
        room_.W     = x1 - x0;
        room_.H     = bottom - top;
        room_.margin = 0;
    }

    const Room& room() const { return room_; }
    V3          middle() const { return middle_; }   // of the room, on the board

    // What the room has too much at its lower corners, as boxes that are in the way.
    std::vector<Box> walls(float gap) const
    {
        constexpr int    kSteps = 8;
        std::vector<Box> out;
        for (int i = 0; i < kSteps; ++i) {
            const float h = room_.H / kSteps;
            const float y = -room_.H / 2 + (i + .5f) * h;
            const float x0 = left(middle_.y + y + h / 2) - middle_.x;
            const float x1 = right(middle_.y + y + h / 2) - middle_.x;
            Box b;
            b.fixed = true;
            b.hw    = 300;
            b.hh    = h / 2;
            b.y     = y;
            b.x     = x0 - gap - b.hw;
            out.push_back(b);
            b.x = x1 + gap + b.hw;
            out.push_back(b);
        }
        return out;
    }

    bool holds(float x, float y, float w, float h) const
    {
        return visible(x, y) && visible(x + w, y) && visible(x, y + h) && visible(x + w, y + h);
    }

private:
    static constexpr int kRows = 28;

    struct Camera {
        float cy = 1, sy = 0, cp = 1, sp = 0;
        V3    at;
    };

    // The camera of common.hlsli, for a point of the board.
    bool visible(float x, float y) const
    {
        const float dist = kDist * unit_;
        return std::all_of(cameras_.begin(), cameras_.end(), [&](const Camera& c) {
            const V3    p{x - c.at.x, y - c.at.y, -c.at.z};
            const float vx = p.x * c.cy + p.z * c.sy, z = -p.x * c.sy + p.z * c.cy;
            const float vy = p.y * c.cp - z * c.sp, vz = p.y * c.sp + z * c.cp;
            const float k  = dist / std::max(dist + vz, dist * .1f);
            const float sx = vx * k, sy = vy * k + kLift * unit_;
            return std::fabs(sx) <= W_ / 2 - margin_ && sy <= H_ / 2 - margin_ &&
                   sy >= -H_ / 2 + stream_;
        });
    }

    // How far one can go from (x, y) into a direction. Returns the coordinate
    // that changes.
    float edge(float x, float y, float dx, float dy) const
    {
        float in = 0, out = W_ + H_;
        for (int i = 0; i < 22; ++i) {
            const float m = (in + out) / 2;
            (visible(x + dx * m, y + dy * m) ? in : out) = m;
        }
        return dx != 0 ? x + dx * in : y + dy * in;
    }
    float left(float y) const { return edge(0, y, -1, 0); }
    float right(float y) const { return edge(0, y, 1, 0); }

    float                  W_, H_, unit_, margin_, stream_;
    std::array<Camera, 32> cameras_;
    Room                   room_;
    V3                     middle_;
};

// -------------------------------------------------------------------- chips

struct Part {
    std::size_t wanted = 0;   // index into LayoutTask::wanted
    int         column = 0;
    float       y      = 0;   // from the top of the chip
    float       h      = 0;
};

struct Chip {
    Key                      key = 0;
    float                    x = 0, y = 0, w = kColumn, h = 0;
    float                    body     = kBody;   // where parts begin in the first column
    int                      terminal = -1;      // index into LayoutTask::wanted
    bool                     works    = false;
    std::vector<std::size_t> wants;            // its other panels
    std::vector<Part>        parts;

    float top(int column) const { return column == 0 ? body : kBody; }

    void fit()
    {
        w = kColumn;
        h = body;
        for (const Part& p : parts) {
            w = std::max(w, kColumn * (p.column + 1));
            h = std::max(h, p.y + p.h);
        }
        h += kFoot;
    }
};

std::vector<Chip> chipsOf(const LayoutTask& task)
{
    std::vector<Chip> chips(task.sessions.size());
    for (std::size_t i = 0; i < chips.size(); ++i) {
        const Session& s = task.scene.sessions[static_cast<std::size_t>(task.sessions[i])];
        chips[i].key     = s.key;
        chips[i].works   = s.state == State::Working;
    }
    for (std::size_t i = 0; i < task.wanted.size(); ++i) {
        const Wanted& w = task.wanted[i];
        const auto    s = std::find(task.sessions.begin(), task.sessions.end(), w.session);
        Chip&         c = chips[static_cast<std::size_t>(s - task.sessions.begin())];
        if (w.kind == PanelKind::Terminal) {
            c.terminal = static_cast<int>(i);
            c.body     = kBody + (w.rows ? w.rows * kSize.line : 0);
        } else {
            c.wants.push_back(i);
        }
    }
    return chips;
}

// A chip with a lot on it grows sideways: its parts go into as many columns as
// keep it about `tall`.
void mount(const LayoutTask& task, Chip& c, float tall)
{
    float sum = c.body;
    for (const std::size_t i : c.wants)
        sum += task.wanted[i].h + kApart;

    std::vector<float> end(static_cast<std::size_t>(
                               std::clamp(static_cast<int>(std::ceil(sum / tall)), 1, 3)),
                           kBody);
    end[0] = c.body;

    // The tall ones choose their column first, so that all end at about the same
    // height. Within a column the order of the scene stays.
    std::vector<std::size_t> order = c.wants;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return task.wanted[a].h > task.wanted[b].h;
    });
    c.parts.clear();
    for (const std::size_t i : order) {
        const auto k = std::min_element(end.begin(), end.end());
        c.parts.push_back({i, static_cast<int>(k - end.begin()), 0, task.wanted[i].h});
        *k += task.wanted[i].h + kApart;
    }
    std::sort(c.parts.begin(), c.parts.end(),
              [](const Part& a, const Part& b) { return a.wanted < b.wanted; });
    std::fill(end.begin(), end.end(), kBody);
    end[0] = c.body;
    for (Part& p : c.parts) {
        float& y = end[static_cast<std::size_t>(p.column)];
        p.y      = y;
        y += p.h + kApart;
    }
    c.fit();
}

// Finds a place for all chips at this scale. Returns false when one has none.
// With `spare` the board below a working chip stays free for one more part, so
// that its next tool does not make everything move.
bool arrange(std::vector<Chip>& chips, const Ground& ground, float gap, bool spare)
{
    const std::size_t n      = chips.size();
    const auto        height = [spare](const Chip& c) {
        return c.h + (spare && c.works ? kSize.head + kApart : 0);
    };

    // The large ones first, they are the hardest to place.
    std::stable_sort(chips.begin(), chips.end(),
                     [](const Chip& a, const Chip& b) { return a.w * a.h > b.w * b.h; });
    std::vector<float> area;
    for (const Chip& c : chips)
        area.push_back(c.w * height(c));

    Room room = ground.room();
    room.gap  = gap;

    std::vector<Box> t = territories(area, room);
    if (n == 2) {
        // Two stand one behind the other, the larger one in front.
        t[0].x = -.03f * room.W;
        t[0].y = .22f * room.H;
        t[1].x = .02f * room.W;
        t[1].y = -.22f * room.H;
    }
    std::vector<Box>  b     = ground.walls(gap);
    const std::size_t first = b.size();
    for (std::size_t i = 0; i < n; ++i) {
        Box q;
        q.x  = t[i].x;
        q.y  = t[i].y;
        q.hw = chips[i].w / 2;
        q.hh = height(chips[i]) / 2;
        q.pull = 0;
        b.push_back(q);
    }
    relax(b, 500, room);

    // Over the whole board, except for one or two, which stay together.
    for (int pass = 0; pass < 2; ++pass) {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (std::size_t i = first; i < b.size(); ++i) {
            x0 = std::min(x0, b[i].x - b[i].hw);
            x1 = std::max(x1, b[i].x + b[i].hw);
            y0 = std::min(y0, b[i].y - b[i].hh);
            y1 = std::max(y1, b[i].y + b[i].hh);
        }
        const float sx = std::clamp(room.W * .94f / (x1 - x0), .8f, n < 3 ? 1.f : 1.35f);
        const float sy = std::clamp(room.H / (y1 - y0), .8f, n < 3 ? 1.f : 1.25f);
        for (std::size_t i = first; i < b.size(); ++i) {
            b[i].x = (b[i].x - (x0 + x1) / 2) * sx;
            b[i].y = (b[i].y - (y0 + y1) / 2) * sy;
        }
        relax(b, 500, room);
    }
    if (pack(b, room) > 0)
        return false;

    for (std::size_t i = 0; i < n; ++i) {
        chips[i].x = ground.middle().x + b[first + i].x - chips[i].w / 2;
        chips[i].y = ground.middle().y + b[first + i].y - b[first + i].hh;
    }
    return true;
}

bool apart(const Chip& a, const Chip& b, float gap)
{
    return a.x + a.w + gap <= b.x + .5f || b.x + b.w + gap <= a.x + .5f ||
           a.y + a.h + gap <= b.y + .5f || b.y + b.h + gap <= a.y + .5f;
}

bool stands(const std::vector<Chip>& chips, std::size_t i, const Ground& ground, float gap)
{
    const Chip& c = chips[i];
    if (!ground.holds(c.x, c.y, c.w, c.h))
        return false;
    for (std::size_t j = 0; j < chips.size(); ++j)
        if (j != i && !apart(c, chips[j], gap))
            return false;
    return true;
}

bool roomOn(const Chip& c, int column, float y, float h)
{
    if (y < c.top(column) - .5f)
        return false;
    return std::none_of(c.parts.begin(), c.parts.end(), [&](const Part& p) {
        return p.column == column && y < p.y + p.h + kApart - .5f && p.y < y + h + kApart - .5f;
    });
}

// Everything stays where it was. What is new takes a free spot on its chip, or
// the chip grows if the board beside it is free.
bool remount(const LayoutTask& task, std::vector<Chip>& chips, const Ground& ground, float gap)
{
    struct Homeless {
        std::size_t chip, wanted;
        const Place* was;
    };
    std::vector<Homeless> homeless;

    for (std::size_t i = 0; i < chips.size(); ++i) {
        Chip&        c = chips[i];
        const Place* p = task.previous->session(c.key);
        c.x            = p->x;
        c.y            = p->y;
        for (const std::size_t k : c.wants) {
            const Wanted& w   = task.wanted[k];
            const Place*  was = task.previous->panel(w.key);
            if (!task.kept(w)) {
                homeless.push_back({i, k, was});
                continue;
            }
            const int column = static_cast<int>(std::lround((was->x - c.x - kIndent) / kColumn));
            if (!roomOn(c, column, was->y - c.y, w.h))
                return false;
            c.parts.push_back({k, column, was->y - c.y, w.h});
        }
        c.fit();
    }
    for (std::size_t i = 0; i < chips.size(); ++i)
        if (!stands(chips, i, ground, gap))
            return false;

    // Those that only changed their size come before the new ones.
    std::stable_sort(homeless.begin(), homeless.end(), [](const Homeless& a, const Homeless& b) {
        return (a.was != nullptr) > (b.was != nullptr);
    });
    for (const Homeless& q : homeless) {
        Chip&       c = chips[q.chip];
        const float h = task.wanted[q.wanted].h;

        const auto grown = [&](const Part& p) {
            const Chip before = c;
            c.parts.push_back(p);
            c.fit();
            const bool  ok   = stands(chips, q.chip, ground, gap);
            const float cost = ok ? c.w * c.h : -1;
            c                = before;
            return cost;
        };

        Part  best;
        float least = 1e30f;
        if (q.was) {
            const int column = static_cast<int>(std::lround((q.was->x - c.x - kIndent) / kColumn));
            const Part p{q.wanted, column, q.was->y - c.y, h};
            if (roomOn(c, column, p.y, h) && grown(p) >= 0) {
                best  = p;
                least = 0;
            }
        }
        if (least > 0) {
            for (int column = 0; column < 4; ++column) {
                std::vector<float> starts{c.top(column)};
                for (const Part& p : c.parts)
                    if (p.column == column)
                        starts.push_back(p.y + p.h + kApart);
                for (const float y : starts) {
                    if (!roomOn(c, column, y, h))
                        continue;
                    const Part  p{q.wanted, column, y, h};
                    const float cost = grown(p);
                    if (cost >= 0 && cost + y < least) {
                        least = cost + y;
                        best  = p;
                    }
                }
            }
        }
        if (least > 1e29f)
            return false;
        c.parts.push_back(best);
        c.fit();
    }
    return true;
}

void putInto(const LayoutTask& task, const std::vector<Chip>& chips, Layout& out)
{
    const auto put = [](Place p, float x, float y, float w, float h) {
        p.x  = x;
        p.y  = y;
        p.w  = w;
        p.h  = h;
        p.hw = w / 2;
        p.hh = h / 2;
        return p;
    };
    for (const Chip& c : chips) {
        Place p;
        p.key = c.key;
        out.sessions.push_back(put(p, c.x, c.y, c.w, c.h));
        if (c.terminal >= 0) {
            const Wanted& w = task.wanted[static_cast<std::size_t>(c.terminal)];
            out.panels.push_back(put(placeFor(w), c.x, c.y + kBody, w.w, w.h));
        }
        for (const Part& q : c.parts) {
            const Wanted& w = task.wanted[q.wanted];
            Place         m = put(placeFor(w), c.x + q.column * kColumn + kIndent, c.y + q.y, w.w, w.h);
            m.z             = kRise;
            out.panels.push_back(m);
        }
    }
}

bool layout(LayoutTask& task, Layout& out)
{
    const std::size_t n = task.sessions.size();
    if (n == 0) {
        out.scale = task.fitScale(1, .5f, 1.25f);
        return true;
    }

    std::vector<Chip> chips = chipsOf(task);
    if (task.previous) {
        out.scale = task.previous->scale;
        const Ground ground(task, out.scale);
        if (!remount(task, chips, ground, std::max(26.f, 17 * task.ui / out.scale)))
            return false;
        putInto(task, chips, out);
        return true;
    }

    float area = 0;
    for (Chip& c : chips) {
        mount(task, c, 560);
        area += (c.w + 70) * (c.h + 60);
    }
    out.scale = task.fitScale(area, n < 3 ? .30f : .56f, 1.25f);
    const Ground ground(task, out.scale);

    // Wide gutters if they fit. Other shapes of the chips only once the text
    // cannot get smaller, because each try takes time.
    const float least = std::max(28.f, 18 * task.ui / out.scale);
    bool        ok    = arrange(chips, ground, std::max(least, 52.f), true) ||
              arrange(chips, ground, least, true);
    if (!ok && task.atFloor) {
        for (const float tall : {380.f, 820.f}) {
            for (Chip& c : chips)
                mount(task, c, tall);
            ok = arrange(chips, ground, least, true);
            if (ok)
                break;
        }
        // The spare board goes last, when all panels are folded already.
        if (!ok && task.floor < 1)
            ok = arrange(chips, ground, least, false);
    }
    putInto(task, chips, out);
    return ok;
}

// ------------------------------------------------------------------ anchors

// Where motion starts and lands. All of them follow the layout while it glides.

V3 chipMiddle(const Place& p) { return {p.x + p.w / 2, p.y + p.h / 2, 0}; }
V3 headerMiddle(const Place& p) { return {p.x + p.w / 2, p.y + kHeader / 2, 0}; }

// On the strip of the last hour, `age` 0 is now and 1 an hour ago.
V3 stripAt(const Place& p, float age)
{
    return {p.x + 14 + (p.w - 28) * (1 - age), p.y + kStrip, 0};
}

// Where a part is soldered to the rail of its column, and the rail beside it.
V3 partJoint(const Place& p) { return {p.x, p.y + kJoint, kRise}; }
V3 railAt(const Place& p, float y) { return {p.x - kIndent + kRail, y, 0}; }

V3 partMiddle(const Place& p) { return {p.x + p.w / 2, p.y + p.h / 2, kRise}; }

// ------------------------------------------------------------------- traces

// The way of a message through the board: straight, at 45 degrees, straight.
struct Trace {
    std::array<V3, 4> p;

    float length() const { return len(p[1] - p[0]) + len(p[2] - p[1]) + len(p[3] - p[2]); }

    V3 at(float u) const
    {
        float left = std::clamp(u, 0.f, 1.f) * length();
        for (std::size_t i = 0; i < 3; ++i) {
            const float l = len(p[i + 1] - p[i]);
            if (left <= l || i == 2)
                return mix(p[i], p[i + 1], l > .01f ? std::min(1.f, left / l) : 0);
            left -= l;
        }
        return p[3];
    }

    Trace shifted(float d) const
    {
        Trace t = *this;
        for (V3& q : t.p)
            q = q + V3{d, d, 0};
        return t;
    }

    Trace reversed() const { return {{p[3], p[2], p[1], p[0]}}; }
};

// The stretch of a trace from u0 to u1, width and light running along with it.
void run(Canvas& g, const Trace& t, float u0, float u1, float w0, float w1, Col c, float a0 = 1,
         float a1 = 1)
{
    if (u1 <= u0)
        return;
    const float L    = std::max(t.length(), 1.f);
    float       from = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const float l = len(t.p[i + 1] - t.p[i]);
        if (l < .01f)
            continue;
        const float to = from + l / L;
        const float lo = std::max(from, u0), hi = std::min(to, u1);
        if (hi > lo) {
            const auto on = [&](float u) { return mix(t.p[i], t.p[i + 1], (u - from) / (to - from)); };
            const float m0 = (lo - u0) / (u1 - u0), m1 = (hi - u0) / (u1 - u0);
            g.line(on(lo), on(hi), w0 + (w1 - w0) * m0, w0 + (w1 - w0) * m1, c, a0 + (a1 - a0) * m0,
                   a0 + (a1 - a0) * m1);
        }
        from = to;
    }
}

// Which part of the way from a to b lies under a chip. False when none does.
bool under(V3 a, V3 b, const Place& c, float& from, float& to)
{
    from = 0;
    to   = 1;
    const auto clip = [&](float s, float d, float lo, float hi) {
        if (std::fabs(d) < 1e-4f)
            return s > lo && s < hi;
        const float u = (lo - s) / d, v = (hi - s) / d;
        from = std::max(from, std::min(u, v));
        to   = std::min(to, std::max(u, v));
        return from < to;
    };
    return clip(a.x, b.x - a.x, c.x, c.x + c.w) && clip(a.y, b.y - a.y, c.y, c.y + c.h);
}

Trace bent(V3 a, V3 b, float share)
{
    const V3    d    = b - a;
    const float m    = std::min(std::fabs(d.x), std::fabs(d.y));
    const V3    slant{d.x < 0 ? -m : m, d.y < 0 ? -m : m, 0};
    const V3    rest = d - slant;
    return {{a, a + rest * share, a + rest * share + slant, b}};
}

// From chip a to chip b, bent where the least of it is hidden by others. The
// choice is a soft one: while the chips glide, the trace glides too.
Trace route(const Frame& f, const Place& a, const Place& b, float lane)
{
    const V3 off{lane, lane, kBuried};
    const V3 from = chipMiddle(a) + off, to = chipMiddle(b) + off;

    constexpr std::array<float, 5> kShares{.5f, .25f, .75f, 0, 1};
    std::array<float, 5>           hidden{};
    for (std::size_t i = 0; i < kShares.size(); ++i) {
        const Trace t = bent(from, to, kShares[i]);
        hidden[i]     = 30 * std::fabs(kShares[i] - .5f);
        for (const Place& c : f.layout.sessions) {
            if (c.key == a.key || c.key == b.key)
                continue;
            for (std::size_t k = 0; k < 3; ++k) {
                float u = 0, v = 0;
                if (under(t.p[k], t.p[k + 1], c, u, v))
                    hidden[i] += (v - u) * len(t.p[k + 1] - t.p[k]);
            }
        }
    }
    const float least = *std::min_element(hidden.begin(), hidden.end());
    float       sum = 0, share = 0;
    for (std::size_t i = 0; i < kShares.size(); ++i) {
        const float w = std::exp((least - hidden[i]) / 6);
        sum += w;
        share += w * kShares[i];
    }
    return bent(from, to, share / sum);
}

// The same lane for the same two chips, whatever else is on the board.
float laneOf(Key a, Key b)
{
    return 9.f * (static_cast<int>(hashOf((a ^ b) * 0x9E3779B97F4A7C15ULL) % 9) - 4);
}

// -------------------------------------------------------------------- moods

constexpr float kLong = 1e6f;   // seconds: so long ago that nothing is left of it

// When the big moments strike, in seconds from their beginning.
constexpr float kFalls = 1.12f, kSeat = 1.6f;      // a chip drops and hits the board
constexpr float kFuse  = 1.4f;                     // the fuse of one that ends
constexpr float kTrip  = .9f, kAgain = 1.45f;      // the breaker, and the second beat
constexpr float kPressed = .75f, kFreed = 1.55f;   // the slider of a compaction
constexpr float kClick = 1.0f;                     // a new part is in its place
constexpr float kHome  = 1.05f;                    // a finished one is back in its chip

// A session as it is drawn in this frame, with what happens to it.
struct Drawn {
    const Session* s     = nullptr;
    const Place*   place = nullptr;
    float          there = 1;   // how solid the chip is
    float          text  = 1;   // how present its words are
    float          open  = 1;   // and its parts
    float          awake = 0;   // 1 working, .5 waiting for its background work, 0 not
    float          needs = 0;   // how red it is
    float          loose = 0;   // Awaiting: the outline is dashed
    float          h     = 0;   // it opens from its header
    Col            ink;         // amber, or red when it needs the user
    float          bright = 1;
    float          level = 1, panels = 1;   // for AtLevel: the chip, and the rows in it

    // Seconds since these began, below 0 for never.
    float born = -1, gone = -1, trip = -1, wake = -1, compact = -1, rest = -1;
    float bornRoom = 1, goneRoom = 1, tripRoom = 1, wakeRoom = 1, compactRoom = 1;
    bool  wasRed = false;

    float gold = 0, struck = 0, beat = 0;   // lit up by a call, a message, or in red
    float slide = 0, held = 0;              // where the slider on the strip is
    float charge = 0, leaves = 0;           // light gathered for a message, and where it will go
    float entry = -1, landed = -1;          // where the last message struck its outline
    V3    shift;                            // out of its place
    float tiltX = 0, tiltY = 0;
};

// Light that runs through the copper of the board from the edge of a box.
struct Front {
    V3    at;
    float hw = 0, hh = 0, reach = 0, tail = 100, even = 0, seed = 0;
    Col   c;
};

// A message on its way, with the stretch of its trace that can be seen.
struct Fly {
    Flight     q;
    FlightTime t;
    Trace      way;
    float      from = 0, to = 1;   // where the trace leaves one chip and meets the other
    float      there = 1, room = 1;

    float head() const { return q.flies ? from + (to - from) * t.head : 1; }
};

struct Now {
    Frame&              f;
    Canvas&             g;
    std::vector<Beat>   all;
    std::vector<Drawn>  chips;
    std::vector<Fly>    flies;
    std::vector<Front>  fronts;
};

float sq(float x) { return x * x; }

// How much a session is in a state, 0 to 1, in between while it changes.
template <class F> float level(const Frame& f, const Session& s, F of)
{
    const float u = ease(sinceSeen(f.scene, s.stateMs, f.now) / 900.f);
    return of(s.before) + (of(s.state) - of(s.before)) * u;
}

// Two beats when the breaker trips, then a slow pulse.
float redBeat(double t, float trip, float room)
{
    const float a = trip - kTrip;
    if (a < 0)
        return 0;
    float k = (1.3f * hit(a, .04f, 3.4f) + 1.1f * hit(trip - kAgain, .04f, 3.4f)) * room;
    if (a > 2) {
        const auto slow = static_cast<float>(std::fmod(trip > 1e5f ? t : a - 2.0, 2.5));
        k += .5f * hit(slow, .16f, 1.7f);
    }
    return k;
}

Drawn drawnOf(const Frame& f, const std::vector<Beat>& all, int index)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(index)];
    Drawn          c;
    c.place = f.layout.session(s.key);
    if (!c.place)
        return c;
    const Place& p     = *c.place;
    const float  since = static_cast<float>(std::min<std::int64_t>(
                            sinceSeen(f.scene, s.stateMs, f.now), 1'000'000'000)) / 1000;
    const auto last = [&](EventKind k) { return newest(all, k, index); };

    c.level  = f.level(index);
    c.panels = f.panelLevel(index);

    c.s     = &s;
    c.awake = level(f, s, [](State q) {
        return q == State::Working ? 1.f : q == State::Awaiting ? .5f : 0.f;
    });
    c.loose = level(f, s, [](State q) { return q == State::Awaiting ? 1.f : 0.f; });
    c.h     = p.h;

    // Waiting for the user, and the way out of it. A turn that has to wait for another
    // big moment of the session has not begun yet.
    const Beat* waits = last(EventKind::SessionWaits);
    const Beat* wakes = last(EventKind::SessionWakes);
    float       stops = 1;
    if (s.state == State::NeedsYou) {
        c.trip     = waits ? waits->age : since < 2 ? -1 : kLong;
        c.tripRoom = waits ? waits->room : 1;
        c.needs    = sat((c.trip - kTrip) / .08f);
        c.beat     = redBeat(f.t, c.trip, c.tripRoom);
        // It stops short, and the light sags until the breaker goes.
        if (c.trip >= 0 && c.trip < kTrip)
            stops = .30f + .25f * std::fabs(ringing(c.trip, 2.2f, 1.5f));
        c.awake = c.trip < kTrip ? 1 : .30f;
    } else if (wakes && wakes->age < 4) {
        c.wake     = wakes->age;
        c.wakeRoom = wakes->room;
        c.wasRed   = s.before == State::NeedsYou;
        c.needs    = c.wasRed ? 1 - sat((c.wake - .06f) / .22f) : 0;
        c.awake    = std::max(c.awake, ease(c.wake / .5f));
    } else if (s.before == State::NeedsYou && since < 1) {
        c.needs = 1 - ease(since / .5f);
    }
    if (const Beat* b = last(EventKind::SessionRests); b && b->age < 3)
        c.rest = b->age;

    if (const Beat* b = last(EventKind::SessionAppears); b && b->age < 5 && !s.life.goneMs) {
        const float a = c.born = b->age;
        c.bornRoom    = b->room;
        c.there       = a < kFalls ? 0 : sat((a - kFalls) / .08f);
        c.text        = sat((a - 1.95f) / .22f);
        c.open        = sat((a - 2.25f) / .40f);
        const float u = sat((a - kFalls) / (kSeat - kFalls));
        c.shift.z     = -950 * (1 - u * u) + 30 * ringing(a - kSeat, 4.5f, 5.5f);
        c.tiltX       = .16f * (1 - u) + .020f * ringing(a - kSeat, 5.5f, 5);
        c.tiltY       = -.20f * (1 - u) - .024f * ringing(a - kSeat, 4.7f, 5);
    } else if (!s.life.goneMs) {
        c.there = c.text = c.open = presence(s.life, f.now);
        c.h = kHeader + (p.h - kHeader) * ease(c.there);
    }
    if (s.life.goneMs) {
        const Beat* b = last(EventKind::SessionEnds);
        const float a = c.gone = std::max(0.f, static_cast<float>(f.now - s.life.goneMs) / 1000);
        c.goneRoom    = b ? b->room : 1;
        c.text        = 1 - sat(a / .35f);
        c.open        = 1 - sat(a / .32f);
        c.there       = 1 - ease((a - 1.75f) / .75f);
        const float u = sat((a - kFuse - .08f) / 1.0f);
        c.shift       = V3{0, -30, -620} * (u * u) + kX * (7 * ringing(a - kFuse, 11, 7));
        c.tiltX       = .10f * u * u;
        c.tiltY       = .16f * u * u;
        stops         = a < kFuse ? 1 - .65f * sat(a / 1.2f) : .10f + .9f * hit(a - kFuse, .02f, 9);
    }

    if (const Beat* b = last(EventKind::SessionCompacts); b && b->age < 5) {
        const float a = c.compact = b->age;
        c.compactRoom = b->room;
        c.slide       = .72f * (a < kFreed ? in3(a / kPressed) : 1 - over((a - kFreed) / .45f, 1.1f));
        c.held        = sat((a - .3f) / .45f) * (1 - sat((a - kFreed) / .5f)) * b->room;
        c.shift.z += 34 * in3(a / kPressed) * (1 - over((a - kFreed) / .4f)) * b->room;
        if (a > kPressed && a < kFreed)
            c.shift.x += 1.6f * std::sin(a * 95) * b->room;
        c.shift.x += 9 * ringing(a - kPressed, 7, 9) * b->room;
    }

    // Calls: it dips like the armature of a relay.
    for (const Beat& b : all) {
        if (b.kind != EventKind::CallStarts || b.session != index || b.age > 2)
            continue;
        const float k = b.room * b.flash;
        c.gold        = std::max(c.gold, hit(b.age, .045f, 5.5f) * k);
        if (b.front) {
            c.shift.z += 30 * hit(b.age, .045f, 10) * k;
            c.tiltY += (h01(b.subject) - .5f) * .030f * hit(b.age, .045f, 9) * k;
        }
    }
    if (c.trip >= 0)
        c.shift.x += 8 * (ringing(c.trip - kTrip, 9, 7) + .7f * ringing(c.trip - kAgain, 9, 7)) * c.tripRoom;
    if (c.wake >= 0)
        c.shift.z -= 26 * hit(c.wake, .05f, 6) * c.wakeRoom;

    // What comes nearer would also move away from the middle of the picture. It is to
    // hang above its place, and a little further back, when it falls or lifts out.
    if (c.born >= 0 || c.gone >= 0) {
        const V3    m    = chipMiddle(p) * f.layout.scale;
        const float high = std::min(0.f, c.shift.z), k = high / (kDist * f.layout.W / kWide);
        c.shift.x += m.x * k * .85f;
        c.shift.y += m.y * k * .85f + .20f * high;
    }

    const float calm = 1 + .30f * (1 - sat(c.awake * 2)) * (breathe(f.t, 7, h01(s.key) * kTau) - .5f);
    c.ink    = mix(kAmber, kRed * .8f, c.needs);
    c.bright = (.5f + .5f * c.awake) * calm * stops * (1 + .28f * std::min(c.beat, 1.4f) * c.needs);
    return c;
}

// The board takes light that starts at `at` and dies on its way. `even` is 0 when it
// keeps to some of the ways and 1 when it takes all. The shader draws it, so it takes the
// level of what is drawn now along.
void front(Now& n, V3 at, float hw, float hh, float age, float range, float speed, float decay, Col c,
           float even, Key seed)
{
    if (age < 0)
        return;
    const float k = sat(age / .03f) * std::exp(-age * decay);
    if (k * std::max(c.r, c.g) < .01f)
        return;
    Front q;
    q.at    = at;
    q.hw    = hw;
    q.hh    = hh;
    q.reach = range * (1 - std::exp(-age * speed));
    q.tail  = 50 + .30f * q.reach;
    q.even  = even;
    q.seed  = h01(seed);
    q.c     = c * k * n.f.inBackground(n.g.level);
    n.fronts.push_back(q);
}

void frontOf(Now& n, const Place& p, float age, float range, float speed, float decay, Col c, float even,
             Key seed)
{
    front(n, chipMiddle(p), p.w / 2, p.h / 2, age, range, speed, decay, c, even, seed);
}

// The other way: light is drawn out of the board into a chip, `u` from 0 to 1.
void drawnIn(Now& n, const Place& p, float u, float range, Col c, float even, Key seed)
{
    if (u <= 0 || u >= 1)
        return;
    Front q;
    q.at    = chipMiddle(p);
    q.hw    = p.w / 2;
    q.hh    = p.h / 2;
    q.reach = range * (1 - u * u);
    q.tail  = -(60 + 160 * (1 - u));
    q.even  = even;
    q.seed  = h01(seed);
    q.c     = c * (sat(u * 5) * sat((1 - u) * 8)) * n.f.inBackground(n.g.level);
    n.fronts.push_back(q);
}

// -------------------------------------------------------------------- shapes

// Along the outline of a chip, clockwise from its top left corner.
float around(const Place& p) { return 2 * (p.w + p.h); }

V3 rimAt(const Place& p, float s, V3* out = nullptr)
{
    const float all = around(p);
    s -= std::floor(s / all) * all;
    const auto side = [&](V3 n, V3 at) {
        if (out)
            *out = n;
        return at;
    };
    if (s < p.w)
        return side({0, -1, 0}, {p.x + s, p.y, 0});
    s -= p.w;
    if (s < p.h)
        return side({1, 0, 0}, {p.x + p.w, p.y + s, 0});
    s -= p.h;
    if (s < p.w)
        return side({0, 1, 0}, {p.x + p.w - s, p.y + p.h, 0});
    return side({-1, 0, 0}, {p.x, p.y + p.h - (s - p.w), 0});
}

// The nearest place on the outline.
float rimNear(const Place& p, V3 q)
{
    const float x = std::clamp(q.x - p.x, 0.f, p.w), y = std::clamp(q.y - p.y, 0.f, p.h);
    const std::array<float, 4> d{y, p.w - x, p.h - y, x};
    switch (std::min_element(d.begin(), d.end()) - d.begin()) {
    case 0: return x;
    case 1: return p.w + y;
    case 2: return p.w + p.h + p.w - x;
    default: return 2 * p.w + p.h + p.h - y;
    }
}

// A stretch of the outline. s0 may be above s1, then it runs the other way.
void rimRun(Canvas& g, const Place& p, float s0, float s1, float w0, float w1, Col c, float a0, float a1)
{
    if (s0 > s1) {
        std::swap(s0, s1);
        std::swap(w0, w1);
        std::swap(a0, a1);
    }
    const float all = around(p), L = s1 - s0;
    if (L < .5f)
        return;
    const std::array<float, 4> corners{0, p.w, p.w + p.h, 2 * p.w + p.h};
    float                      s = s0;
    for (int guard = 0; guard < 12 && s < s1 - .01f; ++guard) {
        const float turn = std::floor((s + .01f) / all) * all;
        float       to   = turn + all;
        for (const float k : corners)
            if (turn + k > s + .01f)
                to = std::min(to, turn + k);
        to            = std::min(to, s1);
        const float u = (s - s0) / L, v = (to - s0) / L;
        g.line(rimAt(p, s + .02f), rimAt(p, to - .02f), w0 + (w1 - w0) * u, w0 + (w1 - w0) * v, c,
               a0 + (a1 - a0) * u, a0 + (a1 - a0) * v);
        s = to;
    }
}

// An electric arc. It takes a new way 25 times a second.
void spark(Canvas& g, V3 a, V3 b, float swing, float age, float light, Col c, Key seed)
{
    if (light <= .02f)
        return;
    constexpr int kBends = 9;
    const auto    step   = static_cast<Key>(std::max(0.f, age) * 25);
    const V3      d      = b - a, side = norm(V3{-d.y, d.x, 0});
    V3            from   = a;
    for (int i = 1; i <= kBends; ++i) {
        const float u    = static_cast<float>(i) / kBends;
        const Key   k    = seed * 977 + step * 131 + static_cast<Key>(i);
        const float bow  = 4 * u * (1 - u);
        V3          to   = a + d * u + side * (swing * bow * (h01(k) * 1.6f - .4f));
        to.z -= .6f * swing * bow * h01(k + 7);
        g.line(from, to, 9, 9, c, .16f * light, .16f * light);
        g.line(from, to, 1.8f, 1.8f, mix(c, kWhite, .5f), 1.5f * light, 1.5f * light);
        from = to;
    }
}

void sparks(Now& n, V3 at, V3 way, float spread, int count, float age, float life, Col c, Key seed)
{
    Emitter e;
    e.at       = at;
    e.ball     = 6;
    e.gravity  = {0, 160, 60};
    e.vary     = .85f;
    e.age      = age;
    e.size     = 2.4f;
    e.sizeEnd  = .7f;
    e.stretch  = .035f;
    e.color    = c;
    e.colorEnd = kAmber * .25f;
    if (age < 0)
        return;
    // All grains of one throw are equally fast and would fly as a ball. So it is several
    // throws, each with its own speed and its own way.
    constexpr int kThrows = 5;
    for (int i = 0; i < kThrows; ++i) {
        const Key   own  = seed * 31 + static_cast<Key>(i) * 977;
        const float fast = .16f + .30f * static_cast<float>(i);
        const float turn = kTau * h01(own);
        e.outward  = spread * fast * .75f;
        e.velocity = way * (.5f + fast) + V3{std::cos(turn), std::sin(turn) * .7f, -.3f} * (spread * fast * .55f);
        e.drag     = 2.2f + 1.6f * h01(own + 1);
        e.count    = (count + i) / kThrows;
        e.life     = life * (.6f + .5f * h01(own + 2));
        e.seed     = own;
        n.g.emit(e);
    }
}

// Smoke or steam that rises from a chip and from the edges around it.
void smoke(Now& n, const Place& p, float age, float life, int count, Col c, Key seed)
{
    if (age < 0)
        return;
    // Four wisps from places of their own, or it would be one even patch.
    constexpr int kWisps = 4;
    for (int i = 0; i < kWisps; ++i) {
        const Key own = seed * 31 + static_cast<Key>(i) * 733;
        Emitter   e;
        e.at       = chipMiddle(p) + V3{p.w * .8f * (h01(own + 4) - .5f), p.h * .7f * (h01(own) - .5f), 0};
        e.spreadX  = kX * (14 + 60 * h01(own + 5));
        e.spreadY  = kY * 14.f;
        e.velocity = {20 + 30 * h01(own + 1), -50 - 60 * h01(own + 2), -60};
        e.wander   = 70;
        e.count    = count / kWisps;
        e.life     = life * (.7f + .4f * h01(own + 3));
        e.vary     = .5f;
        e.age      = age;
        e.stagger  = .9f;
        e.size     = 14;
        e.sizeEnd  = 62;
        e.color    = c;
        e.colorEnd = c * .05f;
        e.seed     = own;
        n.g.emit(e);
    }
}

// Moves and tilts everything that was drawn since `from`, as one stiff thing.
void pose(Canvas& g, std::size_t from, V3 pivot, V3 shift, float tiltX, float tiltY)
{
    const float k = g.scale();
    pivot = pivot * k;
    shift = shift * k;
    const auto moved = [&](V3 q) {
        q.z += (q.x - pivot.x) * tiltY + (q.y - pivot.y) * tiltX;
        return q + shift;
    };
    const auto turned = [&](V3 d) { return V3{d.x, d.y, d.z + d.x * tiltY + d.y * tiltX}; };
    for (std::size_t i = from; i < g.inst.size(); ++i) {
        Inst& q = g.inst[i];
        q.o     = moved(q.o);
        if (q.type == static_cast<float>(Shape::Line)) {
            q.u = moved(q.u);
        } else {
            q.u = turned(q.u);
            q.v = turned(q.v);
        }
    }
}

// ------------------------------------------------------------- ends of a trace

struct Ends {
    const Place* a = nullptr;
    const Place* b = nullptr;
    float        there = 0;
};

Ends endsOf(const Now& n, int a, int b)
{
    const Drawn& s = n.chips[static_cast<std::size_t>(a)];
    const Drawn& t = n.chips[static_cast<std::size_t>(b)];
    return {s.place, t.place, s.place && t.place ? std::min(s.text, t.text) : 0};
}

// Always from the lower index to the higher one, so that both directions of a
// conversation share one trace.
Trace traceOf(const Frame& f, const Ends& e, int from, int to)
{
    const float lane = laneOf(e.a->key, e.b->key);
    return from < to ? route(f, *e.a, *e.b, lane) : route(f, *e.b, *e.a, lane).reversed();
}

// ---------------------------------------------------------- messages, conflicts

// One bus for each pair that exchanged a message in the last hour. The first
// message etches it into the board.
void buses(Now& n)
{
    struct Bus {
        const Fly* oldest = nullptr;
        float      light  = 0;
        float      level  = 0;
    };
    std::map<std::pair<int, int>, Bus> bus;
    for (const Fly& m : n.flies) {
        const float hour = 1 - m.q.old / static_cast<float>(kLinkMs);
        Bus&        b    = bus.try_emplace(std::minmax(m.q.from, m.q.to), Bus{&m, 0}).first->second;
        if (m.q.age > b.oldest->q.age)
            b.oldest = &m;
        b.light = std::max(b.light, std::sqrt(std::max(0.f, hour)));
        b.level = std::max(b.level, flightLevel(n.f, m.q));
    }
    for (const auto& [pair, b] : bus) {
        const AtLevel dim(n.g, b.level);
        for (int i = -2; i <= 2; ++i)
            run(n.g, b.oldest->way.shifted(i * 7.f), 0, b.oldest->head(), 1.5f, 1.5f,
                kAmber * ((i ? .16f : .40f) * b.light * b.oldest->there));
    }
}

// How far along the trace its first chip ends.
float leaves(const Trace& t, const Place& chip)
{
    constexpr int kSteps = 80;
    float         u      = 0;
    for (int i = 0; i <= kSteps; ++i) {
        const V3 p = t.at(i / static_cast<float>(kSteps));
        if (p.x < chip.x || p.x > chip.x + chip.w || p.y < chip.y || p.y > chip.y + chip.h)
            break;
        u = i / static_cast<float>(kSteps);
    }
    return u;
}

// Finds the way of every message, and what it does to the two chips.
void collect(Now& n)
{
    for (const Flight& q : flightsOf(n.f)) {
        const Ends e = endsOf(n, q.from, q.to);
        if (e.there <= 0)
            continue;
        Fly m;
        m.q     = q;
        m.t     = flightTime(q.age);
        m.way   = traceOf(n.f, e, q.from, q.to);
        m.there = e.there;
        if (q.flies) {
            m.from = leaves(m.way, *e.a);
            m.to   = std::max(m.from, 1 - leaves(m.way.reversed(), *e.b));
            m.room = roomOf(n.all, n.f.scene.messages[static_cast<std::size_t>(q.index)].key);

            Drawn&      a = n.chips[static_cast<std::size_t>(q.from)];
            Drawn&      b = n.chips[static_cast<std::size_t>(q.to)];
            const float k = m.room * m.there;
            const V3    exit = m.way.at(m.from), entry = m.way.at(m.to);
            if (m.t.launch < .5f) {
                const float gone = m.t.launch < 0 ? 1 : std::exp(-m.t.launch * 12);
                if (m.t.charge * gone > a.charge)
                    a.charge = m.t.charge * gone, a.leaves = rimNear(*e.a, exit);
            }
            // The one that sends recoils, the one that gets it is thrown back.
            if (m.t.launch >= 0) {
                const V3 way = norm(m.way.at(m.from + .03f) - exit);
                a.shift      = a.shift - way * (20 * hit(m.t.launch, .05f, 6) * k);
                a.shift.z += 40 * hit(m.t.launch, .05f, 7) * k;
            }
            if (m.t.landed >= 0) {
                const V3    way = norm(entry - m.way.at(std::max(m.from, m.to - .03f)));
                const float l   = m.t.landed;
                b.shift = b.shift + way * (30 * hit(l, .05f, 5) * k + 9 * ringing(l, 6, 5) * k);
                b.shift.z += 55 * ringing(l, 3.4f, 4.5f) * k;
                b.tiltY += .040f * way.x * ringing(l, 4.2f, 4) * k;
                b.tiltX += .040f * way.y * ringing(l, 4.2f, 4) * k;
                b.struck = std::max(b.struck, hit(l, .04f, 4) * k);
                b.landed = l;
                b.entry  = rimNear(*e.b, entry);
            }
        }
        n.flies.push_back(m);
    }

    // One that was sent and not yet confirmed: its chip gathers light and holds it.
    for (const Beat& b : n.all) {
        if (b.kind != EventKind::MessageCharges || b.age > 6)
            continue;
        const bool settled = std::any_of(n.all.begin(), n.all.end(), [&](const Beat& o) {
            return o.subject == b.subject &&
                   (o.kind == EventKind::MessageLaunches || o.kind == EventKind::MessageFails);
        });
        Drawn&      a = n.chips[static_cast<std::size_t>(b.session)];
        const float k = .55f * ease(b.age / .6f) * (1 - sat((b.age - 4) / 2));
        if (!settled && a.s && k > a.charge)
            a.charge = k;
    }
}

// Seconds after the launch at which the head has come this far.
float passes(float u)
{
    float in = 0, out = 1;
    for (int i = 0; i < 14; ++i) {
        const float m = (in + out) / 2;
        (m * m * (1.9f - .9f * m) < u ? in : out) = m;
    }
    return in * (kFlyMs - kChargeMs) / 1000.f;
}

void messages(Now& n)
{
    Canvas& g = n.g;
    for (const Fly& m : n.flies) {
        if (!m.q.flies && m.q.old > kWarmMs)
            continue;
        const Trace&   t    = m.way;
        const float    head = m.head();
        const Message& msg  = n.f.scene.messages[static_cast<std::size_t>(m.q.index)];

        // Warm where the light has been.
        const float left = std::max(0.f, 1 - m.q.old / static_cast<float>(kWarmMs));
        const float warm = left * left * m.there;
        {
            const AtLevel dim(g, flightLevel(n.f, m.q));
            run(g, t, 0, head, 3, 3, kPale * (.9f * warm));
            run(g, t, 0, head, 26, 26, kAmber * (.10f * warm));
        }
        if (!m.q.flies)
            continue;
        const AtLevel full(g, 1);

        const float  k = m.room * m.there, L = std::max(t.length(), 1.f);
        const Drawn& a = n.chips[static_cast<std::size_t>(m.q.from)];
        const Drawn& b = n.chips[static_cast<std::size_t>(m.q.to)];
        // The copper around the sender gives its light away.
        if (m.t.launch < 0)
            drawnIn(n, *a.place, m.t.charge, 420, kPale * (.75f * k), .4f, msg.key);
        front(n, t.at(m.from), 10, 10, m.t.launch, 260, 5, 5, kPale * (.9f * k), .5f, msg.key + 1);
        if (m.t.launch >= 0)
            g.shock({t.at(m.from), m.t.launch, 9 * k, 1400, 110, 2.6f});

        if (m.t.launch >= 0 && m.t.landed < .12f) {
            const float go = 1 - sat(m.t.landed / .12f);
            const V3    at = t.at(head);
            run(g, t, std::max(0.f, head - .45f), head, 1, 8, kWhite * (1.9f * k * go), 0, 1);
            run(g, t, std::max(0.f, head - .25f), head, 4, 46, kAmber * (.45f * k * go), 0, 1);
            g.glow(at, 90, kPale * (.8f * k * go), 3);
            const float px = n.f.layout.scale;
            g.light((at + V3{0, 0, -40}) * px, 260 * n.f.layout.W / kWide, kPale * (.22f * k * go));
        }
        // Sparks where it has to turn, and when it leaves.
        if (m.t.launch >= 0) {
            float far_ = 0;
            for (std::size_t i = 0; i < 3; ++i) {
                const float u = i == 0 ? m.from : far_ / L;
                if (u >= m.from && u < m.to) {
                    const float since = m.t.launch - passes((u - m.from) / std::max(.01f, m.to - m.from));
                    const V3    way   = norm(t.p[i + 1] - t.p[i]);
                    const V3    old   = i ? norm(t.p[i] - t.p[i - 1]) : way;
                    if (since >= 0 && since < 1.2f) {
                        const V3 at = t.at(u);
                        sparks(n, at, old * 520.f, 240, static_cast<int>(130 * k), since, 1.1f,
                               kPale * (.9f * k), msg.key + 10 + i);
                        front(n, at, 4, 4, since, 200, 6, 6, kPale * (.8f * k), .5f, msg.key + i);
                    }
                }
                far_ += len(t.p[i + 1] - t.p[i]);
            }
        }
        if (m.t.launch >= 0 && m.t.landed < .2f)
            flightWords(n.f, msg, [&](float u) { return t.at(u); }, L, head,
                        kPale * (1.0f * m.there * (1 - sat(m.t.landed / .2f))), 17, m.from * L + 40);

        // It lands: the board bends, and light runs on through the copper behind the chip.
        if (const float l = m.t.landed; l >= 0) {
            const V3 at = t.at(m.to), way = norm(at - t.at(std::max(m.from, m.to - .03f)));
            frontOf(n, *b.place, l, 1500, 1.5f, 1.5f, kPale * (1.0f * k), .15f, msg.key + 3);
            g.shock({at, l, 21 * k, 1500, 150, 1.6f});
            sparks(n, at, way * -260.f, 760, static_cast<int>(420 * k), l, 1.5f, kPale * k, msg.key + 4);
        }
    }
}

// Dashes that wander along the trace, and the name of the file or repository
// where there is room for it.
void conflictTraces(Now& n)
{
    constexpr float kPeriod = 34, kName = 14, kMost = 260;

    Frame&           f = n.f;
    std::vector<Box> names;   // drawn so far
    for (const Conflict& x : f.scene.conflicts) {
        const Ends e = endsOf(n, x.a, x.b);
        if (e.there <= 0)
            continue;
        const AtLevel dim(f.g, std::max(f.level(x.a), f.level(x.b)));
        const Trace t = route(f, *e.a, *e.b, laneOf(e.a->key, e.b->key) + (x.a < x.b ? 27.f : -27.f));
        const Col   c = (x.sameFile ? kConflict * 1.5f : kAmber * .34f) * e.there;
        const float w = x.sameFile ? 3.f : 1.6f;
        const float L = std::max(t.length(), 1.f);
        const int   dashes = std::clamp(static_cast<int>(L / kPeriod), 4, 90);
        const auto  shift  = static_cast<float>(std::fmod(f.t * .5, 1.0));
        for (int i = -1; i < dashes; ++i) {
            const float u = (i + shift) / dashes;
            run(f.g, t, std::max(0.f, u), std::min(1.f, u + .45f / dashes), w, w, c);
        }

        // The place beside the trace that is furthest from all chips and other names.
        // Cut shorter when there is no room for the whole name.
        constexpr int   kSteps = 48;
        constexpr float kHigh  = 9, kClear = 12, kEnough = 34;
        const float     full   = std::min(kMost, f.g.width(Font::Mono, kName, x.name));
        Box             best;
        float           most = 0;
        for (const float wide : {full, full * .7f, full * .45f}) {
            for (int i = 1; i < kSteps; ++i) {
                const float u = i / static_cast<float>(kSteps);
                const V3    p = t.at(u);
                for (const V3 off : {V3{wide / 2 + 16, 0, 0}, V3{-wide / 2 - 16, 0, 0}, V3{0, -18, 0},
                                     V3{0, 18, 0}}) {
                    Box b;
                    b.x  = p.x + off.x;
                    b.y  = p.y + off.y;
                    b.hw = wide / 2;
                    b.hh = kHigh;
                    const auto gap = [&](float x, float y, float hw, float hh) {
                        return std::max(std::fabs(b.x - x) - hw - b.hw, std::fabs(b.y - y) - hh - b.hh);
                    };
                    float room = kEnough;
                    for (const Place& q : f.layout.sessions)
                        room = std::min(room, gap(q.x + q.w / 2, q.y + q.h / 2, q.w / 2, q.h / 2) - kClear);
                    for (const Box& q : names)
                        room = std::min(room, gap(q.x, q.y, q.hw, q.hh));
                    room -= 12 * std::fabs(u - .5f);
                    if (room > most) {
                        most = room;
                        best = b;
                    }
                }
            }
            if (most > 0)
                break;
        }
        const float light = sat(most / 4) * e.there;
        if (light <= 0)
            continue;
        names.push_back(best);
        // Dark behind it, because a trace may cross.
        const V3 mid{best.x, best.y, kBuried - 4};
        f.g.rect(mid, kX, kY, best.hw + 6, best.hh + 1, 3, 0, {}, 0, .8f * light);
        f.g.text(Font::Mono, kName, mid + V3{-best.hw, 5, 0}, kX, kY,
                 (x.sameFile ? kConflict * 2.f : kAmber * .8f) * light, x.name, 2 * best.hw + 1);
    }
}

// --------------------------------------------------------------------- chip

// The board around a chip glows faintly, and the haze above it takes its light.
void ground(Now& n, const Drawn& c)
{
    const Place& p  = *c.place;
    const V3     m  = chipMiddle(p);
    const float  k  = n.f.layout.scale, on = c.there * std::min(1.f, c.bright);
    const float  up = .5f * c.gold + 1.1f * c.struck + .5f * c.beat;
    const AtLevel dim(n.g, c.level);
    n.g.light((m + V3{0, 0, -30}) * k, 520 * n.f.layout.W / kWide,
              c.ink * ((.009f + .026f * c.awake) * (on + up * c.there)));
    n.g.glow(m + V3{0, 0, 30}, std::max(p.w, p.h) * .75f,
             c.ink * ((.02f + .03f * c.awake) * on * (1 + .6f * up)), 2, p.h / p.w);
}

// How bright the pin at `u` is, 0 to 1 around the chip from its top left corner. They
// are fed one after the other, which tells most of what happens apart.
float pinLight(const Now& n, const Drawn& c, float u)
{
    float k = c.awake * (.30f + .50f * std::pow(std::max(0.f, std::sin(u * 31 - static_cast<float>(std::fmod(n.f.t * 2.6, kTau)) +
                                                                     h01(c.s->key) * 9)), 6.f));
    k = std::max(k, .16f) * c.bright;
    if (c.born >= 0 && c.born < 4) {
        const float a = c.born - kSeat - .55f * u;
        k             = k * sat(a / .08f) + 1.3f * hit(a, .03f, 4) * c.bornRoom;
    }
    if (c.rest >= 0) {
        const float a = c.rest - .75f * u;
        k += a < 0 ? .45f : .8f * std::exp(-a * 9);
    }
    if (c.wake >= 0) {
        const float a = c.wake - .55f * std::fabs(2 * u - 1);
        k             = (a < 0 ? .1f : k) + 1.2f * hit(a, .03f, 3.5f) * c.wakeRoom;
    }
    if (c.charge > 0) {
        // The far side first, the one where the message leaves last.
        const float per  = around(*c.place);
        float       away = std::fabs(u - c.leaves / per);
        away             = 2 * std::min(away, 1 - away);
        k += 1.35f * c.charge * sat((c.charge * 1.15f - (1 - away)) * 9);
    }
    if (c.landed >= 0) {
        float away = std::fabs(u - c.entry / around(*c.place));
        away       = 2 * std::min(away, 1 - away);
        k += 1.3f * hit(c.landed - .45f * away, .03f, 5) * std::min(1.f, c.struck + .5f);
    }
    if (c.gone >= 0)
        k *= 1 - sat((c.gone - .2f - .9f * u) / .1f);
    return k + .5f * c.gold + .6f * c.beat * c.needs;
}

template <class F> void eachPin(const Place& p, F of)
{
    constexpr float kEvery = 27;
    const float     all    = around(p);
    const int       n      = static_cast<int>(all / kEvery);
    for (int i = 0; i < n; ++i) {
        V3          out;
        const float s = (static_cast<float>(i) + .5f) * all / static_cast<float>(n);
        const V3    q = rimAt(p, s, &out);
        // None at the corners.
        if (std::min(std::fabs(q.x - p.x), std::fabs(q.x - p.x - p.w)) +
                std::min(std::fabs(q.y - p.y), std::fabs(q.y - p.y - p.h)) > 16)
            of(s / all, q, out);
    }
}

// The body: a stack of thin layers with a lit header.
void body(Now& n, const Drawn& c)
{
    Canvas&      g  = n.g;
    const Place& p  = *c.place;
    const float  hw = p.w / 2, hh = c.h / 2;
    const V3     m{p.x + hw, p.y + hh, 0};
    const V3     head = headerMiddle(p);
    const Col    k    = c.ink * (c.bright * c.there);

    if (c.h >= p.h - 1)
        eachPin(p, [&](float u, V3 q, V3 out) {
            const float l = pinLight(n, c, u) * c.there;
            g.line(q, q + out * 10.f + V3{0, 0, 16}, 1.9f, 1.5f, mix(c.ink, kPale, sat(l - .4f) * (1 - c.needs)) * l);
        });
    for (int d = 3; d > 0; --d)
        g.rect(m + V3{0, 0, d * 13.f}, kX, kY, hw, hh, 3, 1, k * .10f, .02f, .5f * c.there);
    g.rect(m, kX, kY, hw, hh, 3, 1.4f, k * (.7f * (1 - c.loose)), 0, .975f * c.there);
    g.rect(m, kX, kY, hw, hh, 3, 0, k * (.7f + .5f * c.struck + .8f * c.beat * c.needs), .030f, 0);
    if (c.loose > 0)
        g.dashedRect(m, kX, kY, hw, hh, 1.8f, k * (1.1f * c.loose), 0, 0, 30,
                     static_cast<float>(std::fmod(n.f.t * .35, 1.0)));
    g.rect(head, kX, kY, hw, kHeader / 2, 3, 0, k, .10f + .16f * c.awake * (1 - c.needs), 0);
    g.line({p.x, p.y + kHeader, 0}, {p.x + p.w, p.y + kHeader, 0}, 1, 1, k * .35f);
    if (const float up = std::min(1.f, .75f * c.gold + .8f * c.struck) * c.there; up > .01f)
        g.rect(head, kX, kY, hw, kHeader / 2, 3, 2, mix(kPale, c.ink, c.needs) * (1.1f * up), .42f, 0);

    // Current runs around a working chip, now faster and now slower.
    if (const float w = c.awake * c.awake * c.there * c.bright * (1 - c.needs) * c.text; w > .02f) {
        const float per = around(p), own = h01(c.s->key) * kTau;
        for (int i = 0; i < 3; ++i) {
            const double t = n.f.t;
            const auto   s = static_cast<float>(
                std::fmod(t * 120 + 80 * std::sin(t * 1.1 + own + i * 2.1) + per * (i / 3.0 + 1), per));
            rimRun(g, p, s, s + 150, .8f, 2.6f, kPale * (.85f * w), 0, 1);
        }
    }
}

// Everything that strikes a chip and the board around it. Drawn on top of the chip.
void strikes(Now& n, const Drawn& c)
{
    Canvas&      g   = n.g;
    const Place& p   = *c.place;
    const Key    key = c.s->key;
    const float  per = around(p);
    const V3     mid = chipMiddle(p);

    // A message: its light runs from where it struck around both sides.
    if (c.landed >= 0 && c.landed < 1.1f) {
        const float a = c.landed, to = per * .5f * out3(a / .6f), from = per * .5f * out3((a - .10f) / .75f);
        const float l = 1.35f * std::exp(-a * 1.6f) * std::min(1.f, .4f + c.struck);
        rimRun(g, p, c.entry + from, c.entry + to, 1, 4, kPale * l, .1f, 1);
        rimRun(g, p, c.entry - from, c.entry - to, 1, 4, kPale * l, .1f, 1);
    }

    // The breaker is at the top right corner. Red creeps from there, then it trips.
    if (c.trip >= 0 && c.trip < 4) {
        const float a = c.trip, r = c.tripRoom, at = p.w;
        if (a < kTrip + .1f) {
            const float to = per * .5f * in3(a / kTrip);
            rimRun(g, p, at, at + to, 1.6f, 3.4f, kRed * .9f, .7f, 1);
            rimRun(g, p, at, at - to, 1.6f, 3.4f, kRed * .9f, .7f, 1);
        }
        for (const float when : {kTrip, kAgain}) {
            const float x = a - when, k = (when == kTrip ? 1.f : .7f) * r;
            if (x < 0)
                continue;
            if (x < .30f) {
                const float l = k * (1 - x / .30f);
                for (int i = 0; i < 6; ++i)
                    spark(g, rimAt(p, at + per * (static_cast<float>(i) / 6)) + V3{0, 0, -8},
                          rimAt(p, at + per * (static_cast<float>(i + 1) / 6)) + V3{0, 0, -8}, 26, x, l * .8f,
                          kRed, key + static_cast<Key>(i) * 7);
            }
            frontOf(n, p, x, 900, 1.9f, 1.9f, kRed * (.95f * k), .25f, key + 21);
            g.shock({mid, x, 14 * k, 1300, 130, 2.2f});
        }
        sparks(n, {p.x + p.w, p.y, -6}, {120, -160, -80}, 420, static_cast<int>(150 * r), a - kTrip, 1.0f,
               kRed * 1.1f, key + 22);
    } else if (c.needs > .5f && c.trip > 4) {
        const auto slow = static_cast<float>(std::fmod(c.trip > 1e5f ? n.f.t : c.trip - kTrip - 2.0, 2.5));
        frontOf(n, p, slow, 240, 2.2f, 1.9f, kRed * .30f, .3f, key + 21);
    }

    // The breaker closes: amber floods out of the pins and runs far along the copper.
    if (c.wake >= 0 && c.wake < 3) {
        const float a = c.wake, r = c.wakeRoom, to = per * .5f * out3(a / .7f), from = per * .5f * out3((a - .2f) / .8f);
        rimRun(g, p, p.w + from, p.w + to, 1, 4, kPale * (1.2f * r * std::exp(-a * 1.8f)), .1f, 1);
        rimRun(g, p, p.w - from, p.w - to, 1, 4, kPale * (1.2f * r * std::exp(-a * 1.8f)), .1f, 1);
        frontOf(n, p, a - .06f, 1000, 1.1f, 1.1f, mix(kAmber, kPale, .35f) * (.95f * r), .35f, key + 31);
        g.shock({mid, a, 9 * r, 1000, 140, 2.2f});
        if (c.wasRed)
            for (int i = 0; i < 6; ++i)
                sparks(n, rimAt(p, per * (static_cast<float>(i) + .5f) / 6), {}, 330, static_cast<int>(40 * r), a, 1.1f,
                       kRed * 1.1f, key + 32 + static_cast<Key>(i));
    }

    // Its work is done: what current is left runs back out of the board into the chip.
    if (c.rest >= 0 && c.rest < 1.3f)
        drawnIn(n, p, c.rest / 1.3f, 330, kAmber * .40f, .3f, key + 41);

    if (c.compact >= 0 && c.compact < 4) {
        const float a = c.compact, r = c.compactRoom;
        drawnIn(n, p, a / kPressed, 460, kAmber * (.8f * r), .4f, key + 51);
        frontOf(n, p, a - kFreed, 620, 1.3f, 1.4f, mix(kAmber, kPale, .5f) * (.8f * r), .4f, key + 52);
        const V3 at = stripAt(p, 1 - c.slide) + kY * 10.f;
        if (a >= kPressed)
            g.shock({at, a - kPressed, 8 * r, 1000, 110, 2.8f});
        if (a >= kFreed)
            g.shock({mid, a - kFreed, 8 * r, 620, 170, 1.8f});
        sparks(n, stripAt(p, .28f) + kY * 10.f, {-260, -120, -60}, 200, static_cast<int>(110 * r), a - kPressed, .8f,
               kPale * .9f, key + 53);
    }

    if (c.born >= 0 && c.born < 5) {
        const float a = c.born - kSeat, r = c.bornRoom;
        frontOf(n, p, a, 1700, 1.4f, 1.35f, mix(kAmber, kPale, .5f) * (1.1f * r), .1f, key + 61);
        if (a >= 0)
            g.shock({mid, a, 24 * r, 1400, 170, 1.5f});
        // Dust and drops of solder are pressed out on all sides.
        for (int i = 0; i < 4; ++i) {
            V3       out;
            const V3 at = rimAt(p, i == 0 ? p.w / 2 : i == 1 ? p.w + p.h / 2 : i == 2 ? p.w * 1.5f + p.h : p.w * 2 + p.h * 1.5f, &out);
            const V3 side = i % 2 == 0 ? kX * (p.w / 2) : kY * (p.h / 2);
            // Single pins, each as hard as it was hit, or the edge would fly off as one
            // outline.
            constexpr int kPieces = 11;
            for (int j = 0; a >= 0 && j < kPieces; ++j) {
                const Key   own  = (key + static_cast<Key>(i) * 101) * 31 + static_cast<Key>(j) * 977;
                const float hard = .15f + 1.1f * h01(own) * h01(own + 1);
                Emitter     e;
                e.at       = at + side * ((static_cast<float>(j) + h01(own + 5)) * 2 / kPieces - 1) + V3{0, 0, 20};
                e.ball     = 3;
                e.velocity = out * (620.f * hard) + norm(side) * (420 * (h01(own + 2) - .5f)) + V3{0, 0, -90};
                e.outward  = 90 + 420 * hard;
                e.wander   = 50;
                e.drag     = 2.4f + 1.6f * h01(own + 3);
                e.gravity  = {0, 60, 40};
                e.count    = static_cast<int>((7 + 22 * hard) * r);
                e.life     = 1.0f + .9f * h01(own + 4);
                e.vary     = .85f;
                e.age      = a;
                e.size     = 2.4f;
                e.sizeEnd  = .7f;
                e.stretch  = .035f;
                e.color    = kPale * .95f;
                e.colorEnd = kAmber * .2f;
                e.seed     = own;
                g.emit(e);
            }
        }
    }

    // The fuse: one arc across the chip, then it is only a dark thing that lifts out.
    if (c.gone >= 0) {
        const float a = c.gone - kFuse, r = c.goneRoom;
        if (a >= 0 && a < .28f) {
            const float l = r * (1 - a / .28f);
            spark(g, {p.x + 8, p.y + p.h * .75f, -10}, {p.x + p.w - 8, p.y + kHeader * .5f, -10}, p.h * .30f, a,
                  1.1f * l, kPale, key + 71);
            spark(g, {p.x + p.w * .55f, p.y + p.h * .4f, -10}, {p.x + p.w * .72f, p.y + p.h, -10}, 40, a, .7f * l,
                  kPale, key + 72);
        }
    }
}

// What stays on the board when the chip is not in its place: pads of solder, a scorched
// patch, smoke. Before it comes, the outline is etched and the pads melt.
void socket(Now& n, const Drawn& c)
{
    const Place& p   = *c.place;
    const Key    key = c.s->key;
    if (c.born >= 0 && c.born < kSeat + .3f) {
        const float a = c.born, r = c.bornRoom, per = around(p);
        drawnIn(n, p, a / 1.15f, 1500, mix(kAmber, kPale, .4f) * (1.0f * r), .15f, key + 81);
        drawnIn(n, p, (a - .35f) / .9f, 700, kAmber * (.8f * r), .3f, key + 82);
        const float drawn = per * .5f * ease(a / 1.0f), out = 1 - sat((a - kSeat) / .3f);
        for (const float way : {1.f, -1.f}) {
            rimRun(n.g, p, 0, way * drawn, 1.2f, 1.2f, kAmber * (.55f * out), 1, 1);
            if (a < 1.05f)
                rimRun(n.g, p, way * std::max(0.f, drawn - 130), way * drawn, 1, 4, kPale * (1.2f * r), 0, 1);
        }
        eachPin(p, [&](float u, V3 q, V3 in) {
            const float w = std::min(u, 1 - u) * 2, x = a - .10f - .85f * w;
            if (x <= 0)
                return;
            const float hot = std::exp(-x * 1.8f);
            n.g.line(q - in * 5.f, q + in * 9.f, 4.2f, 4.2f, mix(kAmber * .8f, kPale, hot) * ((.35f + .75f * hot) * out * sat(x / .06f)));
        });
        // The shadow gets closer.
        const float down = sat((a - kFalls + .15f) / .5f);
        n.g.glow(chipMiddle(p) + V3{0, 0, 20}, std::max(p.w, p.h) * (.95f - .25f * down), {0, 0, 0, .8f * down * out}, 1.2f, p.h / p.w);
    }
    if (c.gone >= 0) {
        const float a = c.gone - kFuse, r = c.goneRoom;
        if (a < 0)
            return;
        const float cool = std::exp(-a * 1.1f) * (1 - sat((a - 1.7f) / .8f));
        eachPin(p, [&](float u, V3 q, V3 in) {
            const float l = cool * (.5f + .5f * h01(key + static_cast<Key>(u * 999)));
            n.g.line(q - in * 5.f, q + in * 9.f, 4.2f, 4.2f, mix(Col{.9f, .16f, .02f}, kPale, std::exp(-a * 3)) * l);
        });
        frontOf(n, p, a, 800, 2.0f, 2.4f, kPale * (.95f * r), .12f, key + 73);
        n.g.shock({chipMiddle(p), a, 15 * r, 1300, 130, 2.0f});
        sparks(n, chipMiddle(p), {0, -60, -120}, 640, static_cast<int>(260 * r), a, 1.5f, kPale, key + 74);
        smoke(n, p, a, 2.6f, 130, Col{1, .36f, .08f} * .0075f, key + 75);
    }
}

// Two pins near each other, and an arc that jumps between them: a relay that snaps.
void relays(Now& n)
{
    for (const Beat& b : n.all) {
        if (b.kind != EventKind::CallStarts || b.age > 1.2f || !b.front)
            continue;
        const Drawn& c = n.chips[static_cast<std::size_t>(b.session)];
        if (!c.s || c.text <= 0)
            continue;
        const Place& p = *c.place;
        const AtLevel fresh(n.g, callLevel(n.f, b.session, b.age));
        const float  k = b.room * b.flash * c.text, per = around(p);
        const float  s = p.w + p.h + p.w * (.1f + .8f * h01(b.subject));   // along the lower edge
        const Col    hue = mix(kPale, c.ink, c.needs);
        if (b.age < .17f) {
            V3       out;
            const V3 q = rimAt(p, s, &out), r = rimAt(p, s + std::min(81.f, per * .1f));
            spark(n.g, q + out * 9.f, r + out * 9.f, -34, b.age, k * (1 - b.age / .17f), hue, b.subject);
        }
        front(n, rimAt(p, s + 40), 40, 2, b.age, 330, 4.5f, 3.6f, hue * (.8f * k), .35f, b.subject);
        sparks(n, rimAt(p, s + 40), {0, 190, 0}, 170, static_cast<int>(26 * k), b.age, .7f, hue * .8f, b.subject + 1);
        n.g.shock({rimAt(p, s + 40), b.age, 6 * k, 900, 90, 4, true});
    }
}

void header(Frame& f, const Drawn& c)
{
    Canvas&        g = f.g;
    const Session& s = *c.s;
    const Place&   p = *c.place;
    if (c.text <= .01f)
        return;

    // The name goes first: what the line at the right says about the context is
    // also in the bar below.
    const float name = g.width(Font::Head, 26, s.name);
    const float most = p.w - 14 - 12 - 24;
    Text        line = s.state == State::Awaiting ? contextText(s) : stateLine(s, f.now);
    if (name + g.width(Font::Mono, 14, line) > most)
        line = s.state == State::Awaiting ? contextText(s) : stateLine(s, f.now, false);
    const float w = g.width(Font::Mono, 14, line);

    // A name can be read at every moment, also while the light of its chip sags.
    const float bright = std::clamp(c.bright, .5f, 1.1f);
    const Col   rest   = mix(c.ink * (1.2f * bright), kRed * 1.25f, c.needs);
    g.still = true;
    g.text(Font::Head, 26, {p.x + 14, p.y + 32, 0}, kX, kY,
           mix(rest, kWhite * (1.15f * bright), c.awake * (1 - c.needs)) * c.text, s.name, most - w);
    g.still = false;
    g.text(Font::Mono, 14, {p.x + p.w - w - 12, p.y + 30, 0}, kX, kY,
           mix(c.ink, kWhite, c.awake * (1 - c.needs)) * (.8f * c.text), line);
}

// One bar for each call of the last hour, at its own minute. The lower edge is
// the context window.
void strip(Frame& f, const Drawn& c)
{
    constexpr std::int64_t kHour = 3'600'000, kSlot = 15'000;

    Canvas&        g = f.g;
    const Session& s = *c.s;
    const Place&   p = *c.place;
    const float    y = p.y + kStrip;

    // A new chip gets its strip with its words. One that ends goes dark from the oldest
    // call to the newest.
    const float there = c.gone >= 0 ? c.there : c.text;
    const float dark  = c.gone >= 0 ? sat((c.gone - .2f) / 1.1f) * 1.05f : -1;
    if (there <= .01f || dark > 1.04f)
        return;

    const V3 from = stripAt(p, 1), to = stripAt(p, 0);
    g.line(from + kY * 22.f, to + kY * 22.f, 1, 1, c.ink * (.30f * c.bright * there));

    // A compaction: the slider pushes all bars together at the end of the strip, where
    // they glow until it lets go.
    if (c.compact >= 0 && c.compact < kFreed + .45f) {
        const V3    o = stripAt(p, 1 - c.slide);
        const float l = c.compactRoom * sat(c.compact / .1f) * (1 - sat((c.compact - kFreed) / .4f));
        g.line(o - kY * 5.f, o + kY * 26.f, 4, 4, kPale * (1.3f * l));
        g.line(o - kX * (60 * (1 - c.held)) + kY * 10.f, o + kY * 10.f, 2, 22, kAmber * (.35f * l), 0, 1);
    }

    // Calls of the same 15 seconds would lie on top of each other. They become
    // one bar at the place of the first, as bright as all of them.
    const std::vector<std::int64_t>& calls = s.calls;
    for (std::size_t i = 0; i < calls.size();) {
        const std::int64_t at = calls[i];
        std::int64_t       last = at;
        std::size_t        n = 0;
        for (; i < calls.size() && calls[i] / kSlot == at / kSlot; ++i) {
            if (calls[i] > f.now)
                continue;
            last = calls[i];
            ++n;
        }
        const float age = (f.now - at) / static_cast<float>(kHour);
        if (n == 0 || age < 0 || age >= 1)
            continue;
        const std::int64_t fresh = sinceSeen(f.scene, last, f.now);
        // It slams up, a little too far, and stands.
        const float grown = n > 1 ? 1 : over(fresh / 110.f, 3.2f);
        const float pulse = std::max(0.f, 1 - fresh / 900.f);
        const float many  = std::min(3.2f, std::pow(static_cast<float>(n), .7f));
        float light = .42f * (1 - .5f * age) * many * std::min(1.f, (1 - age) * 40) + pulse * pulse;
        const float gone = sat((dark - (1 - age)) * 18);
        if (gone >= 1)
            continue;
        light *= 1 - gone;
        const float at_ = std::max(1 - age, c.slide + (1 - c.slide) * (1 - age));
        // Close together they share their light, so that the block stays one of bars.
        light *= 1 + c.held * (.9f / std::max(1.f, .02f * static_cast<float>(calls.size())) - .45f);
        const V3 o = stripAt(p, 1 - at_);
        g.line({o.x, y + 21 - 21 * grown, 0}, {o.x, y + 21, 0}, 2, 2,
               mix(mix(kAmber, kPale, 1 - age), kWhite, .5f * c.held) *
                   (light * (.7f + .3f * c.awake) * there * std::min(1.f, c.bright + .3f)));
    }
    if (s.context >= 0 && dark < 0) {
        const bool full = s.context > .8f;
        g.line(from + kY * 23.f, mix(from, to, std::min(1.f, s.context)) + kY * 23.f, full ? 5.f : 4.f,
               full ? 5.f : 4.f, (full ? kFull * 1.5f : kPale * 1.1f) * (c.bright * there));
    }
}

// What it is about right now, then the end of its terminal.
void terminal(Frame& f, const Drawn& c, const Place* rows)
{
    Canvas&        g = f.g;
    const Session& s = *c.s;
    const Place&   p = *c.place;
    if (c.text <= .01f)
        return;

    const float bright = std::clamp(c.bright, .45f, 1.1f) * c.text;
    const bool  waits =s.state == State::Awaiting;
    const bool  asks  = s.state == State::NeedsYou && !s.attention.empty();
    const Text& note  = waits  ? s.awaits
                        : asks ? s.attention
                        : s.state == State::Working && !s.activity.empty() ? s.activity
                                                                           : s.prompt;
    const float shown = p.y + c.h - 6;
    if (p.y + kNote < shown) {
        const Col ink = asks    ? mix(kAmber * .5f, kRed * 1.1f, c.needs) * c.text
                        : waits ? kAmber * (1.1f * c.text)
                                : kAmber * (1.15f * bright);
        g.text(Font::Mono, kSize.text, {p.x + 14, p.y + kNote, 0}, kX, kY, ink, note, p.w - 28);
    }
    if (!rows)
        return;
    const AtLevel dim(g, c.panels);
    const int have = static_cast<int>(s.rows.size());
    const int n    = std::min(have, rows->rows);
    // A new row is typed, and those before it slide up.
    const auto sinceRow = [&](const Row& r) {
        return r.atMs == 0 ? kLong : static_cast<float>(f.now - r.atMs) / 1000;
    };
    const float slide = n > 0 && have > n ? 1 - out3(sinceRow(s.rows.back()) / .16f) : 0;
    for (int i = 0; i < n; ++i) {
        const Row&  r = s.rows[static_cast<std::size_t>(have - n + i)];
        const float y = p.y + kNote + 20 + (static_cast<float>(i) + slide) * kSize.line;
        const float a = sinceRow(r);
        if (y > shown || a < 0)
            break;
        const float typed = c.born >= 0 ? (c.born - 2.3f - .07f * static_cast<float>(i)) / .3f : a / .3f;
        if (typed <= 0)
            break;
        const Col   ink = r.tone == Tone::Command ? kPale
                          : r.tone == Tone::Quiet ? kAmber * .30f
                                                  : kAmber * .72f;
        g.text(Font::Mono, kSize.text, {p.x + 14, y, 0}, kX, kY,
               ink * (bright * (.5f + .5f * (i + 1) / n) * (1 + .5f * std::exp(-a * 3.2f))), r.text,
               kColumn - 28, std::min(1.f, typed));
    }
}

// -------------------------------------------------------------------- parts

PanelInk inkFor(const Frame& f, const Drawable& d)
{
    PanelInk i;
    i.frame   = kPale * .85f;   // of the title: the outline is drawn by part()
    i.command = d.kind == PanelKind::Tasks ? kWhite : kPale * .85f;
    i.prose   = kAmber * .72f;
    i.quiet   = kAmber * .28f;
    i.border  = 0;
    i.fill    = 0;
    i.occ     = .80f;
    i.radius  = 2;
    i.header  = 0;
    if (d.kind == PanelKind::Agent && !f.scene.agents[static_cast<std::size_t>(d.index)].running)
        i.bright = .45f;
    return i;
}

// How much of a part its chip has room for, below 1 while the chip still grows.
float covered(const Drawn& c, const Place& p)
{
    const float below = p.y + p.h - (c.place->y + c.h);
    const float right = p.x + p.w - (c.place->x + c.place->w);
    return std::clamp(1 - std::max(below, right) / 40, 0.f, 1.f);
}

// `next` is how present the parts below it in the same column are, `top` where
// the rail of that column begins.
void part(Now& n, const Drawn& c, const Drawable& d, float next, float top)
{
    Frame&         f = n.f;
    Canvas&        g = f.g;
    const Place&   p = *d.place;
    const PanelInk i = inkFor(f, d);
    const float    a = d.presence;
    const AtLevel  dim(g, d.level);

    // The rail comes from above and goes on to the next part.
    const V3  joint = partJoint(p), rail = railAt(p, joint.y);
    const Col wire = c.ink * a;
    g.line(railAt(p, p.y - kApart), rail, 1.4f, 1.4f, wire * .45f);
    if (next > 0)
        g.line(rail, railAt(p, p.y + p.h), 1.4f, 1.4f, wire * (.45f * next));
    g.line(rail, joint, 1.4f, 1.4f, wire * .7f);

    // The chip as a whole says where text is, so the claim of the part goes.
    const std::size_t from   = g.inst.size();
    const std::size_t claims = g.claims.size();
    panel(f, d, partMiddle(p), kX, kY, i);
    if (g.claims.size() > claims)
        g.claims.pop_back();

    const float h = kSize.head + (p.h - kSize.head) * ease(a);
    g.rect({p.x + p.w / 2, p.y + h / 2, kRise}, kX, kY, p.w / 2, h / 2, 2, 1,
           kAmber * (.48f * i.bright * a), .035f, 0);

    // It drops into its socket and lifts out of it, and rattles when the chip is hit.
    const float own  = h01(p.key), rattle = c.struck + (c.born >= kSeat ? hit(c.born - kSeat, .04f, 4) : 0);
    float       lift = -80 * (1 - out3(a));
    float       jolt = 0;
    for (const Beat& b : n.all)
        if (b.kind == EventKind::CallStarts && b.age < 1 &&
            (b.subject == p.key || (d.kind == PanelKind::Agent && b.agent == d.index)))
            jolt = std::max(jolt, hit(b.age, .04f, 8) * b.room);
    lift += 26 * jolt;
    if (rattle > .01f) {
        const float t = static_cast<float>(std::fmod(f.t, 100.0));
        lift += 26 * rattle * std::sin(t * (38 + 16 * own) + own * 9);
    }
    pose(g, from, partMiddle(p), {0, 0, lift}, .05f * rattle * (own - .5f), .06f * rattle * (h01(p.key + 1) - .5f));
    if (jolt > .02f) {
        const AtLevel full(g, 1);   // a new call
        g.rect({p.x + p.w / 2, p.y + kSize.head / 2, kRise}, kX, kY, p.w / 2, kSize.head / 2, 2, 1.6f,
               kPale * (.9f * jolt * a), .20f, 0);
    }
    if (d.kind != PanelKind::Agent)
        return;

    // A subagent has a solder point that lights up with each of its calls, and
    // the light runs up the rail into the chip.
    const std::int64_t age =
        sinceSeen(f.scene, f.scene.agents[static_cast<std::size_t>(d.index)].lastCallMs, f.now);
    const float pulse = std::max(0.f, 1 - age / 900.f);
    // Its calls have all of their light, also where the rest of it is dim.
    const AtLevel lit(g, d.level + (1 - d.level) * pulse * pulse);
    g.glow(joint, 16 + 24 * pulse * pulse, kPale * ((.55f * i.bright + .7f * pulse * pulse) * a), 2.5f);
    if (age < 900) {
        const AtLevel full(g, 1);
        const float u = ease(age / 900.f);
        const float y = joint.y + (top - joint.y) * u;
        g.line(railAt(p, std::min(joint.y, y + 60)), railAt(p, y), 1, 3.5f,
               kPale * (1.4f * a * (1 - u * u)), 0, 1);
    }
}

// The stretch from u0 to u1 of a way with corners.
void along(Canvas& g, const std::vector<V3>& way, float u0, float u1, float w, Col c)
{
    float L = 0;
    for (std::size_t i = 1; i < way.size(); ++i)
        L += len(way[i] - way[i - 1]);
    float at = 0;
    for (std::size_t i = 1; i < way.size() && L > 1; ++i) {
        const float l = len(way[i] - way[i - 1]) / L;
        const float a = std::max(u0, at), b = std::min(u1, at + l);
        if (b > a && l > 0) {
            const auto on = [&](float u) { return mix(way[i - 1], way[i], (u - at) / l); };
            g.line(on(a), on(b), w * .4f, w, c, (a - u0) / (u1 - u0), (b - u0) / (u1 - u0));
        }
        at += l;
    }
}

// Results run back: from the part up its rail, along the header and out at a pin.
void results(Now& n, const Drawn& c, int session, const std::vector<Drawable>& panels)
{
    constexpr float kRuns = .46f;
    const Place&    p     = *c.place;
    for (const Beat& b : n.all) {
        if (b.kind != EventKind::ResultArrives || b.session != session || b.age > kRuns + .5f || c.text <= 0)
            continue;
        std::vector<V3> way;
        for (const Drawable& d : panels)
            if (d.session == session && d.kind != PanelKind::Terminal && d.presence > .3f &&
                (d.place->key == b.subject || (way.empty() && d.kind == PanelKind::Agent && d.index == b.agent))) {
                const V3 joint = partJoint(*d.place);
                way            = {joint + kX * 60.f, joint, railAt(*d.place, joint.y), railAt(*d.place, p.y + kHeader)};
            }
        if (way.empty())
            way = {stripAt(p, 0) + kY * 21.f, V3{p.x + p.w - 14, p.y + kHeader, 0}};
        const float x = p.x + p.w * (.15f + .7f * h01(b.subject));
        way.push_back({x, p.y + kHeader, 0});
        way.push_back({x, p.y, 0});
        way.push_back({x, p.y - 12, 10});
        const AtLevel fresh(n.g, callLevel(n.f, session, b.age));
        const float u = ease(b.age / kRuns), k = b.room * c.text;
        if (b.age < kRuns)
            along(n.g, way, std::max(0.f, u - .30f), u, 4.5f, mix(kPale, kWhite, .4f) * (1.3f * k));
        front(n, {x, p.y, 0}, 8, 2, b.age - kRuns * .92f, 150, 6, 6, kPale * (.6f * k), .6f, b.subject + 5);
    }
}

// A subagent as a bare part, on its way out of the header of its chip or back into it.
void carried(Now& n, const Drawn& c, const Drawable& d)
{
    Canvas&      g     = n.g;
    const Agent& agent = n.f.scene.agents[static_cast<std::size_t>(d.index)];
    const Place& p     = *d.place;
    const Place& chip  = *c.place;
    const Beat*  born  = newest(n.all, EventKind::AgentBorn, d.session, agent.key);
    const Beat*  done  = newest(n.all, EventKind::AgentFinishes, d.session, agent.key);
    const bool   back  = done && agent.life.goneMs != 0;
    const Beat*  b     = back ? done : born;
    if (!b || b->age > 3.5f || c.there < .5f)
        return;

    const AtLevel fresh(g, callLevel(n.f, d.session, b->age));
    const float a = b->age, k = b->room, hh = kSize.head / 2;
    const float top = chip.y + kHeader / 2, place = p.y + hh;
    const float left = p.x + p.w / 2;
    float       y = 0, z = 0, light = 0;
    if (!back) {
        // It breaks loose, slides down its rail and snaps in.
        const float u = ease((a - .18f) / .68f);
        y             = top + (place - top) * u;
        z             = -95 * out3(a / .2f) * (1 - in3((a - .80f) / .2f)) + kRise * sat((a - .8f) / .2f);
        light         = a < kClick ? .55f + .45f * hit(a, .05f, 4) : 0;
    } else {
        const float u = in3((a - .42f) / (kHome - .42f)) * .75f + .25f * ease((a - .42f) / (kHome - .42f));
        const float mid = p.y + p.h / 2;
        y             = mid + (top - mid) * u;
        z             = kRise - 80 * out3((a - .28f) / .16f) * (1 - in3((a - .85f) / .2f));
        light         = a < .26f || a > kHome ? 0.f : 1.f;
    }

    // The rail is hot where the part has been, and cools from white over amber to dark.
    const float cools = std::max(0.f, a - (back ? kHome : kClick));
    const Col   hot   = mix(kAmber, kWhite, std::exp(-cools * 2.4f)) * (1.2f * k * std::exp(-cools * 1.5f));
    const float y0 = chip.y + kHeader, y1 = back ? p.y + kJoint : std::max(y0, std::min(y, p.y + kJoint));
    if (!back || a > .42f)
        g.line(railAt(p, back && light > 0 ? std::max(y0, y) : y0) + V3{0, 0, -2}, railAt(p, y1) + V3{0, 0, -2}, 2.6f, 3.4f, hot);

    if (light > 0) {
        const V3 at{left, y, z};
        g.rect(at + V3{0, 14, 60}, kX, kY, p.w / 2, hh, 4, 0, {}, 0, .45f);   // its shadow
        g.rect(at, kX, kY, p.w / 2, hh, 2, 2.2f, kPale * (1.05f * light * (.5f + .5f * k)), .10f, .90f);
        for (int i = 0; i < 2; ++i)   // its two contacts
            g.line(at + V3{-p.w / 2 - 16, i ? 7.f : -7.f, 0}, at + V3{-p.w / 2, i ? 7.f : -7.f, 0}, 3, 3, kPale * light);
        g.glow(at + V3{-p.w / 2, 0, 0}, 60, kPale * (.5f * light * k), 2.6f);
        g.light((at + V3{0, 0, -20}) * n.f.layout.scale, 300 * n.f.layout.W / kWide, kPale * (.07f * light * k));
    }
    if (!back) {
        if (a < .22f)
            spark(g, {p.x, top, -20}, {p.x + p.w, top, -20}, 24, a, .8f * k * (1 - a / .22f), kPale, agent.key);
        front(n, {left, chip.y, 0}, p.w / 2, 4, a, 360, 3.5f, 3.2f, kPale * (.8f * k), .3f, agent.key + 1);
        sparks(n, {p.x, place, -20}, {-160, -60, -60}, 300, static_cast<int>(150 * k), a - kClick, .9f, kPale, agent.key + 2);
        sparks(n, {p.x + p.w, place, -20}, {160, -60, -60}, 300, static_cast<int>(110 * k), a - kClick, .9f, kPale, agent.key + 3);
        if (a >= kClick) {
            g.shock({{left, place, 0}, a - kClick, 9 * k, 1100, 100, 3});
            const float l = hit(a - kClick, .03f, 5);
            g.rect({left, place, kRise}, kX, kY, p.w / 2, hh, 2, 2.4f, kPale * (1.2f * l * k), .22f, 0);
        }
        frontOf(n, chip, a - kClick, 420, 3, 2.8f, kPale * (.75f * k), .3f, agent.key + 4);
    } else if (a >= kHome) {
        const float x = a - kHome;
        g.rect(headerMiddle(chip), kX, kY, chip.w / 2, kHeader / 2, 3, 2, kPale * (1.0f * hit(x, .04f, 4.5f) * k), .40f, 0);
        frontOf(n, chip, x, 480, 2.6f, 2.4f, kPale * (.8f * k), .3f, agent.key + 5);
        g.shock({{left, top, 0}, x, 9 * k, 1000, 110, 2.8f});
        sparks(n, {left, chip.y, -10}, {0, -240, -60}, 260, static_cast<int>(130 * k), x, .9f, kPale, agent.key + 6);
    }
}

// ------------------------------------------------------------------- camera

void camera(Frame& f)
{
    const float unit = f.layout.W / kWide;

    Style& st = f.style;
    st        = {};
    st.dist   = kDist * unit;
    st.pitch  = kPitch;
    st.yaw    = kYaw;
    st.oy     = kLift * unit;
    // Once around a circle in 25 s, at even speed, as if on a rail.
    st.camX = 48 * unit * static_cast<float>(std::sin(f.t * kTau / 25));
    st.camY = 48 * unit * static_cast<float>(std::cos(f.t * kTau / 25));
    st.fullBackground = true;

    st.fogLen     = 1500 * unit;
    st.focus      = 80 * unit;
    st.blur       = .0014f / unit;
    st.haze0      = {.0065f, .0024f, .0005f};
    st.haze1      = {.010f, .0030f, .0003f};
    st.bloom     = .30f;
    st.aberration = .002f;
    st.vignette   = .85f;
    st.scan       = .08f;
}

// What bg_substrate.hlsl needs, see there.
void constants(Now& n)
{
    constexpr std::size_t kMostChips = 16, kMostFronts = 20;
    constexpr int         kChipsAt = 2, kFrontsAt = 50;   // as in the shader

    Frame&      f    = n.f;
    const float k    = f.layout.scale;
    float*      user = f.style.user;
    const auto  put  = [&](int row, float a, float b, float c, float d) {
        float* u = user + 4 * row;
        u[0] = a, u[1] = b, u[2] = c, u[3] = d;
    };

    int chips = 0;
    for (const Drawn& c : n.chips) {
        if (!c.s || chips >= static_cast<int>(kMostChips) || (c.there <= .004f && c.gone < 0))
            continue;
        const Place& p   = *c.place;
        const V3     m   = chipMiddle(p);
        const int    row = kChipsAt + 3 * chips++;
        const Col    fed = c.ink * ((.035f + .26f * c.awake) * c.there * c.bright * (1 + 1.2f * c.struck + .9f * c.beat * c.needs)) *
                            f.inBackground(c.level);
        const float  scorch = c.gone < 0 ? 0 : sat((c.gone - kFuse) / .1f) * (1 - sat((c.gone - 2.7f) / 1.3f));
        put(row, m.x * k, m.y * k, p.w / 2 * k, p.h / 2 * k);
        put(row + 1, fed.r, fed.g, fed.b, c.awake * (1 - c.needs) * c.there * c.bright);
        put(row + 2, scorch, std::max(0.f, -c.shift.z) * .35f * k, c.there, h01(c.s->key));
    }

    // The brightest ones, when there are too many.
    const auto loud = [](const Front& q) { return std::max(q.c.r, q.c.g); };
    std::stable_sort(n.fronts.begin(), n.fronts.end(),
                     [&](const Front& a, const Front& b) { return loud(a) > loud(b); });
    if (n.fronts.size() > kMostFronts)
        n.fronts.resize(kMostFronts);
    int row = kFrontsAt;
    for (const Front& q : n.fronts) {
        put(row, q.at.x * k, q.at.y * k, q.hw * k, q.hh * k);
        put(row + 1, q.reach * k, q.tail * k, q.even, q.seed);
        put(row + 2, q.c.r, q.c.g, q.c.b, 0);
        row += 3;
    }

    put(0, f.layout.W / kWide, kBuried * k, static_cast<float>(chips), static_cast<float>(n.fronts.size()));
    // On an empty board nothing but the low light shows the copper, so there is more of
    // it then, and less haze.
    float there = 0;
    for (const Drawn& c : n.chips)
        there += c.s ? c.there : 0;
    const float bare = 1 - sat(there);
    put(1, -.9f + .42f * static_cast<float>(std::sin(f.t * kTau / 41)), 1 + 5 * bare, 1 - .6f * bare, 0);
}

// Dust in the light of the chips: fine and slow near the board, large and quick near the
// eye.
void dust(Now& n)
{
    const float u    = n.f.layout.W / kWide / n.f.layout.scale;   // a pixel at 2940
    const auto  mote = [&](int count, float z, float depth, float size, float bright, V3 way, float life, Key seed) {
        const float k = (kDist + z) / kDist;
        Emitter     e;
        e.at       = {0, 0, z * u};
        e.spreadX  = kX * (1650 * k * u);
        e.spreadY  = kY * (1100 * k * u);
        e.depth    = depth * u;
        e.count    = count;
        e.life     = life;
        e.velocity = way * u;
        e.wander   = 40 * u;
        e.size     = size * u;
        e.sizeEnd  = size * u;
        e.color    = Col{1, .85f, .7f} * bright;
        e.colorEnd = e.color;
        e.twinkle  = .7f;
        e.lit      = true;
        e.seed     = seed;
        n.g.emit(e);
    };
    mote(900, -60, 90, 1.5f, 9, {30, 12, -4}, 11, 71);
    mote(260, -620, 260, 2.4f, 7, {58, 20, 0}, 10, 72);
    mote(46, -1150, 220, 6, 2.6f, {84, 26, 0}, 12, 73);
}

void draw(Frame& f)
{
    camera(f);

    Now n{f, f.g, beats(f.scene, f.now), {}, {}, {}};
    for (std::size_t i = 0; i < f.scene.sessions.size(); ++i)
        n.chips.push_back(drawnOf(f, n.all, static_cast<int>(i)));
    collect(n);
    const std::vector<Drawn>& chips = n.chips;
    const auto shown = [](const Drawn& c) { return c.s && c.there > .004f; };

    // The haze lives on the light of the chips. With few of them, or none, it
    // glows a little by itself, so that the empty board is not just black.
    float lit = 0;
    for (const Drawn& c : chips)
        lit += c.there * (.4f + .6f * c.awake);
    const float own = 1 + 2.2f * std::exp(-1.5f * lit);
    f.style.haze0   = f.style.haze0 * own;
    f.style.haze1   = f.style.haze1 * own;

    for (const Drawn& c : chips)
        if (shown(c))
            ground(n, c);

    buses(n);
    messages(n);
    conflictTraces(n);
    for (const Drawn& c : chips)
        if (c.s) {
            const AtLevel dim(f.g, c.level);
            socket(n, c);
        }

    std::vector<Drawable> panels = drawables(f);
    for (Drawable& d : panels) {
        const Drawn& c = chips[static_cast<std::size_t>(d.session)];
        if (!shown(c) || d.kind == PanelKind::Terminal)
            continue;
        d.presence *= covered(c, *d.place) * c.open;
        // A subagent opens when its part has snapped in.
        if (d.kind == PanelKind::Agent)
            if (const Beat* b = newest(n.all, EventKind::AgentBorn, d.session, d.place->key))
                d.presence *= sat((b->age - kClick) / .3f);
    }

    // What leaves lies below what may already have taken its place.
    std::stable_sort(panels.begin(), panels.end(),
                     [](const Drawable& a, const Drawable& b) { return a.presence < b.presence; });

    // What hovers above the board covers the rest.
    std::vector<std::size_t> order(chips.size());
    for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const auto high = [&](std::size_t i) { return chips[i].born >= 0 || chips[i].gone >= 0; };
        return high(a) < high(b);
    });
    for (const std::size_t i : order) {
        const Drawn& c = chips[i];
        if (!c.s)
            continue;
        const AtLevel     dim(f.g, c.level);
        const Place&      p    = *c.place;
        const std::size_t from = f.g.inst.size();
        if (!shown(c)) {
            strikes(n, c);
            continue;
        }
        if (!c.s->life.goneMs)
            f.g.claim(chipMiddle(p), kX, kY, p.w / 2, p.h / 2);
        body(n, c);

        const auto mine = [&](const Drawable& d) { return d.session == static_cast<int>(i); };
        f.g.busy = c.s->state == State::Working && !c.s->life.goneMs;
        header(f, c);
        strip(f, c);
        const auto rows = std::find_if(panels.begin(), panels.end(), [&](const Drawable& d) {
            return mine(d) && d.kind == PanelKind::Terminal;
        });
        terminal(f, c, rows == panels.end() ? nullptr : rows->place);
        f.g.busy = false;

        for (const Drawable& d : panels) {
            if (!mine(d) || d.kind == PanelKind::Terminal || d.presence <= .004f)
                continue;
            float next = 0, top = d.place->y;
            for (const Drawable& o : panels) {
                if (!mine(o) || o.kind == PanelKind::Terminal ||
                    std::fabs(o.place->x - d.place->x) > 1)
                    continue;
                top = std::min(top, o.place->y);
                if (o.place->y > d.place->y + 1)
                    next = std::max(next, o.presence);
            }
            part(n, c, d, next, top - kApart);
        }
        for (const Drawable& d : panels)
            if (mine(d) && d.kind == PanelKind::Agent)
                carried(n, c, d);
        results(n, c, static_cast<int>(i), panels);
        strikes(n, c);
        pose(f.g, from, chipMiddle(p), c.shift, c.tiltX, c.tiltY);
    }
    relays(n);
    dust(n);
    constants(n);

    stream(f, kPale * 1.2f, kAmber * .95f);
}

} // namespace

const Look kSubstrate{"substrate", L"Substrate", kSize, layout, draw, kBg_substrate};

} // namespace cx::wet
