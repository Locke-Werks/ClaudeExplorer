#include "draw/core.h"
#include "looks/looks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

// Substrate: a circuit board in amber, seen at an angle. Every session is a chip,
// its subagents, tools and tasks are parts mounted on it, and messages run as
// light through traces in the board.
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
constexpr Sway kSway{.032f, .014f, 0, 70, 16, 26};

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
        if (!remount(task, chips, ground, std::max(18.f, 17 * task.ui / out.scale)))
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
    const float least = std::max(20.f, 18 * task.ui / out.scale);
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

struct Ends {
    const Place* a = nullptr;
    const Place* b = nullptr;
    float        there = 0;
};

Ends endsOf(const Frame& f, int a, int b)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(a)];
    const Session& t = f.scene.sessions[static_cast<std::size_t>(b)];
    Ends           e{f.layout.session(s.key), f.layout.session(t.key), 0};
    if (e.a && e.b)
        e.there = std::min(presence(s.life, f.now), presence(t.life, f.now));
    return e;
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
void buses(Frame& f, const std::vector<Flight>& all)
{
    struct Bus {
        Flight oldest;
        float  light = 0;
    };
    std::map<std::pair<int, int>, Bus> bus;
    for (const Flight& m : all) {
        const float hour = 1 - m.age / static_cast<float>(kLinkMs);
        Bus&        b    = bus.try_emplace(std::minmax(m.from, m.to), Bus{m, 0}).first->second;
        if (m.age > b.oldest.age)
            b.oldest = m;
        b.light = std::max(b.light, std::sqrt(std::max(0.f, hour)));
    }
    for (const auto& [pair, b] : bus) {
        const Flight& m = b.oldest;
        const Ends    e = endsOf(f, m.from, m.to);
        if (e.there <= 0)
            continue;
        const Trace t    = traceOf(f, e, m.from, m.to);
        const float head = m.flies ? ease(m.age / static_cast<float>(kFlyMs)) : 1;
        for (int i = -2; i <= 2; ++i)
            run(f.g, t.shifted(i * 7.f), 0, head, 1.5f, 1.5f,
                kAmber * ((i ? .16f : .40f) * b.light * e.there));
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

void messages(Frame& f, const std::vector<Flight>& all)
{
    constexpr float kRingMs = 900;

    Canvas& g = f.g;
    for (const Flight& m : all) {
        if (m.age > kWarmMs)
            continue;
        const Ends e = endsOf(f, m.from, m.to);
        if (e.there <= 0)
            continue;
        const Trace t    = traceOf(f, e, m.from, m.to);
        const float head = m.flies ? ease(m.age / static_cast<float>(kFlyMs)) : 1;

        // Warm where the light has been.
        const float left = 1 - m.age / static_cast<float>(kWarmMs);
        const float warm = left * left * e.there;
        run(g, t, 0, head, 3, 3, kPale * (.9f * warm));
        run(g, t, 0, head, 26, 26, kAmber * (.10f * warm));
        if (!m.flies)
            continue;

        if (m.age < kFlyMs) {
            run(g, t, std::max(0.f, head - .45f), head, 1, 9, kWhite * (2.6f * e.there), 0, 1);
            run(g, t, std::max(0.f, head - .25f), head, 4, 46, kAmber * (.45f * e.there), 0, 1);
            g.glow(t.at(head), 130, kPale * (1.2f * e.there), 3);
            const float L = t.length();
            flightWords(f, f.scene.messages[static_cast<std::size_t>(m.index)],
                        [&](float u) { return t.at(u); }, L, head, kPale * (1.3f * e.there), 17,
                        leaves(t, *e.a) * L + 40);
        } else {
            // It lands as an outline that runs off the edge of the chip.
            const float u = (m.age - kFlyMs) / kRingMs;
            if (u >= 1)
                continue;
            const float out = 70 * ease(u);
            g.rect(chipMiddle(*e.b), kX, kY, e.b->w / 2 + out, e.b->h / 2 + out,
                   3 + out * .4f, 3 * (1 - u) + .5f,
                   kPale * (1.6f * (1 - u) * (1 - u) * e.there), 0, 0);
        }
    }
}

// Dashes that wander along the trace, and the name of the file or repository
// where most of the trace can be seen.
void conflictTraces(Frame& f)
{
    constexpr float kPeriod = 34, kName = 14, kMost = 260;

    std::vector<Box> names;   // drawn so far
    for (const Conflict& x : f.scene.conflicts) {
        const Ends e = endsOf(f, x.a, x.b);
        if (e.there <= 0)
            continue;
        const Trace t = route(f, *e.a, *e.b, laneOf(e.a->key, e.b->key) + (x.a < x.b ? 27.f : -27.f));
        const Col   c = (x.sameFile ? kConflict * 1.5f : kAmber * .34f) * e.there;
        const float w = x.sameFile ? 3.f : 1.6f;
        const float L = std::max(t.length(), 1.f);
        const int   n = std::clamp(static_cast<int>(L / kPeriod), 4, 90);
        const auto  shift = static_cast<float>(std::fmod(f.t * .5, 1.0));
        for (int i = -1; i < n; ++i) {
            const float u = (i + shift) / n;
            run(f.g, t, std::max(0.f, u), std::min(1.f, u + .45f / n), w, w, c);
        }

        // The longest stretch in the open. Where two are about as long the name
        // is dark, so that it never jumps from one to the other.
        constexpr int kSteps = 96;
        float         best = 0, second = 0, middle = .5f, start = -1;
        for (int i = 0; i <= kSteps + 1; ++i) {
            const float u    = i / static_cast<float>(kSteps);
            const V3    p    = t.at(u);
            const bool  open = i <= kSteps &&
                              std::none_of(f.layout.sessions.begin(), f.layout.sessions.end(),
                                           [&](const Place& q) {
                                               return p.x > q.x && p.x < q.x + q.w && p.y > q.y &&
                                                      p.y < q.y + q.h;
                                           });
            if (open && start < 0)
                start = u;
            if (open || start < 0)
                continue;
            const float l = (u - start) * L;
            if (l > best) {
                second = best;
                best   = l;
                middle = (u + start) / 2;
            } else {
                second = std::max(second, l);
            }
            start = -1;
        }
        const float light = std::clamp((best - second) / 12, 0.f, 1.f);
        if (light <= 0)
            continue;

        // Above a level trace, beside a steep one, and below a name that is
        // already there.
        const V3    way  = t.at(middle + .01f) - t.at(middle - .01f);
        const float wide = std::min(kMost, f.g.width(Font::Mono, kName, x.name));
        const bool  flat = std::fabs(way.x) > 2 * std::fabs(way.y);
        V3          o    = t.at(middle) + (flat ? V3{-wide / 2, -9, 0} : V3{14, 5, 0});
        for (const Box& b : names)
            if (std::fabs(b.x - (o.x + wide / 2)) < b.hw + wide / 2 + 8 && std::fabs(b.y - o.y) < 20)
                o.y = b.y + 20;
        Box b;
        b.x  = o.x + wide / 2;
        b.y  = o.y;
        b.hw = wide / 2;
        names.push_back(b);
        f.g.text(Font::Mono, kName, o, kX, kY,
                 (x.sameFile ? kConflict * 2.f : kAmber * .8f) * (light * e.there), x.name, kMost);
    }
}

// --------------------------------------------------------------------- chip

// How much a session is in a state, 0 to 1, in between while it changes.
template <class F> float level(const Frame& f, const Session& s, F of)
{
    const float u = ease(sinceSeen(f.scene, s.stateMs, f.now) / 900.f);
    return of(s.before) + (of(s.state) - of(s.before)) * u;
}

// A session as it is drawn in this frame.
struct Drawn {
    const Session* s     = nullptr;
    const Place*   place = nullptr;
    float          there = 0;   // its presence
    float          awake = 0;   // 1 working, .5 waiting for its background work, 0 not
    float          needs = 0;
    float          open  = 0;   // Awaiting: the outline is dashed
    float          h     = 0;   // it opens from its header
    Col            ink;         // amber, or red when it needs the user
    float          bright = 1;
};

Drawn drawnOf(const Frame& f, const Session& s, const Place& p)
{
    Drawn c;
    c.s     = &s;
    c.place = &p;
    c.there = presence(s.life, f.now);
    c.awake = level(f, s, [](State q) {
        return q == State::Working ? 1.f : q == State::Awaiting ? .5f : 0.f;
    });
    c.needs  = level(f, s, [](State q) { return q == State::NeedsYou ? 1.f : 0.f; });
    c.open   = level(f, s, [](State q) { return q == State::Awaiting ? 1.f : 0.f; });
    c.h      = kHeader + (p.h - kHeader) * ease(c.there);
    c.ink    = mix(kAmber, kRed * .8f, c.needs);
    c.bright = (.5f + .5f * c.awake) * c.there;
    return c;
}

// The board around a chip glows faintly, and the haze above it takes its light.
void ground(Frame& f, const Drawn& c)
{
    const Place& p = *c.place;
    const V3     m = chipMiddle(p);
    const float  k = f.layout.scale;
    f.g.lights.push_back({m * k, 520 * f.layout.W / kWide,
                          kAmber * ((.009f + .026f * c.awake) * c.there)});
    f.g.glow(m + V3{0, 0, 30}, std::max(p.w, p.h) * .75f,
             kAmber * ((.02f + .03f * c.awake) * c.there), 2, p.h / p.w);
}

// The body: a stack of thin layers with a lit header.
void body(Frame& f, const Drawn& c)
{
    Canvas&      g  = f.g;
    const Place& p  = *c.place;
    const float  hw = p.w / 2, hh = c.h / 2;
    const V3     m{p.x + hw, p.y + hh, 0};
    const V3     head = headerMiddle(p);
    const Col    k    = c.ink * c.bright;

    for (int d = 3; d > 0; --d)
        g.rect(m + V3{0, 0, d * 13.f}, kX, kY, hw, hh, 3, 1, k * .10f, .02f, .5f * c.there);
    g.rect(m, kX, kY, hw, hh, 3, 1.4f, k * (.7f * (1 - c.open)), 0, .975f * c.there);
    g.rect(m, kX, kY, hw, hh, 3, 0, k * .7f, .030f, 0);
    if (c.open > 0)
        g.dashedRect(m, kX, kY, hw, hh, 1.8f, k * (1.1f * c.open), 0, 0, 30);
    g.rect(head, kX, kY, hw, kHeader / 2, 3, 0, k, .10f + .16f * c.awake, 0);
    g.line({p.x, p.y + kHeader, 0}, {p.x + p.w, p.y + kHeader, 0}, 1, 1, k * .35f);
}

void flash(Frame& f, const Drawn& c)
{
    const std::int64_t age = sinceSeen(f.scene, c.s->lastCallMs, f.now);
    if (age >= 700)
        return;
    const float u = 1 - age / 700.f;
    f.g.rect(headerMiddle(*c.place), kX, kY, c.place->w / 2, kHeader / 2, 3, 2,
             kPale * (1.6f * u * u * c.there), .5f, 0);
}

void header(Frame& f, const Drawn& c)
{
    Canvas&        g = f.g;
    const Session& s = *c.s;
    const Place&   p = *c.place;

    // The name goes first: what the line at the right says about the context is
    // also in the bar below.
    const float name = g.width(Font::Head, 26, s.name);
    const float most = p.w - 14 - 12 - 24;
    Text        line = s.state == State::Awaiting ? contextText(s) : stateLine(s, f.now);
    if (name + g.width(Font::Mono, 14, line) > most)
        line = s.state == State::Awaiting ? contextText(s) : stateLine(s, f.now, false);
    const float w = g.width(Font::Mono, 14, line);

    const Col rest = mix(c.ink * (1.2f * c.bright), kRed * (1.25f * c.there), c.needs);
    g.text(Font::Head, 26, {p.x + 14, p.y + 32, 0}, kX, kY,
           mix(rest, kWhite * (1.15f * c.bright), c.awake), s.name, most - w);
    g.text(Font::Mono, 14, {p.x + p.w - w - 12, p.y + 30, 0}, kX, kY,
           mix(c.ink * c.there, kWhite * c.there, c.awake) * .8f, line);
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

    const V3 from = stripAt(p, 1), to = stripAt(p, 0);
    g.line(from + kY * 22.f, to + kY * 22.f, 1, 1, c.ink * (.30f * c.bright));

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
        const float        grown = n > 1 ? 1 : ease(fresh / 250.f);
        const float        pulse = std::max(0.f, 1 - fresh / 900.f);
        const float many  = std::min(3.2f, std::pow(static_cast<float>(n), .7f));
        const float light = .42f * (1 - .5f * age) * many * std::min(1.f, (1 - age) * 40) + pulse * pulse;
        const V3    o     = stripAt(p, age);
        g.line({o.x, y + 21 - 21 * grown, 0}, {o.x, y + 21, 0}, 2, 2,
               mix(kAmber, kPale, 1 - age) * (light * (.7f + .3f * c.awake) * c.there));
    }
    if (s.context >= 0) {
        const bool full = s.context > .8f;
        g.line(from + kY * 23.f, mix(from, to, std::min(1.f, s.context)) + kY * 23.f, full ? 5.f : 4.f,
               full ? 5.f : 4.f, (full ? kFull * 1.5f : kPale * 1.1f) * c.bright);
    }
}

// What it is about right now, then the end of its terminal.
void terminal(Frame& f, const Drawn& c, const Place* rows)
{
    Canvas&        g = f.g;
    const Session& s = *c.s;
    const Place&   p = *c.place;

    const bool  waits = s.state == State::Awaiting;
    const bool  asks  = s.state == State::NeedsYou && !s.attention.empty();
    const Text& note  = waits  ? s.awaits
                        : asks ? s.attention
                        : s.state == State::Working && !s.activity.empty() ? s.activity
                                                                           : s.prompt;
    const float shown = p.y + c.h - 6;
    if (p.y + kNote < shown) {
        const Col ink = asks    ? mix(kAmber * .5f, kRed * 1.1f, c.needs) * c.there
                        : waits ? kAmber * (1.1f * c.there)
                                : kAmber * (1.15f * c.bright);
        g.text(Font::Mono, kSize.text, {p.x + 14, p.y + kNote, 0}, kX, kY, ink, note, p.w - 28);
    }
    if (!rows)
        return;
    const int have = static_cast<int>(s.rows.size());
    const int n    = std::min(have, rows->rows);
    for (int i = 0; i < n; ++i) {
        const Row&  r = s.rows[static_cast<std::size_t>(have - n + i)];
        const float y = p.y + kNote + 20 + i * kSize.line;
        if (y > shown)
            break;
        const Col   ink = r.tone == Tone::Command ? kPale
                          : r.tone == Tone::Quiet ? kAmber * .30f
                                                  : kAmber * .72f;
        g.text(Font::Mono, kSize.text, {p.x + 14, y, 0}, kX, kY,
               ink * (c.bright * (.5f + .5f * (i + 1) / n)), r.text, kColumn - 28);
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
void part(Frame& f, const Drawn& c, const Drawable& d, float next, float top)
{
    Canvas&        g = f.g;
    const Place&   p = *d.place;
    const PanelInk i = inkFor(f, d);
    const float    a = d.presence;

    // The rail comes from above and goes on to the next part.
    const V3  joint = partJoint(p), rail = railAt(p, joint.y);
    const Col wire = c.ink * a;
    g.line(railAt(p, p.y - kApart), rail, 1.4f, 1.4f, wire * .45f);
    if (next > 0)
        g.line(rail, railAt(p, p.y + p.h), 1.4f, 1.4f, wire * (.45f * next));
    g.line(rail, joint, 1.4f, 1.4f, wire * .7f);

    // The chip as a whole says where text is, so the claim of the part goes.
    const std::size_t claims = g.claims.size();
    panel(f, d, partMiddle(p), kX, kY, i);
    if (g.claims.size() > claims)
        g.claims.pop_back();

    const float h = kSize.head + (p.h - kSize.head) * ease(a);
    g.rect({p.x + p.w / 2, p.y + h / 2, kRise}, kX, kY, p.w / 2, h / 2, 2, 1,
           kAmber * (.48f * i.bright * a), .035f, 0);
    if (d.kind != PanelKind::Agent)
        return;

    // A subagent has a solder point that lights up with each of its calls, and
    // the light runs up the rail into the chip.
    const std::int64_t age =
        sinceSeen(f.scene, f.scene.agents[static_cast<std::size_t>(d.index)].lastCallMs, f.now);
    const float pulse = std::max(0.f, 1 - age / 900.f);
    g.glow(joint, 16 + 24 * pulse * pulse, kPale * ((.7f * i.bright + .7f * pulse * pulse) * a), 2.5f);
    if (age < 900) {
        const float u = ease(age / 900.f);
        const float y = joint.y + (top - joint.y) * u;
        g.line(railAt(p, std::min(joint.y, y + 60)), railAt(p, y), 1, 3.5f,
               kPale * (1.6f * a * (1 - u * u)), 0, 1);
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
    st.yaw    = kYaw + .03f * static_cast<float>(std::sin(f.t * .04));
    st.oy     = kLift * unit;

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

void draw(Frame& f)
{
    camera(f);

    std::vector<Drawn> chips(f.scene.sessions.size());
    for (std::size_t i = 0; i < chips.size(); ++i) {
        const Session& s = f.scene.sessions[i];
        if (const Place* p = f.layout.session(s.key))
            chips[i] = drawnOf(f, s, *p);
    }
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
            ground(f, c);

    const std::vector<Flight> all = flightsOf(f);
    buses(f, all);
    conflictTraces(f);
    messages(f, all);

    std::vector<Drawable> panels = drawables(f);
    for (Drawable& d : panels)
        if (const Drawn& c = chips[static_cast<std::size_t>(d.session)];
            shown(c) && d.kind != PanelKind::Terminal)
            d.presence *= covered(c, *d.place);

    // What leaves lies below what may already have taken its place.
    std::stable_sort(panels.begin(), panels.end(),
                     [](const Drawable& a, const Drawable& b) { return a.presence < b.presence; });

    for (std::size_t i = 0; i < chips.size(); ++i) {
        const Drawn& c = chips[i];
        if (!shown(c))
            continue;
        const Place& p = *c.place;
        if (!c.s->life.goneMs)
            f.g.claim(chipMiddle(p), kX, kY, p.w / 2, p.h / 2);
        body(f, c);
        flash(f, c);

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
            part(f, c, d, next, top - kApart);
        }
    }

    stream(f, kPale * 1.2f, kAmber * .95f);
}

} // namespace

const Look kSubstrate{"substrate", L"Substrate", kSize, layout, draw, {}};

} // namespace cx::wet
