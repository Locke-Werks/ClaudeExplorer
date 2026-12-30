#include "draw/core.h"
#include "draw/motion.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBg_slipstream.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>

// Slipstream: the view down a tunnel. Its mouth is now, its far end is an hour ago.
// Every session owns a lane of the wall, each of its calls is a bar across that lane
// that drifts away and cools, and its panels stand around the mouth like plates on
// three walls: left, right and floor.
//
// The origin is the vanishing point. The mouth lies in the picture plane, and what
// is `s` times as large on screen as there has the depth D (1/s - 1).
//
// Panels of one wall lie in one plane. Whatever does not touch there does not touch
// on screen either, wherever the camera goes, so places are found on the walls.
namespace cx::wet {
namespace {

constexpr V3  kZ{0, 0, 1};
constexpr Col kUv{.36f, .12f, 1.f};
constexpr Col kLilac{.66f, .50f, 1.f};
constexpr Col kWhite{1.f, .90f, 1.f};
constexpr Col kRose{1.f, .47f, .27f};

// Distances in the tunnel are pixels of a picture 2940 wide and grow with it. Panels
// and text are in look units like everywhere.
constexpr float kWide = 2940;
constexpr float kDist = 1500;
constexpr Sway  kSway{0, 0, 0, 36, 36, 0};

constexpr float kFarEnd   = .05f;   // scale of the far end
constexpr float kInViewer = 1.9f;   // of what runs on past the mouth

constexpr float kLabelW = 460, kNameSize = 23, kNameLine = 26, kStateLine = 26;
constexpr float kGap = 16;

// The tunnel itself has a place among the panels, so that it glides with the rest.
constexpr Key kTunnelKey = 0x51195712EA4ULL;

// What Place::v holds. The directions are those of the wall it stands on.
enum : std::size_t {
    vFrom = 0, vTo = 1,       // sessions: the angles of the lane
    vUxX = 2, vUxZ = 3, vUyY = 4, vUyZ = 5,
    vSide = 6,                // -1 on the left wall, 0 on the floor, 1 on the right one
    vEdge = 7,                // sessions: length of the whole block's lit edge
    vRing = 0,                // tunnel: 1 when the lanes run on past the viewer
};

float pixelOf(float W, float scale) { return W / kWide / scale; }

// ------------------------------------------------------------------- octagon

// A point of the mouth at an angle, 0 at the right and clockwise.
V3 octagon(float angle, float Rx, float Ry)
{
    const float c = std::cos(angle), s = std::sin(angle);
    const float k = 1 / std::max({std::fabs(c), std::fabs(s), (std::fabs(c) + std::fabs(s)) / 1.5f});
    return {c * k * Rx, s * k * Ry, 0};
}

const std::array<float, 8>& cornerAngles()
{
    static const float                c = std::atan2(.5f, 1.f);
    static const std::array<float, 8> a{c,           kPi / 2 - c, kPi / 2 + c, kPi - c,
                                        kPi + c,     1.5f * kPi - c, 1.5f * kPi + c, kTau - c};
    return a;
}

// ------------------------------------------------------------- (a) the walls

struct Wall {
    V3    o, ux, uy;        // its top left corner, along and down
    float la = 0, lb = 0;   // how long and how high
    V3    at(float a, float b) const { return o + ux * a + uy * b; }
};

constexpr std::size_t kWallFloats = 11;

void store(std::vector<float>& out, const Wall& w)
{
    for (const V3 v : {w.o, w.ux, w.uy})
        out.insert(out.end(), {v.x, v.y, v.z});
    out.insert(out.end(), {w.la, w.lb});
}

Wall load(const std::vector<float>& in, std::size_t index)
{
    const float* f = in.data() + index * kWallFloats;
    return {{f[0], f[1], f[2]}, {f[3], f[4], f[5]}, {f[6], f[7], f[8]}, f[9], f[10]};
}

// The picture during one attempt, in look units.
struct Room3 {
    float W = 0, H = 0, D = 0, px = 1;
    float streamBottom = 0;   // from the middle of the picture
    float edge = 0;           // to the border of the picture
    V3    vanish;             // from the middle of the picture

    // All that a point can cover on screen while the camera drifts.
    struct Reach {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    };
    Reach reachOf(V3 p) const
    {
        Reach r;
        for (int m = 0; m < 32; ++m) {
            const auto  way = [m](int bit) { return (m >> bit & 1) ? 1.f : -1.f; };
            const float yaw = kSway.yaw * way(0), pitch = kSway.pitch * way(1);
            V3          q{p.x - kSway.x * px * way(2), p.y - kSway.y * px * way(3),
                          p.z - kSway.z * px * way(4)};
            q = {q.x + q.z * yaw, q.y, q.z - q.x * yaw};
            q = {q.x, q.y - q.z * pitch, q.z + q.y * pitch};
            const float k = D / std::max(D + q.z, D * .1f);
            const float x = q.x * k + vanish.x, y = q.y * k + vanish.y;
            r.x0 = std::min(r.x0, x);
            r.x1 = std::max(r.x1, x);
            r.y0 = std::min(r.y0, y);
            r.y1 = std::max(r.y1, y);
        }
        return r;
    }
    V3 onScreen(V3 p) const
    {
        const float k = D / (D + p.z);
        return {p.x * k, p.y * k, 0};
    }
};

// A side wall, as high as the picture allows. Its edge towards the tunnel is deeper
// than the other one.
Wall sideWall(const Room3& r, int side, float length, bool belowStream)
{
    constexpr int kSamples = 13;

    const float deep = std::min(length * .53f, .30f * r.D);
    const float sine = deep / length, cosine = std::sqrt(1 - sine * sine);
    const float nearZ = -deep * .55f;
    const float k     = (r.D + nearZ) / r.D;

    Wall w;
    w.ux = {cosine, 0, side < 0 ? sine : -sine};
    w.uy = kY;
    w.la = length;

    // Moved until it just touches the border wherever the camera may be.
    float x      = side * (r.W / 2 - r.edge) - r.vanish.x;
    float top    = -r.H / 2 + r.edge - r.vanish.y;
    float bottom = r.H / 2 - r.edge - r.vanish.y;
    for (int round = 0; round < 7; ++round) {
        w.o = {x * k, top * k, nearZ};
        if (side > 0)
            w.o = w.o - w.ux * length;
        w.lb = std::max((bottom - top) * k, 1.f);

        float overX = -1e9f, overTop = -1e9f, overBottom = -1e9f;
        for (int i = 0; i < kSamples; ++i) {
            const float a = length * i / (kSamples - 1);
            const auto  t = r.reachOf(w.at(a, 0)), b = r.reachOf(w.at(a, w.lb));
            overX = std::max(overX, side < 0 ? -r.W / 2 + r.edge - std::min(t.x0, b.x0)
                                             : std::max(t.x1, b.x1) - r.W / 2 + r.edge);
            const bool under = belowStream || t.x0 < r.W * .25f + 12 * r.px;
            overTop    = std::max(overTop, (under ? r.streamBottom : -r.H / 2 + r.edge) - t.y0);
            overBottom = std::max(overBottom, b.y1 - r.H / 2 + r.edge);
        }
        x -= side * overX;
        top += overTop;
        bottom -= overBottom;
    }
    return w;
}

// Where the edge of a side wall that faces the tunnel is on screen.
float innerEdge(const Room3& r, const Wall& w, int side)
{
    return r.onScreen(side < 0 ? w.at(w.la, 0) : w.o).x;
}

// The floor between two places on screen. It rises into the depth.
Wall floorWall(const Room3& r, float height, float left, float right)
{
    constexpr float kTilt = .50f;

    const float deep = height * std::sin(kTilt), nearZ = -deep * .6f;
    const float k    = (r.D + nearZ) / r.D;

    Wall w;
    w.ux = kX;
    w.uy = {0, std::cos(kTilt), -std::sin(kTilt)};
    w.la = std::max((right - left) * k, 1.f);
    w.lb = height;

    float bottom = r.H / 2 - r.edge - r.vanish.y;
    for (int round = 0; round < 5; ++round) {
        w.o = V3{left * k, bottom * k, nearZ} - w.uy * height;
        bottom -= std::max(r.reachOf(w.at(0, height)).y1, r.reachOf(w.at(w.la, height)).y1) -
                  r.H / 2 + r.edge;
    }
    return w;
}

// ------------------------------------------------------------ (a) the blocks

// All of one session: name and terminal in the column at the tunnel, the rest below
// it and in columns further out.
struct Slot {
    int   wanted = -1;          // -1 for the name
    float out = 0, down = 0;    // from the lit edge, and from the top
    float w = 0, h = 0;
};
struct Block {
    std::vector<Slot> slots;
    float             w = 0, h = 0, area = 0;
};

Block blockOf(const LayoutTask& task, int session, float labelH, float most)
{
    Block b;
    b.slots.push_back({-1, 0, 0, kLabelW, labelH});
    b.w    = kLabelW;
    b.area = 45'000;

    float out = 0, down = labelH, column = kLabelW;
    bool  first = true;   // of its column
    for (std::size_t i = 0; i < task.wanted.size(); ++i) {
        const Wanted& w = task.wanted[i];
        if (w.session != session)
            continue;
        b.area += w.w * w.h;
        if (w.kind == PanelKind::Terminal) {
            b.slots.push_back({static_cast<int>(i), 0, down, w.w, w.h});
            down += w.h + kGap;
            continue;
        }
        if (down + w.h > most && !first) {
            out += column + kGap;
            down = 0;
            column = 0;
        }
        if (out == 0 && b.slots.size() == 1 && first)
            down += kGap;
        first = false;
        column = std::max(column, w.w);
        b.slots.push_back({static_cast<int>(i), out, down, w.w, w.h});
        down += w.h + kGap;
        b.w = std::max(b.w, out + w.w);
    }
    for (const Slot& s : b.slots)
        b.h = std::max(b.h, s.down + s.h);
    return b;
}

// ------------------------------------------------------------ (a) the search

constexpr int kMostBins = 4;

// Which blocks stand where. Bins 0 and 1 are columns of the left wall from the
// tunnel outwards, 2 and 3 those of the right one.
struct Plan {
    bool                                   found = false;
    float                                  score = -1e9f;
    std::array<std::vector<int>, kMostBins> bin;
    std::vector<int>                       floor;
    int                                    sideShape = 0, floorShape = 0;
    float                                  lengthL = 0, lengthR = 0, floorH = 0;
};

constexpr std::array<float, 3> kSideShapes{1.f, .62f, .42f};    // of the height of the wall
constexpr std::array<float, 2> kFloorShapes{.31f, .21f};        // of the height of the picture

class Search {
public:
    Search(const LayoutTask& task, const std::vector<float>& labelH, const Room3& withFloor,
           const Room3& without)
        : n_(static_cast<int>(task.sessions.size())), tight_(task.atFloor),
          least_(task.floor < 1 ? .24f : task.atFloor ? .34f : .38f), rooms_{without, withFloor}
    {
        const float high = side(0, 1, kLabelW).lb;
        for (std::size_t c = 0; c < kSideShapes.size(); ++c)
            for (int i = 0; i < n_; ++i)
                sides_[c].push_back(blockOf(task, task.sessions[static_cast<std::size_t>(i)],
                                            labelH[static_cast<std::size_t>(i)],
                                            high * kSideShapes[c]));
        for (std::size_t c = 0; c < kFloorShapes.size(); ++c)
            for (int i = 0; i < n_; ++i)
                floors_[c].push_back(blockOf(task, task.sessions[static_cast<std::size_t>(i)],
                                             labelH[static_cast<std::size_t>(i)],
                                             withFloor.H * kFloorShapes[c]));
    }

    Plan run()
    {
        // On the floor there is room for a few. One or two sessions stand on the sides.
        const unsigned all  = 1u << std::min(n_, 14);
        for (int c = 0; c < static_cast<int>(kSideShapes.size()); ++c) {
            order_.resize(static_cast<std::size_t>(n_));
            for (int i = 0; i < n_; ++i)
                order_[static_cast<std::size_t>(i)] = i;
            const auto& b = sides_[static_cast<std::size_t>(c)];
            std::stable_sort(order_.begin(), order_.end(), [&](int p, int q) {
                return b[static_cast<std::size_t>(p)].h > b[static_cast<std::size_t>(q)].h;
            });
            for (unsigned m = 0; m < (n_ < 3 ? 1u : all); ++m) {
                if (std::popcount(m) > 5)
                    continue;
                for (int d = 0; d < static_cast<int>(kFloorShapes.size()) && (m || !d); ++d)
                    attempt(m, c, d);
            }
        }
        return best_;
    }

    const Block& block(const Plan& p, int i, bool floor) const
    {
        return floor ? floors_[static_cast<std::size_t>(p.floorShape)][static_cast<std::size_t>(i)]
                     : sides_[static_cast<std::size_t>(p.sideShape)][static_cast<std::size_t>(i)];
    }
    // Walls of a length are asked for again and again.
    const Wall& side(int withFloor, int which, float length)
    {
        for (const Known& k : known_)
            if (k.withFloor == withFloor && k.side == which && std::fabs(k.length - length) < .5f)
                return k.wall;
        const Room3& r = rooms_[static_cast<std::size_t>(withFloor)];
        known_.push_back({withFloor, which, length, sideWall(r, which, length, which < 0 || n_ < 3)});
        return known_.back().wall;
    }

private:
    struct Known {
        int   withFloor, side;
        float length;
        Wall  wall;
    };

