#include "draw/core.h"
#include "draw/motion.h"
#include "looks/looks.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <utility>

#include <windows.h>

#include "kBg_arcology.h"

// Left over in windows.h from 16 bit days.
#undef near
#undef far

// Arcology: a city at night. Every session is a tower and every lit window one of
// its calls of the last hour, in the storey of its minute. Its panels are boards on
// arms, its name is the sign on the roof, messages race along elevated roads.
namespace cx::wet {
namespace {

constexpr Col kMagenta{1.0f, .035f, .62f};
constexpr Col kBlue{.035f, .36f, 1.0f};
constexpr Col kAmber{1.0f, .44f, .05f};
constexpr Col kPale{.72f, .80f, 1.0f};
constexpr Col kNight{.0020f, .0019f, .0066f};
constexpr Col kComet{1.0f, .55f, .90f};
constexpr Col kAsleep{.36f, .17f, .52f};   // boards of a session that needs you
constexpr Col kSignRed{1.0f, .10f, .08f};
// kRed for light in the open: it is added up from many layers, and with any more
// green in it the sum turns pink.
constexpr Col kBeacon{1.0f, .018f, .012f};

// All lengths of the city are for a picture this wide and grow with it, so that the
// perspective is the same on every monitor. bg_arcology.hlsl has the same numbers.
constexpr float kWide   = 2940;
constexpr float kTall   = 1848;
constexpr float kGround = 500;    // the street, below the middle of the picture
constexpr float kDist   = 2100;   // of the camera
constexpr float kPitch  = .36f;   // the camera looks down on the city
constexpr float kTurn   = .65f;   // the streets against the picture

// The room there is for the camera, for a picture kWide wide.
constexpr float kYaw = 0, kNod = 0, kMoveX = 50, kMoveY = 50, kMoveZ = 0;
constexpr float kTilt = .07f;     // of a board at the edge of the picture

constexpr float kNameSize = 24, kLineSize = 14.5f, kSignH = 60;

// ------------------------------------------------------------------- camera

// Rotations between the scene and the axes of the resting camera. Places are found
// on the picture plane of that camera and then put into the city.
V3 toCam(V3 p)
{
    static const float c = std::cos(kPitch), s = std::sin(kPitch);
    return {p.x, p.y * c - p.z * s, p.y * s + p.z * c};
}
V3 toWorld(V3 p)
{
    static const float c = std::cos(kPitch), s = std::sin(kPitch);
    return {p.x, p.y * c + p.z * s, -p.y * s + p.z * c};
}

struct View {
    float unit   = 1;   // one length of the city in look units
    float dist   = kDist;
    float ground = kGround;

    explicit View(float W) : unit(W / kWide), dist(kDist * unit), ground(kGround * unit) {}

    // How much larger something at camera depth z has to be to look the same.
    float grow(float z) const { return (dist + z) / dist; }
    // Where a point lands on the picture plane. z stays its depth.
    V3 pix(V3 p) const
    {
        const V3    q = toCam(p);
        const float s = dist / std::max(dist + q.z, 60 * unit);
        return {q.x * s, q.y * s, q.z};
    }
    // The point at depth z that lands on (x, y), on the camera's axes.
    V3 behind(float x, float y, float z) const { return {x * grow(z), y * grow(z), z}; }
    V3 onGround(float x, float y) const
    {
        const float c = std::cos(kPitch), s = std::sin(kPitch);
        const float z = (dist * ground * c - y * (dist + ground * s)) / (y * c + dist * s);
        return {x * (dist + ground * s + z * c) / dist, ground, z};
    }
};

// What is drawn while one of these lives is given on the camera's axes and turned
// into the scene at the end. Boards and signs face the viewer that way, and their
// letters are taken from the atlas at the size they really have.
class Facing {
public:
    explicit Facing(Canvas& g) : g_(g), inst_(g.inst.size()), claims_(g.claims.size()) {}
    ~Facing()
    {
        for (std::size_t i = inst_; i < g_.inst.size(); ++i) {
            Inst& q = g_.inst[i];
            q.o     = toWorld(q.o);
            q.u     = toWorld(q.u);
            if (q.type != static_cast<float>(Shape::Line))
                q.v = toWorld(q.v);
        }
        for (std::size_t i = claims_; i < g_.claims.size(); ++i)
            for (V3& p : g_.claims[i].c)
                p = toWorld(p);
    }
    Facing(const Facing&)            = delete;
    Facing& operator=(const Facing&) = delete;

private:
    Canvas&     g_;
    std::size_t inst_, claims_;
};

// ------------------------------------------------------------------- towers

struct Rc {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;

    void add(float x, float y)
    {
        x0 = std::min(x0, x);
        y0 = std::min(y0, y);
        x1 = std::max(x1, x);
        y1 = std::max(y1, y);
    }
    void add(const Rc& o)
    {
        add(o.x0, o.y0);
        add(o.x1, o.y1);
    }
};
bool meets(const Rc& a, const Rc& b, float gap)
{
    return a.x0 < b.x1 + gap && b.x0 < a.x1 + gap && a.y0 < b.y1 + gap && b.y0 < a.y1 + gap;
}

// The axes of the streets.
const V3 kAlong{std::cos(kTurn), 0, std::sin(kTurn)};
const V3 kAcross{-std::sin(kTurn), 0, std::cos(kTurn)};

struct Tower {
    V3    foot;
    float h = 0, hw = 0, hd = 0;
    float cut[4] = {0, .2f, .55f, 1};   // where it steps back, from the roof down
    // While it is built only what lies below `top` stands, and while it sinks what lies
    // below `low` is in the ground.
    float top = 0, low = 1;

    float girth(float f) const { return f < cut[1] ? .70f : f < cut[2] ? .85f : 1.f; }
    float corner() const { return hd / (hw + hd); }
    float high(float f) const { return h * (low - f); }   // above the ground
    V3    roof() const { return foot - V3{0, std::max(0.f, high(top)), 0}; }
    // On the two walls that can be seen: `a` runs from the left edge over the near
    // corner to the right one, `f` from the roof to the foot.
    V3 wall(float a, float f, float g) const
    {
        const float w = hw * g, d = hd * g, split = corner();
        const V3    k = foot - V3{0, high(f), 0} - kAlong * w - kAcross * d;
        return a < split ? k + kAcross * (2 * d * (1 - a / split))
                         : k + kAlong * (2 * w * (a - split) / (1 - split));
    }
    V3 wall(float a, float f) const { return wall(a, f, girth(f)); }
};

Tower towerAt(Key key, V3 foot, float h, float hw, float hd)
{
    Tower t;
    t.foot   = foot;
    t.h      = h;
    t.hw     = hw;
    t.hd     = hd;
    t.cut[1] = .14f + .10f * h01(key + 2);
    t.cut[2] = .46f + .18f * h01(key + 3);
    return t;
}

// The outline of a tower on the picture, in four parts from the roof down. Off the
// middle the perspective leans it outward.
struct Outline {
    Rc    body, part[4];
    float roofX = 0, footX = 0;
};
Outline outlineOf(const Tower& t, const View& v)
{
    static constexpr float kGirth[4] = {.85f, 1, 1, 1.2f};
    Outline                o;
    for (int e = 0; e < 4; ++e) {
        for (const float f : {e * .25f, (e + 1) * .25f}) {
            for (int k = 0; k < 4; ++k) {
                const V3 p = v.pix(t.foot - V3{0, t.h * (1 - f), 0} +
                                   kAlong * (t.hw * kGirth[e] * (k & 1 ? 1.f : -1.f)) +
                                   kAcross * (t.hd * kGirth[e] * (k & 2 ? 1.f : -1.f)));
                o.part[e].add(p.x, p.y);
            }
        }
        o.body.add(o.part[e]);
    }
    o.roofX = v.pix(t.roof()).x;
    o.footX = v.pix(t.foot).x;
    return o;
}

// What Place::v of a session holds, lengths as a share of the picture's width so
// that they do not depend on the scale.
enum { kFootX, kFootY, kHeight, kHalfW, kHalfD, kHue };

Tower towerOf(const Place& p, const View& v, float W)
{
    return towerAt(p.key, v.onGround(p.v[kFootX] * W, p.v[kFootY] * W), p.v[kHeight] * W,
                   p.v[kHalfW] * W, p.v[kHalfD] * W);
}

// ------------------------------------------------------------------- places

float widthOf(const Metrics& m, Font f, float size, const Text& t)
{
    float w = 0;
    Canvas::forEach(t.str(), [&](char32_t c) { w += m.advance(f, c); });
    return w * size;
}

// Something no board may lie on.
struct Block {
    Rc   r;
    int  owner = -1;      // the session
    bool text  = false;   // else a wall
    int  board = -1;
    float cover = 0;      // what it costs to lie on this wall
};

struct Spot {
    float x = 0, y = 0, cost = 0;
};

// What a board looks for: near the owner's axis at (x, y), `half` wide.
struct Search {
    float hw = 0, hh = 0;
    float x = 0, y = 0, half = 0;
    int   owner = -1, parent = -1;   // the session, and the board it hangs on
};

struct Plan {
    const LayoutTask& task;
    View              view;
    float             W, H, K;
    Sway              sway;
    Rc                room;   // for text
    Rc                stream;
    float             gap;

    Plan(const LayoutTask& t, float scale)
        : task(t), view(t.W / scale), W(t.W / scale), H(t.H / scale), K(scale)
    {
        const float u = view.unit, c = std::cos(kPitch), s = std::sin(kPitch);
        // The camera moves on the axes of the scene, which it looks at from above.
        sway = {kYaw, kNod, kTilt, kMoveX * u, (kMoveY * c + kMoveZ * s) * u,
                (kMoveY * s + kMoveZ * c) * u};

        // edgeSway() for each direction by itself. A turn around the upright axis
        // also rolls a picture that is seen from above.
        const float x = W / 2, y = H / 2, D = view.dist, roll = kYaw * s;
        const float mx = (x * x * kYaw + x * y * kNod + x * sway.z) / D + sway.x + y * roll;
        const float my = (x * y * kYaw + y * y * kNod + y * sway.z) / D + sway.y + x * roll;
        const float edge = 10 * t.ui / K;
        gap    = 11 * t.ui / K;
        room.x0 = -x + mx + edge;
        room.x1 = x - mx - edge;
        room.y0 = -y + my + edge;
        room.y1 = y - my - edge;
        stream  = {-1e6f, -1e6f, W * .25f + mx, -y + t.streamH() / K + my};
    }

    // Half the room a board or sign needs when it stands at camera depth z.
    std::pair<float, float> halfOf(float w, float h, float z, float tilt) const
    {
        Sway s = sway;
        s.tilt = tilt;
        Box b;
        reach(b, w * view.grow(z), h * view.grow(z), z, view.dist, W / 2, s);
        return {b.hw * (1 + b.bulge), b.hh + b.lean * H / 2};
    }
};

// The arm from an owner to a board at (x, y), as an area on the picture.
Rc armTo(const Search& q, float x, float y)
{
    if (std::fabs(x - q.x) > q.hw) {
        const float ay = std::clamp(q.y, y - q.hh * .7f, y + q.hh * .7f);
        return {std::min(q.x, x + q.hw), ay - 8, std::max(q.x, x - q.hw), ay + 8};
    }
    return {q.x - 8, std::min(q.y, y + q.hh), q.x + 8, std::max(q.y, y - q.hh)};
}

// The free place closest to the owner. For each height the walls and boards leave
// some gaps, and only the point of each gap closest to the owner has to be tried.
bool findSpot(const Plan& p, const Search& q, const std::vector<Block>& all, bool overWalls,
              Spot& out)
{
    constexpr float kStep = 18, kCrossing = 170;
    const float     x0 = p.room.x0 + q.hw, x1 = p.room.x1 - q.hw;
    const float     y0 = p.room.y0 + q.hh, y1 = p.room.y1 - q.hh;
    if (x0 > x1 || y0 > y1)
        return false;

    const auto counts = [&](const Block& b) { return b.text || !overWalls; };

    static thread_local std::vector<float>                   ys;
    static thread_local std::vector<std::pair<float, float>> shut;
    ys.clear();
    for (float y = y0; y <= y1; y += kStep)
        ys.push_back(y);
    for (const Block& b : all) {
        if (!b.text)
            continue;
        for (const float y : {b.r.y0 - p.gap - q.hh - .1f, b.r.y1 + p.gap + q.hh + .1f})
            if (y >= y0 && y <= y1)
                ys.push_back(y);
    }
    std::sort(ys.begin(), ys.end(), [&](float a, float b) {
        return std::fabs(a - q.y) < std::fabs(b - q.y);
    });

    out.cost   = 1e9f;
    bool found = false;
    for (const float y : ys) {
        const float dy   = std::fabs(y - q.y);
        const float high = 1.1f * std::max(0.f, dy - q.hh) + .06f * dy;
        if (high >= out.cost)
            break;

        shut.clear();
        const Rc line{-1e6f, y - q.hh, 1e6f, y + q.hh};
        if (meets(line, p.stream, 0))
            shut.emplace_back(-1e6f, p.stream.x1 + q.hw);
        for (const Block& b : all)
            if (counts(b) && meets(line, b.r, p.gap))
                shut.emplace_back(b.r.x0 - p.gap - q.hw, b.r.x1 + p.gap + q.hw);
        shut.emplace_back(x1, 1e7f);
        std::sort(shut.begin(), shut.end());

        float open = x0;
        for (const auto& [from, to] : shut) {
            if (from >= open) {
                const float x    = std::clamp(q.x, open, from);
                const float dx   = std::fabs(x - q.x);
                // Outwards of its owner a board has less of the city around it.
                const bool  outer = x * q.x > 0 && std::fabs(x) > std::fabs(q.x);
                float cost = high + std::max(0.f, dx - q.hw - q.half) + .04f * dx + (outer ? 14 : 0);
                if (cost < out.cost) {
                    const Rc arm = armTo(q, x, y), me{x - q.hw, y - q.hh, x + q.hw, y + q.hh};
                    for (const Block& b : all) {
                        const bool own = q.parent >= 0 ? b.board == q.parent
                                                       : b.owner == q.owner && !b.text;
                        if (!own && meets(arm, b.r, 0))
                            cost += kCrossing;
                        if (overWalls && !b.text && meets(me, b.r, 0))
                            cost += b.owner == q.owner ? b.cover : 2 * b.cover;
                    }
                    if (cost < out.cost) {
                        out   = {x, y, cost};
                        found = true;
                    }
                }
            }
            open = std::max(open, to);
        }
    }
    return found;
}

struct Site {
    Tower   t;
    Outline o;
    Rc      sign;      // with the room it needs
    float   x = 0, y = 0, z = 0;   // the middle of the sign, and its depth
    float   footX = 0, footY = 0;
};

// Where a tower that stands at (x, y) of the picture has its sign.
Site siteAt(const Plan& p, Key key, float x, float y, float h, float hw, float hd, float signW)
{
    Site s;
    s.footX = x;
    s.footY = y;
    s.t     = towerAt(key, p.view.onGround(x, y), h, hw, hd);
    s.o     = outlineOf(s.t, p.view);
    s.z     = toCam(s.t.roof()).z;

    const auto [w, hh] = p.halfOf(signW, kSignH, s.z, 0);
    s.x = std::clamp(s.o.roofX, p.room.x0 + w, std::max(p.room.x0 + w, p.room.x1 - w));
    s.y = s.o.body.y0 - 14 - kSignH / 2;
    s.sign = {s.x - w, s.y - hh, s.x + w, s.y + hh};
    return s;
}

// The sign has to be wide enough for the lines that a session may get later, since
// it stays as it is until the next layout.
float signWidth(const LayoutTask& task, const Session& s, float most)
{
    const float name = widthOf(task.metrics, Font::Head, kNameSize, s.name);
    const float line = widthOf(task.metrics, Font::Mono, kLineSize, stateLine(s, task.scene.madeMs));
    return std::clamp(std::max(name, line) + 34, std::min(300.f, most), most);
}

std::vector<std::pair<float, float>> slotsFor(std::size_t n, float W, float H, unsigned variant)
{
    std::vector<std::pair<float, float>> out;
    if (n == 1)
        return {{0.f, H * .33f}};
    if (n == 2)
        return {{W * .12f, H * .33f}, {-W * .30f, H * .37f}};

    // High towers at the back, the highest at the right where the stream does not
    // limit it, low ones in front. Rows are shifted against each other.
    const std::size_t        R = n < 6 ? 2 : 3;
    const std::vector<float> ys =
        R == 2 ? (variant & 8 ? std::vector<float>{.08f, .37f} : std::vector<float>{.13f, .39f})
               : (variant & 8 ? std::vector<float>{.08f, .27f, .435f}
                              : std::vector<float>{.045f, .225f, .425f});
    std::vector<std::vector<std::pair<float, float>>> rows(R);
    for (std::size_t r = 0; r < R; ++r) {
        const std::size_t count = n / R + (R - 1 - r < n % R ? 1 : 0);
        const float       wide  = W * .92f / count;
        for (std::size_t k = 0; k < count; ++k)
            rows[r].emplace_back((k + .5f) * wide - W * .46f + (r + 2 == R ? .21f : -.21f) * wide,
                                 H * (ys[r] + (k % 2 ? .014f : -.008f)));
    }
    out.push_back(rows[R - 2].back());
    rows[R - 2].pop_back();
    for (std::size_t r = 0; r < R; ++r) {
        if (rows[r].empty())
            continue;
        const auto by = static_cast<std::ptrdiff_t>((variant >> r) % rows[r].size());
        std::rotate(rows[r].begin(), rows[r].begin() + by, rows[r].end());
        out.insert(out.end(), rows[r].begin(), rows[r].end());
    }
    return out;
}

// Puts up all towers, as high as their signs leave room for. Returns that share of
// their full height, 0 when they do not fit at all.
float raise(const Plan& p, const std::vector<const Session*>& who, const std::vector<float>& signs,
           unsigned variant, std::vector<Site>& out)
{
    const std::size_t        n = who.size();
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return who[a]->calls.size() > who[b]->calls.size();
    });
    const auto  slots = slotsFor(n, p.W, p.H, variant);
    const float grand = (n < 3 ? 1.42f : n < 6 ? 1.18f : n < 10 ? 1.f : .88f) *
                        std::min(p.W / kWide, p.H / kTall);

