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

constexpr Col kUv{.36f, .12f, 1.f};
constexpr Col kLilac{.66f, .50f, 1.f};
constexpr Col kWhite{1.f, .90f, 1.f};
constexpr Col kRose{1.f, .47f, .27f};

// Distances in the tunnel are pixels of a picture 2940 wide and grow with it. Panels
// and text are in look units like everywhere.
constexpr float kWide = 2940;
constexpr float kDist = 1500;
constexpr Sway  kSway{.032f, .014f, 0, 70, 16, 26};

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
    static float gapAtFloor(const Room3& r) { return 46 * r.px; }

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
// screen, and so that each lane is near its own plates.
void cutLanes(Layout& out, const std::vector<float>& area, const std::vector<V3>& middle, float Rx,
              float Ry)
{
    const std::size_t n = out.sessions.size();
    if (n == 0)
        return;
    const auto angle = [&](std::size_t i) {
        const float a = std::atan2(middle[i].y / Ry, middle[i].x / Rx) + kPi / 2;
        return a < 0 ? a + kTau : a;
    };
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
    std::vector<V3>    middle(n);   // of the lit edges, on screen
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
        area[i]   = b.area;
        middle[i] = r.onScreen(wall == 0   ? walls[0].at(walls[0].la - out_, down + b.h / 2)
                               : wall == 2 ? walls[2].at(out_, down + b.h / 2)
                                           : walls[1].at(out_ + b.w / 2, 0));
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
    cutLanes(out, area, middle, Rx, Ry);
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

    float depth(float s) const { return D * (1 / s - 1); }
    V3    at(V3 onMouth, float s) const { return {onMouth.x, onMouth.y, depth(s)}; }
};

struct Lane {
    const Session* s = nullptr;
    const Place*   place = nullptr;
    float          from = 0, to = 0;
    std::array<V3, 12> rim;       // its part of the mouth, with the corners in it
    std::size_t        rims = 0;

    float there = 0;   // presence
    float awake = 0;   // 1 working, 0 not
    float red   = 0;   // needs the user
    float loose = 0;   // waits for its own work: rails dashed
    float kick  = 0;   // a call was just made
};

// 0 to 1 while the last change of state blends in.
float turnOf(const Frame& f, const Session& s) { return ease(sinceSeen(f.scene, s.stateMs, f.now) / 900.f); }

template <class F> float blended(const Frame& f, const Session& s, F level)
{
    const float a = level(s.before), b = level(s.state);
    return a + (b - a) * turnOf(f, s);
}