    void attempt(unsigned onFloor, int shape, int floorShape)
    {
        const auto&  blocks = sides_[static_cast<std::size_t>(shape)];
        const int    kind   = onFloor ? 1 : 0;
        const Room3& r      = rooms_[static_cast<std::size_t>(kind)];
        // What stays free in each column, so that the next tool finds a place.
        const float spare = tight_ ? 0 : 34 + kGap;

        float floorW = 0, floorH = 0;
        int   count  = 0;
        if (onFloor) {
            for (int i = 0; i < n_; ++i) {
                if (!(onFloor >> i & 1))
                    continue;
                const Block& b = floors_[static_cast<std::size_t>(floorShape)][static_cast<std::size_t>(i)];
                floorW += b.w + kGap;
                floorH = std::max(floorH, b.h);
                ++count;
            }
            if (floorH > r.H * (tight_ ? .36f : .31f))
                return;
        }

        for (const auto& [left, right] : {std::pair{1, 1}, {1, 2}, {2, 1}, {2, 2}}) {
            std::array<float, kMostBins> used{}, wide{};
            std::array<int, 14>          in{};
            const auto high = [&](int bin) { return side(kind, bin < 2 ? -1 : 1, kLabelW).lb; };
            const auto open = [&](int bin) { return bin < 2 ? bin < left : bin - 2 < right; };
            bool ok = true;
            for (const int i : order_) {
                if (onFloor >> i & 1)
                    continue;
                const Block& b    = blocks[static_cast<std::size_t>(i)];
                int          into = -1;
                float        most = b.h + spare - .01f;
                for (int q = 0; q < kMostBins; ++q) {
                    const auto  at   = static_cast<std::size_t>(q);
                    const float room = open(q) ? high(q) - used[at] : 0;
                    if (room > most) {
                        most = room;
                        into = q;
                    }
                }
                if (into < 0) {
                    ok = false;
                    break;
                }
                used[static_cast<std::size_t>(into)] += b.h + kGap;
                wide[static_cast<std::size_t>(into)] = std::max(wide[static_cast<std::size_t>(into)], b.w);
                in[static_cast<std::size_t>(i)] = into;
            }
            if (!ok)
                continue;

            const auto  length = [&](std::size_t q) {
                return std::max(wide[q], kLabelW) + (wide[q + 1] > 0 ? wide[q + 1] + kGap : 0);
            };
            const float lengthL = length(0), lengthR = length(2);
            const Wall  l = side(kind, -1, lengthL), q = side(kind, 1, lengthR);
            if (std::max(used[0], used[1]) - kGap + spare > l.lb ||
                std::max(used[2], used[3]) - kGap + spare > q.lb)
                continue;
            const float x0 = innerEdge(r, l, -1), x1 = innerEdge(r, q, 1);
            const float open_ = (x1 - x0) / r.W;
            if (open_ < least_)
                continue;
            float filled = 0;
            if (onFloor) {
                const Wall f = floorWall(r, floorH, x0 + gapAtFloor(r), x1 - gapAtFloor(r));
                if (floorW > f.la)
                    continue;
                filled = floorW / f.la;
            }

            const float fullL = std::max(used[0], used[1]) / l.lb;
            const float fullR = std::max(used[2], used[3]) / q.lb;
            const float score = std::min(open_, .52f) - .35f * std::fabs(fullL - fullR) -
                                .25f * floorH / r.H + (count ? .12f + .10f * filled : 0) -
                                .10f * std::max(fullL, fullR) - .06f * (left + right - 2);
            if (score > best_.score) {
                best_            = {};
                best_.found      = true;
                best_.score      = score;
                best_.sideShape  = shape;
                best_.floorShape = floorShape;
                best_.lengthL    = lengthL;
                best_.lengthR    = lengthR;
                best_.floorH     = floorH;
                for (int i = 0; i < n_; ++i) {
                    if (onFloor >> i & 1)
                        best_.floor.push_back(i);
                    else
                        best_.bin[static_cast<std::size_t>(in[static_cast<std::size_t>(i)])].push_back(i);
                }
            }
            return;   // more columns only when they are needed
        }
    }

public:
    static float gap(float px) { return 46 * px; }
    static float gapAtFloor(const Room3& r) { return gap(r.px); }

private:
    int                               n_;
    bool                              tight_;
    float                             least_;   // of the picture that stays open for the tunnel
    std::array<Room3, 2>              rooms_;   // without and with a floor
    std::array<std::vector<Block>, 3> sides_;
    std::array<std::vector<Block>, 2> floors_;
    std::vector<int>                  order_;
    std::vector<Known>                known_;
    Plan                              best_;
};

// ------------------------------------------------------------ (a) the layout

// A place on a wall. x and y are measured from the vanishing point.
void put(Place& p, const Room3& r, const Wall& w, float side, float a, float b)
{
    const V3 c = w.at(a + p.w / 2, b + p.h / 2);
    const V3 s = r.onScreen(c);
    p.x        = s.x;
    p.y        = s.y;
    p.z        = c.z;
    p.hw       = p.w / 2 * r.D / (r.D + c.z);
    p.hh       = p.h / 2 * r.D / (r.D + c.z);
    p.v[vUxX]  = w.ux.x;
    p.v[vUxZ]  = w.ux.z;
    p.v[vUyY]  = w.uy.y;
    p.v[vUyZ]  = w.uy.z;
    p.v[vSide] = side;
}

V3 centreOf(const Place& p, float D)
{
    const float k = (D + p.z) / D;
    return {p.x * k, p.y * k, p.z};
}

float labelHeight(const Metrics& m, const Session& s)
{
    const auto lines = wrap(m, Font::Head, kNameSize, s.name, kLabelW - 18, 2).size();
    return kNameLine * static_cast<float>(std::max<std::size_t>(lines, 1)) + kStateLine;
}

Room3 roomOf(const LayoutTask& task, float scale, bool floor)
{
    Room3 r;
    r.W            = task.W / scale;
    r.H            = task.H / scale;
    r.px           = pixelOf(task.W, scale);
    r.D            = kDist * r.px;
    r.streamBottom = -r.H / 2 + (task.streamH() + 14 * task.ui) / scale;
    r.edge         = 14 * task.ui / scale;
    r.vanish       = {64 * r.px, r.H * (floor ? -.025f : .041f), 0};
    return r;
}

void putTunnel(Layout& out, const Room3& r, float Rx, float Ry, bool ring)
{
    Place p;
    p.key      = kTunnelKey;
    p.x        = r.vanish.x;
    p.y        = r.vanish.y;
    p.hw       = Rx;
    p.hh       = Ry;
    p.v[vRing] = ring ? 1.f : 0.f;
    out.panels.push_back(p);
}

// Shares the ring among the sessions, clockwise from the top: by what they have on
// screen, and so that each lane is near its own plates. `facing` is where those are,
// clockwise from the top.
void cutLanes(Layout& out, const std::vector<float>& area, const std::vector<float>& facing)
{
    const std::size_t n = out.sessions.size();
    if (n == 0)
        return;
    const auto angle = [&](std::size_t i) { return facing[i]; };
    std::vector<std::size_t> order(n);
    float                    sum = 0;
    for (std::size_t i = 0; i < n; ++i) {
        order[i] = i;
        sum += area[i];
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return angle(a) < angle(b); });

    const float least = std::min(.16f, kTau / static_cast<float>(n) * .5f);
    // The seam of a lane that goes all around is at the bottom. At the top it would run
    // through the log.
    const float first = n == 1 ? kPi : 0;
    float       upTo = 0, from = first;
    for (std::size_t k = 0; k < n; ++k) {
        const std::size_t i = order[k];
        upTo += area[i] / sum;
        float to = first + kTau;
        if (k + 1 < n) {
            const float between = (angle(i) + angle(order[k + 1])) / 2;
            to = std::clamp(upTo * kTau * .55f + between * .45f, from + least,
                            kTau - least * static_cast<float>(n - 1 - k));
        }
        const float apart        = std::min(.022f, (to - from) * .08f);
        out.sessions[i].v[vFrom] = from - kPi / 2 + apart;
        out.sessions[i].v[vTo]   = to - kPi / 2 - apart;
        from                     = to;
    }
}

int sideOf(std::size_t wall) { return static_cast<int>(wall) - 1; }

// Everything stays, and what is new goes to the free place on the same wall that is
// nearest to its terminal, or to another wall.
bool layoutAround(LayoutTask& task, Layout& out)
{
    const Layout& old = *task.previous;
    out.scale         = old.scale;
    out.extra         = old.extra;
    const Room3 r     = roomOf(task, out.scale, false);
    if (const Place* t = old.panel(kTunnelKey))
        out.panels.push_back(*t);

    std::array<Wall, 3>             walls;
    std::array<std::vector<Box>, 3> on;
    if (out.extra.size() != 3 * kWallFloats)
        return false;
    for (std::size_t w = 0; w < 3; ++w)
        walls[w] = load(out.extra, w);

    const auto wallOf = [](const Place& p) {
        return static_cast<std::size_t>(std::lround(p.v[vSide]) + 1);
    };
    const auto boxOn = [&](const Place& p, std::size_t w) {
        const V3 d = centreOf(p, r.D) - walls[w].o;
        Box      b;
        b.x     = d.x * walls[w].ux.x + d.y * walls[w].ux.y + d.z * walls[w].ux.z - walls[w].la / 2;
        b.y     = d.x * walls[w].uy.x + d.y * walls[w].uy.y + d.z * walls[w].uy.z - walls[w].lb / 2;
        b.hw    = p.w / 2;
        b.hh    = p.h / 2;
        b.fixed = true;
        return b;
    };

    for (const int i : task.sessions) {
        const Place* p = old.session(task.scene.sessions[static_cast<std::size_t>(i)].key);
        out.sessions.push_back(*p);
        on[wallOf(*p)].push_back(boxOn(*p, wallOf(*p)));
    }
    for (const Wanted& w : task.wanted) {
        const Place* p = task.kept(w);
        if (!p)
            continue;
        Place q = *p;
        q.kind  = w.kind;
        q.rows  = w.rows;
        q.folded = w.folded;
        out.panels.push_back(q);
        on[wallOf(q)].push_back(boxOn(q, wallOf(q)));
    }

    for (const Wanted& w : task.wanted) {
        if (task.kept(w))
            continue;
        Place        p     = placeFor(w);
        const Key    owner = task.scene.sessions[static_cast<std::size_t>(w.session)].key;
        const Place& label = *old.session(owner);
        const Place* had   = old.panel(w.key);
        const auto   home  = wallOf(had ? *had : label);

        bool placed = false;
        for (const std::size_t at : {home, std::size_t{2}, std::size_t{0}, std::size_t{1}}) {
            const Wall& wall = walls[at];
            if (wall.la < w.w || wall.lb < w.h)
                continue;
            Box b;
            b.hw = w.w / 2;
            b.hh = w.h / 2;
            if (at == home) {
                // One that grew stays at its own top corner, a new one starts below
                // the name, at the lit edge.
                const Box   o   = boxOn(had ? *had : label, at);
                const float lit = home == 0 ? 1.f : -1.f;
                b.x             = o.x + lit * (o.hw - b.hw);
                b.y             = o.y - o.hh + b.hh + (had ? 0 : 2 * o.hh + kGap);
            }
            Room room;
            room.W      = wall.la;
            room.H      = wall.lb;
            room.gap    = kGap;
            room.margin = 0;
            std::vector<Box> boxes = on[at];
            boxes.push_back(b);
            // The name and its terminal stand closer than the gap. Both are fixed.
            if (pack(boxes, room) > 0)
                continue;
            b       = boxes.back();
            b.fixed = true;
            on[at].push_back(b);
            put(p, r, wall, static_cast<float>(sideOf(at)), b.x - b.hw + wall.la / 2,
                b.y - b.hh + wall.lb / 2);
            placed = true;
            break;
        }
        if (!placed)
            return false;
        out.panels.push_back(p);
    }
    return true;
}

bool layout(LayoutTask& task, Layout& out)
{
    if (task.previous)
        return layoutAround(task, out);

    const std::size_t n = task.sessions.size();
    float             area_ = 0;
    for (const Wanted& w : task.wanted)
        area_ += (w.w + kGap) * (w.h + kGap);
    out.scale = task.fitScale(area_ + 45'000.f * n, .62f, n < 3 ? 1.62f : 1.30f);
    if (n == 0) {
        const Room3 r  = roomOf(task, out.scale, false);
        const float Ry = r.H * .345f;
        for (int w = 0; w < 3; ++w)
            store(out.extra, {});
        putTunnel(out, r, Ry * 1.12f, Ry, true);
        return true;
    }

    std::vector<float> labelH;
    for (const int i : task.sessions)
        labelH.push_back(labelHeight(task.metrics, task.scene.sessions[static_cast<std::size_t>(i)]));

    Search     search(task, labelH, roomOf(task, out.scale, true), roomOf(task, out.scale, false));
    const Plan plan = search.run();
    out.sessions.resize(n);
    if (!plan.found) {
        // Something to draw, for the case that nothing ever fits.
        const Room3 r = roomOf(task, out.scale, false);
        out.sessions.clear();
        for (int w = 0; w < 3; ++w)
            store(out.extra, {});
        putTunnel(out, r, r.H * .39f, r.H * .345f, true);
        return false;
    }

    const bool          withFloor = !plan.floor.empty();
    Room3               r         = roomOf(task, out.scale, withFloor);
    std::array<Wall, 3> walls;
    float               x0 = 0, x1 = 0;
    for (int round = 0; round < 5; ++round) {
        // The tunnel goes to the middle of what the walls leave open.
        if (round > 0) {
            const float middle = (x0 + x1) / 2 + r.vanish.x;
            r.vanish.x         = std::clamp(64 * r.px, middle - .02f * r.W, middle + .02f * r.W);
        }
        walls[0] = sideWall(r, -1, plan.lengthL, true);
        walls[2] = sideWall(r, 1, plan.lengthR, n < 3);
        // One session alone has the tunnel beside it.
        x0 = plan.bin[0].empty() && n < 3 ? -r.W / 2 - r.vanish.x : innerEdge(r, walls[0], -1);
        x1 = plan.bin[2].empty() && n < 3 ? r.W / 2 - r.vanish.x : innerEdge(r, walls[2], 1);
    }
    if (r.vanish.x != 64 * r.px) {
        // That moved the walls by a little, so it has to fit again.
        for (std::size_t q = 0; q < kMostBins; ++q) {
            float used = -kGap;
            for (const int i : plan.bin[q])
                used += search.block(plan, i, false).h + kGap;
            if (used > walls[q < 2 ? 0 : 2].lb)
                return false;
        }
    }
    if (withFloor)
        walls[1] = floorWall(r, plan.floorH, x0 + Search::gapAtFloor(r), x1 - Search::gapAtFloor(r));

    std::vector<float> area(n);
    std::vector<float> facing(n);
    const auto set = [&](int index, std::size_t wall, float out_, float down) {
        const auto   i    = static_cast<std::size_t>(index);
        const Block& b    = search.block(plan, index, wall == 1);
        const float  side = static_cast<float>(sideOf(wall));
        for (const Slot& s : b.slots) {
            Place p = s.wanted < 0 ? Place{} : placeFor(task.wanted[static_cast<std::size_t>(s.wanted)]);
            p.w     = s.w;
            p.h     = s.h;
            const float lit = out_ + s.out;
            put(p, r, walls[wall], side, wall == 0 ? walls[0].la - lit - s.w : lit, down + s.down);
            if (s.wanted >= 0) {
                out.panels.push_back(p);
                continue;
            }
            p.key           = task.scene.sessions[static_cast<std::size_t>(task.sessions[i])].key;
            p.v[vEdge]      = wall == 1 ? b.w : b.h;
            out.sessions[i] = p;
        }
        area[i] = b.area;
        // Down the right wall, along the floor and up the left one: in this order no
        // line from a lane to its plates crosses that of another.
        const float reach = withFloor ? .80f : 1.25f;
        const float along = wall == 1 ? (out_ + b.w / 2) / walls[1].la * 2 - 1
                                      : (down + b.h / 2) / walls[wall].lb * 2 - 1;
        facing[i] = wall == 2   ? kPi / 2 + reach * along
                    : wall == 1 ? kPi - .70f * along
                                : 1.5f * kPi - reach * along;
    };

    for (std::size_t q = 0; q < kMostBins; ++q) {
        const std::size_t wall = q < 2 ? 0 : 2;
        const auto&       bin  = plan.bin[q];
        if (bin.empty())
            continue;
        float used = 0, first = 0;
        for (const int i : bin)
            used += search.block(plan, i, false).h;
        for (const int i : plan.bin[q & ~std::size_t{1}])
            first = std::max(first, search.block(plan, i, false).w);
        const float out_ = q & 1 ? std::max(first, kLabelW) + kGap : 0;
        // Spread evenly when a new panel fits between them, else all space at the end.
        const float even = (walls[wall].lb - used) / static_cast<float>(bin.size());
        const float gap  = even >= 34 + 2 * kGap ? even : kGap;
        float       down = gap == even ? even / 2 : 0;
        for (const int i : bin) {
            set(i, wall, out_, down);
            down += search.block(plan, i, false).h + gap;
        }
    }
    if (withFloor) {
        float used = 0;
        for (const int i : plan.floor)
            used += search.block(plan, i, true).w;
        const float gap = (walls[1].la - used) / static_cast<float>(plan.floor.size());
        if (gap < kGap)
            return false;
        float       at  = gap / 2;
        for (const int i : plan.floor) {
            set(i, 1, at, 0);
            at += search.block(plan, i, true).w + gap;
        }
    }

    const float top    = r.streamBottom - r.vanish.y;
    const float bottom = withFloor ? r.onScreen(walls[1].o).y : r.H / 2 - 60 * r.px - r.vanish.y;
    const float Ry     = std::min(-top, bottom) + 4 * r.px;
    float       Rx     = std::min(-x0, x1) + 18 * r.px;
    if (n < 3)
        Rx = std::max(Rx, Ry * 1.12f);
    cutLanes(out, area, facing);
    for (const Wall& w : walls)
        store(out.extra, w);
    putTunnel(out, r, Rx, Ry, n < 3);
    return true;
}

// --------------------------------------------------------- what a frame needs

struct Tunnel {
    float D = 0, Rx = 0, Ry = 0;
    float px   = 1;   // a pixel of a picture 2940 wide, in look units
    float ring = 0;   // 1 when the lanes run on past the viewer, 0 when into plates
    // The bend, on screen: how far the vanishing point is off, and the sway halfway.
    // bendAt in bg_slipstream.hlsl does the same.
    float farX = 0, farY = 0, midX = 0, midY = 0;

    float depth(float s) const { return D * (1 / s - 1); }
    V3    bend(float s) const
    {
        const float k = 1 - std::min(s, 1.f), m = 2.5f * s;
        return V3{farX + midX * m, farY + midY * m, 0} * (k * k / std::max(s, .02f));
    }
    V3 at(V3 onMouth, float s) const
    {
        const V3 b = bend(s);
        return {onMouth.x + b.x, onMouth.y + b.y, depth(s)};
    }
};

// A front that runs along the wall from where something struck. It lights rails, hoops,
// bars and fog as it passes, and is itself nothing to see.
struct Front {
    float angle = 0, deep = 0;    // where it struck, the depth as -log(s)
    float run   = 0, power = 0;   // how far it has come
    float push  = 0;              // of the mouth, in pixels
};
constexpr std::size_t kMostFronts = 4;

float sq(float x) { return x * x; }
float between(float a, float b) { return std::fabs(std::remainder(a - b, kTau)); }
float deepOf(float s) { return -std::log(std::max(s, .01f)); }

float lightOf(const std::vector<Front>& all, float angle, float deep)
{
    float sum = 0;
    for (const Front& w : all) {
        const float d = std::hypot(between(angle, w.angle) * 1.1f, deep - w.deep) - w.run;
        sum += w.power * (std::exp(-sq(d / .20f)) + (d < 0 ? .22f * std::exp(d * 2.2f) : 0));
    }
    return sum;
}

// Something that passes along the lit edge at the mouth, from the middle to both ends.
struct Strike {
    float age = 0, power = 0;
    bool  result = false;
};

// Where a session stands in its own story. Ages in seconds, below 0 for what has not
// happened.
struct Mood {
    float born = -1, gone = -1, needs = -1, wake = -1, compact = -1, rest = -1;
    float bornRoom = 1, goneRoom = 1, needsRoom = 1, wakeRoom = 1, compactRoom = 1;
    float head   = 1;    // the scale at which the lane ends: 1 is the mouth
    float card   = 1;    // name and terminal
    float tie    = 1;    // the lines to them
    float jam    = 0;    // how far the bars have run into each other
    float gather = 0;    // how far they are pressed into one
    float redTo  = 9;    // how deep the red has come, and from where on it is gone again
    float redOff = -1;
    float pluck  = 0;    // the mouth drawn inward like a string, in pixels
    float swing  = 0;    // the lane torn sideways, in pixels
    float phase  = 0;
    float swell  = -1;   // a subagent that was swallowed: seconds since
    float swellRoom = 1;
    float sag    = 0;    // the rails go slack, in pixels
    float drain  = 0;    // gives its light to a message
    float struck = 0;    // a message has just hit it
    float kick   = 0;    // a call was just made
};

struct Lane {
    const Session* s = nullptr;
    const Place*   place = nullptr;
    float          from = 0, to = 0;
    std::array<V3, 12> rim;       // its part of the mouth, with the corners in it
    std::size_t        rims = 0;
    V3                 along;     // the way of the mouth in the middle of the lane

    float there = 0;   // presence
    float awake = 0;   // 1 working, 0 not
    float red   = 0;   // needs the user
    float loose = 0;   // waits for its own work: rails dashed
    float kick  = 0;   // a call was just made
    Mood  m;
    std::vector<Strike> strikes;

    // The same light for a wide lane as for a narrow one.
    float share() const { return std::min(1.f, 1.1f / std::max(to - from, .1f)); }
    // How red it is at a scale. It comes and goes along the lane.
    float redAt(float q) const
    {
        const float x = deepOf(q) / 3;
        float       r = m.needs >= 0 ? sat((m.redTo - x) / .12f) : 0;
        if (m.redOff >= 0)
            r *= sat((x - m.redOff) / .10f);
        return r;
    }
};

// Into the depth at an even speed, which looks like being torn away: 1 is the mouth.
float tornAway(float u, float bent = 1.6f) { return 1 / (1 + (1 / kFarEnd - 1) * std::pow(sat(u), bent)); }

// 0 to 1 while the last change of state blends in.
float turnOf(const Frame& f, const Session& s) { return ease(sinceSeen(f.scene, s.stateMs, f.now) / 900.f); }

Mood moodOf(const Frame& f, int i, const std::vector<Beat>& all, std::vector<Strike>& strikes)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(i)];
    Mood           m;