    out.assign(n, {});
    for (float high = 1.12f; high > .22f; high *= .93f) {
        // Low towers are slimmer too, or they would turn into sheds.
        const float girth = grand * std::min(1.f, .45f + .6f * high);
        bool        all   = true;
        for (std::size_t k = 0; k < n && all; ++k) {
            const Session& s = *who[order[k]];
            // From some 200 calls on it grows more slowly.
            const float root = std::sqrt(static_cast<float>(s.calls.size()));
            const float c    = root < 14 ? root : 14 + (root - 14) * .4f;
            const float h    = (230 + 60 * c) * grand * high;
            const float hw   = (78 + 2.4f * c + 14 * h01(s.key)) * girth;
            const float hd   = (70 + 2.2f * c + 14 * h01(s.key + 1)) * girth;

            bool ok = false;
            for (int d = 0; d < 41 && !ok; ++d) {
                const float x = slots[k].first + (d % 2 ? 1.f : -1.f) * ((d + 1) / 2) * 24 * p.view.unit;
                const Site  q = siteAt(p, s.key, x, slots[k].second, h, hw, hd, signs[order[k]]);
                const float edge = p.W / 2 - 14 - kMoveX * p.view.unit;
                ok = q.o.body.x0 > -edge && q.o.body.x1 < edge &&
                     q.sign.y0 >= p.room.y0 && q.sign.y1 <= p.room.y1 && !meets(q.sign, p.stream, 0);
                for (std::size_t j = 0; j < k && ok; ++j) {
                    const Site& o = out[order[j]];
                    ok = !meets(q.sign, o.sign, p.gap) && !meets(q.sign, o.o.body, 4) &&
                         !meets(q.o.body, o.sign, 4) && !meets(q.o.body, o.o.body, 0);
                }
                if (ok || d == 0)
                    out[order[k]] = q;
            }
            all = ok;
        }
        if (all)
            return high;
    }
    return 0;
}

std::vector<Block> blocksOf(const std::vector<Site>& sites)
{
    std::vector<Block> out;
    for (std::size_t i = 0; i < sites.size(); ++i) {
        out.push_back({sites[i].sign, static_cast<int>(i), true});
        // The newest windows are at the top.
        for (int e = 0; e < 4; ++e)
            out.push_back({sites[i].o.part[e], static_cast<int>(i), false, -1, e < 2 ? 200.f : 70.f});
    }
    return out;
}

// Boards stand closer to the picture plane than their towers. The camera then
// moves them less against each other, and they need less room.
float boardDepth(const Site& s) { return .3f * toCam(s.t.foot).z; }

struct Board {
    int   site = 0, parent = -1;   // the board it hangs on
    float z = 0, hw = 0, hh = 0;
    Spot  at;
    bool  fixed = false;
};

Search searchFor(const std::vector<Site>& sites, const std::vector<Board>& boards, const Board& b,
                 PanelKind kind)
{
    Search q;
    q.hw    = b.hw;
    q.hh    = b.hh;
    q.owner = b.site;
    if (b.parent >= 0) {
        const Board& up = boards[static_cast<std::size_t>(b.parent)];
        q.parent        = b.parent;
        q.x             = up.at.x;
        q.y             = up.at.y;
        q.half          = up.hw;
        return q;
    }
    const Outline& o = sites[static_cast<std::size_t>(b.site)].o;
    q.x              = (o.footX + o.roofX) / 2;
    q.y    = o.body.y0 + (o.body.y1 - o.body.y0) * (kind == PanelKind::Terminal ? .35f : .62f);
    q.half = (o.body.x1 - o.body.x0) / 2;
    return q;
}

// Finds a place for each board that has none, in the given order. Stops when it
// gets worse than `most`. False when one found none.
bool hang(const Plan& p, const std::vector<Site>& sites, const std::vector<std::size_t>& order,
          bool overWalls, float most, std::vector<Block> blocks, std::vector<Board>& boards,
          float& score)
{
    const auto put = [&](std::size_t j) {
        const Board& b = boards[j];
        blocks.push_back({{b.at.x - b.hw, b.at.y - b.hh, b.at.x + b.hw, b.at.y + b.hh},
                          b.site, true, static_cast<int>(j)});
    };
    for (std::size_t j = 0; j < boards.size(); ++j)
        if (boards[j].fixed)
            put(j);
    score = 0;
    for (const std::size_t j : order) {
        if (boards[j].fixed)
            continue;
        const PanelKind kind = p.task.wanted[j].kind;
        const Search    q    = searchFor(sites, boards, boards[j], kind);
        if (!findSpot(p, q, blocks, false, boards[j].at) &&
            !(overWalls && findSpot(p, q, blocks, true, boards[j].at)))
            return false;
        const float c = boards[j].at.cost;
        score += c * c * (kind == PanelKind::Terminal ? 1.f : .7f);
        if (score > most)
            return false;
        put(j);
    }
    return true;
}

// The largest first, and what hangs on another board after that one.
std::vector<std::size_t> orderOf(const LayoutTask& task, const std::vector<Board>& boards,
                                 unsigned trial)
{
    std::vector<std::pair<int, float>> key;
    for (std::size_t j = 0; j < boards.size(); ++j) {
        int level = 0;
        for (int k = boards[j].parent; k >= 0 && level < 20;
             k = boards[static_cast<std::size_t>(k)].parent)
            ++level;
        const Wanted& w = task.wanted[j];
        key.emplace_back(level, -w.w * w.h * (trial ? .5f + h01(w.key + trial * 977) : 1.f));
    }
    std::vector<std::size_t> order(boards.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return key[a] < key[b]; });
    return order;
}

// The board of the subagent that a tool or another subagent belongs to.
int parentOf(const LayoutTask& task, const Wanted& w)
{
    if (w.agent < 0)
        return -1;
    for (std::size_t j = 0; j < task.wanted.size(); ++j)
        if (task.wanted[j].kind == PanelKind::Agent && task.wanted[j].index == w.agent)
            return task.wanted[j].key == w.key ? -1 : static_cast<int>(j);
    return -1;
}

// The board that hangs furthest from its owner may choose first, for as long as
// that makes the whole better.
void settle(const Plan& p, const std::vector<Site>& sites, std::vector<std::size_t> order,
            float best, std::vector<Board>& boards)
{
    const std::vector<Block> blocks = blocksOf(sites);
    std::size_t              rank   = 0;
    for (int k = 0; k < 60 && rank < std::min<std::size_t>(boards.size(), 12); ++k) {
        std::vector<std::size_t> apart = order;
        std::stable_sort(apart.begin(), apart.end(), [&](std::size_t a, std::size_t b) {
            return boards[a].at.cost > boards[b].at.cost;
        });
        std::vector<std::size_t> next = order;
        for (int j = static_cast<int>(apart[rank]); j >= 0; j = boards[static_cast<std::size_t>(j)].parent) {
            const auto it = std::find(next.begin(), next.end(), static_cast<std::size_t>(j));
            std::rotate(next.begin(), it, it + 1);
        }
        std::vector<Board> b     = boards;
        float              score = 0;
        if (hang(p, sites, next, p.task.atFloor, best, blocks, b, score) && score < best * .998f) {
            best   = score;
            boards = b;
            order  = next;
            rank   = 0;
        } else {
            ++rank;
        }
    }
}

Key labelKey(const Scene& s, const Conflict& c)
{
    const Key a = s.sessions[static_cast<std::size_t>(c.a)].key;
    const Key b = s.sessions[static_cast<std::size_t>(c.b)].key;
    return keyOf(c.name.str()) ^ (std::min(a, b) * 31 + std::max(a, b) * 17 + c.sameFile);
}

// The names of shared files get what is left. They are kept among the panels, so
// that they glide with everything else.
void label(const Plan& p, const std::vector<Site>& sites, std::vector<Block> blocks, Layout& out)
{
    const Scene& scene = p.task.scene;
    const auto   site  = [&](int session) -> const Site* {
        const auto it = std::find(p.task.sessions.begin(), p.task.sessions.end(), session);
        return it == p.task.sessions.end()
                   ? nullptr
                   : &sites[static_cast<std::size_t>(it - p.task.sessions.begin())];
    };
    for (const Conflict& c : scene.conflicts) {
        const Site *a = site(c.a), *b = site(c.b);
        const Key   key = labelKey(scene, c);
        if (out.panel(key))
            continue;
        // One of the two is on its way out: the name stays where it is until that is over.
        const auto   leaves = [&](int i) { return scene.sessions[static_cast<std::size_t>(i)].life.goneMs != 0; };
        const Place* stays  = p.task.previous ? p.task.previous->panel(key) : nullptr;
        if (stays && (leaves(c.a) || leaves(c.b))) {
            blocks.push_back({{stays->x - stays->hw, stays->y - stays->hh, stays->x + stays->hw,
                               stays->y + stays->hh}, -1, true});
            out.panels.push_back(*stays);
            continue;
        }
        if (!a || !b)
            continue;
        Place q;
        q.key = key;
        q.w   = std::min(280.f, widthOf(p.task.metrics, Font::Mono, kLineSize, c.name)) + 20;
        q.h   = 26;
        std::tie(q.hw, q.hh) = p.halfOf(q.w, q.h, 0, 0);

        const Place* old = p.task.previous ? p.task.previous->panel(key) : nullptr;
        Spot         at;
        Search       want;
        want.hw = q.hw;
        want.hh = q.hh;
        want.x  = (a->o.roofX + b->o.roofX) / 2;
        want.y  = (a->o.body.y0 + b->o.body.y0) / 2 + 120 * p.view.unit;
        const auto free = [&](const Place& o) {
            const Rc me{o.x - q.hw, o.y - q.hh, o.x + q.hw, o.y + q.hh};
            return std::none_of(blocks.begin(), blocks.end(), [&](const Block& k) {
                return k.text && meets(me, k.r, 0);
            });
        };
        if (old && free(*old))
            at = {old->x, old->y, 0};
        else if (!findSpot(p, want, blocks, false, at) && !findSpot(p, want, blocks, true, at))
            continue;
        q.x = at.x;
        q.y = at.y;
        blocks.push_back({{q.x - q.hw, q.y - q.hh, q.x + q.hw, q.y + q.hh}, -1, true});
        out.panels.push_back(q);
    }
}

bool layout(LayoutTask& task, Layout& out)
{
    const std::size_t n = task.sessions.size();
    if (n == 0) {
        out.scale = task.fitScale(1, .5f, 1.35f);
        return true;
    }

    std::vector<const Session*> who;
    for (const int i : task.sessions)
        who.push_back(&task.scene.sessions[static_cast<std::size_t>(i)]);

    // The towers take room as well, and that part does not shrink with the scale.
    float area = 0;
    for (const Wanted& w : task.wanted)
        area += (w.w + 60) * (w.h + 40);
    area += 45'000.f * n;
    out.scale = task.previous ? task.previous->scale
                              : task.fitScale(area, n < 3 ? .34f : .56f, n < 3 ? 1.55f : 1.2f);
    const Plan p(task, out.scale);

    const float        across = (p.room.x1 - p.room.x0) / (n < 6 ? 3.f : (n + 2) / 3.f);
    const float        most   = std::clamp(across * .92f, 210.f, n < 10 ? 440.f : 370.f);
    std::vector<float> signs;
    for (const Session* s : who)
        signs.push_back(signWidth(task, *s, most));

    std::vector<Board> empty;
    for (const Wanted& w : task.wanted) {
        Board b;
        b.site = static_cast<int>(std::find(task.sessions.begin(), task.sessions.end(), w.session) -
                                  task.sessions.begin());
        b.parent = parentOf(task, w);
        empty.push_back(b);
    }
    const auto measure = [&](const std::vector<Site>& sites, std::vector<Board>& boards) {
        for (std::size_t j = 0; j < boards.size(); ++j) {
            const Wanted& w = task.wanted[j];
            Board&        b = boards[j];
            const Place*  o = task.kept(w);
            b.z     = o ? o->z : boardDepth(sites[static_cast<std::size_t>(b.site)]);
            b.fixed = o != nullptr;
            if (o)
                b.at = {o->x, o->y, 0};
            std::tie(b.hw, b.hh) = p.halfOf(w.w, w.h, b.z, kTilt);
        }
    };

    std::vector<Site>  sites;
    std::vector<Board> boards;
    bool               fits = false;
    if (task.previous) {
        for (std::size_t i = 0; i < n; ++i) {
            const Place& o = *task.previous->session(who[i]->key);
            signs[i]       = o.w;
            sites.push_back(siteAt(p, o.key, o.v[kFootX] * p.W, o.v[kFootY] * p.W,
                                   o.v[kHeight] * p.W, o.v[kHalfW] * p.W, o.v[kHalfD] * p.W, o.w));
        }
        boards = empty;
        measure(sites, boards);
        float score = 0;
        fits = hang(p, sites, orderOf(task, boards, 0), true, 1e30f, blocksOf(sites), boards, score);
    } else {
        // Of several arrangements the one that keeps boards closest to their towers.
        // Walls are only covered when the text cannot get any smaller.
        float                    best = 1e30f, base = 0, tall = 0;
        std::vector<std::size_t> order;
        for (unsigned variant = 0; variant < (n < 3 ? 1u : n < 10 ? 16u : 8u); ++variant) {
            std::vector<Site> s;
            const float       high = raise(p, who, signs, variant, s);
            if (sites.empty()) {
                sites  = s;
                boards = empty;
                measure(sites, boards);
            }
            if (high <= 0)
                continue;
            // High towers count as well.
            const float low = 90'000.f * n * std::max(0.f, 1 - high);
            if (low >= best)
                continue;
            const std::vector<Block> blocks = blocksOf(s);
            for (unsigned trial = 0; trial < 4; ++trial) {
                std::vector<Board> b = empty;
                measure(s, b);
                float                          score = 0;
                const std::vector<std::size_t> o     = orderOf(task, b, trial);
                if (!hang(p, s, o, task.atFloor, best - low, blocks, b, score))
                    continue;
                best   = score + low;
                base   = low;
                tall   = high;
                order  = o;
                sites  = s;
                boards = b;
                fits   = true;
            }
        }
        if (fits)
            settle(p, sites, order, best - base, boards);

        // Large boards far away from low towers are no city. Smaller text comes first.
        float away = 0;
        for (const Board& b : boards)
            away += b.at.cost / boards.size();
        if (n > 2 && !task.atFloor && (tall < .85f || away > 170))
            fits = false;
    }

    // Neighbors have different colors.
    std::vector<std::size_t> byX(n);
    std::iota(byX.begin(), byX.end(), std::size_t{0});
    std::stable_sort(byX.begin(), byX.end(), [&](std::size_t a, std::size_t b) {
        return sites[a].footX < sites[b].footX;
    });
    std::vector<float> hue(n);
    for (std::size_t k = 0; k < n; ++k)
        hue[byX[k]] = k % 2 ? 1.f : 0.f;

    for (std::size_t i = 0; i < n; ++i) {
        const Site& s = sites[i];
        Place       q;
        q.key = who[i]->key;
        q.x   = s.x;
        q.y   = s.y;
        q.z   = s.z;
        q.w   = signs[i];
        q.h   = kSignH;
        q.hw  = (s.sign.x1 - s.sign.x0) / 2;
        q.hh  = (s.sign.y1 - s.sign.y0) / 2;
        q.v[kFootX]  = s.footX / p.W;
        q.v[kFootY]  = s.footY / p.W;
        q.v[kHeight] = s.t.h / p.W;
        q.v[kHalfW]  = s.t.hw / p.W;
        q.v[kHalfD]  = s.t.hd / p.W;
        q.v[kHue]    = hue[i];
        if (task.previous)
            q = *task.previous->session(q.key);
        out.sessions.push_back(q);
    }
    std::vector<Block> blocks = blocksOf(sites);
    for (std::size_t j = 0; j < boards.size(); ++j) {
        const Board& b = boards[j];
        Place        q = placeFor(task.wanted[j]);
        q.x            = b.at.x;
        q.y            = b.at.y;
        q.z            = b.z;
        q.hw           = b.hw;
        q.hh           = b.hh;
        out.panels.push_back(q);
        blocks.push_back({{q.x - q.hw, q.y - q.hh, q.x + q.hw, q.y + q.hh}, b.site, true});
    }
    if (fits)
        label(p, sites, blocks, out);
    return fits;
}

