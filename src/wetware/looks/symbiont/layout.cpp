#include "looks/symbiont/layout_boxes.h"
#include "looks/symbiont/parts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

// Every session gets a chamber, and everything of a session stays inside it. So a new node
// or subagent only ever has to look for room among its own.
namespace cx::wet::symbiont {

V3 sporeAt(Key key, float age, float R, float M)
{
    const float in = 1.12f * R, u = sat(age / 3600);
    const float r  = std::sqrt(in * in + (M * M - in * in) * u);
    const float a  = kTau * h01(key);
    return {r * std::cos(a), r * std::sin(a), 0};
}

float sporeSize(std::size_t nodes, float R, float M)
{
    const float area = M * M - R * R;
    return std::clamp(.42f * std::sqrt(area / static_cast<float>(nodes + 8)), 3.f, 15.f);
}

namespace {

constexpr float kLeast = 5;      // between two things of a chamber
constexpr float kStep  = 13;    // between two places that are tried
constexpr float kWall  = 9;      // from the border of a chamber to what is in it

struct P2 {
    float x = 0, y = 0;
};

Area moved(const Area& a, float x, float y) { return {a.x0 + x, a.y0 + y, a.x1 + x, a.y1 + y}; }

bool overlap(const Area& a, const Area& b, float gap)
{
    return a.x0 < b.x1 + gap && b.x0 < a.x1 + gap && a.y0 < b.y1 + gap && b.y0 < a.y1 + gap;
}

bool overlap(const Area& a, P2 c, float r)
{
    const float dx = std::max({a.x0 - c.x, 0.f, c.x - a.x1}), dy = std::max({a.y0 - c.y, 0.f, c.y - a.y1});
    return dx * dx + dy * dy < r * r;
}

// Whether the way from p to q leads through the area.
bool crosses(P2 p, P2 q, const Area& a)
{
    float      t0 = 0, t1 = 1;
    const auto slab = [&](float at, float to, float lo, float hi) {
        if (std::fabs(to) < 1e-4f)
            return at > lo && at < hi;
        const float u = (lo - at) / to, v = (hi - at) / to;
        t0 = std::max(t0, std::min(u, v));
        t1 = std::min(t1, std::max(u, v));
        return t0 < t1;
    };
    return slab(p.x, q.x - p.x, a.x0, a.x1) && slab(p.y, q.y - p.y, a.y0, a.y1);
}

float widthOf(const Metrics& m, Font f, float size, const Text& t)
{
    float w = 0;
    Canvas::forEach(t.str(), [&](char32_t c) { w += m.advance(f, c); });
    return w * size;
}

// ---------------------------------------------------------------- chambers

struct Tiles {
    const std::vector<float>& weight;
    const std::vector<Key>&   key;

    static float misfit(const Area& a)
    {
        // Titles lie, so an upright chamber is worse than a wide one.
        const float off = std::log(a.w() / a.h() / 1.3f), narrow = std::max(0.f, 300 - a.w()) / 60;
        const float low = std::max(0.f, 330 - a.h()) / 60;
        return off * off * (off < 0 ? 2.2f : 1.f) + narrow * narrow + low * low;
    }

    // Cuts the area in two again and again, so that no border runs through the whole
    // picture. Of the ways to cut it takes the one whose chambers have the best shape.
    float cut(std::size_t first, std::size_t n, const Area& a, std::vector<Area>& out) const
    {
        if (n == 1) {
            out.assign(1, a);
            return misfit(a);
        }
        const std::size_t half = n / 2, reach = n > 20 ? 0 : 1;
        float             best = 1e30f, all = 0;
        for (std::size_t i = 0; i < n; ++i)
            all += weight[first + i];
        std::vector<Area> left, right;
        for (std::size_t k = std::max<std::size_t>(1, half - std::min(half, reach)); k <= std::min(n - 1, half + reach); ++k) {
            float part = 0;
            for (std::size_t i = 0; i < k; ++i)
                part += weight[first + i];
            const float at = part / all + .05f * (h01(key[first] * 31 + n) - .5f);
            for (const bool across : {false, true}) {
                Area p = a, q = a;
                if (across)
                    p.y1 = q.y0 = a.y0 + a.h() * at;
                else
                    p.x1 = q.x0 = a.x0 + a.w() * at;
                float cost = cut(first, k, p, left);
                if (cost >= best)
                    continue;
                cost += cut(first + k, n - k, q, right);
                if (cost < best) {
                    best = cost;
                    out  = left;
                    out.insert(out.end(), right.begin(), right.end());
                }
            }
        }
        return best;
    }
};

// ---------------------------------------------------------------- one chamber

// Something that has a place: a round body, a text, or both.
struct Thing {
    P2          at;
    float       r = -1;          // below 0 without a body
    Area        text;
    bool        says = false;
    P2          root;            // where its stalk comes from
    bool        hangs = false;   // has a stalk
    std::size_t node  = kNone;   // index into Scene::nodes
    float       hold  = 1e9f;    // what it costs to send it away, for a node that may go