    const float since = static_cast<float>(std::min<std::int64_t>(
                            sinceSeen(f.scene, s.stateMs, f.now), 1'000'000'000)) / 1000;
    const Beat* waits = newest(all, EventKind::SessionWaits, i);
    const Beat* wakes = newest(all, EventKind::SessionWakes, i);
    if (s.state == State::NeedsYou) {
        // A turn that waits for another big moment of the session has not begun yet.
        m.needs     = waits ? waits->age : since < 2 ? -1 : 1e6f;
        m.needsRoom = waits ? waits->room : 1;
    } else if (s.before == State::NeedsYou && since < 4) {
        m.needs    = 1e6f;
        m.wake     = wakes ? wakes->age : s.state == State::Working && since < 1 ? 0 : since;
        m.wakeRoom = wakes ? wakes->room : 1;
    }
    if (m.needs >= 0) {
        // It brakes hard: the bars run into each other and spring back a little.
        const float a = m.needs;
        m.redTo       = a > 3 ? 9 : 1.2f * sat((a - .18f) / .72f);
        m.jam         = a > 5 ? .30f : .30f + .45f * hit(a, .28f, 1.6f) - .30f * (1 - sat(a / .28f));
        m.swing       = a < 2 ? 15 * m.needsRoom * ringing(a, 6, 4) : 0;
        m.phase       = a * 30;
        if (a >= .9f && a < 4)
            m.pluck -= (20 * hit(a - .9f, .04f, 5) + 16 * hit(a - 1.52f, .04f, 5)) * m.needsRoom;
        if (m.wake >= 0) {
            // The jam bursts: they shoot past their places and come back.
            m.jam    = m.wake < .1f ? .30f + .10f * m.wake / .1f
                                    : .40f * std::cos((m.wake - .1f) * 7) * std::exp(-(m.wake - .1f) * 3.2f);
            m.redOff = 1.3f * out3((m.wake - .08f) / 1.0f);
        }
    }
    if (s.state == State::Idle || s.state == State::Awaiting)
        if (const Beat* b = newest(all, EventKind::SessionRests, i); b && b->age < 4) {
            m.rest = b->age;
            m.sag  = 26 * hit(b->age, .22f, 1.2f) * std::cos(b->age * 5.5f);
        }

    if (const Beat* b = newest(all, EventKind::SessionAppears, i); b && b->age < 5) {
        const float a = m.born = b->age;
        m.bornRoom    = b->room;
        m.head        = a >= 1.6f ? 1.f : tornAway(1 - (a - .15f) / 1.45f, 1.7f);
        m.tie         = out3((a - 1.62f) / .35f);
        m.card        = sat((a - 1.75f) / .45f);
        m.pluck -= 34 * b->room * ringing(a - 1.6f, 3.2f, 3.4f);
    }
    if (s.life.goneMs) {
        const Beat* b = newest(all, EventKind::SessionEnds, i);
        const float a = m.gone = std::max(0.f, static_cast<float>(f.now - s.life.goneMs) / 1000);
        m.goneRoom    = b ? b->room : 1;
        m.card        = 1 - sat(a / .32f);
        m.tie         = 1 - in3((a - .08f) / .34f);
        // It tears loose, whips once and is gone into the depth.
        m.head  = tornAway((a - .52f) / .88f, 2.3f);
        m.swing = 95 * hit(a - .34f, .16f, 2.0f);
        m.phase = a * 11;
    }
    if (const Beat* b = newest(all, EventKind::SessionCompacts, i); b && b->age < 6) {
        const float a = m.compact = b->age;
        m.compactRoom = b->room;
        m.gather      = a < 1.55f ? in3(a / .75f)
                                  : std::cos((a - 1.55f) * 6.5f) * std::exp(-(a - 1.55f) * 4.2f);
        m.pluck += b->room * (30 * m.gather + (a < 1.55f ? 0 : -14 * ringing(a - 1.55f, 3, 3)));
    }

    for (const Beat& b : all) {
        if (b.session != i)
            continue;
        if (b.kind == EventKind::CallStarts) {
            // That of a subagent has to come from its plate first.
            const float a = b.age - (b.agent >= 0 ? .18f : 0);
            m.kick        = std::max(m.kick, hit(a, .04f, 3) * b.room * b.flash);
            if (a >= 0 && a < 1)
                strikes.push_back({a, .9f * b.room * b.flash, false});
            if (b.front && a < 1)
                m.pluck -= 9 * b.room * b.flash * ringing(a, 7, 6);
        } else if (b.kind == EventKind::ResultArrives && b.age > .42f && b.age < 1.4f) {
            strikes.push_back({b.age - .42f, .8f * b.room * b.flash, true});
        } else if (b.kind == EventKind::AgentFinishes && b.age >= 1.05f && b.age < 2.6f) {
            m.swell     = b.age - 1.05f;
            m.swellRoom = b.room;
        } else if (b.kind == EventKind::AgentBorn && b.age < 1) {
            // The edge gives before the splinter comes off.
            m.pluck -= 26 * b.room * (b.age < .16f ? ease(b.age / .16f) : -ringing(b.age - .16f, 4, 5));
        } else if (b.kind == EventKind::MessageCharges && b.age < 11) {
            // Called and not confirmed: the edge stays drawn, and slackens if nothing
            // comes of it.
            const Beat* out  = newest(all, EventKind::MessageLaunches, i, b.subject);
            const Beat* fail = newest(all, EventKind::MessageFails, i, b.subject);
            if (!out)
                m.pluck += 12 * ease(b.age / .7f) * (fail ? 1 - ease(fail->age / .9f) : sat((11 - b.age) / 2));
        }
    }
    return m;
}

template <class F> float blended(const Frame& f, const Session& s, F level)
{
    const float a = level(s.before), b = level(s.state);
    return a + (b - a) * turnOf(f, s);
}

Lane laneOf(const Frame& f, const Tunnel& u, int i, const Place& p, const std::vector<Beat>& all)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(i)];
    Lane           l;
    l.s     = &s;
    l.place = &p;
    l.m     = moodOf(f, i, all, l.strikes);
    const Mood& m = l.m;
    // One that comes or goes does so along the tunnel, not by fading.
    l.there = m.gone >= 0 ? sat((1.42f - m.gone) / .10f) : m.born >= 0 ? sat((m.born - .12f) / .10f) : 1.f;
    l.awake = blended(f, s, [](State q) { return q == State::Working ? 1.f : 0.f; });
    l.loose = blended(f, s, [](State q) { return q == State::Awaiting ? 1.f : 0.f; });
    l.red   = m.needs >= 0 ? sat((m.needs - .45f) / .35f) * (m.wake < 0 ? 1 : 1 - sat((m.wake - .1f) / .3f)) : 0;
    l.kick  = m.kick;