// ------------------------------------------------------------------ session

float sq(float x) { return x * x; }

// How a storey is lit: one state, or a blend of two while a change runs through the
// tower.
struct Lighting {
    float light = 0;                        // of its neon
    float power = 0;                        // what it throws on the city
    float need = 0, await = 0, work = 0;    // which state it is
};
Lighting lightingOf(State q, float busy)
{
    switch (q) {
    case State::Working: return {.85f, busy, 0, 0, 1};
    case State::NeedsYou: return {.95f, .42f, 1, 0, 0};
    case State::Awaiting: return {.48f, .30f, 0, 1, 0};
    default: return {.22f, .16f, 0, 0, 0};
    }
}
Lighting mix(const Lighting& a, const Lighting& b, float u)
{
    const auto m = [u](float x, float y) { return x + (y - x) * u; };
    return {m(a.light, b.light), m(a.power, b.power), m(a.need, b.need), m(a.await, b.await),
            m(a.work, b.work)};
}

// Light that runs through the storeys of a tower. `way` is 1 on the way down and -1 on
// the way up: its tail is behind it.
struct Band {
    float at = 0, width = .05f, way = -1;
    Col   c;
};

// Everything an event does to a tower goes storey by storey, `f` from the roof to the
// foot as in Tower. Ages are in seconds, below 0 for what has not happened.
struct Home {
    const Session* s     = nullptr;
    const Place*   place = nullptr;
    Tower          t;
    Outline        o;
    float          there = 0;   // whether it stands at all
    float          room  = 0;   // how far the city has made way for it
    float          power = 0;   // how much light it throws on the city
    float          level = 1;   // of all its light, when what is quiet is dimmed
    float          need = 0, work = 0;   // of the whole tower
    Col            hue;         // its own color
    Col            col;         // red while it needs you

    enum class Turn { None, Up, Down };
    Lighting before, after;
    Turn     turn = Turn::None;   // which way the change runs
    float    turned = 9;          // how far it has come, 1 is the other end

    float born = -1, gone = -1, needs = -1, wake = -1, compact = -1;
    float bornRoom = 1, goneRoom = 1, needsRoom = 1, wakeRoom = 1, compactRoom = 1;
    float drained = 0;            // a message pulls the light up from the foot
    float card = 1, sign = 1;     // its boards, its name
    float flare = 0;              // of the sign on the roof
    float beat = 0;               // of the red light
    float lobby = 0;              // light at the foot
    float roof = 0;               // light around the edge of the roof
    std::vector<Band> bands;

    float share(float f) const
    {
        switch (turn) {
        case Turn::Up: return sat((turned * 1.1f - (1 - f)) / .07f);
        case Turn::Down: return sat((turned * 1.15f - f) / .14f);
        default: return 1;
        }
    }
    Lighting at(float f) const { return mix(before, after, share(f)); }
    // Whether there is power in a storey.
    float on(float f) const
    {
        const float up = 1 - f;
        float       k  = 1;
        if (born >= 0)
            k *= sat((1.25f * (born - 1.62f) / .5f - up) / .08f);
        if (gone >= 0)
            k *= sat((f - failed()) / .025f);
        if (needs >= 0 && needs < 1)
            k *= std::max(.03f, share(f));
        if (drained > 0)
            k *= 1 - drained * .8f * sat((drained * 1.05f - up) / .10f);
        if (compact >= 1.5f)
            k *= .10f + .90f * sat((1.25f * (compact - 1.55f) / 1.3f - up) / .10f);
        return k;
    }
    // How far down the power has failed.
    float failed() const { return 1.08f * std::pow(sat((gone - .28f) / 1.1f), 1.35f) - .03f; }
    Col   glowAt(float f) const
    {
        Col c;
        for (const Band& b : bands) {
            const float d = (f - b.at) * b.way;   // above 0 is ahead of it
            const float k = d > 0 ? std::exp(-sq(d / b.width)) : std::exp(d / (b.width * 3.2f));
            if (k > .01f)
                c = c + b.c * k;
        }
        return c;
    }
};

constexpr float kBuildFrom = .30f, kBuildFor = 1.25f;
constexpr int   kLifts = 8;
// When a new tower is lifted by one more part. Each time sooner than the last.
float liftAt(int k) { return kBuildFrom + kBuildFor * std::pow(static_cast<float>(k) / kLifts, .62f); }

float ageOf(const Frame& f, std::int64_t atMs)
{
    return static_cast<float>(std::min<std::int64_t>(sinceSeen(f.scene, atMs, f.now), 1'000'000'000)) / 1000;
}

Home homeOf(const Frame& f, const View& v, int index, const Place& p, const std::vector<Beat>& all)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(index)];
    Home           h;
    h.s     = &s;
    h.place = &p;
    h.level = f.level(index);
    h.there = h.room = 1;
    h.t     = towerOf(p, v, f.W);
    h.o     = outlineOf(h.t, v);
    h.hue   = mix(kMagenta, kBlue, p.v[kHue]);
    const Col hot = mix(h.hue, kPale, .45f);

    const float busy  = .55f + .45f * std::min(1.f, s.calls.size() / 120.f);
    const float since = ageOf(f, s.stateMs);
    h.before = lightingOf(s.before, busy);
    h.after  = lightingOf(s.state, busy);

    const auto took = [](const Beat* b) { return b ? b->room : 1.f; };
    if (s.state == State::NeedsYou) {
        // One that has to wait for another big moment has not begun yet.
        const Beat* b = newest(all, EventKind::SessionWaits, index);
        h.needs       = b ? b->age : since < 2 ? -1 : 1e6f;
        h.needsRoom   = took(b);
        h.turn        = Home::Turn::Up;
        h.turned      = h.needs < 0 ? 0 : h.needs > 9 ? 9 : 1.1f * ease((h.needs - .15f) / .75f);
        if (h.needs > .15f && h.turned < 1)
            h.bands.push_back({1 - h.turned, .035f, -1, kSignRed * (1.1f * h.needsRoom)});
    } else if (s.before == State::NeedsYou && since < 4) {
        const Beat* b = newest(all, EventKind::SessionWakes, index);
        h.wake        = b ? b->age : since;
        h.wakeRoom    = took(b);
        h.needs       = 1e6f;
        h.turn        = Home::Turn::Up;
        h.turned      = 1.1f * out3(h.wake / 1.25f);
        if (h.turned < 1.08f)
            h.bands.push_back({1 - h.turned, .05f, -1, hot * (1.3f * h.wakeRoom)});
    } else if (since < 4) {
        // The day is over: somebody goes from floor to floor and turns down the light.
        const bool rests = s.state != State::Working;
        h.turn           = rests ? Home::Turn::Down : Home::Turn::Up;
        h.turned         = 1.1f * ease(since / (rests ? 1.5f : .8f));
        if (h.turned < 1.08f)
            h.bands.push_back({rests ? h.turned : 1 - h.turned, .03f, rests ? 1.f : -1.f,
                               h.hue * (rests ? .35f : .8f)});
    }
    if (h.needs >= .9f && h.wake < .3f) {
        const float a = h.needs - .9f;
        h.beat        = (hit(a, .03f, 3) + .85f * hit(a - .62f, .03f, 3)) * 1.3f * h.needsRoom;
        if (a > 1.8f)
            h.beat += .5f * hit(static_cast<float>(std::fmod(a > 1e5f ? f.t + h01(s.key) * 2.5 : a - 1.8, 2.5)),
                                .22f, 1.5f);
    }

    if (const Beat* b = newest(all, EventKind::SessionAppears, index); b && b->age < 5) {
        const float a = h.born = b->age;
        h.bornRoom    = b->room;
        h.room        = ease(a / .35f);
        float up = 0;
        for (int k = 0; k < kLifts; ++k) {
            const float x = a - liftAt(k);
            up += out3(x / .10f) / kLifts;
        }
        // The jolts are in the movement and the sparks. The light on the crown only swells:
        // a flash for each lift would flicker in one place.
        h.roof  = std::max(h.roof, (.22f + .23f * sat(a / 1.62f)) * ease((a - .2f) / .3f) *
                                       (1 - ease((a - 1.62f) / .5f)) * b->room);
        h.t.top = 1 - up;
        if (up < 1 || a < 1.62f)
            h.bands.push_back({h.t.top, .05f, -1, hot * (.45f + .55f * h.roof)});
        h.lobby += 1.5f * hit(a, .05f, 2.2f) * b->room;
        const float x = a - 1.62f;
        if (x >= 0 && x < .6f)
            h.bands.push_back({1 - x / .45f, .07f, -1, hot * (1.5f * b->room)});
        // Its name comes last, and not at the first try.
        const float y = a - 2.0f;
        h.sign  = y < 0 ? 0 : y < .05f ? .8f : y < .13f ? .25f : 1;
        h.flare = 1.1f * hit(y - .13f, .03f, 4) * b->room;
        h.card  = sat((a - 2.3f) / .4f);
    }
    if (s.life.goneMs) {
        const Beat* b = newest(all, EventKind::SessionEnds, index);
        const float a = h.gone = std::max(0.f, static_cast<float>(f.now - s.life.goneMs) / 1000);
        h.goneRoom    = took(b);
        h.card        = 1 - sat(a / .38f);
        h.sign        = a < .20f ? 1 : a < .27f ? .2f : a < .36f ? .9f : 0;
        if (a > .28f && a < 1.45f)
            h.bands.push_back({h.failed(), .02f, 1, hot * (.8f * h.goneRoom)});
        h.lobby += 1.7f * hit(a - 1.4f, .03f, 5) * h.goneRoom;
        h.t.low = 1 - ease((a - 1.5f) / 2.1f);
        h.there = 1 - ease((a - 3.2f) / .5f);
        h.room  = 1 - ease((a - 2.5f) / 1.4f);
    }
    if (const Beat* b = newest(all, EventKind::SessionCompacts, index); b && b->age < 5) {
        const float a = h.compact = b->age;
        h.compactRoom = b->room;
        h.lobby += (.9f * ease(a / .7f) * (1 - ease((a - 1.5f) / .5f)) + hit(a - .75f, .04f, 5)) * b->room;
        if (a >= 1.55f && a < 3)
            h.bands.push_back({1 - (a - 1.55f) / 1.3f, .06f, -1, hot * (1.1f * b->room)});
    }

    // Calls strike the roof from below, results fall down the lift shaft.
    for (const Beat& b : all) {
        if (b.session != index || h.gone > .28f || (h.born >= 0 && h.born < 1.7f))
            continue;
        const float a = b.age - (b.agent >= 0 ? .18f : 0), k = b.room * b.flash;
        if (b.kind == EventKind::CallStarts && a >= 0 && a < 1.2f) {
            const float u = a / .22f;
            if (u < 1.6f)
                h.bands.push_back({1 - u, .06f, -1, hot * (.80f * k * (b.agent < 0 ? 1.f : .6f))});
            h.flare += .55f * hit(a - .18f, .04f, 5) * k;
            h.lobby += .5f * hit(a, .03f, 8) * k;
        } else if (b.kind == EventKind::ResultArrives && a < .8f) {
            h.lobby += .7f * hit(a - .4f, .03f, 7) * k;
        } else if (b.kind == EventKind::AgentFinishes && b.age > 1.05f && b.age < 2.6f) {
            // The craft has landed.
            const float x = b.age - 1.05f;
            h.roof = std::max(h.roof, 1.2f * hit(x, .04f, 2.6f) * b.room);
            if (x < .7f)
                h.bands.push_back({x / .5f, .05f, 1, hot * (.8f * b.room)});
        } else if (b.kind == EventKind::AgentBorn && b.age < 1) {
            h.roof = std::max(h.roof, .8f * hit(b.age, .06f, 4) * b.room);
        }
    }
    h.flare = std::min(h.flare, 1.2f);
    h.lobby = std::min(h.lobby, 2.f);

    float power = 0;
    for (const float x : {.1f, .5f, .9f}) {
        const Lighting q = h.at(x);
        const float    k = h.on(x) / 3;
        power += q.power * k;
        h.need += q.need / 3;
        h.work += q.work / 3;
    }
    h.power = h.there * (power * h.t.low + .30f * h.lobby + (h.need > 0 ? .5f * h.beat : 0));
    h.col   = mix(h.hue, kBeacon, h.need);
    return h;
}

// Light that runs along the streets, away from the foot of a tower: around every block
// and into every alley, so what it draws is the city and not a circle.
struct Surge {
    V3    at;
    Col   c;
    float age = 0, power = 1;
    float level = 1;   // that of its tower, all of it for a message

    float front(float unit) const { return 2100 * unit * (1 - std::exp(-age * 1.15f)); }
    float lightAt(V3 p, float unit) const
    {
        const V3    d    = p - at;
        const float way  = std::fabs(d.x * kAlong.x + d.z * kAlong.z) + std::fabs(d.x * kAcross.x + d.z * kAcross.z);
        const float x    = (front(unit) - way) / unit;   // above 0: it has passed
        const float edge = x < 0 ? std::exp(-sq(x / 60)) : std::exp(-x / 260);
        return power * edge * std::exp(-age * 1.5f);
    }
};
constexpr std::size_t kMostSurges = 6;