    static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
};

// A place for the text beside a body, from its middle.
struct Side {
    Area  text;
    float cost = 0;
};

// What looks for a place.
struct Seeker {
    float             r = 0;
    std::vector<Side> sides;     // empty without text
    P2                root;
    float             rim   = 0; // it wants to be that far from `root`
    float             angle = 0, turn = 0;   // and in this direction, with that force
    float             pull  = .6f;
    float             into  = 0; // how far its body may reach into the mantle
    Key               key   = 0;
};

struct Found {
    P2                       at;
    int                      side = -1;
    std::vector<std::size_t> away;   // things that have to go for it
};

struct Chamber {
    std::size_t        out = 0;      // index into Layout::sessions
    Area               in;
    P2                 organ;
    float              R = 0, M = 0;
    std::vector<Thing> things;       // the mantle and the name first
    int                room = 0;     // titled nodes that fit well
    float              air  = 0;     // between them when they are spread over the chamber
    float              nodeR = 15, titleW = 230;
    std::size_t        tight = 0;    // how much less air there is by now: what did not fit once will not again

    bool find(const Seeker& s, float gap, bool push, Found& best) const;
};

bool Chamber::find(const Seeker& s, float gap, bool push, Found& best) const
{
    float                    least = 1e8f;
    std::vector<std::size_t> away;
    const std::size_t        sides = std::max<std::size_t>(s.sides.size(), 1);
    const int                nx = static_cast<int>(in.w() / kStep), ny = static_cast<int>(in.h() / kStep);
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const auto     cell = static_cast<std::uint64_t>(j * 4096 + i);
            const P2       c{in.x0 + (static_cast<float>(i) + h01(cell * 7 + 1)) * kStep,
                             in.y0 + (static_cast<float>(j) + h01(cell * 7 + 2)) * kStep};
            if (c.x - s.r < in.x0 || c.x + s.r > in.x1 || c.y - s.r < in.y0 || c.y + s.r > in.y1)
                continue;
            const float ox = c.x - organ.x, oy = c.y - organ.y, reach = M + s.r - s.into + kLeast;
            if (ox * ox + oy * oy < reach * reach)
                continue;

            const float dx = c.x - s.root.x, dy = c.y - s.root.y;
            float       cost = s.pull * std::fabs(std::sqrt(dx * dx + dy * dy) - s.rim) + 22 * h01(s.key + cell);
            if (s.turn > 0)
                cost += s.turn * std::fabs(std::remainder(std::atan2(dy, dx) - s.angle, kTau));
            if (cost >= least)
                continue;

            for (std::size_t k = 0; k < sides; ++k) {
                const bool says = !s.sides.empty();
                const Area q    = says ? moved(s.sides[k].text, c.x, c.y) : Area{};
                float      sum  = cost + (says ? s.sides[k].cost : 0);
                if (says && (q.x0 < in.x0 || q.x1 > in.x1 || q.y0 < in.y0 || q.y1 > in.y1))
                    continue;
                if (says) {
                    // A title points away from the organ, so that its stalk ends at the form.
                    const float lean = (q.x0 + q.x1) / 2 - c.x;
                    if (lean * ox < 0)
                        sum += 26 * std::min(1.f, std::fabs(ox) / M);
                }
                away.clear();
                for (std::size_t t = 0; t < things.size() && sum < least; ++t) {
                    const Thing& o = things[t];
                    // The mantle has no need for air, and a body was checked against it above.
                    const float g = t == 0 ? kLeast : gap;
                    bool hit = false;
                    if (o.r >= 0) {
                        const float ax = c.x - o.at.x, ay = c.y - o.at.y, both = s.r + o.r + g;
                        hit = (t > 0 && ax * ax + ay * ay < both * both) || (says && overlap(q, o.at, o.r + g));
                    }
                    if (!hit && o.says)
                        hit = overlap(o.text, c, s.r + g) || (says && overlap(q, o.text, g));
                    if (hit) {
                        sum += push ? o.hold : 1e9f;
                        away.push_back(t);
                        continue;
                    }
                    if (o.says && crosses(s.root, c, o.text))
                        sum += t == 1 ? 130.f : 55.f;
                    if (says && o.hangs && crosses(o.root, o.at, q))
                        sum += 55;
                }
                if (sum < least) {
                    least     = sum;
                    best.at   = c;
                    best.side = says ? static_cast<int>(k) : -1;
                    best.away = away;
                }
            }
        }
    return least < 1e8f;
}

// ---------------------------------------------------------------- the search

class Search {
public:
    Search(LayoutTask& task, Layout& out) : task_(task), scene_(task.scene), out_(out) {}
    void run();

private:
    struct Rank {
        int          group = 0;
        std::int64_t atMs  = 0;
        Key          key   = 0;
        std::size_t  node  = 0;
        bool operator<(const Rank& o) const   // the most important first
        {
            return group != o.group ? group > o.group : atMs != o.atMs ? atMs > o.atMs : key < o.key;
        }
    };