Lane laneOf(const Frame& f, const Tunnel& u, const Session& s, const Place& p)
{
    Lane l;
    l.s     = &s;
    l.place = &p;
    l.there = presence(s.life, f.now);
    l.awake = blended(f, s, [](State q) { return q == State::Working ? 1.f : 0.f; });
    l.red   = blended(f, s, [](State q) { return q == State::NeedsYou ? 1.f : 0.f; });
    l.loose = blended(f, s, [](State q) { return q == State::Awaiting ? 1.f : 0.f; });
    if (const std::int64_t age = sinceSeen(f.scene, s.lastCallMs, f.now); age < 5000)
        l.kick = ease(age / 70.f) * std::exp(-age / 500.f);

    // A lane opens and closes like a fan.
    const float mid = (p.v[vFrom] + p.v[vTo]) / 2, half = (p.v[vTo] - p.v[vFrom]) / 2 * l.there;
    l.from = mid - half;
    l.to   = mid + half;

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

// A strip of the lane's wall between two scales, with the light at each.
void strip(Canvas& g, const Tunnel& u, const Lane& l, float s0, float s1, Col c, float i0, float i1)
{
    for (std::size_t k = 1; k < l.rims; ++k)
        g.quad(u.at(l.rim[k - 1], s0), l.rim[k] - l.rim[k - 1], {0, 0, u.depth(s1) - u.depth(s0)}, c,
               i0, i0, i1, i1, 0);
}

// A bar across the lane, as wide on screen as `width` pixels wherever it stands.
void bar(Canvas& g, const Tunnel& u, const Lane& l, float s, float width, Col c)
{
    const float w = width * u.px / s;
    for (std::size_t k = 1; k < l.rims; ++k)
        g.line(u.at(l.rim[k - 1], s), u.at(l.rim[k], s), w, w, c);
}

void hoops(Canvas& g, const Tunnel& u)
{
    // Even steps of depth, from the far end to behind the viewer's shoulder.
    for (int k = 34; k >= -2; --k) {
        const float s     = 1 / (1 + k * .22f);
        const float light = .10f * std::min(1.f, s * 1.8f);
        V3          p     = u.at(octagon(cornerAngles().back(), u.Rx, u.Ry), s);
        for (const float a : cornerAngles()) {
            const V3 q = u.at(octagon(a, u.Rx, u.Ry), s);
            g.line(p, q, 1.6f * u.px, 1.6f * u.px, kUv * light);
            p = q;
        }
    }
}

Col railColor(const Lane& l) { return mix(mix(kUv, kLilac, std::max(l.awake, l.loose)), kRed, l.red); }

float railLight(const Lane& l) { return .30f + .20f * l.awake + .06f * l.loose + 1.2f * l.red; }

// Along the edge of a lane. Dashed while the session waits for its own work.
void rail(Canvas& g, const Tunnel& u, const Lane& l, V3 rim, float width)
{
    constexpr int kDashes = 15;

    const Col   c = railColor(l) * l.there;
    const float i = railLight(l), w = width * u.px;
    if (l.loose < 1)
        g.line(u.at(rim, 1), u.at(rim, kFarEnd), w, w * 1.6f, c * (1 - l.loose), i, i * .55f);
    if (l.loose <= 0)
        return;
    for (int k = 0; k < kDashes; ++k) {
        const float s0 = std::pow(kFarEnd, k / static_cast<float>(kDashes));
        const float s1 = std::pow(kFarEnd, (k + .55f) / kDashes);
        g.line(u.at(rim, s0), u.at(rim, s1), w, w, c * (l.loose * i * 1.5f));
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
void rails(Canvas& g, const Tunnel& u, const Lane& l)
{
    const V3    r0 = l.rim[0], r1 = l.rim[l.rims - 1];
    const float width = 2.4f + 3.1f * l.red, w = width * u.px, i = railLight(l);
    const Col   c = railColor(l) * l.there;
    rail(g, u, l, r0, width);
    rail(g, u, l, r1, width);

    const float dash = l.loose > .5f ? 18.f : 0.f;
    if (u.ring > 0)
        for (const V3 e : {r0, r1})
            g.line(u.at(e, kInViewer), u.at(e, 1), w, w, c * u.ring, 0, i, dash);
    if (u.ring < 1) {
        // The lane runs clockwise, and so do the plates around it.
        const Edge  b    = blockEdge(u, *l.place);
        const bool  down = l.place->v[vSide] > .5f;
        const float k    = 1 - u.ring;
        const V3    e0 = down ? b.a : b.b, e1 = down ? b.b : b.a;
        g.line(tieFrom(u, l, true, e0), e0, w, w, c * k, i, i * .7f, dash);
        g.line(tieFrom(u, l, false, e1), e1, w, w, c * k, i, i * .7f, dash);
    }
}

void laneFloor(Canvas& g, const Tunnel& u, const Lane& l, float heat)
{
    const Col   c = mix(kUv, kRed, l.red) * l.there;
    const float mouth = .006f + .022f * heat + .004f * l.red, middle = .012f + .030f * heat + .010f * l.red;
    strip(g, u, l, 1, .32f, c, mouth, middle);
    strip(g, u, l, .32f, .07f, c, middle, .06f - .01f * l.red);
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
    g.line(u.at(e, kNear), u.at(e, kFull), w, w, kLilac * (.10f * l.there));
    g.line(u.at(e, kNear), u.at(e, at), w, w, c * (1.1f * dim * l.there));
    g.line(u.at(e, kFull), u.at(q, kFull), 5 * u.px, 5 * u.px, kLilac * (.6f * dim * l.there));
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
    const float level = wide * (.72f + .28f * std::max(l.awake, l.red)) * (1 - .30f * l.loose) * l.there;

    float last = 9;
    for (std::size_t i = l.s->calls.size(); i-- > 0;) {
        const std::int64_t at  = l.s->calls[i];
        const std::int64_t age = f.now - at;
        if (age < 0)
            continue;
        if (age >= 3'600'000)
            break;
        const float s     = scaleAt(static_cast<double>(age));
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

void flare(Canvas& g, const Tunnel& u)
{
    constexpr float s = kFarEnd;
    const V3        c{0, 0, u.depth(s)};
    const float     k = u.px / s;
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

    g.busy = s.state == State::Working && !s.life.goneMs;
    if (!s.life.goneMs)
        g.claim(m, x.ux, x.uy, p.w / 2, hh);
    g.rect(m, x.ux, x.uy, p.w / 2, hh, 4, 0, mix(kUv, kRed, l.red) * (.5f * l.there),
           .05f + .05f * l.red, .93f * l.there);

    const int  lines = std::max(1, static_cast<int>(std::lround((p.h - kStateLine) / kNameLine)));
    const auto name  = nameLines(g, s.name, lines, p.w - 18);
    const Col  ink   = mix(kWhite * (.60f + .55f * l.awake + .12f * l.loose + l.kick), kRed * 1.5f, l.red) * l.there;
    for (std::size_t k = 0; k < name.size(); ++k)
        g.text(Font::Head, kNameSize, tl + x.ux * 9.f + x.uy * (23 + kNameLine * k), x.ux, x.uy, ink,
               name[k], p.w - 18);

    const Text state = s.state == State::NeedsYou && !s.attention.empty() ? s.attention
                                                                          : stateLine(s, f.now);
    g.text(Font::Mono, 14.5f, tl + x.ux * 9.f + x.uy * (p.h - 10), x.ux, x.uy,
           mix(kLilac * .95f, mix(kRed, kWhite, .45f), l.red) * l.there, state, p.w - 18);
    g.busy = false;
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
    i.bright += .25f * l.kick;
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
    i += (own ? .9f * l.red : 0) + 3 * l.kick * (own ? 1.f : .3f);
    f.g.line(e.a, e.b, 4, 4, c * (i * d.presence));
}

// --------------------------------------------------- (b) atmosphere, camera

void camera(Frame& f, const Place& tunnel)
{
    const float scale = f.layout.scale;
    Style&      st    = f.style;
    st                = {};
    st.dist           = kDist * f.layout.W / kWide;
    st.ox             = tunnel.x * scale;
    st.oy             = tunnel.y * scale;
    st.fogLen         = 1e8f;   // what is far away has its own light here
    st.blur           = 0;
    st.bloom          = .22f;
    st.aberration     = .0012f;
    st.vignette       = .45f;
    // Inside kSway. The rest of it is room for motion.
    st.yaw   = .011f * static_cast<float>(std::sin(f.t * .11));
    st.pitch = .007f * static_cast<float>(std::sin(f.t * .083 + 1));

    st.fullBackground = true;
    st.user[0]        = tunnel.hw * scale;
    st.user[1]        = tunnel.hh * scale;
    st.user[2]        = LayoutTask::kStreamH * f.layout.ui / f.layout.H;
}

// ------------------------------------------------------ (c) motion of events

// A call that was just made races down the lane ahead of its own bar.
void callWave(Frame& f, const Tunnel& u, const Lane& l)
{
    const std::int64_t age = sinceSeen(f.scene, l.s->lastCallMs, f.now);
    if (age >= 1300)
        return;
    const float t  = age / 1300.f;
    const float s0 = 1 - .86f * ease(t);
    strip(f.g, u, l, s0, std::min(1.f, s0 * 1.5f), kLilac * l.there, .20f * (1 - t) * ease(t * 12), 0);
}

// Waits for the user: one slow pulse after the other from the far end to the mouth.
void redPulse(Frame& f, const Tunnel& u, const Lane& l)
{
    if (l.red <= 0)
        return;
    const auto  t  = static_cast<float>(std::fmod(f.t / 5.2 + h01(l.s->key), 1.0));
    const float s0 = std::pow(.065f, 1 - t), s1 = std::min(1.f, s0 * 1.55f);
    const float on = ease(t * 6) * ease((1 - t) * 4) * l.red * l.there;
    strip(f.g, u, l, s0, s1, kRed, .085f * on * std::min(1.f, 1.1f / std::max(l.to - l.from, .1f)), 0);
    bar(f.g, u, l, s0, 5, kRed * (1.5f * on));
    for (const V3 e : {l.rim[0], l.rim[l.rims - 1]})
        f.g.line(u.at(e, s0), u.at(e, s1), 13 * u.px, 13 * u.px, kRed * (2.4f * on), 1, 0);
}

// From what started it to a panel, with the pulse of a subagent's call.
void link(Frame& f, const Tunnel& u, const Lane& l, const Drawable& d, const Place& from)
{
    const Track way = linkPath(u, from, *d.place);
    const float i   = (runs(f, d) ? .55f : .22f) * d.presence;
    for (std::size_t k = 1; k < way.n; ++k)
        f.g.line(way.p[k - 1], way.p[k], 2.2f, 2.2f, lightOf(d.kind) * i);
    if (d.kind != PanelKind::Agent)
        return;
    const std::int64_t age =
        sinceSeen(f.scene, f.scene.agents[static_cast<std::size_t>(d.index)].lastCallMs, f.now);
    if (age >= 1400)
        return;
    // From the subagent back to where it was started.
    constexpr int kSteps = 8;
    const float   t = ease(age / 1400.f), tail = std::max(0.f, t - .3f);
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
void messages(Frame& f, const Tunnel& u, const std::vector<Lane>& lanes)
{
    constexpr float kRingMs = 900;

    Canvas&   g   = f.g;
    const Col hot = mix(kWhite, kRose, .35f) * 1.5f;
    for (const Flight& q : flightsOf(f)) {
        const Lane &a = lanes[static_cast<std::size_t>(q.from)], &b = lanes[static_cast<std::size_t>(q.to)];
        if (!a.s || !b.s)
            continue;
        const Message& m     = f.scene.messages[static_cast<std::size_t>(q.index)];
        const Curve    c     = messagePath(u, a, b, m.key);
        const float    there = std::min(a.there, b.there), w = 4.2f * u.px;
        const float    age   = static_cast<float>(q.age);
        const float    warm  = std::max(0.f, 1 - age / kWarmMs), hour = 1 - age / kLinkMs;
        stroke(g, c, 40, w * .5f, w * .5f, kRose * (.05f * hour + .55f * warm * warm), there, there);
        if (!q.flies)
            continue;

        if (q.age >= kFlyMs) {
            const float t = std::min(1.f, (age - kFlyMs) / kRingMs);
            g.arc(c.at(1), kX, kY, (30 + 120 * ease(t)) * u.px, (2.5f * (1 - t) + .4f) * u.px, 0, kTau,
                  hot * (1.2f * (1 - t) * (1 - t) * there));
            continue;
        }
        const float h = flightTime(q.age).head, tail = std::max(0.f, h - .42f);
        stroke(g, c, 46, .5f * u.px, w * 2.4f, hot * there, 0, 1, tail, h);
        stroke(g, c, 30, .5f * u.px, w * 9, hot * (.10f * there), 0, 1, tail + (h - tail) * .4f, h);
        g.glow(c.at(h), w * 20, hot * (.55f * there), 3.5f);
        g.glow(c.at(h), w * 5, hot * (1.8f * there), 2);

        const V3    d    = c.d - c.a;
        const float way  = d.x < 0 ? -1.f : 1.f;
        const float turn = std::clamp(std::atan2(way * d.y, std::fabs(d.x)), -kPi / 4, kPi / 4);
        const V3    along = V3{std::cos(turn), std::sin(turn), 0} * way;
        const V3    head  = c.at(h);
        const float L     = lengthOf(c);
        const float clear = 90 * u.px;
        // Dark behind them, because they pass over the bars.
        const float shown = std::min(g.width(Font::Mono, 17, m.words), h * L - clear);
        if (shown > 0) {
            const V3 ux = along * way, uy{-ux.y, ux.x, 0};
            g.rect(head - along * (shown / 2) - uy * 14.f, ux, uy, shown / 2 + 6, 11, 5, 0, {}, 0,
                   .72f * there);
        }
        flightWords(f, m, [&](float t) { return head + along * ((t - h) * L); }, L, h,
                    hot * (.8f * there), 17, clear);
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

    std::vector<Lane> lanes(f.scene.sessions.size());
    for (std::size_t i = 0; i < lanes.size(); ++i)
        if (const Place* p = f.layout.session(f.scene.sessions[i].key))
            lanes[i] = laneOf(f, u, f.scene.sessions[i], *p);

    hoops(g, u);
    for (const Lane& l : lanes) {
        if (!l.s || l.there <= .004f)
            continue;
        const float heat = heatOf(f, *l.s);
        laneFloor(g, u, l, heat);
        calls(f, u, l);
        callWave(f, u, l);
        const float mouthLight = railLight(l) * .9f * (1 - .4f * l.loose) + 2 * l.kick;
        bar(g, u, l, 1, 3 + 2 * l.red, railColor(l) * (mouthLight * l.there));
        rails(g, u, l);
        redPulse(f, u, l);
        contextBar(g, u, l);
        g.lights.push_back({laneAt(u, l, 1) * f.layout.scale, 380 * u.px * f.layout.scale,
                            mix(kUv * (.010f + .025f * heat + .03f * l.kick), kRed * .014f, l.red) * l.there});
    }
    flare(g, u);
    collisions(f, u, lanes);
    messages(f, u, lanes);

    std::vector<Drawable> panels = drawables(f);
    std::erase_if(panels, [&](const Drawable& d) { return !lanes[static_cast<std::size_t>(d.session)].s; });
    for (const Drawable& d : panels) {
        const Lane& l = lanes[static_cast<std::size_t>(d.session)];
        if (d.kind != PanelKind::Terminal)
            link(f, u, l, d, *startOf(f, d, *l.place));
    }
    for (const Drawable& d : panels)
        plate(f, u, lanes[static_cast<std::size_t>(d.session)], d);
    for (const Lane& l : lanes)
        if (l.s && l.there > .004f)
            label(f, u, l);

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