std::vector<Surge> surgesOf(const std::vector<Home>& homes, const std::vector<Beat>& all)
{
    std::vector<Surge> out;
    const auto         add = [&](const Home& h, float age, float power, Col c, bool message = false) {
        if (age >= 0 && age < 2.6f && power > .05f)
            out.push_back({h.t.foot, c, age, power, message ? 1.f : h.level});
    };
    for (const Home& h : homes) {
        if (!h.s)
            continue;
        const Col hot = mix(h.hue, kPale, .25f);
        if (h.born >= 0) {
            add(h, h.born, .5f * h.bornRoom, h.hue);
            add(h, h.born - 1.62f, h.bornRoom, hot);
        }
        if (h.gone >= 0)
            add(h, h.gone - 1.4f, .7f * h.goneRoom, h.hue);
        if (h.needs >= .9f && h.wake < 0) {
            add(h, h.needs - .9f, .9f * h.needsRoom, kBeacon);
            add(h, h.needs - 1.52f, .7f * h.needsRoom, kBeacon);
        }
        if (h.wake >= 0)
            add(h, h.wake, .8f * h.wakeRoom, hot);
        if (h.compact >= 1.55f)
            add(h, h.compact - 1.55f, .55f * h.compactRoom, h.hue);
    }
    for (const Beat& b : all)
        if (b.kind == EventKind::MessageLands && homes[static_cast<std::size_t>(b.session)].s)
            add(homes[static_cast<std::size_t>(b.session)], b.age, 1.1f * b.room, kComet, true);
    const auto left = [](const Surge& q) { return q.power * std::exp(-q.age * 1.5f); };
    std::stable_sort(out.begin(), out.end(), [&](const Surge& a, const Surge& b) { return left(a) > left(b); });
    if (out.size() > kMostSurges)
        out.resize(kMostSurges);
    return out;
}

// An upright box on the axes of the streets: two walls and the roof. `y0` is its
// lower edge. `low` and `high` are the light at the foot and at the top.
void block(Canvas& g, V3 c, float hw, float hd, float y0, float y1, Col left, Col right, Col roof,
           float low, float high, float occ)
{
    V3 f = c - kAlong * hw - kAcross * hd;
    f.y  = y1;
    const V3 along = kAlong * (2 * hw), across = kAcross * (2 * hd), down{0, y0 - y1, 0};
    g.quad(f + across, across * -1.f, down, left, high, high * 1.25f, low, low, occ);
    g.quad(f, along, down, right, high * 1.25f, high, low, low, occ);
    g.quad(f, along, across, roof, 1.2f, .8f, .8f, .5f, occ);
}

// Draws on a tower or on its reflection in the wet street.
struct Pen {
    Canvas&     g;
    const Home& h;
    float       ground = 0;
    float       sink   = 1;      // how fast the reflection loses its light
    bool        mirror = false;

    V3    at(V3 p) const { return mirror ? V3{p.x, 2 * ground - p.y, p.z} : p; }
    V3    down(float d) const { return {0, mirror ? -d : d, 0}; }
    float light(float f) const
    {
        return mirror ? .22f * std::exp(-h.t.high(f) / sink) : 1.f;
    }
    // Only the part that stands above the ground and is built already.
    void line(float a0, float f0, float a1, float f1, float girth, float w, Col c, float dash = 0,
              float k0 = 1, float k1 = 1) const
    {
        if (f1 <= f0 ? f0 < h.t.top || f0 > h.t.low : f1 <= h.t.top || f0 >= h.t.low)
            return;
        f0 = std::max(f0, h.t.top);
        f1 = std::min(std::max(f0, f1), h.t.low);
        g.line(at(h.t.wall(a0, f0, girth)), at(h.t.wall(a1, f1, girth)), w, w, c, k0 * light(f0),
               k1 * light(f1), dash);
    }
};

// One window for each call, in the storey of its minute. The storeys sink as the
// minutes pass.
constexpr float kStorey = 1 / 61.f;

struct Pane {
    float a0 = 0, a1 = 0;   // along the walls
};
Pane paneAt(const Tower& t, std::int64_t minute, int index, int inMinute)
{
    int C = 12;
    while (C < inMinute && C < 96)
        C *= 2;
    const float split = t.corner();
    const int   L     = std::clamp(static_cast<int>(std::lround(C * split)), 1, C - 1);
    const int   start = static_cast<int>(hashOf(static_cast<std::uint64_t>(minute)) % C);
    const int   slot  = (start + index * 5) % C;
    if (slot < L)
        return {split * (slot + .14f) / L, split * (slot + .86f) / L};
    return {split + (1 - split) * (slot - L + .14f) / (C - L),
            split + (1 - split) * (slot - L + .86f) / (C - L)};
}

void windows(const Frame& f, const Pen& p, int& room)
{
    const Home&  h   = p.h;
    const Tower& t   = h.t;
    const auto&  v   = h.s->calls;
    const double min = f.now / 60000.0;
    const Col    tired = mix(Col{.55f, .24f, .30f}, kPale, .15f);

    // The newest first, so that a limit takes the oldest.
    for (std::size_t end = v.size(); end > 0;) {
        const std::int64_t m = v[end - 1] / 60000;
        std::size_t        k = end;
        while (k > 0 && v[k - 1] / 60000 == m)
            --k;
        const std::size_t from = k, to = std::exchange(end, k);
        const float       at   = static_cast<float>(min - static_cast<double>(m)) * kStorey;
        if (at > .985f)
            break;
        // A compaction drops them through the floors, the lowest first.
        const float y0    = std::max(at, .006f);
        const float drop  = h.compact < 0 || h.compact > 1.55f ? 0 : in3((h.compact - .28f * (1 - y0)) / .45f);
        const float y     = y0 + (.95f - y0) * drop;
        if (y < t.top || y > t.low)
            continue;
        const Lighting q0    = h.at(y0);
        const float    shine = p.light(y) * std::min(1.f, (.985f - y0) / kStorey) * h.there * (1 - sq(drop));
        const float    power = shine * h.on(y0);
        const Col      run   = h.glowAt(y) * (.8f * shine);
        if (power < .012f && run.r + run.g + run.b < .03f)
            continue;
        const float girth = t.girth(y);
        for (std::size_t i = from; i < to; ++i) {
            if (v[i] > f.now)
                break;
            if (room-- <= 0)
                return;
            Pane        a    = paneAt(t, m, static_cast<int>(i - from), static_cast<int>(to - from));
            const float left = std::pow(std::clamp(1 - (f.now - v[i]) / 3'600'000.f, 0.f, 1.f), 2.2f);
            const float seen = ageOf(f, v[i]);
            // A new one is thrown open: at once, wider than it is, then it settles.
            const float slam = seen < 4 ? hit(seen, .04f, 1.5f) : 0;
            if (seen < .3f) {
                const float wide = .9f * (a.a1 - a.a0) * (1 - out3(seen / .3f));
                const float lo = a.a0 < t.corner() ? 0 : t.corner(), hi = a.a0 < t.corner() ? t.corner() : 1;
                a = {std::max(lo, a.a0 - wide), std::min(hi, a.a1 + wide)};
            }

            const float lit = q0.work * (.26f + .95f * left) + q0.await * (.17f + .50f * left) +
                              std::max(0.f, 1 - q0.work - q0.await - q0.need) * (.10f + .25f * left);
            Col c = mix(h.hue, kPale, .07f + .73f * left * left * left) *
                        (lit + 1.5f * slam * (1 - q0.need)) +
                    tired * (q0.need * (.10f + .26f * left));
            c = c * (power * sat(seen / .03f)) + run;
            const V3 q = t.wall(a.a0, y, girth), r = t.wall(a.a1, y, girth);
            p.g.quad(p.at(q), p.at(r) - p.at(q), p.down(t.h * kStorey * .66f), c, 1, 1, .7f, .7f, 0);
        }
    }
}

// The outline. Dashed while it waits for its background work. In a working tower the gas
// in the tubes is never quite still: light climbs in it.
void neon(const Pen& p, double time, float unit)
{
    const Home&  h = p.h;
    const Tower& t = h.t;
    const auto   both = [&](float a0, float f0, float a1, float f1, float girth, float w, float br) {
        const float    f    = (f0 + f1) / 2;
        const Lighting q    = h.at(f);
        const float    hum  = static_cast<float>(std::fmod(time * 2.3 + h01(h.s->key + 5) * kTau, static_cast<double>(kTau)));
        const float    wave = 1 + q.work * (.30f * std::sin(f * 21 + hum) + .10f * std::sin(f * 57 + 3 * hum));
        const Col      run  = h.glowAt(f);
        // A frame that is still being built is lit by nothing but the work on it.
        const float bare = h.born >= 0 ? .22f * (1 - h.on(f)) : 0;
        const Col   c    = mix(h.hue, kBeacon, q.need) *
                          (h.there * br * (q.light * h.on(f) * wave * (1 + .30f * h.beat * q.need) + bare)) +
                      run * (.9f * br);
        if (c.r + c.g + c.b < .004f)
            return;
        if (q.await < .99f)
            p.line(a0, f0, a1, f1, girth, w, c * (1 - q.await));
        if (q.await > .01f) {
            const float L = len(t.wall(a1, f1, girth) - t.wall(a0, f0, girth));
            p.line(a0, f0, a1, f1, girth, w, c * (q.await * 1.25f), std::max(1.f, std::round(L / (30 * unit))));
        }
    };
    const float split = t.corner();
    for (int z = 0; z < 3; ++z) {
        const float g = t.girth(t.cut[z] + .001f), d = t.cut[z + 1] - t.cut[z];
        const int   n = std::max(2, static_cast<int>(d * 18));
        for (int k = 0; k < n; ++k) {
            const float f0 = t.cut[z] + d * k / n, f1 = t.cut[z] + d * (k + 1) / n;
            both(0, f0, 0, f1, g, 2.2f * unit, .8f);
            both(1, f0, 1, f1, g, 2.2f * unit, .8f);
        }
        both(0, t.cut[z], split, t.cut[z], g, 2.6f * unit, 1);
        both(split, t.cut[z], 1, t.cut[z], g, 2.6f * unit, 1);
    }
    // The edge that is highest right now.
    if (t.top > .005f && t.top < 1) {
        const float g = t.girth(t.top);
        const Col   c = h.glowAt(t.top) * .9f;
        p.line(0, t.top, split, t.top, g, 3 * unit, c);
        p.line(split, t.top, 1, t.top, g, 3 * unit, c);
    }
}

// All its windows have come down to the lobby: some storeys full of light, until they
// go up again.
void gathered(const Pen& p)
{
    const Home& h = p.h;
    if (h.compact < 0 || h.compact > 2.1f)
        return;
    const Tower&  t    = h.t;
    const float   full = ease((h.compact - .25f) / .5f) * (1 - ease((h.compact - 1.55f) / .5f)) * h.compactRoom;
    const Col     c    = mix(h.hue, kPale, .32f) * (.85f * full * h.there);
    constexpr int kFloors = 11, kAcrossEach = 7;
    const float   split = t.corner();
    for (int k = 0; k < kFloors; ++k) {
        const float f = .985f - (k + 1) * kStorey * 1.25f, tremble = .75f + .25f * std::sin(h.compact * 40 + k * 2.1f);
        for (int side = 0; side < 2; ++side) {
            const float a0 = side ? split : 0, d = (side ? 1 - split : split) / kAcrossEach;
            for (int i = 0; i < kAcrossEach; ++i) {
                const V3 q = p.at(t.wall(a0 + d * (i + .12f), f)), r = p.at(t.wall(a0 + d * (i + .88f), f));
                p.g.quad(q, r - q, p.down(t.h * kStorey * .9f),
                         c * (tremble * p.light(f) * (1 - .09f * k)), .7f, .7f, 1, 1, 0);
            }
        }
    }
}

// How much of its context a session uses, as a bar of light on the near corner.
void contextBar(const Pen& p, float unit)
{
    const Home&  h = p.h;
    const Tower& t = h.t;
    if (h.s->context < 0)
        return;
    const float used = 1 - std::min(1.f, h.s->context);
    const Col   c = (h.s->context > .8f ? kAmber : mix(kPale, Col{.75f, .60f, .66f}, h.need)) * h.there;
    const float light = .55f + .95f * h.work + .20f * h.need;
    const float w     = 7 * unit;
    const V3    out   = (kAlong + kAcross) * (-w);
    for (int z = 0; z < 3; ++z) {
        const float g    = t.girth(t.cut[z] + .001f);
        const auto  part = [&](float f0, float f1, Col k) {
            f0 = std::max(f0, t.top);
            f1 = std::min(f1, t.low);
            if (f1 <= f0)
                return;
            k = k * std::max(h.born >= 0 || h.gone >= 0 ? 0.f : .25f, h.on((f0 + f1) / 2));
            p.g.line(p.at(t.wall(t.corner(), f0, g) + out), p.at(t.wall(t.corner(), f1, g) + out), w,
                     w, k, p.light(f0), p.light(f1));
        };
        part(t.cut[z], t.cut[z + 1], c * .10f);
        if (const float a = std::max(t.cut[z], used); a < t.cut[z + 1])
            part(a, t.cut[z + 1], c * light);
    }
}

// ------------------------------------------------------------------- events

// The light that runs through the tower washes over its walls as well.
void washes(const Pen& p, float unit)
{
    const Home&  h = p.h;
    const Tower& t = h.t;
    for (const Band& b : h.bands) {
        const float f = b.at, tail = b.width * 2.4f * b.way;
        if (f < t.top || f > t.low || f < 0 || f > 1)
            continue;
        const float end = std::clamp(f - tail, t.top, t.low), g = t.girth(f) * 1.01f, k = p.light(f) * h.there;
        const V3    th  = p.down((end - f) * t.h);
        const V3 a = p.at(t.wall(0, f, g)), m = p.at(t.wall(t.corner(), f, g)), d = p.at(t.wall(1, f, g));
        p.g.quad(a, m - a, th, b.c * (.22f * k), 1, 1, 0, 0, 0);
        p.g.quad(m, d - m, th, b.c * (.22f * k), 1, 1, 0, 0, 0);
        p.g.line(a, m, 2.6f * unit, 2.6f * unit, b.c * (1.1f * k));
        p.g.line(m, d, 2.6f * unit, 2.6f * unit, b.c * (1.1f * k));
    }
}

// Many small lights thrown off one place, falling back to the street.
void sparks(Canvas& g, V3 at, V3 spreadX, V3 spreadY, V3 velocity, float outward, int count, float life,
            float age, Col c, Key seed, float unit)
{
    Emitter e;
    e.at       = at;
    e.spreadX  = spreadX;
    e.spreadY  = spreadY;
    e.ball     = 4 * unit;
    e.velocity = velocity * unit;
    e.outward  = outward * unit;
    e.drag     = 2;
    e.gravity  = kY * (620 * unit);
    e.count    = count;
    e.life     = life;
    e.vary     = .6f;
    e.age      = age;
    e.size     = 2.1f * unit;
    e.sizeEnd  = .8f * unit;
    e.stretch  = .045f;
    e.color    = mix(c, kPale, .5f) * 1.5f;
    e.colorEnd = c * .5f;
    e.seed     = seed;
    g.emit(e);
}