    void  chambers();
    Place sessionIn(const Session& s, const Area& tile, int buds, bool busy) const;
    void  enter(std::size_t session, const Place& p);
    void  measure(Chamber& c) const;

    void budOf(const Wanted& w);
    void addBud(Chamber& c, const Place& p, P2 root);

    float       age(const Node& n) const { return static_cast<float>(scene_.madeMs - n.atMs) / 1000.f; }
    bool        stays(const Node& n) const { return n.outcome == Outcome::Running || n.work >= 0 || waits(n); }
    bool        waits(const Node& n) const;
    int         groupOf(const Node& n) const;
    float       holdOf(const Node& n) const;
    P2          rootOf(const Chamber& c, const Node& n, bool& bud) const;
    void        addNode(Chamber& c, const Place& p, std::size_t node);
    bool        nodeOf(Chamber& c, const Rank& r, float angle, bool push);
    void        letGo(Chamber& c, std::vector<std::size_t> things);
    void        fill(std::vector<Rank>& ranks, Chamber& c);
    void        keep();
    std::int64_t before() const;

    Chamber* of(int session)
    {
        const int k = at_[static_cast<std::size_t>(session)];
        return k < 0 ? nullptr : &cells_[static_cast<std::size_t>(k)];
    }

    LayoutTask&                          task_;
    const Scene&                         scene_;
    Layout&                              out_;
    float                                W_ = 0, H_ = 0;
    std::vector<Chamber>                 cells_;
    std::vector<int>                     at_;      // by session, -1 for one that left
    std::unordered_map<Key, std::size_t> place_;   // index into out_.nodes
};

// The time of the scene that a layout was made for, in floats that hold it exactly. What
// is younger is new, and what is older and has no place has sunk already.
std::int64_t Search::before() const
{
    const std::vector<float>& e = task_.previous->extra;
    return e.size() < 3 ? 0
                        : (static_cast<std::int64_t>(e[0]) << 40) | (static_cast<std::int64_t>(e[1]) << 20) |
                              static_cast<std::int64_t>(e[2]);
}

void Search::chambers()
{
    const std::size_t  n = task_.sessions.size();
    std::vector<float> weight(n);
    std::vector<Key>   key(n);
    std::vector<int>   buds(n), nodes(n);
    for (std::size_t k = 0; k < n; ++k)
        at_[static_cast<std::size_t>(task_.sessions[k])] = static_cast<int>(k);
    for (const Wanted& w : task_.wanted)
        if (w.kind == PanelKind::Agent || w.kind == PanelKind::Tasks)
            ++buds[static_cast<std::size_t>(at_[static_cast<std::size_t>(w.session)])];
    for (const Node& q : scene_.nodes)
        if (const int k = at_[static_cast<std::size_t>(q.session)]; k >= 0)
            ++nodes[static_cast<std::size_t>(k)];
    for (std::size_t k = 0; k < n; ++k) {
        const Session& s = scene_.sessions[static_cast<std::size_t>(task_.sessions[k])];
        key[k]           = s.key;
        weight[k]        = (s.state == State::Working ? 1.15f : s.state == State::Idle ? .72f : .95f) +
                    .09f * static_cast<float>(std::min(buds[k], 7)) +
                    .25f * std::min(1.f, static_cast<float>(nodes[k]) / 60);
    }
    std::vector<Area> tiles;
    Tiles{weight, key}.cut(0, n, {-W_ / 2, -H_ / 2, W_ / 2, H_ / 2}, tiles);
    for (std::size_t k = 0; k < n; ++k) {
        const std::size_t i = static_cast<std::size_t>(task_.sessions[k]);
        enter(i, sessionIn(scene_.sessions[i], tiles[k], buds[k], nodes[k] > 12));
    }
}

// What the camera moves at the edge of the picture, and the wall.
Area inside(const Area& tile, float W, float H)
{
    const float turn = (W / 2 * kYaw + H / 2 * kPitch) / kDist;
    const float mx = kShiftX + W / 2 * turn + 4, my = kShiftY + H / 2 * turn + 4;
    Area        a{tile.x0 + kWall, tile.y0 + kWall, tile.x1 - kWall, tile.y1 - kWall};
    a.x0 = std::max(a.x0, -W / 2 + mx);
    a.x1 = std::min(a.x1, W / 2 - mx);
    a.y0 = std::max(a.y0, -H / 2 + my);
    a.y1 = std::min(a.y1, H / 2 - my);
    return a;
}

Place Search::sessionIn(const Session& s, const Area& tile, int buds, bool busy) const
{
    const Area  in   = inside(tile, W_, H_);
    const float mean = std::sqrt(in.w() * in.h());
    // Titles do not shrink with the chamber, so in a small one the mantle has to give way.
    const float share = busy ? .355f - .013f * static_cast<float>(std::min(buds, 7)) - .065f * sat((520 - mean) / 120) : .40f;

    // Name and state. The state changes while the place does not, so there is room for more
    // than it says now.
    float       size  = std::clamp(mean * .034f, 20.f, 34.f);
    const float most  = std::min(420.f, in.w() - 2);
    const float unit  = widthOf(task_.metrics, Font::Head, 1, s.name);
    if (unit * size > most)
        size = std::max(20.f, most / unit);
    const float state = widthOf(task_.metrics, Font::Body, kStateSize, stateLine(s, scene_.madeMs)) + 12;
    const float nameW = std::min(most, std::max({unit * size + 2, state, std::clamp(in.w() * .45f, 230.f, 330.f)}));
    const float up = kRise * size, down = 2 * kStateLine + kDrop * kStateSize, nameH = up + down;

    const float M = std::max(40.f, std::min({mean * share, (in.h() - nameH - 2 * kLeast) / 2, in.w() / 2 - 2, 450.f}));
    const float R = std::min(M / (2.f + .4f * sat((M - 130) / 260)), 172.f);

    // The organ stands off the middle, and the name hangs below its mantle to one side.
    const float slackX = in.w() / 2 - M, slackY = in.h() - 2 * M - nameH - 2 * kLeast;
    const float sx = 2 * h01(s.key * 3 + 1) - 1, sy = .22f + .56f * h01(s.key * 3 + 2);
    const float x = (in.x0 + in.x1) / 2 + slackX * .55f * sx;
    const float y = in.y0 + M + std::max(0.f, slackY) * sy;
    const float side = .55f * M * (2 * h01(s.key * 3 + 3) - 1);
    const float nx   = std::clamp(x + side - nameW / 2, in.x0, std::max(in.x0, in.x1 - nameW));
    const float off  = std::max({nx - x, 0.f, x - nx - nameW}), rim = M + kLeast + 1;
    const float top  = std::min(y + (off < rim ? std::sqrt(rim * rim - off * off) : 0.f), in.y1 - nameH);

    Place p;
    p.key          = s.key;
    p.x            = x;
    p.y            = y;
    p.hw           = tile.w() / 2;
    p.hh           = tile.h() / 2;
    p.v[kOrganR]   = R;
    p.v[kMantleR]  = M;
    p.v[kChamberX] = (tile.x0 + tile.x1) / 2;
    p.v[kChamberY] = (tile.y0 + tile.y1) / 2;
    p.v[kNameX]    = nx - x;
    p.v[kNameY]    = top + up - y;
    p.v[kNameSize] = size;
    p.v[kNameW]    = nameW;
    return p;
}

void Search::enter(std::size_t session, const Place& p)
{
    Chamber c;
    c.out   = out_.sessions.size();
    c.organ = {p.x, p.y};
    c.R     = p.v[kOrganR];
    c.M     = p.v[kMantleR];
    c.in    = inside({p.v[kChamberX] - p.hw, p.v[kChamberY] - p.hh, p.v[kChamberX] + p.hw, p.v[kChamberY] + p.hh}, W_, H_);
    Thing mantle;
    mantle.at = c.organ;
    mantle.r  = c.M;
    Thing name;
    name.text = nameArea(p);
    name.says = true;
    c.things  = {mantle, name};
    at_[session] = static_cast<int>(cells_.size());
    cells_.push_back(std::move(c));
    out_.sessions.push_back(p);
}

// How many nodes, how large, and how far apart, once the buds have their places.
void Search::measure(Chamber& c) const
{
    float free = c.in.w() * c.in.h() - kPi * c.M * c.M;
    for (const Thing& t : c.things)
        if (t.node == Thing::kNone && &t != &c.things[0])
            free -= (t.r > 0 ? 4.4f * t.r * t.r : 0) + (t.says ? 1.15f * t.text.w() * t.text.h() : 0);
    free            = std::max(free, 1.f);
    c.room          = std::clamp(static_cast<int>(free / 14000), 3, 30);
    const float own = free / static_cast<float>(c.room);
    c.nodeR         = std::clamp(.085f * std::sqrt(own), 13.f, 19.f);
    c.titleW        = std::clamp(c.in.w() * .37f, 110.f, 230.f);
    // (w + air) * (h + air) is what each of them has, less what packing never fills.
    const float w = c.titleW * .8f + 2 * c.nodeR + 6, h = 2 * c.nodeR, b = w + h;
    c.air = std::max(kLeast, (std::sqrt(b * b + 4 * std::max(0.f, own * .52f - w * h)) - b) / 2);
}

// ------------------------------------------------------------ subagents, task lists

void Search::addBud(Chamber& c, const Place& p, P2 root)
{
    Thing t;
    t.at    = {p.x, p.y};
    t.r     = p.v[kBudR];
    t.says  = p.v[kBudLines] > 0;
    t.text  = t.says ? budArea(p) : Area{};
    t.root  = root;
    t.hangs = true;
    c.things.push_back(t);
}

void Search::budOf(const Wanted& w)
{
    Chamber& c = *of(w.session);
    P2       root = c.organ;
    bool     child = false;
    float    r = std::clamp(.30f * c.R, 22.f, 44.f), first = 0, second = 0;
    if (w.kind == PanelKind::Agent) {
        const Agent& a = scene_.agents[static_cast<std::size_t>(w.index)];
        first  = widthOf(task_.metrics, Font::SansSemi, kTitleSize, a.type);
        second = widthOf(task_.metrics, Font::Body, kTitleSize, a.task);
        if (!a.running)
            r = std::max(22.f, .85f * r);
        if (a.parent >= 0)
            if (const Place* p = out_.panel(scene_.agents[static_cast<std::size_t>(a.parent)].key)) {
                root  = {p->x, p->y};
                child = true;
            }
    } else {
        const TaskList& l = scene_.tasks[static_cast<std::size_t>(w.index)];
        first = widthOf(task_.metrics, Font::SansSemi, kTitleSize, doneText(l));
        // Which one is active changes, the width does not.
        second = 150;
        for (const Todo& t : l.items)
            if (t.state == TodoState::Active)
                second = std::max(second, widthOf(task_.metrics, Font::Body, kTitleSize, t.text));
    }

    Place p = placeFor(w);
    Found f;
    int   lines = second > 0 ? 2 : 1;
    float most  = std::clamp(c.in.w() * .36f, 120.f, 230.f), wide = 0;
    bool  found = false;
    // With less and less text, and only at the end in the place of a node that works.
    for (int attempt = 0; attempt < 5 && !found; ++attempt) {
        if (attempt == 2)
            most = 110;
        if (attempt == 3) {
            lines = 1;
            r     = 22;
        }
        if (attempt == 4)
            lines = 0;
        wide = std::min(most, (lines > 1 ? std::max(first, second) : first) + 1);

        Seeker s;
        s.r    = r;
        s.key  = w.key;
        s.root = root;
        s.rim  = child ? 2 * r + 34 : c.M + .8f * r;
        s.into = .7f * r;
        s.angle = kTau * h01(w.key * 5 + 1);
        s.turn  = child ? 0.f : 14.f;
        if (lines > 0) {
            const float up = kRise * kTitleSize, h = up + static_cast<float>(lines - 1) * kBudLine + kDrop * kTitleSize;
            const float x = r * 1.12f + 6;
            s.sides = {{{x, -h / 2, x + wide, h / 2}, 0},
                       {{-x - wide, -h / 2, -x, h / 2}, 0},
                       {{-wide / 2, x - 2, wide / 2, x - 2 + h}, 12}};
        }
        found = c.find(s, attempt == 0 ? 12.f : kLeast, task_.previous && attempt > 0, f);
    }
    if (!found) {
        const float a = kTau * h01(w.key * 5 + 1);
        f.at = {std::clamp(c.organ.x + c.M * std::cos(a), c.in.x0 + r, c.in.x1 - r),
                std::clamp(c.organ.y + c.M * std::sin(a), c.in.y0 + r, c.in.y1 - r)};
        lines = 0;
    }
    p.x         = f.at.x;
    p.y         = f.at.y;
    p.hw = p.hh = r;
    p.v[kBudR]  = r;
    if (lines > 0) {
        const float up = kRise * kTitleSize, h = up + static_cast<float>(lines - 1) * kBudLine + kDrop * kTitleSize;
        const float x = r * 1.12f + 6;
        p.v[kBudTextX] = f.side == 0 ? x : f.side == 1 ? -x - wide : -wide / 2;
        p.v[kBudTextY] = up + (f.side == 2 ? x - 2 : -h / 2);
        p.v[kBudTextW] = wide;
        p.v[kBudLines] = static_cast<float>(lines);
    }
    letGo(c, f.away);
    addBud(c, p, root);
    out_.panels.push_back(p);
}

// ---------------------------------------------------------------------- nodes

bool Search::waits(const Node& n) const
{
    if (n.kind != NodeKind::Permission && n.kind != NodeKind::Question && n.kind != NodeKind::Elicit &&
        n.kind != NodeKind::Notice)
        return false;
    const Session& s = scene_.sessions[static_cast<std::size_t>(n.session)];
    return s.state == State::NeedsYou && n.outcome != Outcome::Done && n.outcome != Outcome::Failed &&
           n.atMs >= std::max(s.stateMs, s.lastMs) - 10'000;
}

int Search::groupOf(const Node& n) const
{
    if (n.outcome == Outcome::Running || n.work >= 0)
        return 6;
    if (waits(n))
        return 5;
    const float a = age(n);
    if (n.outcome == Outcome::Failed && a < 600)
        return 4;
    return a < 12 ? 3 : n.kind == NodeKind::Prompt ? 2 : 1;
}

// Between other places that are as good, the one of the oldest and least important goes.
float Search::holdOf(const Node& n) const
{
    if (stays(n))
        return 1e9f;
    return 120.f + 160.f * static_cast<float>(groupOf(n) - 1) + 90 / (1 + std::max(age(n), 0.f) / 240);
}

P2 Search::rootOf(const Chamber& c, const Node& n, bool& bud) const
{
    bud = false;
    if (n.agent >= 0)
        if (const Place* p = out_.panel(scene_.agents[static_cast<std::size_t>(n.agent)].key)) {
            bud = true;
            return {p->x, p->y};
        }
    return c.organ;
}

void Search::addNode(Chamber& c, const Place& p, std::size_t node)
{
    const Node& n = scene_.nodes[node];
    Thing       t;
    bool        bud = false;
    t.at    = {p.x, p.y};
    t.r     = p.v[kNodeR];
    t.says  = p.v[kTitled] > 0;
    t.text  = t.says ? titleArea(p) : Area{};
    t.root  = rootOf(c, n, bud);
    t.hangs = true;
    t.node  = node;
    t.hold  = holdOf(n);
    c.things.push_back(t);
    place_[p.key] = out_.nodes.size();
    out_.nodes.push_back(p);
}

void Search::letGo(Chamber& c, std::vector<std::size_t> things)
{
    std::sort(things.rbegin(), things.rend());
    for (const std::size_t t : things) {
        const Node& n   = scene_.nodes[c.things[t].node];
        Place&      p   = out_.nodes[place_.at(n.key)];
        p.v[kTitled]    = 0;
        p.v[kLetGo]     = std::max(age(n), .001f);
        c.things.erase(c.things.begin() + static_cast<std::ptrdiff_t>(t));
    }
}

bool Search::nodeOf(Chamber& c, const Rank& rank, float angle, bool push)
{
    const Node& n = scene_.nodes[rank.node];
    const float name = widthOf(task_.metrics, Font::SansSemi, kTitleSize, n.name);
    const float object = n.object.empty() ? 0 : kTitleGap + widthOf(task_.metrics, Font::Body, kTitleSize, n.object);
    float       wide = std::min(c.titleW, name + object + 1);
    const float r = std::min(24.f, c.nodeR * (n.kind == NodeKind::Prompt ? 1.35f : rank.group == 6 ? 1.2f : 1.f) *
                                       (.94f + .12f * h01(n.key * 3)));

    bool   bud = false;
    Seeker s;
    s.r     = r;
    s.key   = n.key;
    s.root  = rootOf(c, n, bud);
    // Not all at the rim: a column of titles would read as a list.
    s.rim   = bud ? 70.f : c.M + r + 8 + h01(n.key * 5) * std::clamp(2.2f * c.air, 40.f, 170.f);
    s.pull  = bud ? .8f : .55f;
    s.angle = angle;
    s.turn  = bud ? 0.f : 42.f;
    const float x    = r * 1.12f + 5, half = .62f * kTitleSize;
    const auto  beside = [&] {
        s.sides = {{{x, -half, x + wide, half}, 0}, {{-x - wide, -half, -x, half}, 0}};
    };
    beside();

    Found f;
    bool  found = false;
    constexpr std::array<float, 4> kAir{1.f, .55f, .25f, 0.f};
    for (; !found && c.tight < kAir.size(); c.tight += !found)
        found = c.find(s, std::max(kLeast, c.air * kAir[c.tight]), false, f);
    c.tight = std::min(c.tight, kAir.size() - 1);
    for (const float less : {120.f, 84.f})
        if (!found && wide > less) {
            wide = less;
            beside();
            found = c.find(s, kLeast, false, f);
        }
    if (!found && push) {
        // Only for something that is more important than what has to go for it.
        const float own = holdOf(n);
        found = c.find(s, kLeast, true, f) &&
                std::all_of(f.away.begin(), f.away.end(), [&](std::size_t t) { return c.things[t].hold < own; });
    }
    if (!found && rank.group >= 5) {
        s.sides.clear();
        found = c.find(s, kLeast, false, f);
    }
    if (!found)
        return false;

    letGo(c, f.away);
    Place p;
    p.key       = n.key;
    p.x         = f.at.x;
    p.y         = f.at.y;
    p.hw = p.hh = r;
    p.v[kNodeR] = r;
    if (f.side >= 0) {
        p.v[kNodeTextX] = f.side == 0 ? x : -x - wide;
        p.v[kNodeTextY] = .3f * kTitleSize;
        p.v[kNodeTextW] = wide;
        p.v[kTitled]    = 1;
    }
    addNode(c, p, rank.node);
    return true;
}

// The first nodes of a chamber, all around its organ.
void Search::fill(std::vector<Rank>& ranks, Chamber& c)
{
    std::sort(ranks.begin(), ranks.end());
    // An hour with many questions would show nothing but them.
    int prompts = std::clamp(c.room / 6, 1, 3);
    for (Rank& r : ranks)
        if (r.group == 2 && --prompts < 0)
            r.group = 1;
    std::sort(ranks.begin(), ranks.end());

    const float start = kTau * h01(out_.sessions[c.out].key * 11);
    int         have = 0, failed = 0;
    for (const Rank& r : ranks) {
        if (have >= c.room && r.group < 5)
            break;
        if (nodeOf(c, r, start + 2.39996f * static_cast<float>(have), false))
            ++have;
        else if (++failed > 5)
            break;
    }
}

// What has a place keeps it.
void Search::keep()
{
    const Layout& old = *task_.previous;
    for (std::size_t i = 0; i < scene_.sessions.size(); ++i)
        if (!scene_.sessions[i].life.goneMs)
            if (const Place* p = old.session(scene_.sessions[i].key))
                enter(i, *p);

    std::vector<const Wanted*> fresh;
    for (const Wanted& w : task_.wanted)
        if (const Place* p = old.panel(w.key)) {
            Place q = *p;
            q.kind  = w.kind;
            out_.panels.push_back(q);
        }
    for (const Wanted& w : task_.wanted) {
        if (w.kind != PanelKind::Agent && w.kind != PanelKind::Tasks)
            continue;
        Chamber& c = *of(w.session);
        if (const Place* p = old.panel(w.key)) {
            const int parent = w.kind == PanelKind::Agent ? scene_.agents[static_cast<std::size_t>(w.index)].parent : -1;
            const Place* from = parent >= 0 ? old.panel(scene_.agents[static_cast<std::size_t>(parent)].key) : nullptr;
            addBud(c, *p, from ? P2{from->x, from->y} : c.organ);
        } else {
            fresh.push_back(&w);
        }
    }

    const std::int64_t             last = before();
    std::vector<std::vector<Rank>> come(cells_.size());
    std::vector<int>               titled(cells_.size());
    for (std::size_t i = 0; i < scene_.nodes.size(); ++i) {
        const Node&  n = scene_.nodes[i];
        const Place* p = old.node(n.key);
        Chamber*     c = of(n.session);
        if (!c) {
            // Its session is leaving, and goes with all it has.
            if (p)
                out_.nodes.push_back(*p);
            continue;
        }
        const std::size_t k = static_cast<std::size_t>(at_[static_cast<std::size_t>(n.session)]);
        if (p && p->v[kLetGo] > 0) {
            if (age(n) - p->v[kLetGo] < kSinkS)
                out_.nodes.push_back(*p);
        } else if (p) {
            addNode(*c, *p, i);
            titled[k] += p->v[kTitled] > 0;
        } else if (std::max(n.atMs, n.seenMs) > last || n.outcome == Outcome::Running || n.work >= 0) {
            come[k].push_back({groupOf(n), n.atMs, n.key, i});
        }
    }

    // A subagent comes before nodes: it takes the place of some if it has to.
    for (const Wanted* w : fresh)
        budOf(*w);

    for (std::size_t k = 0; k < cells_.size(); ++k) {
        Chamber& c = cells_[k];
        measure(c);
        std::sort(come[k].begin(), come[k].end());
        if (come[k].size() > static_cast<std::size_t>(c.room) + 8)
            come[k].resize(static_cast<std::size_t>(c.room) + 8);
        titled[k] = static_cast<int>(std::count_if(c.things.begin(), c.things.end(),
                                                   [](const Thing& t) { return t.node != Thing::kNone && t.says; }));
        for (const Rank& r : come[k]) {
            if (titled[k] >= c.room) {
                std::size_t out = Thing::kNone;
                Rank        least;
                for (std::size_t t = 0; t < c.things.size(); ++t) {
                    if (c.things[t].node == Thing::kNone || c.things[t].hold > 1e8f)
                        continue;
                    const Node& n = scene_.nodes[c.things[t].node];
                    const Rank  q{groupOf(n), n.atMs, n.key, c.things[t].node};
                    if (out == Thing::kNone || least < q) {
                        out   = t;
                        least = q;
                    }
                }
                if (out != Thing::kNone && r < least)
                    letGo(c, {out});
                else if (r.group < 5)
                    continue;
            }
            nodeOf(c, r, kTau * h01(r.key), true);
            titled[k] = static_cast<int>(std::count_if(c.things.begin(), c.things.end(), [](const Thing& t) {
                return t.node != Thing::kNone && t.says;
            }));
        }
    }
}

void Search::run()
{
    const float n    = static_cast<float>(task_.sessions.size());
    const float most = std::clamp(task_.H / task_.ui / 900, 1.f, 1.6f);
    out_.scale       = task_.previous ? task_.previous->scale : task_.fitScale(380'000 * n, 1, most);
    out_.extra       = {static_cast<float>(scene_.madeMs >> 40), static_cast<float>((scene_.madeMs >> 20) & 0xFFFFF),
                        static_cast<float>(scene_.madeMs & 0xFFFFF)};
    W_ = task_.W / out_.scale;
    H_ = task_.H / out_.scale;
    at_.assign(scene_.sessions.size(), -1);
    out_.nodes.reserve(scene_.nodes.size());

    if (task_.previous) {
        keep();
    } else if (!task_.sessions.empty()) {
        chambers();
        for (const Wanted& w : task_.wanted)
            if (w.kind == PanelKind::Agent || w.kind == PanelKind::Tasks)
                budOf(w);
        std::vector<std::vector<Rank>> ranks(cells_.size());
        for (std::size_t i = 0; i < scene_.nodes.size(); ++i) {
            const Node& q = scene_.nodes[i];
            if (const int k = at_[static_cast<std::size_t>(q.session)]; k >= 0)
                ranks[static_cast<std::size_t>(k)].push_back({groupOf(q), q.atMs, q.key, i});
        }
        for (std::size_t k = 0; k < cells_.size(); ++k) {
            measure(cells_[k]);
            fill(ranks[k], cells_[k]);
        }
    }

    // Terminals and work have no body of their own. Work sits where its node is.
    std::unordered_map<int, Key> nodeOfWork;
    for (const Node& q : scene_.nodes)
        if (q.work >= 0)
            nodeOfWork[q.work] = q.key;
    for (const Wanted& w : task_.wanted) {
        if (out_.panel(w.key))
            continue;
        const Chamber& c = *of(w.session);
        Place          p = placeFor(w);
        p.x              = c.organ.x;
        p.y              = c.organ.y;
        if (w.kind == PanelKind::Work) {
            const auto by = nodeOfWork.find(w.index);
            const auto at = place_.find(by != nodeOfWork.end() ? by->second : w.key);
            if (at != place_.end()) {
                p.x = out_.nodes[at->second].x;
                p.y = out_.nodes[at->second].y;
            }
        }
        out_.panels.push_back(p);
    }
}

} // namespace

bool layout(LayoutTask& task, Layout& out)
{
    Search(task, out).run();
    return true;
}

} // namespace cx::wet::symbiont