    // Pressed together the lane is narrower, and it springs open again.
    const float mid  = (p.v[vFrom] + p.v[vTo]) / 2;
    const float half = (p.v[vTo] - p.v[vFrom]) / 2 * (1 - .30f * std::max(m.gather, -.05f));
    l.from  = mid - half;
    l.to    = mid + half;
    l.along = norm(octagon(mid + .04f, u.Rx, u.Ry) - octagon(mid - .04f, u.Rx, u.Ry));

    l.rim[l.rims++] = octagon(l.from, u.Rx, u.Ry);
    for (const float turn : {-kTau, 0.f, kTau})
        for (const float c : cornerAngles())
            if (c + turn > l.from + .004f && c + turn < l.to - .004f && l.rims + 1 < l.rim.size())
                l.rim[l.rims++] = octagon(c + turn, u.Rx, u.Ry);
    l.rim[l.rims++] = octagon(l.to, u.Rx, u.Ry);
    return l;
}

// The scale at which a call of that age stands. Even steps on it are even factors of
// time: 20 seconds are near the mouth, five minutes halfway.
float scaleAt(double ageMs)
{
    static const double whole = std::log1p(180.0);
    return static_cast<float>(
        std::max(.045, 1 - .94 * std::log1p(std::max(0.0, ageMs) / 20'000.0) / whole));
}

// ------------------------------------------------------- anchors for motion

// The middle of a lane at scale s: 1 is the mouth, kFarEnd the end.
V3 laneAt(const Tunnel& u, const Lane& l, float s)
{
    return u.at(octagon((l.from + l.to) / 2, u.Rx, u.Ry), s);
}
// Where messages leave and arrive, a little inside the mouth.
V3 dockOf(const Tunnel& u, const Lane& l) { return laneAt(u, l, 1) * .97f; }

struct Edge {
    V3 a, b;
    V3 middle() const { return mix(a, b, .5f); }
};
struct Axes {
    V3 ux, uy;
};
Axes axesOf(const Place& p) { return {norm({p.v[vUxX], 0, p.v[vUxZ]}), norm({0, p.v[vUyY], p.v[vUyZ]})}; }

// The edge of a plate that faces the tunnel and carries its light. `high` and `wide`
// may reach further than the plate, for the whole block of a session.
Edge litEdge(const Tunnel& u, const Place& p, float wide, float high)
{
    const Axes  x    = axesOf(p);
    const float side = p.v[vSide], off = std::min(std::fabs(side), 1.f);
    const V3    tl   = centreOf(p, u.D) - x.ux * (p.w / 2) - x.uy * (p.h / 2);
    const V3    inner = side < 0 ? tl + x.ux * p.w : tl;
    return {mix(tl, inner, off), mix(tl + x.ux * wide, inner + x.uy * high, off)};
}
Edge litEdge(const Tunnel& u, const Place& p) { return litEdge(u, p, p.w, p.h); }
Edge blockEdge(const Tunnel& u, const Place& label)
{
    return litEdge(u, label, label.v[vEdge], label.v[vEdge]);
}

// The way from what started a panel to that panel. Below each other it runs along
// the lit edges, to a column further out it takes the gap between the columns.
// Panels lie on top of it.
struct Track {
    std::array<V3, 4> p;
    std::size_t       n = 2;

    V3 at(float t) const
    {
        float whole = 0;
        for (std::size_t i = 1; i < n; ++i)
            whole += len(p[i] - p[i - 1]);
        float left = std::clamp(t, 0.f, 1.f) * whole;
        for (std::size_t i = 1; i < n; ++i) {
            const float l = len(p[i] - p[i - 1]);
            if (left <= l && l > 0)
                return mix(p[i - 1], p[i], left / l);
            left -= l;
        }
        return p[n - 1];
    }
};

float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Track linkPath(const Tunnel& u, const Place& from, const Place& to)
{
    constexpr float kTitle = 12;   // the middle of a title line

    const Axes  x    = axesOf(from);
    const float side = from.v[vSide];
    const V3    a = centreOf(from, u.D), b = centreOf(to, u.D), d = b - a;
    if (std::fabs(side - to.v[vSide]) > .01f)
        return {{a, b}, 2};

    // Away from the tunnel, which on the floor is to the right.
    const float out   = side < -.5f ? -1.f : 1.f;
    const float right = dot(d, x.ux) * out, down = dot(d, x.uy);
    const float step  = right - to.w / 2 + from.w / 2;   // between the edges at the tunnel
    if (std::fabs(step) < 6) {
        if (std::fabs(side) > .5f)
            return {{litEdge(u, from).middle(), litEdge(u, to).middle()}, 2};
        const V3 edge = x.ux * (26 - from.w / 2);
        return {{a + edge, a + edge + x.uy * (down - to.h / 2)}, 2};
    }
    const V3    start = a + x.uy * (kTitle - from.h / 2);
    const float lane  = right - to.w / 2 - kGap / 2;
    const float drop  = down - to.h / 2 + from.h / 2;
    return {{start, start + x.ux * (out * lane), start + x.ux * (out * lane) + x.uy * drop,
             start + x.ux * (out * (lane + kGap / 2)) + x.uy * drop},
            4};
}

// The way of a message through the open middle, bent towards the vanishing point.
Curve messagePath(const Tunnel& u, const Lane& a, const Lane& b, Key key)
{
    const V3    p = dockOf(u, a), q = dockOf(u, b), d = q - p;
    const float pull = .28f + .30f * h01(key + 1);
    const V3    side = norm(V3{-d.y, d.x, 0}) * (len(d) * .10f * (hashOf(key) & 1 ? 1.f : -1.f));
    V3          c0 = p * pull + side, c1 = q * pull + side;
    c0.z = c1.z = 260 * u.px;
    return {p, c0, c1, q};
}

// ------------------------------------------------------------ (a) materials

// A point of the lane's wall. One that tears loose whips from side to side, and most
// where it is loose.
V3 onLane(const Tunnel& u, const Lane& l, V3 rim, float s)
{
    const V3 p = u.at(rim, s);
    if (std::fabs(l.m.swing) < .2f)
        return p;
    const float wave = l.m.swing * u.px * sat(s * 1.4f) * std::sin(l.m.phase + deepOf(s) * 3.4f);
    return p + l.along * (wave / s);
}

// A strip of the lane's wall between two scales, with the light at each. In pieces,
// because the tunnel bends.
void strip(Canvas& g, const Tunnel& u, const Lane& l, float s0, float s1, Col c, float i0, float i1)
{
    s0 = std::min(s0, l.m.head);
    s1 = std::min(s1, l.m.head);
    if (std::fabs(s0 - s1) < .0005f)
        return;
    const int   n    = std::max(1, static_cast<int>(std::ceil(std::fabs(std::log(s1 / s0)) / .42f)));
    const float step = std::pow(s1 / s0, 1.f / static_cast<float>(n));
    float       a = s0, ia = i0;
    for (int j = 1; j <= n; ++j) {
        const float b = a * step, ib = i0 + (i1 - i0) * static_cast<float>(j) / static_cast<float>(n);
        const V3    way = onLane(u, l, l.rim[0], b) - onLane(u, l, l.rim[0], a);
        for (std::size_t k = 1; k < l.rims; ++k)
            g.quad(onLane(u, l, l.rim[k - 1], a), l.rim[k] - l.rim[k - 1], way, c, ia, ia, ib, ib, 0);
        a  = b;
        ia = ib;
    }
}

// A bar across the lane, as wide on screen as `width` pixels wherever it stands.
void bar(Canvas& g, const Tunnel& u, const Lane& l, float s, float width, Col c)
{
    const float w = width * u.px / s;
    for (std::size_t k = 1; k < l.rims; ++k)
        g.line(onLane(u, l, l.rim[k - 1], s), onLane(u, l, l.rim[k], s), w, w, c);
}

// Something bright that runs along a lane at scale `s`, its light behind it. `back`
// says that it comes towards the mouth.
void packet(Canvas& g, const Tunnel& u, const Lane& l, float s, float width, Col c, float k, bool back = false)
{
    const float tail = back ? std::max(kFarEnd, s * .62f) : std::min(l.m.head, s * 1.5f);
    bar(g, u, l, s, width, c * k);
    strip(g, u, l, s, tail, c, .11f * k * l.share(), 0);
    for (const V3 e : {l.rim[0], l.rim[l.rims - 1]})
        g.line(onLane(u, l, e, s), onLane(u, l, e, tail), 9 * u.px, 5 * u.px, c * (1.3f * k), 1, 0);
}

void hoops(Canvas& g, const Tunnel& u, const std::vector<Front>& fronts, double t)
{
    // Even steps of depth, from the far end to behind the viewer's shoulder. They drift
    // away with everything else. They are quiet, the fronts on them are not.
    const float   quiet = g.level;
    const AtLevel level(g, 1);
    const auto  on     = static_cast<float>(std::fmod(t * .9, 1.0));
    const auto& angles = cornerAngles();
    for (int k = 34; k >= -3; --k) {
        const float z = (static_cast<float>(k) + on) * .22f, s = 1 / (1 + z), deep = deepOf(s);
        const float ends  = (k == 34 ? 1 - on : 1.f) * (k == -3 ? on : 1.f);
        const float light = .10f * std::min(1.f, s * 1.8f) * ends * quiet;
        const auto  lit   = [&](float a) {
            return light + (fronts.empty() || s > 1 ? 0 : .9f * ends * lightOf(fronts, a, deep));
        };
        V3    p  = u.at(octagon(angles.back(), u.Rx, u.Ry), s);
        float ip = lit(angles.back());
        for (const float a : angles) {
            const V3    q  = u.at(octagon(a, u.Rx, u.Ry), s);
            const float iq = lit(a);
            g.line(p, q, 1.6f * u.px, 1.6f * u.px, mix(kUv, kLilac, sat((ip + iq) * .8f)), ip, iq);
            p  = q;
            ip = iq;
        }
    }
}

Col railColor(const Lane& l, float s)
{
    return mix(mix(kUv, kLilac, std::max(l.awake, l.loose)), kRed, l.redAt(s));
}

float railLight(const Lane& l, float s)
{
    return .30f + .20f * l.awake + .06f * l.loose + 1.2f * l.redAt(s);
}

// Along an edge of a lane. Dashed while the session waits for its own work. Under a
// working one it hums, and light runs down it in uneven pushes.
void rail(const Frame& f, const Tunnel& u, const Lane& l, bool first, const std::vector<Front>& fronts)
{
    constexpr int kSteps = 22, kDashes = 15;

    Canvas&     g     = f.g;
    const Mood& m     = l.m;
    const V3    rim   = l.rim[first ? 0 : l.rims - 1];
    const V3    out   = norm(l.rim[first ? 0 : l.rims - 1] - l.rim[first ? 1 : l.rims - 2]);
    const float angle = first ? l.from : l.to;
    const float seed  = h01(l.s->key + (first ? 1 : 2)) * kTau;
    const auto  t     = static_cast<float>(std::fmod(f.t, 4096.0));
    const float hum   = l.awake * (1.6f + 1.8f * breathe(f.t, 2.3f, seed) + 5 * m.kick);
    const float swell = m.swell < 0 ? 0 : 30 * m.swellRoom * std::exp(-m.swell * .8f);
    const float bulge = m.swell * 2.4f;

    const auto place = [&](float s) {
        const float x = deepOf(s);
        float       d = 0;
        if (hum > 0)
            d += hum * std::sin(x * 9 - t * 17 + seed) * sat(x * 2.2f) * sat(s * 2);
        if (m.sag != 0)
            d -= m.sag * 4 * s * (1 - s);
        if (swell > 0)
            d += swell * std::exp(-sq((x - bulge) / .22f)) * sat(s * 2);
        return onLane(u, l, rim, s) + out * (d * u.px / s);
    };
    const auto light = [&](float s) {
        const float x = deepOf(s);
        float       i = railLight(l, s) * (.55f + .45f * s);
        i += l.awake * .42f * std::pow(.5f + .5f * std::sin(x * 2.6f - t * 3.1f + seed), 7.f);
        i *= 1 - .6f * m.drain;
        if (swell > 0)
            i += 1.5f * m.swellRoom * std::exp(-sq((x - bulge) / .20f) - m.swell * .8f);
        if (!fronts.empty())
            i += 1.3f * lightOf(fronts, angle, x);
        return i;
    };

    if (l.loose < 1) {
        const float whole = std::log(kFarEnd / m.head);
        float       s     = m.head;
        V3          p     = place(s);
        float       ip    = light(s);
        for (int k = 1; k <= kSteps && m.head > kFarEnd; ++k) {
            const float q  = m.head * std::exp(whole * static_cast<float>(k) / kSteps);
            const V3    b  = place(q);
            const float iq = light(q);
            const float w0 = (2.4f + 3.1f * l.redAt(s) + .6f * deepOf(s) * .8f) * u.px;
            const float w1 = (2.4f + 3.1f * l.redAt(q) + .6f * deepOf(q) * .8f) * u.px;
            g.line(p, b, w0, w1, railColor(l, s) * (l.there * (1 - l.loose)), ip, iq);
            s = q, p = b, ip = iq;
        }
    }
    if (l.loose <= 0)
        return;
    // They creep, nothing here pulls on them.
    const auto creep = static_cast<float>(std::fmod(f.t * .22, 1.0));
    for (int k = 0; k < kDashes; ++k) {
        const float x0 = (static_cast<float>(k) + creep) / kDashes, x1 = x0 + .55f / kDashes;
        const float s0 = std::pow(kFarEnd, x0), s1 = std::pow(kFarEnd, std::min(x1, 1.f));
        const float end = k == 0 ? creep : k == kDashes - 1 ? 1 - creep : 1.f;
        g.line(place(s0), place(s1), 2.4f * u.px, 2.4f * u.px,
               railColor(l, s0) * (l.there * l.loose * end * light(s0) * 1.5f));
    }
}

// The lit edge at the mouth. It gives like a string: calls, messages and all that comes
// and goes pluck it, and fronts run around the whole of it.
void edge(const Tunnel& u, Canvas& g, const Lane& l, const std::vector<Front>& fronts)
{
    constexpr int kPieces = 7;

    const Mood& m = l.m;
    if (m.head < .999f || l.rims < 2)
        return;
    const float red  = l.redAt(1);
    const float base = (railLight(l, 1) * .9f * (1 - .4f * l.loose) * (1 - .75f * m.drain) + 1.4f * l.kick) * l.there;
    const Col   own  = railColor(l, 1);

    V3    p;
    float ip = 0;
    Col   cp;
    for (std::size_t k = 1; k < l.rims; ++k)
        for (int j = k == 1 ? 0 : 1; j <= kPieces; ++j) {
            const V3    e     = mix(l.rim[k - 1], l.rim[k], static_cast<float>(j) / kPieces);
            float       angle = std::atan2(e.y / u.Ry, e.x / u.Rx);
            const float mid   = (l.from + l.to) / 2;
            angle             = mid + std::remainder(angle - mid, kTau);
            const float q     = sat((angle - l.from) / std::max(l.to - l.from, .001f));

            float push = m.pluck * std::sin(kPi * q), i = base, heat = 0;
            for (const Front& w : fronts) {
                if (w.deep > .1f)
                    continue;
                push += w.push * std::exp(-sq((between(angle, w.angle) - w.run / 1.1f) / .16f));
            }
            for (const Strike& s : l.strikes) {
                const float d = std::fabs(q - .5f) * 2 - s.age / .26f;
                const float k_ = s.power * std::exp(-sq(d / .22f)) * std::exp(-s.age * 3);
                i += (s.result ? 1.1f : 1.5f) * k_;
                heat += k_;
            }
            const float w = lightOf(fronts, angle, 0);
            i += 1.6f * w + 1.2f * m.struck * std::exp(-sq((q - .5f) * 3));
            const V3  at = u.at(e * (1 - push * u.px / std::max(len(e), 1.f)), 1);
            const Col c  = mix(own, kWhite, sat(heat + w + m.struck));
            if (j > 0 || k > 1) {
                const float wide = (3 + 2 * red + 1.6f * sat(heat + w)) * u.px;
                g.line(p, at, wide, wide, mix(cp, c, .5f), ip, i);
            }
            p = at, ip = i, cp = c;
        }
}

// Where a line from outside meets the rim of a lane without crossing the mouth, seen
// from one end of the lane.
V3 tieFrom(const Tunnel& u, const Lane& l, bool first, V3 to)
{
    const float k = u.D / (u.D + to.z);
    to            = {to.x * k, to.y * k, 0};
    const auto rim = [&](std::size_t i) { return l.rim[first ? i : l.rims - 1 - i]; };
    for (std::size_t i = 0; i + 1 < l.rims; ++i) {
        const V3    a = rim(i), d = rim(i + 1) - a;
        const float turn = d.x * (to.y - a.y) - d.y * (to.x - a.x);
        // The rim is convex, so the outer side of an edge sees all of that edge.
        if (first ? turn <= 0 : turn >= 0)
            return a;
    }
    return rim(0);
}

// From the mouth to the plates of the session, or on past the viewer when there are
// so few that the lane is all around.
void rails(const Frame& f, const Tunnel& u, const Lane& l, const std::vector<Front>& fronts)
{
    rail(f, u, l, true, fronts);
    rail(f, u, l, false, fronts);

    Canvas&     g   = f.g;
    const V3    r0  = l.rim[0], r1 = l.rim[l.rims - 1];
    const float red = l.redAt(1), w = (2.4f + 3.1f * red) * u.px;
    const float i   = railLight(l, 1) * (1 - .6f * l.m.drain) + .8f * l.m.struck + .5f * l.kick;
    const Col   c   = railColor(l, 1) * l.there;
    const float dash = l.loose > .5f ? 18.f : 0.f;
    if (l.m.tie <= 0)
        return;
    if (u.ring > 0)
        for (const V3 e : {r0, r1})
            g.line(mix(e, u.at(e, kInViewer), l.m.tie), e, w, w, c * u.ring, 0, i, dash);
    if (u.ring >= 1)
        return;

    // The lane runs clockwise, and so do the plates around it.
    const Edge  b    = blockEdge(u, *l.place);
    const bool  down = l.place->v[vSide] > .5f;
    const float k    = 1 - u.ring;
    const float side = l.place->v[vSide];

    // The blocks that stand between this one and the tunnel, on the same wall: from
    // where to where they reach down.
    const V3 inward = axesOf(*l.place).ux * -side;
    std::vector<std::pair<float, float>> before;
    V3                                   front = b.a;
    for (const Place& q : f.layout.sessions) {
        if (std::fabs(side) < .5f || std::fabs(q.v[vSide] - side) > .01f)
            continue;
        const Edge e = blockEdge(u, q);
        if (dot(e.a - b.a, inward) > 100) {
            before.push_back({e.a.y, e.b.y});
            front = e.a;
        }
    }
    std::sort(before.begin(), before.end());

    const auto tie = [&](bool first, V3 end) {
        std::array<V3, 6> p;
        std::size_t       n = 1;
        if (!before.empty()) {
            // Through the nearest gap between those, and along the edge from there.
            float y = before.front().first - kGap / 2;
            for (std::size_t j = 0; j < before.size(); ++j) {
                const float mid = j + 1 < before.size() ? (before[j].second + before[j + 1].first) / 2
                                                        : before[j].second + kGap / 2;
                if (std::fabs(mid - end.y) < std::fabs(y - end.y))
                    y = mid;
            }
            // Both may take the same one.
            y += (end.y == b.a.y ? -3.f : 3.f);
            const V3 gutter = end + inward * (kGap / 2);
            p[n++] = {front.x, y, front.z};
            p[n++] = {gutter.x, y, gutter.z};
            p[n++] = gutter;
        }
        p[n++] = end;
        // To the lower part of a side wall it goes through the gap beside the floor, or
        // it would vanish behind the plates there.
        if (std::fabs(side) > .5f && f.layout.extra.size() == 3 * kWallFloats) {
            const Wall  floor = load(f.layout.extra, 1);
            const float k0 = u.D / (u.D + floor.o.z), top = floor.o.y * k0;
            if (floor.la > 1 && p[1].y * u.D / (u.D + p[1].z) > top) {
                const float inner = (side < 0 ? floor.o.x : floor.o.x + floor.la) * k0;
                for (std::size_t j = n++; j > 1; --j)
                    p[j] = p[j - 1];
                p[1] = {inner + side * Search::gap(u.px) * .45f, top, 0};
            }
        }
        p[0] = tieFrom(u, l, first, p[1]);

        float whole = 0;
        for (std::size_t j = 1; j < n; ++j)
            whole += len(p[j] - p[j - 1]);
        float left = l.m.tie * whole, ip = i;
        for (std::size_t j = 1; j < n && left > 0; ++j) {
            const float d = len(p[j] - p[j - 1]), iq = ip - i * .3f * d / std::max(whole, 1.f);
            if (d < .01f)
                continue;
            g.line(p[j - 1], mix(p[j - 1], p[j], sat(left / d)), w, w, c * k, ip, iq, dash);
            left -= d;
            ip = iq;
        }
    };
    tie(true, down ? b.a : b.b);
    tie(false, down ? b.b : b.a);
}

void laneFloor(Canvas& g, const Tunnel& u, const Lane& l, float heat)
{
    const float r0 = l.redAt(.7f), r1 = l.redAt(.15f);
    const float mouth = .006f + .022f * heat + .004f * r0, middle = .012f + .030f * heat + .010f * r0;
    strip(g, u, l, 1, .32f, mix(kUv, kRed, r0) * l.there, mouth, middle);
    strip(g, u, l, .32f, .07f, mix(kUv, kRed, r1) * l.there, middle, .06f - .01f * r1);
}

// How full the context is, along the edge where the lane begins.
void contextBar(Canvas& g, const Tunnel& u, const Lane& l)
{
    if (l.s->context < 0)
        return;
    constexpr float kNear = .97f, kFull = .42f;

    const float a    = l.from + std::min(.05f, (l.to - l.from) * .14f);
    const V3    e    = octagon(a, u.Rx, u.Ry), q = octagon(a + .02f, u.Rx, u.Ry);
    const float used = std::clamp(l.s->context, 0.f, 1.f);
    const float at   = kNear + (kFull - kNear) * used;
    const Col   c    = mix(kWhite, kRose, ease((used - .76f) / .08f));
    const float w    = 11 * u.px, dim = .62f + .38f * std::max(l.awake, l.red);
    // It is part of the open lane, and there once that has arrived.
    const float there = l.there * l.m.card;
    if (there <= 0)
        return;
    const auto line = [&](float s0, float s1, Col k) {
        constexpr int kSteps = 5;
        for (int i = 0; i < kSteps; ++i)
            g.line(onLane(u, l, e, s0 + (s1 - s0) * static_cast<float>(i) / kSteps),
                   onLane(u, l, e, s0 + (s1 - s0) * static_cast<float>(i + 1) / kSteps), w, w, k);
    };
    line(kNear, kFull, kLilac * (.10f * there));
    line(kNear, at, c * (1.05f * dim * there));
    g.line(u.at(e, kFull), u.at(q, kFull), 5 * u.px, 5 * u.px, kLilac * (.6f * dim * there));
}

// Returns how much was going on in the last five minutes, 0 to 1.
float heatOf(const Frame& f, const Session& s)
{
    float recent = 0;
    for (std::size_t i = s.calls.size(); i-- > 0;) {
        const std::int64_t age = f.now - s.calls[i];
        if (age >= 300'000)
            break;
        if (age >= 0)
            recent += std::min(1.f, (300'000 - age) / 20'000.f);
    }
    return std::min(1.f, recent / 30);
}

void calls(Frame& f, const Tunnel& u, const Lane& l)
{
    // Two that fall on the same pixels are drawn once. The second one fades while they
    // draw nearer to each other.
    const float apart = 2.6f * u.px / u.Ry;
    // A lane all around has a lot more wall to light than one of nine.
    const float wide  = 1 - .35f * std::clamp((l.to - l.from) / kTau * 1.6f - .3f, 0.f, 1.f);
    const float level = wide * (.72f + .28f * std::max(l.awake, l.red)) * (1 - .30f * l.loose) *
                        (1 - .55f * l.m.drain) * l.there;

    // Where a bar really is: its age, unless the lane is jammed, pressed together or
    // torn away.
    constexpr float kPressed = .58f;
    const Mood&     m        = l.m;
    const auto      moved    = [&](float s) {
        s = 1 - (1 - s) * (1 - .62f * m.jam);
        s = s + (kPressed + (s - kPressed) * .17f - s) * m.gather;
        return std::clamp(s, .045f, 1.f);
    };

    float last = 9;
    for (std::size_t i = l.s->calls.size(); i-- > 0;) {
        const std::int64_t at  = l.s->calls[i];
        const std::int64_t age = f.now - at;
        if (age < 0)
            continue;
        if (age >= 3'600'000)
            break;
        const float s = moved(scaleAt(static_cast<double>(age))) * (m.gone >= 0 ? m.head : 1);
        if (s < .045f)
            break;
        if (s > m.head)
            continue;
        const float clear = ease((last - s) / apart * 2 - 1);
        if (clear <= 0)
            continue;
        const float gap = last - s;
        last            = s;

        const float ms   = static_cast<float>(age);
        const float hot  = std::exp(-ms / 22'000);
        const std::int64_t seen = sinceSeen(f.scene, at, f.now);
        const float born = seen < 6000 ? ease(seen / 60.f) * std::exp(-seen / 600.f) : 0;
        const float fade = (.30f + .70f * s) * level * clear * std::min(1.f, (3'600'000 - ms) / 90'000);

        Col c = mix(mix(kUv, kLilac, std::min(1.f, s * 1.2f)), kWhite, hot);
        c     = mix(c, kRose, .55f * std::exp(-std::fabs(ms - 2200) / 1800));
        bar(f.g, u, l, s, 1 + 2.2f * s + 5 * born, c * (fade * (.62f + .75f * hot + 2.2f * born)));
        // Its light on the wall in front of it. Further back it is narrower than a pixel.
        // Where many stand close together they share it, or the wall would turn white.
        const float reach_ = s * (.04f + .07f * hot);
        if (s > .16f)
            strip(f.g, u, l, s, std::min(1.f, s + reach_), mix(kUv, c, .35f),
                  fade * std::min(1.f, gap / reach_) * (.07f + .16f * hot + .3f * born) * std::min(1.f, (s - .16f) * 12), 0);
    }
}

void flare(Canvas& g, const Tunnel& u, double t)
{
    constexpr float s = kFarEnd;
    const V3        c = u.at({}, s);
    const float     k = u.px / s * (.93f + .14f * breathe(t, 7.3f));
    g.glow(c, 210 * k, kUv * .8f, 3);
    g.glow(c, 60 * k, kWhite * 1.6f, 3);
    g.glow(c, 1150 * k, kLilac * .8f, 4, .010f);
    g.glow(c, 640 * k, kWhite * .9f, 4, .005f);
}

// The widths of the letters of one text. A frame has no Metrics, but the canvas tells
// them along a path on which nothing is drawn.
class LettersOf : public Metrics {
public:
    LettersOf(Canvas& g, Font f, const Text& t)
    {
        std::vector<float> wide;
        g.pathText(f, 1, {}, t, [&](float, float adv, Canvas::Pen&) {
            wide.push_back(adv);
            return false;
        });
        std::size_t i = 0;
        Canvas::forEach(t.str(), [&](char32_t c) { known_.push_back({c, wide[i++]}); });
    }
    float advance(Font, char32_t c) const override
    {
        for (const auto& [letter, w] : known_)
            if (letter == c)
                return w;
        return .5f;
    }

private:
    std::vector<std::pair<char32_t, float>> known_;
};

std::vector<Text> nameLines(Canvas& g, const Text& name, int lines, float most)
{
    const bool record = std::exchange(g.record, false);
    const LettersOf letters(g, Font::Head, name);
    g.record = record;
    return wrap(letters, Font::Head, kNameSize, name, most, lines);
}

void label(Frame& f, const Tunnel& u, const Lane& l)
{
    Canvas&        g = f.g;
    const Session& s = *l.s;
    const Place&   p = *l.place;
    const Axes     x = axesOf(p);
    const V3       c = centreOf(p, u.D), tl = c - x.ux * (p.w / 2) - x.uy * (p.h / 2);
    const V3       m = c - x.uy * 2.f;
    const float    hh = p.h / 2 - 3;

    const float card = l.m.card, hit_ = std::min(1.f, l.m.struck + .5f * l.kick);
    if (card <= 0)
        return;
    g.busy = s.state == State::Working && !s.life.goneMs;
    if (!s.life.goneMs)
        g.claim(m, x.ux, x.uy, p.w / 2, hh);
    g.rect(m, x.ux, x.uy, p.w / 2 * out3(card * 1.6f), hh, 4, 0, mix(kUv, kRed, l.red) * (.5f * card),
           .05f + .05f * l.red + .10f * hit_, .93f * card);

    const int  lines = std::max(1, static_cast<int>(std::lround((p.h - kStateLine) / kNameLine)));
    const auto name  = nameLines(g, s.name, lines, p.w - 18);
    const float ink_ = sat((card - .35f) / .65f);
    const Col  ink   = mix(kWhite * (.60f + .55f * l.awake + .12f * l.loose + .25f * hit_), kRed * 1.5f, l.red) * ink_;
    g.still = true;
    for (std::size_t k = 0; k < name.size(); ++k)
        g.text(Font::Head, kNameSize, tl + x.ux * 9.f + x.uy * (23 + kNameLine * k), x.ux, x.uy, ink,
               name[k], p.w - 18);

    const Text state = s.state == State::NeedsYou && !s.attention.empty() ? s.attention
                                                                          : stateLine(s, f.now);
    g.text(Font::Mono, 14.5f, tl + x.ux * 9.f + x.uy * (p.h - 10), x.ux, x.uy,
           mix(kLilac * .95f, mix(kRed, kWhite, .45f), l.red) * ink_, state, p.w - 18);
    g.still = false;
    g.busy  = false;
}

bool runs(const Frame& f, const Drawable& d)
{
    const auto i = static_cast<std::size_t>(d.index);
    return d.kind == PanelKind::Agent  ? f.scene.agents[i].running
           : d.kind == PanelKind::Work ? true
                                       : false;
}

Col lightOf(PanelKind k) { return k == PanelKind::Work ? kRose : kLilac; }

PanelInk inkFor(const Frame& f, const Drawable& d, const Lane& l)
{
    PanelInk i;
    i.frame   = d.kind == PanelKind::Work    ? kRose * .85f
                : d.kind == PanelKind::Agent ? mix(kLilac, kWhite, .45f) * .80f
                                             : mix(kUv, kLilac, .45f);
    i.command = kWhite * 1.05f;
    i.prose   = {.62f, .54f, .86f};
    i.quiet   = {.34f, .25f, .62f};
    i.radius  = 3;
    i.border  = 1.5f;
    i.fill    = .018f;
    i.header  = .09f;
    i.occ     = .975f;
    // What still runs stays bright, also when its session waits for it.
    i.bright = runs(f, d) ? std::max(.85f, l.awake) : .60f + .40f * l.awake;
    if (d.kind == PanelKind::Agent && !runs(f, d))
        i.bright = .5f;
    i.bright += .20f * l.kick + (d.kind == PanelKind::Terminal ? .25f * l.m.struck : 0);
    return i;
}

void plate(Frame& f, const Tunnel& u, const Lane& l, const Drawable& d)
{
    const Place& p = *d.place;
    const Axes   x = axesOf(p);
    panel(f, d, centreOf(p, u.D), x.ux, x.uy, inkFor(f, d, l));

    // It opens downwards, and its light with it. On the terminal it is the session's
    // own light and turns red with it.
    const float open = ease(d.presence);
    const float high = f.look.size.head + (p.h - f.look.size.head) * open;
    const Edge  e    = litEdge(u, p, p.w, high);
    const bool  own  = d.kind == PanelKind::Terminal;
    const Col   c    = own ? mix(kLilac, kRed, l.red) : lightOf(d.kind);
    float       i    = runs(f, d) ? .9f : .40f + .50f * l.awake;
    i += (own ? .9f * l.red + 2.2f * l.kick + 2.5f * l.m.struck : 0);
    const AtLevel level(f.g, own ? f.level(d.session) : d.level);
    f.g.line(e.a, e.b, 4, 4, c * (i * d.presence));
}

// --------------------------------------------------- (b) atmosphere, camera

void camera(Frame& f, const Place& tunnel)
{
    const float scale = f.layout.scale, view = f.layout.W / kWide;
    const auto  wave  = [&](double seconds, double phase = 0) {
        return static_cast<float>(std::sin(f.t * kTau / seconds + phase));
    };
    Style& st = f.style;
    st                = {};
    st.dist           = kDist * f.layout.W / kWide;
    st.ox             = tunnel.x * scale;
    st.oy             = tunnel.y * scale;
    st.fogLen         = 1e8f;   // what is far away has its own light here
    st.blur           = 0;
    st.bloom          = .22f;
    st.aberration     = .0012f;
    st.vignette       = .45f;
    // Once around a circle in 19 s, all that kSway allows. That is an even speed.
    st.camX = kSway.x * view * wave(19);
    st.camY = kSway.y * view * wave(19, kPi / 2);

    st.fullBackground = true;
    st.user[0]        = tunnel.hw * scale;
    st.user[1]        = tunnel.hh * scale;
    st.user[2]        = LayoutTask::kStreamH * f.layout.ui / f.layout.H;
}

// ------------------------------------------------------ (c) motion of events

// Grains thrown off all of a line at once.
void grains(Canvas& g, const Tunnel& u, V3 a, V3 b, V3 velocity, float count, float life, float age,
            Col c, Key seed)
{
    if (count < 1 || age < 0 || age >= life)
        return;
    // From a few balls on the line: out of a single box they would all fly the same way
    // and stay a line.
    const float L = len(b - a);
    const int   n = std::clamp(static_cast<int>(L / (190 * u.px)), 1, 5);
    Emitter     e;
    e.ball     = std::min(L / static_cast<float>(n) * .4f, 60 * u.px);
    e.spreadX  = (b - a) * (.5f / static_cast<float>(n));
    e.velocity = velocity * u.px;
    e.outward  = (190 + .20f * len(velocity)) * u.px;
    e.wander   = 60 * u.px;
    e.drag     = 1.1f;
    e.count    = std::max(1, static_cast<int>(count) / n);
    e.life     = life;
    e.vary     = .6f;
    e.age      = age;
    e.stagger  = .10f;
    e.size     = 2.6f * u.px;
    e.sizeEnd  = 1.4f * u.px;
    e.stretch  = .035f;
    e.color    = c;
    e.colorEnd = mix(c, kUv, .7f) * .4f;
    for (int k = 0; k < n; ++k) {
        e.at   = mix(a, b, (static_cast<float>(k) + .5f) / static_cast<float>(n));
        e.seed = seed + static_cast<Key>(k) * 1009;
        g.emit(e);
    }
}

// The same off a whole bar.
void grainsOff(Canvas& g, const Tunnel& u, const Lane& l, float s, float inward, float away, float count,
               float life, float age, Col c, Key seed)
{
    float whole = 0;
    for (std::size_t k = 1; k < l.rims; ++k)
        whole += len(l.rim[k] - l.rim[k - 1]);
    for (std::size_t k = 1; k < l.rims; ++k) {
        const V3 a = l.rim[k - 1], b = l.rim[k], in = norm((a + b) * -.5f);
        grains(g, u, u.at(a, s), u.at(b, s), in * inward + kZ * away, count * len(b - a) / std::max(whole, 1.f),
               life, age, c, seed + k);
    }
}

// Everything a call does: it slams into the mouth from the viewer's side and is ripped
// away. Its result comes back up the middle of the lane and strikes there.
void callsNow(Frame& f, const Tunnel& u, const Lane& l, int session, const std::vector<Beat>& all)
{
    Canvas& g = f.g;
    if (l.m.head < 1)
        return;
    for (const Beat& b : all) {
        if (b.session != session)
            continue;
        const AtLevel level(g, callLevel(f, session, b.age));
        if (b.kind == EventKind::ResultArrives && b.age < .42f) {
            const V3    mid  = octagon((l.from + l.to) / 2, u.Rx, u.Ry);
            const float t    = b.age / .42f, s0 = tornAway(1 - t, 1.7f);
            const float loud = b.room * (.4f + .6f * b.flash);
            V3          p    = u.at(mid, s0);
            for (int k = 1; k <= 5; ++k) {
                const V3 q = u.at(mid, std::max(kFarEnd, s0 * std::pow(.86f, static_cast<float>(k))));
                const float a = 1 - static_cast<float>(k - 1) / 5;
                g.line(p, q, 4 * a * u.px, 3 * a * u.px, kLilac * (1.5f * loud), a, a - .2f);
                p = q;
            }
            g.glow(u.at(mid, s0), 22 * u.px, kWhite * (1.1f * loud), 2);
            continue;
        }
        if (b.kind != EventKind::CallStarts)
            continue;
        const float a = b.age - (b.agent >= 0 ? .18f : 0), loud = b.room * (b.agent >= 0 ? .7f : 1);
        if (a < 0 || a > .85f)
            continue;
        const Col hot = mix(kWhite, kRose, .25f);
        if (a < .07f)
            bar(g, u, l, 1.16f - .16f * a / .07f, 5, hot * (.9f * loud * b.flash));
        else
            packet(g, u, l, tornAway((a - .05f) / .8f, 1.5f), 4, mix(hot, kLilac, a), loud * (.35f + .55f * b.flash) * sat((.85f - a) * 4));
        if (b.front)
            grainsOff(g, u, l, 1, 60, 1500, 44 * loud, .7f, a, hot * 1.1f, b.subject);
    }
}

// Waits for the user: two heavy beats into the depth, then one slow pulse after the
// other from the far end to the mouth.
void redPulse(Frame& f, const Tunnel& u, const Lane& l, Key key)
{
    const Mood& m = l.m;
    if (m.needs < 0)
        return;
    Canvas& g = f.g;
    if (m.needs < 4 && m.wake < 0) {
        // Sparks fly from both rails while it brakes.
        const float a = m.needs;
        for (const bool first : {true, false}) {
            const V3 e = l.rim[first ? 0 : l.rims - 1], out = norm(e * -1.f);
            for (const float s : {.80f, .55f, .36f})
                grains(g, u, u.at(e, s * 1.2f), u.at(e, s * .82f), out * (260 / s) + kZ * -700.f,
                       70 * m.needsRoom, 1.1f, a - .06f, mix(kRed, kRose, .5f) * 1.5f,
                       key + (first ? 3 : 4) + static_cast<Key>(s * 100));
        }
        for (const float at : {.9f, 1.52f})
            if (const float b = a - at; b >= 0 && b < 1.1f)
                packet(g, u, l, tornAway(b / 1.1f, 1.5f), 8, kRed, 1.5f * m.needsRoom * sat((1.1f - b) * 3));
        if (a < 3)
            return;
    }
    if (l.red <= 0)
        return;
    const double start = m.needs > 1e5f ? h01(key) : -(f.t - m.needs + 3) / 2.6;
    const auto   t     = static_cast<float>(std::fmod(std::fmod(f.t / 2.6 + start, 1.0) + 1, 1.0));
    const float  on    = ease(t * 6) * ease((1 - t) * 4) * l.red * l.there;
    packet(g, u, l, std::pow(.065f, 1 - t), 5, kRed, 1.2f * on, true);
}

// The rest of what happens to a whole lane.
void lifeOf(Frame& f, const Tunnel& u, const Lane& l, Key key)
{
    Canvas&     g = f.g;
    const Mood& m = l.m;
    const V3    mid = octagon((l.from + l.to) / 2, u.Rx, u.Ry);

    if (m.born >= 0 && m.born < 4) {
        const float a = m.born, room = m.bornRoom;
        if (a < 1.6f) {
            // A point far away rushes nearer and tears the lane open behind it.
            const float s = m.head, near_ = sat((a - .1f) / .2f);
            g.glow(u.at(mid, s), (18 / s + 26) * u.px, kWhite * (1.3f * near_ * room), 2.4f);
            packet(g, u, l, s, 3 + 5 * s, mix(kWhite, kLilac, .3f), 1.25f * room * near_, true);
            for (int k = 0; k < 3; ++k)
                if (const float from = .75f + .25f * static_cast<float>(k); a >= from)
                    grainsOff(g, u, l, tornAway(1 - (from - .15f) / 1.45f, 1.7f), 160, 900, 90 * room, 1.0f,
                              a - from, kLilac * 1.4f, key + 31 + static_cast<Key>(k) * 9);
        } else {
            // It stops dead: what it carried flies on past the mouth and is blown back.
            grainsOff(g, u, l, 1, 220, -900, 420 * room, 1.7f, a - 1.6f, kWhite * 1.5f, key + 71);
            grainsOff(g, u, l, .98f, 520, 1700, 380 * room, 1.3f, a - 1.6f, kLilac * 1.5f, key + 83);
            if (a < 2.5f)
                packet(g, u, l, tornAway((a - 1.6f) / .9f, 1.5f), 6, kLilac, 1.2f * room * sat((2.5f - a) * 3));
        }
    }

    if (m.gone >= 0) {
        const float a = m.gone, room = m.goneRoom;
        // The edge snaps, the loose end burns on its way down.
        for (int k = 0; k < 2; ++k)
            grainsOff(g, u, l, 1, k ? 420.f : -160.f, k ? 700.f : -300.f, 260 * room, 1.6f, a - .34f, kWhite * 1.3f,
                      key + 91 + static_cast<Key>(k) * 11);
        if (a < 1.4f) {
            const float s = m.head;
            packet(g, u, l, s, 3 + 3 * s, mix(kLilac, kWhite, .6f), (.5f + .9f * sat((a - .3f) / .1f)) * room * l.there, true);
            if (a > .5f)
                g.glow(u.at(mid, s), (22 + 10 / s) * u.px, kWhite * (1.0f * room), 2.2f);
        } else if (a < 1.5f) {
            g.glow(u.at(mid, kFarEnd), 420 * u.px, kWhite * (1.4f * room * hit(a - 1.4f, .02f, 26)), 2.2f);
        }
        // Embers where it was, for as long as it can be seen.
        for (int k = 0; k < 4; ++k) {
            const float s = .85f * std::pow(.62f, static_cast<float>(k));
            grainsOff(g, u, l, s, 30, 260, 60 * room, 3.0f, a - .62f - .16f * static_cast<float>(k), kLilac * .8f,
                      key + 121 + static_cast<Key>(k) * 13);
        }
    }

    if (m.wake >= .08f && m.wake < 2) {
        // The jam bursts: the red is blown down the lane in pieces.
        const float a = m.wake - .08f, room = m.wakeRoom;
        for (const float s : {.95f, .62f, .40f})
            grainsOff(g, u, l, s, 180, 2600, 210 * room, 1.2f, a, mix(kRed, kRose, .25f) * 1.7f,
                      key + 151 + static_cast<Key>(s * 100));
        for (int k = 0; k < 3; ++k)
            if (const float b = a - .09f * static_cast<float>(k); b >= 0 && b < .8f)
                packet(g, u, l, tornAway(b / .8f, 1.3f), 6 - static_cast<float>(k), mix(kWhite, kLilac, .3f * static_cast<float>(k)),
                       (1.2f - .3f * static_cast<float>(k)) * room * sat((.8f - b) * 4));
    }

    if (m.compact >= 0 && m.compact < 3) {
        // Pressed into one bundle that trembles, and is shot into the depth.
        const float a = m.compact, room = m.compactRoom;
        if (a < 1.55f) {
            const float held = in3(a / .75f), shake = held * std::sin(a * 70) * .004f;
            for (int k = 0; k < 4; ++k)
                bar(g, u, l, .58f + shake + (static_cast<float>(k) - 1.5f) * (.09f - .062f * held), 2.4f,
                    mix(kLilac, kWhite, held) * (.85f * held * room));
        } else {
            const float b = a - 1.55f;
            for (int k = 0; k < 4; ++k)
                if (const float c = b - .045f * static_cast<float>(k); c >= 0 && c < .7f)
                    packet(g, u, l, .58f * tornAway(c / .7f, 1.3f) + .02f, 5 - static_cast<float>(k), mix(kWhite, kLilac, .3f * static_cast<float>(k)),
                           (1.2f - .25f * static_cast<float>(k)) * room * sat((.7f - c) * 4));
            grainsOff(g, u, l, .58f, 90, 2400, 260 * room, 1.0f, b, kWhite * 1.3f, key + 181);
        }
    }

    // Goes to rest: the last light runs down the lane and does not come back.
    if (m.rest >= 0 && m.rest < 1.8f)
        packet(g, u, l, std::max(kFarEnd, 1 - .95f * ease(m.rest / 1.8f)), 3, kLilac, .5f * sat((1.8f - m.rest) * 1.5f));
    // A subagent dived in.
    if (m.swell >= 0 && m.swell < 1.2f)
        packet(g, u, l, std::max(kFarEnd, std::exp(-m.swell * 2.4f)), 5, mix(kLilac, kWhite, .5f),
               .9f * m.swellRoom * sat((1.2f - m.swell) * 2));
}

// The way of a subagent between the lane and its plate: once around in a loop.
V3 splinterAt(const Tunnel& u, V3 lane, V3 plate, float t)
{
    const float r = 150 * u.px * std::sin(kPi * sat(t)), turn = kTau * 1.2f * t + kPi / 2;
    return mix(lane, plate, ease(t)) + V3{std::cos(turn) * r, std::sin(turn) * r * .8f, std::sin(turn) * r};
}

// It peels off the edge of the lane and locks in as the lit edge of its plate, and goes
// back the same way. Drawn on top, because it crosses other plates.
void splinter(Frame& f, const Tunnel& u, const Lane& l, const Drawable& d, const Place* parent,
              const std::vector<Beat>& all)
{
    const Beat* came = newest(all, EventKind::AgentBorn, d.session, d.place->key);
    const Beat* left = newest(all, EventKind::AgentFinishes, d.session, d.place->key);
    const Beat* b    = left ? left : came;
    if (!b || b->age > 3)
        return;
    Canvas&     g    = f.g;
    // It happens right now, also when the plate it leaves is quiet already.
    const AtLevel level(g, 1);
    const Edge  goal = litEdge(u, *d.place), home = parent ? litEdge(u, *parent) : Edge{};
    const V3    lane = parent ? home.middle() : dockOf(u, l);
    const V3    down = goal.b - goal.a;
    const float room = b->room, a = b->age;

    const float t = left ? 1 - in3((a - .22f) / .83f) : ease((a - .14f) / .84f);
    const bool  flies = left ? a > .22f && a < 1.05f : a > .14f && a < .98f;
    if (flies) {
        constexpr int kSteps = 18;
        const float   tail = left ? std::min(1.f, t + .42f) : std::max(0.f, t - .42f);
        V3            p    = splinterAt(u, lane, goal.middle(), t);
        const V3      tip  = p;
        for (int k = 1; k <= kSteps; ++k) {
            const float q = static_cast<float>(k) / kSteps;
            const V3    n = splinterAt(u, lane, goal.middle(), t + (tail - t) * q);
            g.line(p, n, 4.5f * (1 - q) * u.px + .5f, 4.5f * (1 - q) * u.px + .5f, mix(kWhite, kLilac, q) * (1.2f * room), 1 - q, 1 - q);
            p = n;
        }
        // The splinter itself tumbles until it lies along the plate.
        const float turn = (1 - t) * 9, size = (.16f + .84f * in3(t)) * .5f;
        const V3    way  = down * (std::cos(turn) * size) + V3{-down.y, down.x, 0} * (std::sin(turn) * size);
        g.line(tip - way, tip + way, 5 * u.px, 5 * u.px, kWhite * (1.3f * room));
        g.glow(tip, 60 * u.px, kLilac * (.8f * room), 2.6f);
        return;
    }
    const float x = left ? a - 1.05f : a - .98f;
    if (x < 0)
        return;
    if (left) {
        grains(g, u, lane - l.along * (40 * u.px), lane + l.along * (40 * u.px), kZ * 1600.f, 160 * room, .9f, x, kWhite * 1.3f, d.place->key + 5);
        return;
    }
    // It locks in: light runs from the middle of the edge to its ends, chips fly off it.
    const float k = 1.8f * room * hit(x, .03f, 4), half = out3(x / .22f) * .5f;
    const V3    m = goal.middle();
    g.line(m - down * half, m + down * half, 7 * u.px, 7 * u.px, kWhite * k);
    const V3 inward = norm(m * -1.f);
    grains(g, u, goal.a, goal.b, inward * 420.f + kZ * 500.f, 170 * room, 1.2f, x, kLilac * 1.6f, d.place->key + 7);
}

// Air that is always on its way into the depth, at two speeds. No data.
void wind(Canvas& g, const Tunnel& u)
{
    const V3 a = u.at({}, 1) - kZ * (420 * u.px), d = u.at({}, .10f);
    Emitter  e;
    e.along = true;
    e.curve = {a, u.at({}, 1 / 1.9f), u.at({}, 1 / 5.f), d};
    e.at    = a;
    e.width = u.Ry * 1.7f;
    e.count = 700;
    e.life  = 4.2f;
    e.size  = 1.7f * u.px;
    e.sizeEnd  = 5 * u.px;
    e.stretch  = .045f;
    e.color    = kLilac * .34f;
    e.colorEnd = kUv * .5f;
    e.seed     = 5;
    g.emit(e);

    e.count   = 1300;
    e.life    = 17;
    e.wander  = 60 * u.px;
    e.stretch = 0;
    e.size    = 2.0f * u.px;
    e.color   = kLilac * .30f;
    e.twinkle = .5f;
    e.seed    = 6;
    g.emit(e);
}

// From what started it to a panel, with the pulse of a subagent's call.
void link(Frame& f, const Tunnel& u, const Lane& l, const Drawable& d, const Place& from)
{
    const AtLevel level(f.g, d.level);
    const Track way = linkPath(u, from, *d.place);
    const float i   = (runs(f, d) ? .55f : .22f) * d.presence;
    for (std::size_t k = 1; k < way.n; ++k)
        f.g.line(way.p[k - 1], way.p[k], 2.2f, 2.2f, lightOf(d.kind) * i);
    if (d.kind != PanelKind::Agent)
        return;
    const std::int64_t age =
        sinceSeen(f.scene, f.scene.agents[static_cast<std::size_t>(d.index)].lastCallMs, f.now);
    if (age >= 260)
        return;
    // From the subagent back to where it was started, and there the call strikes.
    const AtLevel pulse(f.g, callLevel(f, d.session, static_cast<float>(age) / 1000));
    constexpr int kSteps = 8;
    const float   t = ease(static_cast<float>(age) / 260.f), tail = std::max(0.f, t - .5f);
    const float   on = d.presence * l.there * ease((1 - t) * 5);
    for (int k = 0; k < kSteps; ++k) {
        const float a = static_cast<float>(k) / kSteps, b = static_cast<float>(k + 1) / kSteps;
        f.g.line(way.at(1 - tail - (t - tail) * a), way.at(1 - tail - (t - tail) * b), 2 + 4 * a,
                 2 + 4 * b, kWhite * (1.6f * on), a, b);
    }
    f.g.glow(way.at(1 - t), 26, kLilac * on, 3);
}

float lengthOf(const Curve& c)
{
    float L = 0;
    V3    p = c.at(0);
    for (int i = 1; i <= 24; ++i) {
        const V3 q = c.at(i / 24.f);
        L += len(q - p);
        p = q;
    }
    return L;
}

// Like flights() of the core, except that the words ride on a straight line behind
// the head that is never steeper than 45 degrees. The paths here are too bent to
// read along.
//
// The bolt leaves a wake: three threads wound around its way that open and drift apart,
// and grains that the wind takes.
void wake(Canvas& g, const Tunnel& u, const Curve& c, float head, float tail, float after, float light)
{
    constexpr int kSteps = 34;

    const float spread = 1 + 2.2f * out3(after / 1.1f), fade = light * std::exp(-after * 3.4f);
    if (head - tail < .01f || fade < .01f)
        return;
    for (int thread = 0; thread < 3; ++thread) {
        V3    p;
        float ip = 0;
        for (int k = 0; k <= kSteps; ++k) {
            const float q = static_cast<float>(k) / kSteps, t = head - (head - tail) * q;
            const V3    on = c.at(t), way = norm(c.at(std::min(1.f, t + .01f)) - c.at(std::max(0.f, t - .01f)));
            const V3    side{-way.y, way.x, 0};
            const float turn = t * 26 + static_cast<float>(thread) * kTau / 3 - after * 3;
            const float r    = (3 + 34 * std::pow(q, .8f)) * spread * u.px;
            const V3    at   = on + side * (std::cos(turn) * r) + kZ * (std::sin(turn) * r + 340 * after * u.px);
            const float i    = std::pow(1 - q, 1.4f) * sat(q * 8) * (.65f + .35f * std::sin(turn));
            if (k > 0)
                g.line(p, at, 1.8f * u.px, 1.8f * u.px, mix(kRose, kLilac, sat(q * 1.6f)) * (.95f * fade), ip, i);
            p  = at;
            ip = i;
        }
    }
}

void messages(Frame& f, const Tunnel& u, const std::vector<Lane>& lanes, const std::vector<Beat>& all)
{
    Canvas&   g   = f.g;
    const Col hot = mix(kWhite, kRose, .35f) * 1.5f;
    for (const Flight& q : flightsOf(f)) {
        const Lane &a = lanes[static_cast<std::size_t>(q.from)], &b = lanes[static_cast<std::size_t>(q.to)];
        if (!a.s || !b.s)
            continue;
        const Message& m     = f.scene.messages[static_cast<std::size_t>(q.index)];
        const Curve    c     = messagePath(u, a, b, m.key);
        const float    there = std::min(a.there, b.there), w = 4.2f * u.px;
        const float    age   = static_cast<float>(q.old);
        const float    warm  = std::max(0.f, 1 - age / kWarmMs), hour = 1 - age / kLinkMs;
        const FlightTime time = flightTime(q.age);
        // It is only as long as the message has come.
        const float come = q.flies ? time.head : 1;
        if (come > 0) {
            const AtLevel trace(g, flightLevel(f, q));
            stroke(g, c, 40, w * .5f, w * .5f, kRose * (.05f * hour + .55f * warm * warm), there, there, 0, come);
        }
        if (!q.flies)
            continue;
        const AtLevel level(g, 1);

        const float room = roomOf(all, m.key) * there, h = time.head;
        const V3    from = c.at(0), at = c.at(1);
        if (time.launch < .1f) {
            // Air is drawn out of the whole tunnel to the edge of the sender, and the
            // light of its lane with it.
            const float since = static_cast<float>(q.age) / 1000, on = room * (1 - sat(time.launch / .1f));
            Emitter     e;
            e.at       = from * .45f + kZ * (500 * u.px);
            e.spreadX  = kX * (u.Rx * .8f);
            e.spreadY  = kY * (u.Ry * .8f);
            e.depth    = 700 * u.px;
            e.target   = from;
            e.pull     = .8f;
            e.count    = static_cast<int>(620 * room);
            e.life     = .56f;
            e.vary     = .3f;
            e.age      = since;
            e.stagger  = .30f;
            e.size     = 2.6f * u.px;
            e.sizeEnd  = 1.8f * u.px;
            e.stretch  = .05f;
            e.color    = kLilac * (.35f * on);
            e.colorEnd = hot * (1.1f * on);
            e.seed     = m.key;
            g.emit(e);
            for (int k = 0; k < 3; ++k)
                if (const float x = (since - .13f * static_cast<float>(k)) / .34f; x > 0 && x < 1)
                    packet(g, u, a,tornAway(1 - x, 1.4f), 3.5f, mix(kLilac, kRose, .3f), .8f * on, true);
            g.glow(from, (16 + 44 * sq(time.charge)) * u.px, hot * (1.1f * sq(time.charge) * on), 2.2f);
        }
        if (time.launch >= 0 && time.launch < .8f) {
            const V3 way = norm(c.at(.06f) - from);
            grainsOff(g, u, a, 1, 120, 900, 160 * room, .8f, time.launch, hot, m.key + 3);
            grains(g, u, from, c.at(.05f), way * 1500.f, 120 * room, .7f, time.launch, hot * 1.2f, m.key + 13);
        }
        if (time.launch < 0)
            continue;

        const float after = std::max(0.f, time.landed), gone = sat(after / .30f);
        const float tail = std::min(1.f, std::max(0.f, h - .52f) + (after > 0 ? .52f * ease(gone) : 0));
        // Even one that has to share the moment stays the brightest thing in the air.
        const float bright = there * (.55f + .45f * room);
        wake(g, u, c, h, std::max(0.f, h - .75f), after, .9f * bright);
        if (tail < h) {
            stroke(g, c, 46, .5f * u.px, w * 2.4f * (1 - gone), hot * bright, 0, 1, tail, h);
            stroke(g, c, 30, .5f * u.px, w * 9 * (1 - gone), hot * (.10f * bright), 0, 1, tail + (h - tail) * .4f, h);
        }
        if (time.landed < 0) {
            g.glow(c.at(h), w * 20, hot * (.55f * bright), 3.5f);
            g.glow(c.at(h), w * 5, hot * (1.6f * bright), 2);
            g.light(c.at(h) * f.layout.scale, 430 * u.px * f.layout.scale, mix(kRose, kLilac, .6f) * (.10f * bright));
        }
        Emitter e;
        e.at       = c.at(h);
        e.along    = true;
        e.curve    = c;
        e.from     = std::max(0.f, h - .6f);
        e.to       = h;
        e.width    = 10 * u.px;
        e.outward  = 70 * u.px;
        e.wander   = 46 * u.px;
        e.velocity = kZ * (520 * u.px);
        e.count    = static_cast<int>(620 * room * (1 - sat(after / .8f)));
        e.life     = .8f;
        e.size     = 2.4f * u.px;
        e.sizeEnd  = 1.0f * u.px;
        e.stretch  = .02f;
        e.color    = hot * (.7f * room);
        e.colorEnd = kLilac * (.4f * room);
        e.twinkle  = .5f;
        e.seed     = m.key + 1;
        if (e.count > 0)
            g.emit(e);
        if (time.landed >= 0) {
            // The impact: a core for a few frames, then the edge of the lane, the bars
            // and the rest of the tunnel carry it. See Front.
            const Lane& to = b;
            if (after < .08f)
                g.glow(at, 34 * u.px, hot * (1.5f * room * hit(after, .015f, 30)), 1.8f);
            g.shock({at, after, 15 * u.px * room, 1500 * u.px, 150 * u.px, 1.5f});
            grainsOff(g, u, to, 1, 420, 1900, 420 * room, 1.4f, after, hot * 1.4f, m.key + 21);
            grainsOff(g, u, to, .97f, 90, 3400, 260 * room, 1.0f, after, kWhite * 1.3f, m.key + 33);
            const V3 on = norm(at - c.at(.93f));
            grains(g, u, at - to.along * (50 * u.px), at + to.along * (50 * u.px), on * 900.f, 200 * room, 1.1f, after, hot * 1.5f, m.key + 45);
            for (int k = 0; k < 3; ++k)
                if (const float x = after - .11f * static_cast<float>(k); x >= 0 && x < .85f)
                    packet(g, u, to, tornAway(x / .85f, 1.4f), 7 - 1.5f * static_cast<float>(k), mix(hot * .7f, kLilac, .35f * static_cast<float>(k)),
                           (1.3f - .3f * static_cast<float>(k)) * room * sat((.85f - x) * 4));
            if (after >= .2f)
                continue;
        }
        const float words = 1 - sat(after / .2f);

        const V3    d    = c.d - c.a;
        const float way  = d.x < 0 ? -1.f : 1.f;
        const float turn = std::clamp(std::atan2(way * d.y, std::fabs(d.x)), -kPi / 4, kPi / 4);
        const V3    along = V3{std::cos(turn), std::sin(turn), 0} * way;
        const V3    head  = c.at(h);
        const float L     = lengthOf(c);
        const float clear = 90 * u.px;
        // Dark behind them, because they pass over the bars.
        const float shown = std::min(g.width(Font::Mono, 17, m.words), h * L - clear);
        if (shown > 0 && !m.past) {
            const V3 ux = along * way, uy{-ux.y, ux.x, 0};
            g.rect(head - along * (shown / 2) - uy * 14.f, ux, uy, shown / 2 + 6, 11, 5, 0, {}, 0,
                   .72f * there * words);
        }
        flightWords(f, m, [&](float t) { return head + along * ((t - h) * L); }, L, h,
                    hot * (.8f * there * words), 17, clear);
    }
}

void collisions(Frame& f, const Tunnel& u, const std::vector<Lane>& lanes)
{
    // Each hangs a little lower than the one before, so that their names do not meet.
    int row = 0;
    conflicts(f, kLilac * .55f, [&](int a, int b) {
        const V3 p = dockOf(u, lanes[static_cast<std::size_t>(a)]);
        const V3 q = dockOf(u, lanes[static_cast<std::size_t>(b)]);
        const V3 m{(row % 2 ? -.16f : .10f) * u.Rx, u.Ry * (.24f + .11f * (row % 6)), 0};
        ++row;
        // Dark behind the name, which passes over the bars.
        for (const Conflict& x : f.scene.conflicts) {
            if (x.a != a || x.b != b)
                continue;
            const float w = std::min(260.f, f.g.width(Font::Mono, 14, x.name));
            f.g.rect(m + V3{8 + w / 2, -12.5f, 0}, kX, kY, w / 2 + 6, 10, 4, 0, {}, 0,
                     .78f * std::min(lanes[static_cast<std::size_t>(a)].there,
                                     lanes[static_cast<std::size_t>(b)].there));
            break;
        }
        const V3 c = (m * 8 - p - q) * (1 / 6.f);
        return Curve{p, c, c, q};
    });
}

// --------------------------------------------------------------------- frame

const Place* startOf(const Frame& f, const Drawable& d, const Place& label)
{
    const auto agent = [&](int i) { return f.layout.panel(f.scene.agents[static_cast<std::size_t>(i)].key); };
    if (d.agent >= 0)
        if (const Place* p = agent(d.agent))
            return p;
    const Place* terminal = f.layout.panel(f.scene.sessions[static_cast<std::size_t>(d.session)].key);
    return terminal ? terminal : &label;
}

// What strikes the tunnel as a whole: the fronts on its wall, the light that a message
// takes from its sender and brings to its receiver, and what the background shader has
// to know of it all.
std::vector<Front> impacts(Frame& f, const Tunnel& u, std::vector<Lane>& lanes, const std::vector<Beat>& all)
{
    std::vector<Front> fronts;
    const auto front = [&](const Lane& l, float age, float power, float push) {
        if (age < 0 || age > 2.6f || fronts.size() == kMostFronts)
            return;
        fronts.push_back({(l.from + l.to) / 2, 0, 4.4f * (1 - std::exp(-age * 1.25f)),
                          power * std::exp(-age * 1.7f) * sat((2.6f - age) * 3), push * std::exp(-age * 2.4f)});
    };

    const auto put = [&](int row, float a, float b, float c, float d) {
        float* p = f.style.user + 4 * row;
        p[0] = a, p[1] = b, p[2] = c, p[3] = d;
    };
    constexpr int kFrontAt = 3, kBoltAt = 7, kMostBolts = 3;
    const float   K = f.layout.scale;
    float         hush = 0;
    int           bolts = 0;
    std::int64_t  torn = 0;
    for (const Flight& q : flightsOf(f)) {
        const Message& m     = f.scene.messages[static_cast<std::size_t>(q.index)];
        const bool     tears = m.seenMs != 0 && !m.past && (torn == 0 || m.seenMs - torn >= 10'000);
        if (tears)
            torn = m.seenMs;
        Lane &a = lanes[static_cast<std::size_t>(q.from)], &b = lanes[static_cast<std::size_t>(q.to)];
        if (!q.flies || !a.s || !b.s)
            continue;
        const FlightTime t    = flightTime(q.age);
        const float      room = roomOf(all, m.key);
        a.m.drain = std::max(a.m.drain, room * (t.launch < 0 ? ease(t.charge * 1.3f) : std::exp(-t.launch * 3)));
        a.m.pluck += room * (t.launch < 0 ? 30 * sq(t.charge) : 44 * std::cos(t.launch * 21) * std::exp(-t.launch * 4.5f));
        hush = std::max(hush, sat((static_cast<float>(q.age) / 1000 - .35f) / .45f) * (1 - sat(t.landed / .4f)));
        if (t.launch >= 0 && t.landed < .5f && bolts < kMostBolts) {
            const V3 p = messagePath(u, a, b, m.key).at(t.head) * K;
            put(kBoltAt + bolts++, p.x, p.y, p.z, 1.5f * room * sat(t.launch * 5) * (1 - sat(t.landed / .5f)));
        }
        if (t.landed < 0)
            continue;
        b.m.struck = std::max(b.m.struck, room * hit(t.landed, .03f, 3.2f));
        b.m.pluck -= room * 40 * ringing(t.landed, 3.4f, 3.2f);
        front(b, t.landed, room, 26 * room);
        if (tears && t.landed < .1f)
            f.style.aberration += .006f * (1 - t.landed / .1f);
    }
    for (const Beat& b : all)
        if (b.kind == EventKind::SessionAppears && lanes[static_cast<std::size_t>(b.session)].s) {
            const Lane& l = lanes[static_cast<std::size_t>(b.session)];
            front(l, b.age - 1.6f, 1.1f * b.room, 34 * b.room);
            if (b.age >= 1.6f)
                f.g.shock({dockOf(u, l), b.age - 1.6f, 17 * u.px * b.room, 1500 * u.px, 170 * u.px, 1.6f});
        }

    put(1, u.farX * K, u.farY * K, u.midX * K, u.midY * K);
    // Fronts keep all of their light on the wall, however quiet that is.
    put(2, f.layout.W / kWide, static_cast<float>(fronts.size()), static_cast<float>(bolts), f.inBackground(1));
    for (std::size_t i = 0; i < fronts.size(); ++i)
        put(kFrontAt + static_cast<int>(i), fronts[i].angle, fronts[i].deep, fronts[i].run, .55f * fronts[i].power);
    f.style.user[3] = hush;
    return fronts;
}

void draw(Frame& f)
{
    const Place* mouth = f.layout.panel(kTunnelKey);
    if (!mouth)
        return;
    camera(f, *mouth);

    Canvas& g = f.g;
    Tunnel  u;
    u.px   = pixelOf(f.layout.W, f.layout.scale);
    u.D    = kDist * u.px;
    u.Rx   = mouth->hw;
    u.Ry   = mouth->hh;
    u.ring = std::clamp(mouth->v[vRing], 0.f, 1.f);

    const auto wave = [&](double seconds, double phase = 0) {
        return static_cast<float>(std::sin(f.t * kTau / seconds + phase));
    };
    u.farX = 105 * u.px * wave(23);
    u.farY = 26 * u.px * wave(31, 1);
    u.midX = 66 * u.px * wave(14.3, 2);
    u.midY = 20 * u.px * wave(17.9);

    const std::vector<Beat> all = beats(f.scene, f.now);
    std::vector<Lane>       lanes(f.scene.sessions.size());
    for (std::size_t i = 0; i < lanes.size(); ++i)
        if (const Place* p = f.layout.session(f.scene.sessions[i].key))
            lanes[i] = laneOf(f, u, static_cast<int>(i), *p, all);

    const std::vector<Front> fronts = impacts(f, u, lanes, all);

    hoops(g, u, fronts, f.t);
    wind(g, u);
    for (std::size_t i = 0; i < lanes.size(); ++i) {
        const Lane& l = lanes[i];
        if (!l.s)
            continue;
        const Key     key = l.s->key;
        const AtLevel level(g, f.level(static_cast<int>(i)));
        if (l.there > .004f) {
            const float heat = heatOf(f, *l.s);
            laneFloor(g, u, l, heat);
            calls(f, u, l);
            callsNow(f, u, l, static_cast<int>(i), all);
            rails(f, u, l, fronts);
            edge(u, g, l, fronts);
            redPulse(f, u, l, key);
            contextBar(g, u, l);
            const float loud = .03f * l.kick + .05f * l.m.struck;
            g.light(laneAt(u, l, l.m.head) * f.layout.scale, 380 * u.px * f.layout.scale,
                    mix(kUv * (.010f + .025f * heat + loud), kRed * .014f, l.red) * l.there);
        }
        lifeOf(f, u, l, key);
    }
    flare(g, u, f.t);
    collisions(f, u, lanes);
    messages(f, u, lanes, all);

    std::vector<Drawable> panels = drawables(f);
    std::erase_if(panels, [&](const Drawable& d) { return !lanes[static_cast<std::size_t>(d.session)].s; });
    for (Drawable& d : panels) {
        const Lane& l = lanes[static_cast<std::size_t>(d.session)];
        if (d.kind == PanelKind::Agent) {
            // Its plate opens when it has arrived, and is shut before it goes back.
            if (const Beat* b = newest(all, EventKind::AgentBorn, d.session, d.place->key))
                d.presence = std::min(sat((b->age - .96f) / .34f), presence({0, f.scene.agents[static_cast<std::size_t>(d.index)].life.goneMs}, f.now));
        }
        // The terminal comes after the name, and goes with it.
        d.presence *= l.m.born >= 0 ? sat((l.m.born - 2.05f) / .35f) : l.m.card;
        if (d.kind != PanelKind::Terminal)
            link(f, u, l, d, *startOf(f, d, *l.place));
    }
    for (const Drawable& d : panels)
        plate(f, u, lanes[static_cast<std::size_t>(d.session)], d);
    for (const Lane& l : lanes)
        if (l.s && l.there > .004f) {
            const AtLevel level(g, f.level(static_cast<int>(&l - lanes.data())));
            label(f, u, l);
        }
    for (const Drawable& d : panels)
        if (d.kind == PanelKind::Agent) {
            const Place* parent = d.agent >= 0 ? f.layout.panel(f.scene.agents[static_cast<std::size_t>(d.agent)].key) : nullptr;
            splinter(f, u, lanes[static_cast<std::size_t>(d.session)], d, parent, all);
        }

    stream(f, kRose * 1.05f, {.80f, .72f, 1.f});
}

constexpr PanelSize panelSize()
{
    PanelSize z;
    z.idleRows = 7;
    return z;
}

} // namespace

const Look kSlipstream{"slipstream", L"Slipstream", panelSize(), layout, draw, kBg_slipstream};

} // namespace cx::wet