// Red light on the roof and a column of it into the clouds. When the wait is over it
// breaks off at the roof and is gone upward.
void beacon(Frame& f, const View& v, const Home& h)
{
    if (h.needs < .9f || h.wake > .5f)
        return;
    const float unit  = v.unit;
    const float a     = h.needs - .9f;
    const float pulse = (.58f + .42f * std::min(h.beat, 1.4f)) * h.there * (h.wake < 0 ? 1.f : 1.25f - 2 * h.wake);
    const float from  = h.wake < 0 ? 0 : in3(h.wake / .5f), to = out3(a / .11f);
    const V3    top = h.t.roof(), all = V3{0, -1250 * unit, 0};
    // Thin behind the command stream, or nobody could read it.
    const V3    pt = v.pix(top), pe = v.pix(top + all);
    const float below = -f.H / 2 + LayoutTask::kStreamH * f.layout.ui / f.layout.scale + 70 * unit;
    const bool  behind = pt.x < f.W * .14f && pe.y < below;
    const float cut    = behind ? sat((pt.y - below) / std::max(1.f, pt.y - pe.y)) : 1.f;
    const auto  column = [&](float w0, float w1, Col c) {
        const auto part = [&](float u0, float u1, float k0, float k1) {
            u0 = std::max(u0, from);
            u1 = std::min(u1, to);
            if (u1 > u0)
                f.g.line(top + all * u0, top + all * u1, w0 + (w1 - w0) * u0, w0 + (w1 - w0) * u1, c, k0, k1);
        };
        if (cut >= 1) {
            part(0, 1, 1, 0);
        } else {
            part(0, cut, 1, .16f);
            part(cut, 1, .16f, 0);
        }
    };
    column(9 * unit, 17 * unit, kBeacon * (.85f * pulse));
    // Many thin layers, so that no edge of them shows.
    constexpr int kLayers = 20;
    for (int e = 1; e <= kLayers; ++e) {
        const float x = static_cast<float>(e) / kLayers, w = (14 + 130 * x * x) * unit;
        column(w, w * 1.7f, kBeacon * (.032f * (1 - .55f * x) * pulse));
    }
    if (h.wake >= 0)
        return;
    f.g.glow(top, (170 + 60 * h.beat) * unit, kBeacon * (.55f * pulse), 3, .62f);
    f.g.glow(top, 34 * unit, kSignRed * (1.6f * pulse), 2);
    // Drops that boil off in the light.
    Emitter e;
    e.at       = top + all * .28f;
    e.spreadX  = kX * (22 * unit);
    e.spreadY  = all * .28f;
    e.velocity = kY * (-170 * unit);
    e.count    = 150;
    e.life     = 1.5f;
    e.wander   = 16 * unit;
    e.size     = 1.9f * unit;
    e.color    = kSignRed * (.7f * pulse);
    e.colorEnd = kBeacon * (.2f * pulse);
    e.seed     = h.s->key + 90;
    f.g.emit(e);
    for (int k = 0; k < 2; ++k)
        f.g.shock({top, a - .62f * k, (12 - 3.f * k) * h.needsRoom, 1500, 140, 2});
}

// What the big moments throw into the air around a tower.
void debris(Frame& f, const View& v, const Home& h)
{
    Canvas&      g    = f.g;
    const Tower& t    = h.t;
    const float  unit = v.unit;
    const Col    hot  = mix(h.hue, kPale, .4f);
    const Key    key  = h.s->key;
    const V3     foot{t.foot.x, v.ground - 6 * unit, t.foot.z};
    const V3     sideX = kAlong * (t.hw * 1.2f), sideZ = kAcross * (t.hd * 1.2f);
    if (h.born >= 0 && h.born < 4) {
        const float a = h.born, room = h.bornRoom;
        // The ground breaks open, and light stands in the gap.
        const float gap = hit(a, .08f, 1.7f) * room;
        if (gap > .02f) {
            const V3 near = foot - sideX - sideZ, up{0, -260 * unit * out3(a / .25f), 0};
            g.quad(near, sideX * 2, up, h.hue * (.55f * gap), 1, 1, 0, 0, 0);
            g.quad(near, sideZ * 2, up, h.hue * (.55f * gap), 1, 1, 0, 0, 0);
        }
        sparks(g, foot, sideX, sideZ, {0, -520, 0}, 90, static_cast<int>(240 * room), 1.3f, a, h.hue, key + 1, unit);
        g.shock({foot, a, 7 * room, 900, 110, 2.6f});
        for (int k = 0; k < kLifts; ++k) {
            const float x = a - liftAt(k);
            if (x < 0 || x > .8f)
                continue;
            const float f0 = 1 - (k + 1.f) / kLifts, w = t.girth(f0);
            const V3    at = t.foot - V3{0, t.high(std::max(f0, t.top)), 0};
            sparks(g, at, kAlong * (t.hw * w), kAcross * (t.hd * w), {0, -60, 0}, 200,
                   static_cast<int>(46 * room), .8f, x, hot, key + 10 + static_cast<Key>(k), unit);
            if (x < .3f)
                g.shock({at, x, 3.5f * room, 1100, 80, 6});
        }
        if (a >= 1.62f)
            g.shock({t.roof(), a - 1.62f, 13 * room, 1500, 150, 1.8f});
    }
    if (h.gone > .28f && h.gone < 4) {
        const float a = h.gone, room = h.goneRoom;
        // Fuses blow on the way down.
        for (int k = 0; k < 6; ++k) {
            const float at = (k + .5f) / 6, x = a - (.28f + 1.1f * std::pow((at + .03f) / 1.08f, 1 / 1.35f));
            sparks(g, t.wall(h01(key + 40 + static_cast<Key>(k)), std::min(at, t.low)), {}, {}, {0, -40, 0}, 190,
                   static_cast<int>(26 * room), .9f, x, hot, key + 40 + static_cast<Key>(k), unit);
        }
        if (a >= 1.4f) {
            g.shock({foot, a - 1.4f, 11 * room, 1200, 130, 2});
            sparks(g, foot, sideX, sideZ, {0, -330, 0}, 260, static_cast<int>(180 * room), 1.3f, a - 1.4f, h.hue,
                   key + 60, unit);
            // It goes down in a cloud of its own dust.
            Emitter e;
            e.at       = foot;
            e.spreadX  = sideX * 1.5f;
            e.spreadY  = sideZ * 1.5f;
            e.velocity = kY * (-90 * unit);
            e.outward  = 90 * unit;
            e.drag     = .9f;
            e.wander   = 60 * unit;
            e.count    = 46;
            e.life     = 2.6f;
            e.age      = a - 1.4f;
            e.stagger  = .9f;
            e.size     = 55 * unit;
            e.sizeEnd  = 130 * unit;
            e.color    = mix(h.hue, kPale, .15f) * .018f;
            e.colorEnd = Col{.0035f, .0018f, .0065f};
            e.seed     = key + 61;
            g.emit(e);
        }
    }
    if (h.wake >= 0 && h.wake < 1.6f) {
        g.shock({t.roof(), h.wake, 9 * h.wakeRoom, 1400, 130, 2.2f});
        sparks(g, t.roof(), kAlong * (t.hw * .5f), kAcross * (t.hd * .5f), {0, -260, 0}, 260,
               static_cast<int>(150 * h.wakeRoom), 1.4f, h.wake, mix(kSignRed, h.hue, sat(h.wake)), key + 70, unit);
    }
    if (h.compact >= .75f && h.compact < 4) {
        g.shock({foot, h.compact - .75f, 8 * h.compactRoom, 1000, 110, 2.6f});
        g.shock({foot, h.compact - 1.55f, 7 * h.compactRoom, 700, 160, 1.8f});
        sparks(g, foot, sideX, sideZ, {0, -160, 0}, 300, static_cast<int>(120 * h.compactRoom), .9f,
               h.compact - .75f, h.hue, key + 80, unit);
    }
}

// Calls and results of this session: glass from the window, and the lift.
void work(Frame& f, const Pen& p, int index, const std::vector<Beat>& all, float unit)
{
    const Home&  h = p.h;
    const Tower& t = h.t;
    if (h.gone > .28f || (h.born >= 0 && h.born < 1.7f))
        return;
    constexpr float kShaft = .73f, kFall = .4f;
    int             fronts = 0;
    for (auto b = all.rbegin(); b != all.rend(); ++b) {
        if (b->session != index || b->age > 1.2f)
            continue;
        const Col hot = mix(h.hue, kPale, .55f) * b->room;
        if (b->kind == EventKind::ResultArrives && b->age < kFall + .06f) {
            const float at = .02f + .96f * in3(std::sqrt(sat(b->age / kFall)));
            for (int z = 0; z < 3; ++z)
                p.line(kShaft, std::max(t.cut[z], at - .16f), kShaft, std::min(t.cut[z + 1], at),
                       t.girth(t.cut[z] + .001f), 3.4f * unit, hot, 0, .1f, 1);
            if (!p.mirror)
                p.g.glow(t.wall(kShaft, std::min(at, 1.f)), 20 * unit, hot * 1.1f, 2);
        } else if (!p.mirror && b->kind == EventKind::CallStarts && b->agent < 0) {
            const V3 at = t.wall(.15f + .7f * h01(b->subject), .02f);
            sparks(p.g, at, {}, {}, {0, -120, -160}, 210, static_cast<int>(34 * b->room), .7f, b->age, h.hue,
                   b->subject, unit);
            if (b->front && fronts++ < 2)
                f.g.shock({t.roof(), b->age - .18f, 5 * b->room, 1000, 70, 5, true});
        }
    }
}

// -------------------------------------------------------------------- tower

void tower(Frame& f, const View& v, const Home& h, int index, const std::vector<Beat>& all)
{
    Canvas&      g  = f.g;
    const Tower& t  = h.t;
    const float  u  = v.unit, pw = h.power, on = h.there;
    const Col    wl = (kNight * .55f + h.col * (.0085f * pw)) * on;
    const Col    wr = (kNight * .9f + h.col * (.0036f * pw)) * on;
    const Col    rf = (kNight * 2.2f + h.col * (.014f * pw)) * on;
    const auto   y  = [&](float a) { return v.ground - t.high(a); };

    // The base it stands on.
    const float bw = t.hw * 1.22f, bd = t.hd * 1.22f, bh = std::min(26 * u, t.h * .2f) * t.low * h.room;
    const Col   rim = h.col * (.8f * pw) + mix(h.col, kPale, .3f) * (.55f * h.lobby * on);
    block(g, t.foot, bw, bd, v.ground, v.ground - bh, wl * 1.4f, wr * 1.4f, rf, 2.2f, 1, on);
    const V3 near = t.foot - kAlong * bw - kAcross * bd - V3{0, bh, 0};
    g.line(near, near + kAlong * (2 * bw), 2 * u, 2 * u, rim);
    g.line(near, near + kAcross * (2 * bd), 2 * u, 2 * u, rim);

    for (int z = 2; z >= 0; --z) {
        const float k = t.girth(t.cut[z] + .001f);
        const float f0 = std::max(t.cut[z], t.top), f1 = std::min(t.cut[z + 1], t.low);
        if (f1 > f0)
            block(g, t.foot, t.hw * k, t.hd * k, y(f1), y(f0), wl, wr, rf, 1 + z * .8f, .7f + z * .8f, on);
    }

    // Bare concrete: ribs and the seams between storeys.
    const Pen pen{g, h, v.ground, 1, false};
    const Col rib  = (kNight + h.col * (.035f * pw)) * on;
    const Col seam = (kNight * .7f + h.col * (.016f * pw)) * on;
    for (int z = 0; z < 3; ++z)
        for (const float a : {.12f, .25f, .37f, .60f, .73f, .87f})
            pen.line(a, t.cut[z], a, t.cut[z + 1], t.girth(t.cut[z] + .001f), 1.6f * u, rib);
    const float slide = static_cast<float>(f.now % 60000) / 60000.f;
    for (int z = 0; z < 61; ++z) {
        const float a = (z + slide) * kStorey;
        if (a > .99f)
            break;
        const float k = t.girth(a);
        const Col   c = seam + h.glowAt(a) * (.34f * on);
        pen.line(0, a, t.corner(), a, k, 1.1f * u, c);
        pen.line(t.corner(), a, 1, a, k, 1.1f * u, c);
    }

    int room = static_cast<int>(h.s->calls.size());
    windows(f, pen, room);
    gathered(pen);
    washes(pen, u);
    neon(pen, f.t, u);
    contextBar(pen, u);
    work(f, pen, index, all, u);

    if (t.low > .05f) {
        const V3    top = t.roof();
        const float w = t.girth(t.top);
        for (int z = 0; z < 2; ++z) {
            const V3 m = top + kAlong * (t.hw * (z ? .42f : -.35f)) + kAcross * (t.hd * (z ? -.2f : .3f));
            g.line(m, m - V3{0, 44 * u * h.room * t.low, 0}, 3 * u, 1.5f * u, (kNight * 6 + h.col * .08f) * on);
        }
        // Light runs around its edge where a craft came down.
        if (h.roof > .02f) {
            const V3  p0 = top - kAlong * (t.hw * w) - kAcross * (t.hd * w), a = kAlong * (2 * t.hw * w), b = kAcross * (2 * t.hd * w);
            const Col c = mix(h.hue, kPale, .5f) * (1.2f * h.roof * on);
            const float r = std::clamp(1.6f * h.roof, 0.f, 1.f);
            g.quad(p0, a, b, mix(h.hue, kPale, .3f) * (.30f * h.roof * on), 1, 1, 1, 1, 0);
            for (const auto& [from, way] : {std::pair{p0, a}, {p0 + a, b}, {p0 + a + b, a * -1.f}, {p0 + b, b * -1.f}})
                g.line(from, from + way, 3.4f * u, 3.4f * u, c, 1, r);
        }
        if (h.work > .01f)
            g.glow(top, 150 * u, h.col * (.20f * pw * h.work * (1 + 1.5f * h.flare)), 2.4f, .5f);
    }
    beacon(f, v, h);
    debris(f, v, h);
}

void reflection(Frame& f, const View& v, const Home& h, int& room)
{
    const Pen pen{f.g, h, v.ground, 300 * v.unit, true};
    windows(f, pen, room);
    gathered(pen);
    washes(pen, v.unit);
    neon(pen, f.t, v.unit);
    contextBar(pen, v.unit);
}

// --------------------------------------------------------------- atmosphere

// The rest of the city. It has no windows and only the light of the streets, so
// that nobody takes it for a session.
struct Lot {
    float x, z, hw, hd, h;   // for a picture kWide wide
};

const std::vector<Lot>& lots()
{
    static const std::vector<Lot> all = [] {
        std::vector<Lot> out;
        const auto       plant = [&](float pitch, float z0, float z1, float low, float high,
                               std::uint64_t salt) {
            const int m = static_cast<int>(9000 / pitch);
            for (int i = -m; i <= m; ++i) {
                for (int j = -m; j <= m; ++j) {
                    const std::uint64_t k = salt + static_cast<std::uint64_t>(i + 500) * 7919 +
                                            static_cast<std::uint64_t>(j + 500) * 104729;
                    if (h01(k) < .16f || i % 5 == 0 || j % 6 == 0)
                        continue;
                    const V3 p = kAlong * (i * pitch) + kAcross * (j * pitch);
                    if (p.z < z0 || p.z >= z1 || std::fabs(p.x) > 1500 + .95f * (p.z + 1200))
                        continue;
                    out.push_back({p.x, p.z, pitch * (.30f + .13f * h01(k + 1)),
                                   pitch * (.30f + .13f * h01(k + 2)),
                                   low + (high - low) * std::pow(h01(k + 3), 2.6f)});
                }
            }
        };
        plant(150, -1150, 1700, 24, 170, 11);
        plant(330, 1700, 6800, 120, 1150, 77);
        return out;
    }();
    return all;
}

// How high the city may be at p: it makes way for a tower and its forecourt.
float clearance(const std::vector<Home>& homes, V3 p, float lot, float unit)
{
    float high = 1;
    for (const Home& h : homes) {
        if (!h.s)
            continue;
        const V3    d    = p - h.t.foot;
        const float w    = h.t.hw + h.t.hd;
        const float away = std::max({std::fabs(d.x) - w * 1.05f - lot, -430 * unit - d.z,
                                     d.z - w - lot * 1.2f});
        const float free = ease(away / (60 * unit));
        const float near = .7f + .3f * ease((std::hypot(d.x, d.z) - 280 * unit) / (100 * unit));
        high *= 1 - (1 - free * near) * h.room;
        if (high < .01f)
            return 0;
    }
    return high;
}

// With the level of each home in it.
Col litAt(const std::vector<Home>& homes, V3 p, float unit)
{
    Col c;
    for (const Home& h : homes) {
        if (!h.s)
            continue;
        const float r = std::hypot(p.x - h.t.foot.x, p.z - h.t.foot.z) / (330 * unit);
        c             = c + h.col * (h.power / (1 + r * r * r) * h.level);
    }
    return c;
}

struct Building {
    V3    p;
    float hw = 0, hd = 0, h = 0;
};

void building(Canvas& g, const View& v, const std::vector<Home>& homes, const std::vector<Surge>& surges,
              const Building& b)
{
    // Its own color is quiet, but what falls on it is as bright as where it comes from.
    const Col     night = kNight * g.level;
    const Col     l     = litAt(homes, b.p, v.unit);
    const float   far   = std::clamp((b.p.z / v.unit - 300) / 6500, 0.f, 1.f);
    const Col     fog   = Col{.0105f, .0024f, .0165f} * (far * .85f) * g.level;
    const AtLevel full(g, 1);
    Col           run;
    for (const Surge& s : surges)
        if (const float k = s.lightAt(b.p, v.unit); k > .01f)
            run = run + s.c * (k * s.level);
    block(g, b.p, b.hw, b.hd, v.ground, v.ground - b.h, night * .55f + l * .075f + fog + run * .11f,
          night * 1.0f + l * .045f + fog * 1.15f + run * .07f, night * 1.7f + l * .005f + fog * 1.3f, 1.7f,
          .13f + .87f * far, 1);
    if (b.p.z < 1500 * v.unit) {
        const V3    f = b.p - kAlong * b.hw - kAcross * b.hd - V3{0, b.h, 0};
        const Col   c = night * 3.4f + l * .05f + run * .75f;
        const float w = v.unit * (1 + std::min(1.2f, 2 * (run.r + run.g + run.b)));
        g.line(f, f + kAlong * (2 * b.hw), w, w, c);
        g.line(f, f + kAcross * (2 * b.hd), w, w, c);
        if (run.r + run.g + run.b > .05f)
            g.line(f, f + V3{0, b.h, 0}, w, w, run * .6f, 1, .3f);
    }
}

// Low smog, lit by the tower it lies around. It has body, so far feet sink in it.
struct Smog {
    V3  p;
    Col c;
};
Smog smogOf(const Frame& f, const View& v, const Home& h, int k)
{
    const float a = static_cast<float>(std::fmod(f.t * .31, static_cast<double>(kTau)));
    const float x = (k - 1) * 260.f + 170 * std::sin(a + h01(h.s->key + k * 17) * kTau);
    Smog        s;
    s.p   = V3{h.t.foot.x, v.ground, h.t.foot.z} + V3{x, -20, 170.f + 90 * k} * v.unit;
    // Drawn at the quiet level like all smog.
    s.c   = h.col * ((.017f * h.power + .020f * h.beat * h.need) * f.inBackground(h.level)) +
          Col{.0016f, .0010f, .0042f} * h.there;
    s.c.a = .38f * h.there;
    return s;
}

// Mist over the streets, there without any session as well. It drifts across and comes
// in again on the other side, where nobody sees it start.
constexpr int kMist = 9;
Smog mistOf(const Frame& f, const View& v, int k)
{
    constexpr double kLap = 5600;
    const auto       x = static_cast<float>(std::fmod(k * kLap / kMist + f.t * (48 + 26 * h01(k + 11)), kLap) - kLap / 2);
    Smog             s;
    s.p   = V3{x, 0, 200.f + 1700 * h01(k + 90)} * v.unit;
    s.p.y = v.ground - (40 + 60 * h01(k + 60)) * v.unit;
    const float in = ease((2800 - std::fabs(x)) / 700);
    s.c   = Col{.0070f, .0024f, .0165f} * in;
    s.c.a = .26f * in;
    return s;
}

void camera(Frame& f)
{
    const float unit = f.layout.W / kWide;
    const auto  a    = static_cast<float>(std::fmod(f.t / 25, 1.0)) * kTau;
    const V3    at   = toWorld(V3{kMoveX * std::sin(a), kMoveY * std::cos(a), 0} * unit);
    Style&      st   = f.style;
    st            = {};
    st.dist       = kDist * unit;
    st.pitch      = kPitch;
    st.camX       = at.x;
    st.camY       = at.y;
    st.camZ       = at.z;
    st.fogLen     = 1e6f;
    st.blur       = 0;
    st.haze0      = {.0016f, .0014f, .0068f};
    st.haze1      = {.0180f, .0030f, .0250f};
    st.bloom      = .20f;
    st.aberration = .002f;
    st.vignette   = .58f;
}

// Rain and torn smog in one slice of the city, between the towers in front of it and
// those behind. Both take their light from the sessions.
struct Slice {
    float z, deep, wide;
};
constexpr Slice kSlices[] = {{1500, 500, 2300}, {650, 350, 1750}, {0, 300, 1350}, {-620, 260, 950}};

void air(Canvas& g, const View& v, int k)
{
    const Slice& s = kSlices[k];
    const float  u = v.unit;
    const V3     mid{0, v.ground - 640 * u, s.z * u};
    Emitter      e;
    e.at       = mid - V3{0, 330 * u, 0};
    e.spreadX  = kX * (s.wide * u);
    e.spreadY  = kY * (620 * u);
    e.depth    = s.deep * u;
    e.velocity = V3{-190, 1500, 0} * u;
    e.life     = .62f;
    e.vary     = .25f;
    e.count    = 620;
    e.size     = (k == 3 ? 1.3f : 1.7f) * u;
    e.sizeEnd  = e.size;
    e.stretch  = .034f;
    e.lit      = true;
    e.color = e.colorEnd = Col{1.1f, 1.1f, 1.1f} * 2.6f;
    e.seed     = 300 + static_cast<Key>(k);
    g.emit(e);
    // A little of it shows without any light from a session.
    e.lit   = false;
    e.count = 260;
    e.color = e.colorEnd = Col{.085f, .062f, .15f};
    e.seed  = 310 + static_cast<Key>(k);
    g.emit(e);

    Emitter q;
    q.at       = {500 * u, v.ground - 330 * u, s.z * u};
    q.spreadX  = kX * ((s.wide + 500) * u);
    q.spreadY  = kY * (330 * u);
    q.depth    = s.deep * u;
    q.velocity = V3{-64, -5, 0} * u;
    q.wander   = 150 * u;
    q.life     = 15;
    q.count    = 26;
    q.size     = 90 * u;
    q.sizeEnd  = 230 * u;
    q.lit      = true;
    q.color    = Col{1, 1, 1} * .20f;
    q.colorEnd = Col{1, 1, 1} * .11f;
    q.seed     = 330 + static_cast<Key>(k);
    g.emit(q);
    q.lit   = false;
    q.count = 16;
    q.color = q.colorEnd = Col{.0042f, .0017f, .0095f};
    q.seed  = 340 + static_cast<Key>(k);
    g.emit(q);
}

// Where the rain hits the street.
void splashes(Canvas& g, const View& v)
{
    const float u = v.unit;
    Emitter     e;
    e.at       = {0, v.ground, 400 * u};
    e.spreadX  = kX * (2000 * u);
    e.depth    = 1300 * u;
    e.velocity = kY * (-95 * u);
    e.outward  = 0;
    e.gravity  = kY * (640 * u);
    e.wander   = 0;
    e.life     = .28f;
    e.count    = 700;
    e.size     = 1.5f * u;
    e.sizeEnd  = 2.6f * u;
    e.stretch  = .03f;
    e.lit      = true;
    e.color    = Col{1, 1, 1} * 3.2f;
    e.colorEnd = Col{1, 1, 1} * 1.2f;
    e.seed     = 350;
    g.emit(e);
}

// -------------------------------------------------------------------- roads

// Two sessions that exchanged messages in the last hour.
struct Road {
    int   a = 0, b = 0;      // a < b
    Curve way;               // from a to b
    float built = 1;         // how far the first message has built it, from either end
    bool  fromA = true;
    float there = 0;
    float warm  = 0;
    float level = 0;         // of the brightest message on it
};
constexpr int kSpans = 36;

// The path of a message, and the road under it.
Curve roadWay(const View& v, const Home& a, const Home& b)
{
    // Roads between other towers run at other heights.
    const auto lane = hashOf(a.s->key * 31 ^ b.s->key) % 5;
    V3         p = a.t.foot, q = b.t.foot;
    p.y = q.y = v.ground - (95 + 26.f * lane) * v.unit;
    const V3 d = q - p;
    V3       m = norm(V3{-d.z, 0, d.x});
    if (m.z > 0)
        m = m * -1.f;   // around the front
    const V3 bow = m * (len(d) * .22f);
    return {p, p + d * .25f + bow, p + d * .75f + bow, q};
}
Curve turned(const Curve& c) { return {c.d, c.c, c.b, c.a}; }

std::vector<Road> roadsOf(const Frame& f, const View& v, const std::vector<Home>& homes,
                          const std::vector<Flight>& flying)
{
    std::map<std::pair<int, int>, Road> found;
    for (const Flight& q : flying) {   // oldest first
        const std::pair<int, int> key = std::minmax(q.from, q.to);
        const Home&               a   = homes[static_cast<std::size_t>(key.first)];
        const Home&               b   = homes[static_cast<std::size_t>(key.second)];
        if (!a.s || !b.s)
            continue;
        const auto [it, isNew] = found.try_emplace(key);
        Road& r                = it->second;
        if (isNew) {
            r.a     = key.first;
            r.b     = key.second;
            r.way   = roadWay(v, a, b);
            r.fromA = q.from == r.a;
            // It is there just before the head of the message is.
            if (q.flies && q.age < kFlyMs)
                r.built = std::min(1.f, flightTime(q.age).head * 1.1f + .04f);
        }
        const float left = std::clamp((kLinkMs - q.old) / 60'000.f, 0.f, 1.f);
        const float warm = std::max(0.f, 1 - q.old / static_cast<float>(kWarmMs));
        r.there = std::max(r.there, left * std::min(a.there, b.there));
        r.level = std::max(r.level, flightLevel(f, q));
        // What flies draws its own light until it is there.
        if (!q.flies || q.age >= kFlyMs)
            r.warm = std::max(r.warm, warm * warm);
    }
    std::vector<Road> out;
    for (const auto& [key, r] : found)
        out.push_back(r);
    return out;
}

void span(Canvas& g, const View& v, const std::vector<Home>& homes, const Road& r, int k)
{
    const float u0 = static_cast<float>(k) / kSpans, u1 = (k + 1.f) / kSpans;
    const float reached = r.fromA ? r.built - u0 : r.built - (1 - u1);
    const float on      = r.there * std::clamp(reached * kSpans, 0.f, 1.f);
    if (on < .01f)
        return;
    const AtLevel level(g, r.level);
    const V3    p = r.way.at(u0), q = r.way.at(u1);
    const V3    side = norm(V3{q.z - p.z, 0, p.x - q.x}) * (15 * v.unit);
    const float u    = v.unit;
    if (k % 5 == 2) {
        V3 low = p;
        low.y  = v.ground;
        Col c  = Col{.004f, .004f, .010f} * on;
        c.a    = .95f * on;
        g.line(p, low, 9 * u, 11 * u, c);
    }
    const Col edge = mix(homes[static_cast<std::size_t>(r.a)].hue,
                         homes[static_cast<std::size_t>(r.b)].hue, u0) * (.20f * on);
    g.quad(p - side + V3{0, 7 * u, 0}, q - p, side * 2, Col{.012f, .010f, .028f} * on, 1, 1, 1, 1, on);
    g.line(p - side, q - side, 1.6f * u, 1.6f * u, edge);
    g.line(p + side, q + side, 1.6f * u, 1.6f * u, edge);
    if (r.warm > 0) {
        g.line(p, q, 5 * u, 5 * u, kMagenta * (.55f * r.warm * on));
        g.line(p, q, 40 * u, 40 * u, kMagenta * (.05f * r.warm * on));
    }
}

// A message under way, cut into the same spans, so that towers can stand in front.
struct Comet {
    Curve way;
    float head = 0, tail = 0, there = 1;   // there: with the room it gets
    float words = 1;
};
constexpr float kWordsGo = .2f;   // seconds after the impact
Comet cometOf(const View& v, const std::vector<Home>& homes, const Flight& q, float room)
{
    const Home& a = homes[static_cast<std::size_t>(q.from)];
    const Home& b = homes[static_cast<std::size_t>(q.to)];
    Comet       c;
    // The road is the same in both directions.
    c.way   = q.from < q.to ? roadWay(v, a, b) : turned(roadWay(v, b, a));
    const FlightTime t = flightTime(q.age);
    const float landed = std::max(0.f, t.landed);
    c.head  = t.head;
    // Its tail runs in after it.
    c.tail  = std::max(0.f, c.head - .45f) + .45f * sat(landed / kWordsGo);
    c.words = std::min(a.there, b.there) * (1 - sat(landed / kWordsGo));
    c.there = std::min(a.there, b.there) * room * (1 - sat(landed / kWordsGo));
    return c;
}

void cometSpan(Canvas& g, const Comet& c, int k, float unit)
{
    const float lo = std::max(static_cast<float>(k) / kSpans, c.tail);
    const float hi = std::min((k + 1.f) / kSpans, c.head);
    if (hi <= lo)
        return;
    const auto  at = [&](float u) { return (u - c.tail) / std::max(.01f, c.head - c.tail); };
    const float a = at(lo), b = at(hi);
    const V3    p = c.way.at(lo), q = c.way.at(hi);
    g.line(p, q, (1 + 12 * a) * unit, (1 + 12 * b) * unit, kComet * (2.4f * c.there), a * a, b * b);
    g.line(p, q, (20 + 40 * a) * unit, (20 + 40 * b) * unit, kMagenta * (.34f * c.there), a, b);
}

void cometHead(Canvas& g, const Comet& c, float unit, Key seed)
{
    const V3 p = c.way.at(c.head);
    g.glow(p, 170 * unit, kMagenta * c.there, 3.2f, .7f);
    g.glow(p, 36 * unit, kComet * (2.6f * c.there), 2);

    // It pulls the rain along behind it.
    Emitter e;
    e.along    = true;
    e.curve    = c.way;
    e.from     = std::max(0.f, c.head - .30f);
    e.to       = c.head;
    e.width    = 70 * unit;
    e.outward  = -40 * unit;
    e.wander   = 20 * unit;
    e.count    = static_cast<int>(320 * c.there);
    e.life     = .55f;
    e.size     = 1.8f * unit;
    e.sizeEnd  = 1.1f * unit;
    e.stretch  = .05f;
    e.color    = kMagenta * (.5f * c.there);
    e.colorEnd = kComet * (1.1f * c.there);
    e.seed     = seed;
    g.emit(e);
}

// The bolt comes down the corner of the sender from its roof, before it takes the road.
void leaves(const Pen& p, float launch, float room, float unit)
{
    const Tower& t = p.h.t;
    const float  u = launch / .26f;
    if (u < 0 || u > 1.5f)
        return;
    const float to = in3(std::min(u + .25f, 1.f)) * .82f, from = std::max(0.f, in3(u - .35f) * .82f);
    for (int z = 0; z < 3; ++z)
        p.line(t.corner(), std::max(t.cut[z], from), t.corner(), std::min(t.cut[z + 1], to), t.girth(t.cut[z] + .001f) * 1.04f,
               9 * unit, kComet * (1.5f * room * (1 - sat(u - .5f))), 0, .2f, 1);
    p.g.glow(p.h.t.roof(), 60 * unit, kComet * (1.1f * room * hit(launch, .03f, 14)), 2.2f, .6f);
}

// It hits the tower where the road ends.
void arrival(Canvas& g, const Comet& c, float landed, float room, Key seed, float unit)
{
    const V3 at = c.way.at(1), way = norm(at - c.way.at(.93f));
    g.shock({at, landed, 17 * room, 1500, 150, 1.6f});
    if (landed < .09f)
        g.glow(at, 30 * unit, kComet * (1.8f * room * hit(landed, .02f, 28)), 1.8f);
    // Off the wall it struck, back along the road and up, wide as the storey.
    sparks(g, at, kAlong * (70 * unit), kAcross * (70 * unit), way * -520 + V3{0, -380, 0}, 230,
           static_cast<int>(330 * room), 1.5f, landed, kMagenta, seed + 2, unit);
}

// The words of a message ride behind its head, in the plane of the picture at the
// depth of the head, so that they read upright wherever the road turns.
void cometWords(Frame& f, const View& v, const Comet& c, const Message& m)
{
    constexpr int kSteps = 64;
    const float   z      = toCam(c.way.at(c.head)).z;
    V3            p[kSteps + 1];
    float         upTo[kSteps + 1] = {};
    for (int i = 0; i <= kSteps; ++i) {
        const V3 s = v.pix(c.way.at(static_cast<float>(i) / kSteps));
        p[i]       = v.behind(s.x, s.y, z);
        if (i)
            upTo[i] = upTo[i - 1] + len(p[i] - p[i - 1]);
    }
    const float L = upTo[kSteps];
    if (L < 1)
        return;

    // By length and not by the curve's own measure, or letters would crowd where
    // the road runs into the distance.
    const auto at = [&](float share) {
        const float want = std::clamp(share, 0.f, 1.f) * L;
        int         i    = 1;
        while (i < kSteps && upTo[i] < want)
            ++i;
        return mix(p[i - 1], p[i], (want - upTo[i - 1]) / std::max(1e-3f, upTo[i] - upTo[i - 1]));
    };
    const float x    = c.head * kSteps;
    const int   i    = std::min(static_cast<int>(x), kSteps - 1);
    const float head = (upTo[i] + (upTo[i + 1] - upTo[i]) * (x - i)) / L;
    const float k    = v.grow(z);

    const Facing face(f.g);
    flightWords(f, m, at, L, head, kComet * (1.15f * c.words), 19 * k, 150 * k);
}

// ----------------------------------------------------------------- the city

// Everything that stands in the city, far things first.
void city(Frame& f, const View& v, const std::vector<Home>& homes, const std::vector<Flight>& flying,
          const std::vector<Beat>& all, const std::vector<Surge>& surges)
{
    enum class Kind { Building, Tower, Smog, Mist, Air, Span, CometSpan, CometHead, Leaves, Arrival };
    struct Item {
        float z;
        Kind  kind;
        int   i, k;
    };
    static thread_local std::vector<Item>     items;
    static thread_local std::vector<Building> built;
    items.clear();
    built.clear();

    Canvas&    g   = f.g;
    const auto add = [&](V3 p, float nudge, Kind kind, int i, int k = 0) {
        items.push_back({toCam({p.x, v.ground, p.z}).z + nudge * v.unit, kind, i, k});
    };

    for (const Lot& l : lots()) {
        const V3 p{l.x * v.unit, v.ground, l.z * v.unit};
        const V3 s = v.pix(p);
        if (std::fabs(s.x) > f.W / 2 + 230 * v.unit || s.y > f.H / 2 + 220 * v.unit)
            continue;
        const float h = l.h * v.unit * clearance(homes, p, l.hw * v.unit, v.unit);
        if (h < 1)
            continue;
        add(p, 0, Kind::Building, static_cast<int>(built.size()));
        built.push_back({p, l.hw * v.unit, l.hd * v.unit, h});
    }

    for (std::size_t i = 0; i < homes.size(); ++i) {
        if (!homes[i].s || homes[i].there <= .004f)
            continue;
        add(homes[i].t.foot, 0, Kind::Tower, static_cast<int>(i));
        for (int k = 0; k < 3; ++k)
            add(smogOf(f, v, homes[i], k).p, 0, Kind::Smog, static_cast<int>(i), k);
    }

    for (int k = 0; k < kMist; ++k)
        add(mistOf(f, v, k).p, 0, Kind::Mist, k);
    for (int k = 0; k < static_cast<int>(std::size(kSlices)); ++k)
        add(V3{0, 0, kSlices[k].z * v.unit}, 0, Kind::Air, k);

    const std::vector<Road> roads = roadsOf(f, v, homes, flying);
    for (std::size_t i = 0; i < roads.size(); ++i)
        for (int k = 0; k < kSpans; ++k)
            add(roads[i].way.at((k + .5f) / kSpans), 0, Kind::Span, static_cast<int>(i), k);

    std::vector<Comet> comets(flying.size());
    for (std::size_t i = 0; i < flying.size(); ++i) {
        const Flight& q = flying[i];
        if (!q.flies || !homes[static_cast<std::size_t>(q.from)].s ||
            !homes[static_cast<std::size_t>(q.to)].s)
            continue;
        const Key key = f.scene.messages[static_cast<std::size_t>(q.index)].key;
        comets[i]     = cometOf(v, homes, q, roomOf(all, key));
        if (q.age >= kFlyMs)
            add(homes[static_cast<std::size_t>(q.to)].t.foot, -160, Kind::Arrival, static_cast<int>(i));
        else if (q.age >= kChargeMs && q.age < kChargeMs + 400)
            add(homes[static_cast<std::size_t>(q.from)].t.foot, -8, Kind::Leaves, static_cast<int>(i));
        if (q.age >= kFlyMs + static_cast<std::int64_t>(kWordsGo * 1000)) {
            comets[i].head = 0;
            continue;
        }
        for (int k = 0; k < kSpans; ++k)
            if ((k + 1.f) / kSpans > comets[i].tail && static_cast<float>(k) / kSpans < comets[i].head)
                add(comets[i].way.at((k + .5f) / kSpans), -2, Kind::CometSpan, static_cast<int>(i), k);
        add(comets[i].way.at(comets[i].head), -30, Kind::CometHead, static_cast<int>(i));
    }

    std::stable_sort(items.begin(), items.end(),
                     [](const Item& a, const Item& b) { return a.z > b.z; });
    for (const Item& q : items) {
        const auto i = static_cast<std::size_t>(q.i);
        switch (q.kind) {
        case Kind::Building: building(g, v, homes, surges, built[i]); break;
        case Kind::Tower: {
            const AtLevel level(g, homes[i].level);
            tower(f, v, homes[i], q.i, all);
            break;
        }
        case Kind::Air: air(g, v, q.i); break;
        case Kind::Smog: {
            const Smog s = smogOf(f, v, homes[i], q.k);
            g.glow(s.p, 520 * v.unit, s.c, 1.6f, .26f);
            break;
        }
        case Kind::Mist: {
            const Smog s = mistOf(f, v, q.i);
            g.glow(s.p, 900 * v.unit, s.c, 1.6f, .24f);
            break;
        }
        case Kind::Span: span(g, v, homes, roads[i], q.k); break;
        case Kind::CometSpan: {
            const AtLevel level(g, 1);
            cometSpan(g, comets[i], q.k, v.unit);
            break;
        }
        case Kind::CometHead:
        case Kind::Leaves:
        case Kind::Arrival: {
            const Flight&    m    = flying[i];
            const Key        key  = f.scene.messages[static_cast<std::size_t>(m.index)].key;
            const float      room = roomOf(all, key);
            const FlightTime t    = flightTime(m.age);
            const AtLevel    level(g, 1);
            if (q.kind == Kind::CometHead)
                cometHead(g, comets[i], v.unit, key);
            else if (q.kind == Kind::Leaves)
                leaves({g, homes[static_cast<std::size_t>(m.from)], v.ground, 1, false}, t.launch, room, v.unit);
            else
                arrival(g, comets[i], t.landed, room, key, v.unit);
            break;
        }
        }
    }

    for (std::size_t i = 0; i < flying.size(); ++i)
        if (comets[i].head > 0)
            cometWords(f, v, comets[i], f.scene.messages[static_cast<std::size_t>(flying[i].index)]);
}

// A dashed cable between two towers that work on the same thing.
void cables(Frame& f, const View& v, const std::vector<Home>& homes)
{
    constexpr int kDashes = 40;
    const float   run     = static_cast<float>(std::fmod(f.t * .6, 1.0));
    for (const Conflict& x : f.scene.conflicts) {
        const Home& a = homes[static_cast<std::size_t>(x.a)];
        const Home& b = homes[static_cast<std::size_t>(x.b)];
        if (!a.s || !b.s)
            continue;
        // The cable is strung when both signs are lit.
        const float there = std::min(std::min(a.card, a.sign) * a.there, std::min(b.card, b.sign) * b.there);
        if (there <= .01f)
            continue;
        const AtLevel level(f.g, std::max(a.level, b.level));
        const Col   c = (x.sameFile ? kConflict * 1.3f : mix(kMagenta, kPale, .6f) * .30f) * there;
        const float w = (x.sameFile ? 3.f : 2.f) * v.unit;
        const V3    p = a.t.foot - V3{0, a.t.h * .8f, 0}, q = b.t.foot - V3{0, b.t.h * .8f, 0};
        const V3    sag{0, 120 * v.unit, 0};
        const Curve way{p, mix(p, q, .3f) + sag, mix(p, q, .7f) + sag, q};
        for (int i = 0; i < kDashes; ++i) {
            const float s = (i + run) / kDashes;
            stroke(f.g, way, 1, w, w, c, 1, 1, s, std::min(1.f, s + .013f));
        }

        const Place* l = f.layout.panel(labelKey(f.scene, x));
        if (!l)
            continue;
        const Facing face(f.g);
        const V3     m = v.behind(l->x, l->y, l->z);
        f.g.line(toCam(way.at(.5f)), m, 1.5f * v.unit, 1.5f * v.unit, c * .5f);
        if (there >= .5f && !a.s->life.goneMs && !b.s->life.goneMs)
            f.g.claim(m, kX, kY, l->w / 2, l->h / 2);
        f.g.rect(m, kX, kY, l->w / 2, l->h / 2, 3, 1.2f, c * .7f, .05f, .95f * there);
        f.g.text(Font::Mono, kLineSize, m + V3{-l->w / 2 + 10, 5, 0}, kX, kY, c * 1.2f, x.name,
                 l->w - 18);
    }
}

// ------------------------------------------------------------------- boards

// The arm that holds a board, on the camera's axes: from the tower, or from the
// board of the subagent, to the edge of the board.
struct Arm {
    V3 from, to;
};
Arm armOf(const View& v, const Home& h, const Place& b, const Place* parent)
{
    const float hw = b.w / 2, hh = b.h / 2;
    float       x, z, y0, y1, half;
    if (parent) {
        x    = parent->x;
        z    = parent->z;
        half = parent->w / 2;
        y0   = parent->y - parent->h / 2;
        y1   = parent->y + parent->h / 2;
    } else {
        const Rc&   r = h.o.body;
        const float f = std::clamp((b.y - r.y0) / std::max(1.f, r.y1 - r.y0), 0.f, 1.f);
        x    = h.o.roofX + (h.o.footX - h.o.roofX) * f;
        z    = toCam(h.t.foot - V3{0, h.t.h * (1 - f), 0}).z;
        half = (h.o.part[1].x1 - h.o.part[1].x0) * .30f;
        y0   = r.y0 + std::min(40.f, (r.y1 - r.y0) * .2f);
        y1   = r.y1 - std::min(30.f, (r.y1 - r.y0) * .2f);
    }

    if (std::fabs(b.x - x) > hw) {
        const float side = b.x < x ? 1.f : -1.f;
        const float y    = std::clamp(b.y, y0, y1);
        const float in   = std::min(14.f, hh);
        return {v.behind(x - side * half, parent ? std::clamp(y, y0 + 8, y1 - 8) : y, z),
                v.behind(b.x + side * hw, std::clamp(y, b.y - hh + in, b.y + hh - in), b.z)};
    }
    const float ex = std::clamp(x, b.x - hw + 20, b.x + hw - 20);
    if (b.y > (y0 + y1) / 2)
        return {v.behind(x, parent ? y1 : std::min(y1, b.y - hh), z), v.behind(ex, b.y - hh, b.z)};
    return {v.behind(x, parent ? y0 : std::max(y0, b.y + hh), z), v.behind(ex, b.y + hh, b.z)};
}

struct Lit {
    Col   col;
    float bright = 1;   // without its presence
};
Lit lightOf(const Frame& f, const Home& h, const Drawable& d)
{
    Lit l;
    l.col = mix(h.hue, kAsleep, h.need);
    if (d.kind == PanelKind::Work)
        l.col = kAmber;
    else if (d.kind == PanelKind::Tasks)
        l.col = mix(l.col, kPale, .5f);
    if (d.kind == PanelKind::Agent)
        l.bright = f.scene.agents[static_cast<std::size_t>(d.index)].running ? 1.f : .45f;
    else if (d.kind == PanelKind::Work)
        l.bright = 1;   // what a session waits for stays bright
    else
        l.bright = .72f + .28f * h.work;
    return l;
}

void arm(Frame& f, const View& v, const Drawable& d, const Arm& a, const Lit& l,
         const std::vector<Beat>& all)
{
    Canvas&     g  = f.g;
    // A long one stays in the background, or a full city would be all arms.
    const float quiet = std::clamp(420 / std::max(1.f, std::hypot(a.to.x - a.from.x, a.to.y - a.from.y)),
                                   .30f, 1.f);
    const float br = l.bright * d.presence;
    const float ka = v.grow(a.from.z), kb = v.grow(a.to.z);
    // The far end comes first, and the board with it.
    const V3    to   = mix(a.from, a.to, ease(d.presence));
    const V3    way  = norm(V3{to.x - a.from.x, to.y - a.from.y, 0});
    const V3    off  = V3{-way.y, way.x, 0} * 7.f;
    const Col   rail = kNight * (6 * d.presence * quiet) + l.col * (.22f * br * quiet);
    for (const float s : {-1.f, 1.f})
        g.line(a.from + off * (s * ka), to + off * (s * kb), 3 * ka, 3 * kb, rail);
    g.line(a.from, to, 1.6f * ka, 1.6f * kb, l.col * (.7f * br * quiet));
    g.glow(a.from, 13 * ka, l.col * br, 2);

    // A call runs out to the terminal, and in from a subagent. Its result comes back.
    if (d.kind != PanelKind::Terminal && d.kind != PanelKind::Agent)
        return;
    const bool agent = d.kind == PanelKind::Agent;
    for (auto b = all.rbegin(); b != all.rend() && b->age < .6f; ++b) {
        const bool call = b->kind == EventKind::CallStarts;
        if ((!call && b->kind != EventKind::ResultArrives) || b->session != d.session ||
            b->agent != (agent ? d.index : -1))
            continue;
        const float u = b->age / (call ? .22f : .4f);
        if (u >= 1)
            continue;
        const AtLevel fresh(g, callLevel(f, d.session, b->age));
        const bool  out = call != agent;
        const float e = call ? u : ease(u), at = out ? e : 1 - e, tail = std::clamp(at + (out ? -.45f : .45f), 0.f, 1.f);
        const V3    p = mix(a.from, a.to, at);
        const Col   c = mix(l.col, kPale, .45f) * ((call ? 1.4f : .8f) * d.presence * b->room);
        g.line(mix(a.from, a.to, tail), p, 1 * ka, 4 * kb, c, 0, 1);
        g.glow(p, (call ? 30 : 20) * v.grow(p.z), c, 2.6f);
    }
}

// A craft brings the board of a new subagent from the roof, on a cable that it pays out,
// and takes the folded board home again when the subagent is done.
constexpr float kFlight = .95f, kFoldFor = .32f, kHome = 1.05f;   // seconds

void craft(Frame& f, const View& v, const Home& h, const Drawable& d, const Place* parent, float born,
           float gone, float room, const Lit& l)
{
    if (born > kFlight + .7f && gone < 0)
        return;
    Canvas&      g    = f.g;
    const float  unit = v.unit;
    const Place& b    = *d.place;
    const V3     to   = toWorld(v.behind(b.x, b.y - b.h / 2, b.z));
    const V3     from = parent ? toWorld(v.behind(parent->x, parent->y - parent->h / 2, parent->z)) : h.t.roof();
    const V3     d3   = to - from;
    const V3     side = norm(V3{d3.z, 0, -d3.x}) * (len(d3) * .22f * (h01(b.key + 3) < .5f ? -1.f : 1.f));
    // It drops off the edge, catches itself and comes in from above.
    const Curve  way{from, from + side + V3{0, 90 * unit, 0}, to + side * .4f + V3{0, -150 * unit, 0}, to};

    const bool  back = gone >= 0;
    const float u    = back ? 1 - ease((gone - kFoldFor * .7f) / (kHome - kFoldFor * .7f)) : ease(born / kFlight);
    if (back && gone > kHome)
        return;
    const Col   hot   = mix(l.col, kPale, .4f);
    const float cable = back ? 1.f : 1 - sat((born - kFlight) / .6f);
    if (u > .01f)
        stroke(g, way, 18, 1.5f * unit, 1.5f * unit, hot * (.55f * cable * h.there), .5f, 1, 0, u);
    if (!back && born > kFlight)
        return;

    const V3    p    = way.at(u);
    const V3    go   = norm(way.at(std::min(1.f, u + .02f)) - way.at(std::max(0.f, u - .02f)));
    const float size = (back ? 1.f : .7f + .3f * u) * unit;
    // Hull, lamps on both ends, and its light on what lies below.
    const V3    half{26 * size, -go.y * 14 * size, 0};
    Col         hull = kNight * 5;
    hull.a           = .95f;
    g.line(p - half, p + half, 9 * size, 9 * size, hull);
    g.line(p - half, p + half, 2.2f * size, 2.2f * size, hot * (1.3f * room));
    g.glow(p + V3{0, 26 * size, 0}, 120 * size, l.col * (.55f * room), 2.2f, .55f);
    for (const float s : {-1.f, 1.f})
        g.glow(p + half * s, 20 * size, hot * (1.7f * room), 2);
    Emitter e;
    e.at       = p;
    e.spreadX  = half;
    e.velocity = go * ((back ? 1.f : -1.f) * -120 * unit) + V3{0, 210 * unit, 0};
    e.outward  = 40 * unit;
    e.count    = static_cast<int>(110 * room);
    e.life     = .42f;
    e.size     = 2.1f * unit;
    e.sizeEnd  = .7f * unit;
    e.stretch  = .03f;
    e.color    = hot * 1.2f;
    e.colorEnd = l.col * .3f;
    e.seed     = b.key + 5;
    g.emit(e);
}

// Subagents stand on a platform of their own, and its underside lights the street.
void platform(Canvas& g, const View& v, const Place& b, const Lit& l, float there)
{
    const float br = l.bright * there, k = v.grow(b.z), hw = b.w / 2 * k * .62f;
    const V3    p  = toWorld(v.behind(b.x, b.y + b.h / 2, b.z));
    block(g, {p.x, 0, p.z + 40}, hw * .62f, hw * .34f, p.y + 26, p.y + 4,
          kNight * (2 * there) + l.col * (.10f * br), kNight * (2 * there) + l.col * (.06f * br),
          kNight * (3 * there), 2, 1, there);
    g.glow(p + V3{0, 34, 0}, hw * 1.3f, l.col * (.42f * br), 2.2f, .30f);
}

PanelInk inkFor(const Home& h, const Drawable& d, const Lit& l)
{
    PanelInk i;
    // The type of a subagent is written in this color on a bar of the same.
    i.frame   = d.kind == PanelKind::Agent ? mix(l.col, kPale, .24f) : l.col;
    i.command = d.kind == PanelKind::Work ? mix(kAmber, kPale, .35f) * 1.05f
                                          : mix(l.col, kPale, .42f) * 1.25f;
    i.prose   = mix(kPale * .62f, Col{.46f, .42f, .56f}, h.need);
    i.quiet   = kPale * .26f;
    i.bright  = l.bright;
    i.fill    = .040f;
    i.header  = d.kind == PanelKind::Tasks ? 0 : .16f;
    i.border  = 1.8f;
    i.radius  = 3;
    return i;
}

void boards(Frame& f, const View& v, const std::vector<Home>& homes, const std::vector<Beat>& all)
{
    std::vector<Drawable> panels = drawables(f);
    std::erase_if(panels, [&](const Drawable& d) { return !homes[static_cast<std::size_t>(d.session)].s; });
    const auto home = [&](const Drawable& d) -> const Home& {
        return homes[static_cast<std::size_t>(d.session)];
    };
    const auto cameAt = [&](const Drawable& d) {
        const Beat* b = newest(all, EventKind::AgentBorn, d.session, d.place->key);
        return b ? b->age : ageOf(f, f.scene.agents[static_cast<std::size_t>(d.index)].life.bornMs);
    };
    for (Drawable& d : panels) {
        const Home& h = home(d);
        if (d.kind == PanelKind::Agent) {
            const Life& life = f.scene.agents[static_cast<std::size_t>(d.index)].life;
            const float born = cameAt(d);
            const float gone = life.goneMs ? std::max(0.f, static_cast<float>(f.now - life.goneMs) / 1000) : -1;
            d.presence       = sat((born - kFlight) / .40f) * (gone < 0 ? 1 : 1 - sat(gone / kFoldFor));
            const Beat* b    = newest(all, gone < 0 ? EventKind::AgentBorn : EventKind::AgentFinishes, d.session, d.place->key);
            const float room = b ? b->room : 1.f;
            const Place* parent =
                d.agent < 0 ? nullptr : f.layout.panel(f.scene.agents[static_cast<std::size_t>(d.agent)].key);
            // What comes and goes is new, like a call.
            const AtLevel level(f.g, callLevel(f, d.session, gone < 0 ? born : gone));
            if (h.card > .5f)
                craft(f, v, h, d, parent, born, gone, room, lightOf(f, h, d));
            if (gone < 0 && born >= kFlight && born < kFlight + 1.6f) {
                // The board falls open and the last drops of its light with it.
                const Place& b_ = *d.place;
                const V3     p  = toWorld(v.behind(b_.x, b_.y - b_.h / 2, b_.z));
                sparks(f.g, p, kX * (b_.w / 2), {}, {0, 60, 0}, 70, static_cast<int>(150 * room), 1.1f,
                       born - kFlight, home(d).hue, b_.key + 7, v.unit);
                f.g.shock({p, born - kFlight, 7 * room, 1200, 90, 3.2f});
            }
        }
        d.presence *= h.card;
    }
    std::erase_if(panels, [](const Drawable& d) { return d.presence <= .004f; });

    // All arms lie behind all boards.
    for (const Drawable& d : panels) {
        const AtLevel level(f.g, d.level);
        const Lit    l = lightOf(f, home(d), d);
        const Place* parent =
            d.agent < 0 ? nullptr
                        : f.layout.panel(f.scene.agents[static_cast<std::size_t>(d.agent)].key);
        {
            const Facing face(f.g);
            arm(f, v, d, armOf(v, home(d), *d.place, parent), l, all);
        }
        if (d.kind == PanelKind::Agent)
            platform(f.g, v, *d.place, l, d.presence);
    }

    const Facing face(f.g);
    for (const Drawable& d : panels) {
        const AtLevel level(f.g, d.level);
        const Place& b    = *d.place;
        const Lit    l    = lightOf(f, home(d), d);
        const float  k    = v.grow(b.z);
        const float  tilt = -b.x / (f.W / 2) * kTilt;
        const V3     at   = v.behind(b.x, b.y, b.z);
        f.g.glow(at, b.w / 2 * k * 1.35f, l.col * (.075f * l.bright * d.presence), 1.5f,
                 b.h / b.w * 1.25f);
        V3 ux{std::cos(tilt), 0, std::sin(tilt)}, uy = kY, middle = at;
        if (d.kind == PanelKind::Agent) {
            // It swings on its hook for a moment.
            const float turn = .05f * ringing(cameAt(d) - kFlight, 1.5f, 2.6f);
            uy     = {-std::sin(turn), std::cos(turn), 0};
            ux     = {ux.x * uy.y, -uy.x * ux.x, ux.z};
            middle = at + (uy - kY) * (b.h / 2 * k);
        }
        panel(f, d, middle, ux * k, uy * k, inkFor(home(d), d, l));
    }
}

// The name and state of a session, on its roof.
void sign(Frame& f, const View& v, const Home& h)
{
    Canvas&        g = f.g;
    const Session& s = *h.s;
    const Place&   p = *h.place;
    if (h.sign <= .004f || h.t.low < 1)
        return;

    const Facing face(g);
    const float  k   = v.grow(p.z), hw = p.w / 2, hh = p.h / 2;
    const V3     ux = kX * k, uy = kY * k, at = v.behind(p.x, p.y, p.z);
    const Lighting q  = h.at(0);
    const float    br = (.40f + .60f * q.work + .55f * q.need + .10f * q.await) * h.sign;
    // Neon hums, each sign in its own uneven way, and never far enough to go out.
    const auto  tone = [&](double hz, int n) {
        return static_cast<float>(std::sin(std::fmod(f.t * hz + h01(s.key + static_cast<Key>(n)), 1.0) * kTau));
    };
    const float hum = 1 + q.work * (.09f * tone(.83, 31) * tone(2.9, 32) + .05f * tone(7.3, 33));

    for (const float d : {-46.f, 46.f})
        g.line(v.behind(h.o.roofX + d, p.y + hh, p.z), v.behind(h.o.roofX + d * .8f, p.y + hh + 26, p.z),
               4 * k, 4 * k, kNight * (5 * h.sign) + h.col * (.10f * h.sign));
    if (!s.life.goneMs)
        g.claim(at, ux, uy, hw, hh);
    if (h.flare > .02f)
        g.glow(at, hw * 1.5f * k, h.col * (.30f * h.flare * h.sign), 1.7f, .42f);
    g.rect(at, ux, uy, hw, hh, 4, 2 + 2.2f * h.flare,
           mix(h.col, kPale, std::min(.45f, .4f * h.flare)) * (1.05f * br * hum * (1 + .7f * h.flare)),
           .055f + .015f * h.flare, .95f * h.sign);

    const bool  need = s.state == State::NeedsYou;
    const Text  line = need && !s.attention.empty() ? s.attention : stateLine(s, f.now);
    const float room = p.w - 24;
    const float nw   = std::min(room, g.width(Font::Head, kNameSize, s.name));
    const float lw   = std::min(room, g.width(Font::Mono, kLineSize, line));
    const Col   name = mix(mix(h.hue, kPale, .55f) * (1.55f * br), kSignRed * (1.5f * h.sign), q.need);
    const Col   text = mix(kPale * (.62f * br), Col{1.f, .30f, .26f} * (.75f * h.sign), q.need);
    g.busy           = s.state == State::Working && !s.life.goneMs;
    g.still          = true;
    g.text(Font::Head, kNameSize, at + ux * (-nw / 2) + uy * (-hh + 28), ux, uy, name, s.name, room);
    g.text(Font::Mono, kLineSize, at + ux * (-lw / 2) + uy * (hh - 11), ux, uy, text, line, room);
    g.busy  = false;
    g.still = false;
}

// What messages do to the two towers.
void messages(const Frame& f, const View& v, std::vector<Home>& homes, const std::vector<Flight>& flying,
              const std::vector<Beat>& all)
{
    for (const Flight& q : flying) {
        if (!q.flies)
            continue;
        Home &           a = homes[static_cast<std::size_t>(q.from)], &b = homes[static_cast<std::size_t>(q.to)];
        const float      room = roomOf(all, f.scene.messages[static_cast<std::size_t>(q.index)].key);
        const FlightTime t    = flightTime(q.age);
        if (a.s) {
            // The light of the sender climbs to its roof, floor after floor going dark
            // below it, and comes back when the bolt has left.
            const float gather = t.launch < 0 ? ease(t.charge) : 1 - ease((t.launch - .25f) / .7f);
            a.drained          = std::max(a.drained, gather * (.45f + .55f * room));
            if (t.launch < 0)
                a.bands.push_back({1 - .97f * ease(t.charge), .07f, -1, kComet * (1.0f * room)});
            a.roof  = std::max(a.roof, room * (t.launch < 0 ? sq(t.charge) : hit(t.launch, .02f, 6)));
            a.flare = std::max(a.flare, room * (t.launch < 0 ? .6f * sq(t.charge) : hit(t.launch, .02f, 6)));
        }
        if (b.s && t.landed >= 0 && b.gone < 0) {
            // From where it struck, light runs up and down through the storeys.
            const float at = 1 - 150 * v.unit / std::max(b.t.h, 200 * v.unit), u = t.landed / .42f;
            const float k  = 1.7f * room * std::exp(-t.landed * 2.2f);
            if (u < 1.4f) {
                b.bands.push_back({at - at * u, .07f, -1, kComet * k});
                b.bands.push_back({at + u, .05f, 1, kComet * k});
            }
            b.flare = std::max(b.flare, 1.2f * room * hit(t.landed - .36f, .04f, 4));
            b.lobby = std::min(2.f, b.lobby + 1.4f * room * hit(t.landed, .02f, 4));
            b.power += .5f * room * hit(t.landed, .02f, 4) * b.there;
        }
    }
}

// Light for the street, the rain and the smog. The first ones, one for each tower, also
// lie on the wet ground.
int lights(Frame& f, const View& v, const std::vector<Home>& homes)
{
    const float K   = f.layout.scale;
    const auto  add = [&](float of, V3 p, float r, Col c) {
        const AtLevel level(f.g, of);
        f.g.light(p * K, r * v.unit * K, c);
    };
    int         n   = 0;
    for (const Home& h : homes) {
        if (!h.s || n >= 24)
            continue;
        const V3 foot{h.t.foot.x, v.ground, h.t.foot.z};
        add(h.level, foot - V3{0, 0, h.t.hd}, 330, h.col * ((.27f - .07f * h.need) * h.power));
        ++n;
    }
    for (const Home& h : homes)
        if (h.s && f.g.lights.size() < 46)
            add(h.level, h.t.roof() + V3{0, h.t.h * .25f, -h.t.hd}, 420,
                h.col * (.16f * h.power + .10f * h.flare + .12f * h.beat * h.need));
    return n;
}

// For bg_arcology.hlsl, which says what lies where.
void constants(Frame& f, const View& v, const std::vector<Home>& homes, const std::vector<Surge>& surges,
               int onGround)
{
    const float K   = f.layout.scale, unit = v.unit;
    const auto  put = [&](std::size_t row, float a, float b, float c, float d) {
        float* u = f.style.user + 4 * row;
        u[0] = a, u[1] = b, u[2] = c, u[3] = d;
    };
    float lit = 0;
    for (const Home& h : homes)
        lit += h.power;
    std::size_t row = 1 + 2 * kMostSurges, columns = 0;
    for (const Home& h : homes) {
        if (!h.s || h.needs < .9f || h.wake > .5f || columns == 8)
            continue;
        const V3    p = (h.t.roof() + V3{0, -1000 * unit, 0}) * K;
        const float k = h.there * (.5f + .8f * h.beat) * (h.wake < 0 ? 1 : 1 - 2 * h.wake);
        put(row++, p.x, p.y, p.z, k * f.inBackground(h.level));
        ++columns;
    }
    for (std::size_t i = 0; i < surges.size(); ++i) {
        const Surge& s = surges[i];
        const V3     p = s.at * (1 / unit);
        put(1 + 2 * i, p.x, p.z, s.front(unit) / unit,
            s.power * std::exp(-s.age * 1.5f) * f.inBackground(s.level));
        put(2 + 2 * i, s.c.r, s.c.g, s.c.b, 0);
    }
    put(0, static_cast<float>(onGround), static_cast<float>(surges.size()), static_cast<float>(columns),
        1 - sat(lit / .8f));
}

void draw(Frame& f)
{
    camera(f);
    const View                v(f.W);
    const std::vector<Beat>   all    = beats(f.scene, f.now);
    const std::vector<Flight> flying = flightsOf(f);

    std::vector<Home> homes(f.scene.sessions.size());
    for (std::size_t i = 0; i < homes.size(); ++i)
        if (const Place* p = f.layout.session(f.scene.sessions[i].key))
            homes[i] = homeOf(f, v, static_cast<int>(i), *p, all);
    messages(f, v, homes, flying, all);
    const std::vector<Surge> surges = surgesOf(homes, all);
    constants(f, v, homes, surges, lights(f, v, homes));

    // With a very busy hour only the newest windows are reflected.
    int mirrored = 2500;
    for (const Home& h : homes)
        if (h.s && h.there > .004f) {
            const AtLevel level(f.g, h.level);
            reflection(f, v, h, mirrored);
        }

    splashes(f.g, v);
    city(f, v, homes, flying, all, surges);
    cables(f, v, homes);
    boards(f, v, homes, all);
    for (const Home& h : homes)
        if (h.s) {
            const AtLevel level(f.g, h.level);
            sign(f, v, h);
        }

    stream(f, mix(kMagenta, kPale, .25f) * 1.15f, kPale * .72f);
}

} // namespace

const Look kArcology{"arcology", L"Arcology", {}, layout, draw, kBg_arcology};

} // namespace cx::wet
