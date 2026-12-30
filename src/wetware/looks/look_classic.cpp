#include "draw/core.h"
#include "draw/motion.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBg_classic.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <vector>

// Classic: the canvas of Claude Explorer. Discs think and boxes work, a link says who
// started what, and the graph settles under repulsion and the pull of its links.
//
// Radii, strokes, colors, marks and forces are those of node_graph.cpp,
// node_explorer_panel.cpp, node_effects.cpp and work_marks.cpp in src/gui, times kS.
// Three things differ, because the rules of Wetware come first: the settling is done in
// the layout and not in frames, only a session that waits for the user is red, and the
// ring of segments, which a workflow has there, counts the subagents of a session,
// because a scene does not know of workflows.
namespace cx::wet {
namespace {

// Text of 14 units here is text of 9 to 10 pixels there.
constexpr float kS = 1.45f;

constexpr float kSessionR = 26 * kS, kAgentR = 8 * kS, kShellR = 10 * kS, kToolR = 7 * kS,
                kTasksR = 9 * kS;
constexpr float kGap    = 7 * kS;     // between a rim and its text
constexpr float kCorner = 2.5f * kS;  // of a box

constexpr float kName = 18, kSmall = 12.5f, kSmallLine = 16;
constexpr float kNameTracking = .14f;
constexpr float kNameMost     = 340;
constexpr int   kStateLines   = 2;

// Each session with all that hangs on it rides a small circle, its panels a little
// behind, as if the graph never quite came to rest.
constexpr float kFloat = 5, kBehind = .5f;

constexpr float kGolden = 2.39996322972865332f;

// ------------------------------------------------------------------- colors

// The light that the tone curve in final.hlsl turns into this part of white.
float before(float y)
{
    const float a = 2.51f - 2.43f * y, b = .03f - .59f * y;
    const float x = (-b + std::sqrt(b * b + 4 * a * .14f * y)) / (2 * a);
    return std::min(x / .9f, 1.7f);
}

// A color of theme.h. `alpha` is over black.
Col ink(unsigned rgb, float alpha = 1)
{
    const auto one = [&](int shift) {
        const float c = static_cast<float>(rgb >> shift & 255) / 255 * alpha;
        return before(c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f));
    };
    return {one(16), one(8), one(0)};
}

struct Palette {
    Col surface = ink(0x0A0A0A), elevated = ink(0x141414), borderHi = ink(0x2A2A2A);
    Col red = ink(0xFF0000);
    Col fg1 = ink(0xFFFFFF), fg2 = ink(0xD5D5D5), fg3 = ink(0x8A8A8A), fg4 = ink(0x4A4A4A);
    Col success = ink(0x00CC66), warning = ink(0xFFB800), info = ink(0x0088FF);
    Col linkMajor = ink(0x8A8A8A, 215 / 255.f), linkMinor = ink(0x4A4A4A, 1.2f);
    Col sameFile = ink(0xFF7A1A, .85f);
    Col path     = ink(0x00CC66, .5f);
};
const Palette& pal()
{
    static const Palette p;
    return p;
}

// ------------------------------------------------------------------- places

float turn(double t, double seconds) { return static_cast<float>(std::fmod(t / seconds, 1.0)) * kTau; }

float nodeRadius(const Scene& s, PanelKind kind, int index)
{
    switch (kind) {
    case PanelKind::Terminal: return 0;
    case PanelKind::Agent: return kAgentR;
    case PanelKind::Tasks: return kTasksR;
    case PanelKind::Work: break;
    }
    return s.work[static_cast<std::size_t>(index)].kind == WorkKind::Tool ? kToolR : kShellR;
}

// The node and the panel beside it share one box, so that nothing comes between them.
Box unitBox(const Wanted& w, float r)
{
    Box b;
    b.hw = w.w / 2 + (r > 0 ? r + kGap / 2 : 0) + kFloat;
    b.hh = std::max(w.h / 2, r + 4) + kFloat;
    return b;
}

// Disc, name and state. Place::y is that of the disc, and the box is `kBoxDown` lower.
constexpr float kAbove   = kSessionR + 16;
constexpr float kBelow   = kSessionR + kGap + kName + 6 + kStateLines * kSmallLine;
constexpr float kBoxDown = (kBelow - kAbove) / 2;

float trackedWidth(const Metrics& m, const Text& t)
{
    float w = 0;
    Canvas::forEach(t.str(), [&](char32_t c) { w += m.advance(Font::Head, c) + kNameTracking; });
    return w * kName;
}

Box sessionBox(float x, float y, float hw)
{
    Box b;
    b.x  = x;
    b.y  = y + kBoxDown;
    b.hw = hw;
    b.hh = (kAbove + kBelow) / 2 + kFloat;
    return b;
}

// The forces of node_graph.cpp, for two seconds from the same start. A node pulls its
// panel along here, so the lengths and the weights come from the boxes.
void settle(std::vector<Box>& b, const std::vector<int>& parent, std::size_t sessions, const Room& room)
{
    constexpr int   kSteps = 240;
    constexpr float kStep = 1 / 120.f, kDamping = .959190f, kSpring = 6, kSpringMost = 2500;
    constexpr float kRepel = 400, kNearest = 36, kFastest = 1400, kReach = 900;
    constexpr float kTether = .3f, kTetherMost = 120, kFence = 900;

    struct Body {
        float r = 0, mass = 1, vx = 0, vy = 0, homeX = 0, homeY = 0;
    };
    std::vector<Body> body(b.size());
    for (std::size_t i = 0; i < b.size(); ++i) {
        body[i].r     = .5f * std::sqrt(b[i].hw * b[i].hh);
        body[i].mass  = i < sessions ? 6.f : 1.f;
        body[i].homeX = b[i].x;
        body[i].homeY = b[i].y;
    }

    std::vector<float> fx(b.size()), fy(b.size());
    for (int step = 0; step < kSteps; ++step) {
        std::fill(fx.begin(), fx.end(), 0.f);
        std::fill(fy.begin(), fy.end(), 0.f);
        for (std::size_t i = 0; i < b.size(); ++i) {
            for (std::size_t j = i + 1; j < b.size(); ++j) {
                const float dx = b[j].x - b[i].x, dy = b[j].y - b[i].y;
                const float d2 = std::max(dx * dx + dy * dy, kNearest);
                if (d2 > kReach * kReach)
                    continue;
                const float d = std::sqrt(d2);
                const float p = kRepel * body[i].r * body[j].r * (1 / d2 - 1 / (kReach * kReach)) / d;
                fx[i] -= dx * p;
                fy[i] -= dy * p;
                fx[j] += dx * p;
                fy[j] += dy * p;
            }
        }
        for (std::size_t i = 0; i < b.size(); ++i) {
            if (parent[i] >= 0) {
                const auto  q  = static_cast<std::size_t>(parent[i]);
                const float dx = b[q].x - b[i].x, dy = b[q].y - b[i].y;
                const float d  = std::max(std::sqrt(dx * dx + dy * dy), 1.f);
                // From the middle of one box to that of the other along the link.
                const float ux = std::fabs(dx) / d, uy = std::fabs(dy) / d;
                const auto  half = [&](const Box& k) {
                    return std::min(k.hw / std::max(ux, 1e-3f), k.hh / std::max(uy, 1e-3f));
                };
                const float rest = half(b[i]) + half(b[q]) + 24;
                const float p    = std::clamp(kSpring * (d - rest), -kSpringMost, kSpringMost) / d;
                fx[i] += dx * p;
                fy[i] += dy * p;
                fx[q] -= dx * p;
                fy[q] -= dy * p;
            } else {
                const float dx = body[i].homeX - b[i].x, dy = body[i].homeY - b[i].y;
                const float d  = std::max(std::sqrt(dx * dx + dy * dy), 1.f);
                const float p  = std::min(kTether * body[i].mass * d, kTetherMost * body[i].mass) / d;
                fx[i] += dx * p;
                fy[i] += dy * p;
            }
            const float left = -room.W / 2 + b[i].hw, top = -room.H / 2 + room.top + b[i].hh;
            const float bottom = room.H / 2 - b[i].hh;
            fx[i] += kFence * (sat((left - b[i].x) / 120) - sat((b[i].x + left) / 120));
            fy[i] += kFence * (sat((top - b[i].y) / 120) - sat((b[i].y - bottom) / 120));
        }
        for (std::size_t i = 0; i < b.size(); ++i) {
            Body& m = body[i];
            m.vx    = (m.vx + fx[i] / m.mass * kStep) * kDamping;
            m.vy    = (m.vy + fy[i] / m.mass * kStep) * kDamping;
            const float v = std::sqrt(m.vx * m.vx + m.vy * m.vy);
            if (v > kFastest) {
                m.vx *= kFastest / v;
                m.vy *= kFastest / v;
            }
            b[i].x += m.vx * kStep;
            b[i].y += m.vy * kStep;
        }
    }
}

// Whether the line from a to b runs through a box.
bool crosses(float ax, float ay, float bx, float by, const Box& q)
{
    float      from = 0, to = 1;
    const auto cut = [&](float a, float d, float low, float high) {
        if (std::fabs(d) < 1e-3f)
            return a > low && a < high;
        const float u = (low - a) / d, v = (high - a) / d;
        from = std::max(from, std::min(u, v));
        to   = std::min(to, std::max(u, v));
        return from < to;
    };
    return cut(ax, bx - ax, q.x - q.hw, q.x + q.hw) && cut(ay, by - ay, q.y - q.hh, q.y + q.hh);
}

// Which side of its box the node of `i` is on: that of its parent.
float sideOf(const std::vector<Box>& b, const std::vector<int>& parent, std::size_t i)
{
    return b[i].x < b[static_cast<std::size_t>(parent[i])].x ? 1.f : -1.f;
}

// Finding places for boxes tangles the links. This brings what hangs together close
// again, and moves boxes out of the way of links, as long as one of them gains by it.
void untangle(std::vector<Box>& b, const std::vector<int>& parent, std::size_t sessions, const Room& room)
{
    constexpr float kCrossed = 170;
    const auto      end = [&](std::size_t i) {
        // A session with its disc, anything else with its near side.
        return i < sessions ? V3{b[i].x, b[i].y - kBoxDown, 0}
                            : V3{b[i].x + sideOf(b, parent, i) * b[i].hw, b[i].y, 0};
    };
    const auto cost = [&](std::size_t i) {
        float sum = 0;
        for (std::size_t j = sessions; j < b.size(); ++j) {
            const auto q = static_cast<std::size_t>(parent[j]);
            const V3   from = end(q), to = end(j);
            if (j == i || q == i)
                sum += len(to - from);
            if (j != i && q != i)
                sum += crosses(from.x, from.y, to.x, to.y, b[i]) ? kCrossed : 0;
            if (j == i)
                for (std::size_t k = 0; k < b.size(); ++k)
                    if (k != i && k != q)
                        sum += crosses(from.x, from.y, to.x, to.y, b[k]) ? kCrossed : 0;
        }
        return sum;
    };
    const auto free = [&](std::size_t i) {
        const Box& p = b[i];
        if (std::fabs(p.x) + p.hw + room.margin > room.W / 2 || p.y - p.hh < -room.H / 2 + room.top ||
            p.y + p.hh + room.margin > room.H / 2)
            return false;
        for (std::size_t j = 0; j < b.size(); ++j)
            if (j != i && std::fabs(b[j].x - p.x) < b[j].hw + p.hw + room.gap - .01f &&
                std::fabs(b[j].y - p.y) < b[j].hh + p.hh + room.gap - .01f)
                return false;
        return true;
    };

    for (int round = 0; round < 3; ++round) {
        bool better = false;
        for (std::size_t i = sessions; i < b.size(); ++i) {
            for (std::size_t j = i + 1; j < b.size(); ++j) {
                const float was = cost(i) + cost(j);
                const auto  swap = [&] {
                    std::swap(b[i].x, b[j].x);
                    std::swap(b[i].y, b[j].y);
                };
                swap();
                if (cost(i) + cost(j) < was - 10 && free(i) && free(j))
                    better = true;
                else
                    swap();
            }
        }
        for (std::size_t i = sessions; i < b.size(); ++i) {
            const Box   old  = b[i];
            const float was  = cost(i);
            const Box&  home = b[static_cast<std::size_t>(parent[i])];
            Box         best = old;
            float       least = was - 10;
            // From each side of the parent the nearest free place.
            for (const auto& [sx, sy] : {std::pair{-1.f, 0.f}, {1.f, 0.f}, {-.6f, -1.f}, {.6f, -1.f}, {-.6f, 1.f}, {.6f, 1.f}}) {
                std::vector<Box> all = b;
                for (Box& q : all)
                    q.fixed = true;
                all[i].fixed = false;
                all[i].owner = -1;
                all[i].x     = home.x + sx * (home.hw + old.hw + room.gap);
                all[i].y     = home.y + sy * (home.hh + old.hh + room.gap);
                if (pack(all, room) != 0)
                    break;
                b[i].x = all[i].x;
                b[i].y = all[i].y;
                if (const float c = cost(i); c < least) {
                    least = c;
                    best  = b[i];
                }
            }
            better |= best.x != old.x || best.y != old.y;
            b[i] = best;
        }
        if (!better)
            break;
    }
}

bool layout(LayoutTask& task, Layout& out)
{
    const std::size_t n = task.sessions.size();
    if (n == 0) {
        out.scale = task.fitScale(1, .5f, 1.35f);
        return true;
    }

    const auto session = [&](std::size_t i) -> const Session& {
        return task.scene.sessions[static_cast<std::size_t>(task.sessions[i])];
    };
    const auto at = [&](int index) {
        return static_cast<int>(std::find(task.sessions.begin(), task.sessions.end(), index) -
                                task.sessions.begin());
    };

    std::vector<Box>   b;
    std::vector<int>   parent;
    std::vector<float> load(n), radius;
    float              area = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const Place* p  = task.previous ? task.previous->session(session(i).key) : nullptr;
        const float  hw = p ? p->hw
                            : std::clamp(trackedWidth(task.metrics, session(i).name), 280.f, kNameMost) / 2 + 6 + kFloat;
        b.push_back(sessionBox(p ? p->x : 0, p ? p->y : 0, hw));
        b[i].fixed = p != nullptr;
        parent.push_back(-1);
        load[i] = (2 * b[i].hw + 16) * (2 * b[i].hh + 16);
        area += load[i];
    }

    // The owner of a box has to come before it in the list, which a subagent may not, so
    // that is always the session. The pull comes from the parent.
    for (const Wanted& w : task.wanted) {
        const float r = nodeRadius(task.scene, w.kind, w.index);
        Box         q = unitBox(w, r);
        q.owner       = at(w.session);
        if (const Place* p = task.kept(w)) {
            q.x     = p->x;
            q.y     = p->y;
            q.fixed = true;
        }
        int up = q.owner;
        if (w.agent >= 0)
            for (std::size_t j = 0; j < task.wanted.size(); ++j)
                if (task.wanted[j].kind == PanelKind::Agent && task.wanted[j].index == w.agent)
                    up = static_cast<int>(n + j);
        const float a = (2 * q.hw + 16) * (2 * q.hh + 16);
        load[static_cast<std::size_t>(q.owner)] += a;
        area += a;
        parent.push_back(up);
        radius.push_back(r);
        b.push_back(q);
    }

    out.scale = task.previous ? task.previous->scale
                              : task.fitScale(area, n < 3 ? .42f : .62f, 1.6f);
    const float K = out.scale;
    Room        room;
    room.W      = task.W / K;
    room.H      = task.H / K;
    room.gap    = 12;
    room.margin = 12;
    room.top    = (task.streamH() + 6 * task.ui) / K;

    if (!task.previous) {
        const std::vector<Box> t = territories(load, room);
        for (std::size_t i = 0; i < n; ++i) {
            b[i].x = t[i].x;
            b[i].y = t[i].y;
        }
    }

    // What is new starts near its parent, each a golden angle on from the last.
    std::vector<int> count(b.size(), 0);
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t j = n; j < b.size(); ++j) {
            // Subagents first, so that what hangs on them finds them in their place.
            if (b[j].fixed || (task.wanted[j - n].kind == PanelKind::Agent) != (pass == 0))
                continue;
            const auto  q = static_cast<std::size_t>(parent[j]);
            const float a = static_cast<float>(count[q]++) * kGolden +
                            h01(session(static_cast<std::size_t>(b[j].owner)).key + 5) * kTau;
            const float d = task.previous ? 1.f : .45f;
            b[j].x        = b[q].x + std::cos(a) * d * (b[q].hw + b[j].hw);
            b[j].y        = b[q].y + std::sin(a) * d * (b[q].hh + b[j].hh);
        }
    }

    int homeless = 0;
    if (task.previous) {
        homeless = pack(b, room);
    } else {
        settle(b, parent, n, room);
        for (std::size_t i = 0; i < b.size(); ++i) {
            const auto q = static_cast<std::size_t>(i < n ? static_cast<int>(i) : parent[i]);
            b[i].ax      = b[q].x;
            b[i].ay      = b[q].y;
            b[i].pull    = i < n ? .02f : .006f;
        }
        relax(b, 600, room);
        homeless = spread(b, n < 3, room);
        if (homeless == 0)
            untangle(b, parent, n, room);

        // The next tool has to fit in as well, or everything would move when it comes.
        if (homeless == 0 && !task.wanted.empty()) {
            std::vector<Box> more = b;
            for (Box& q : more)
                q.fixed = true;
            Wanted w;
            w.w = task.size.workW;
            w.h = task.size.head;
            more.push_back(unitBox(w, kToolR));
            homeless = pack(more, room);
        }
    }

    for (std::size_t i = 0; i < n; ++i) {
        Place p;
        p.key = session(i).key;
        p.x   = b[i].x;
        p.y   = b[i].y - kBoxDown;
        p.hw  = b[i].hw;
        p.hh  = b[i].hh;
        out.sessions.push_back(p);
    }
    for (std::size_t j = 0; j < task.wanted.size(); ++j) {
        const Wanted& w = task.wanted[j];
        const Box&    q = b[n + j];
        Place         p = placeFor(w);
        p.x             = q.x;
        p.y             = q.y;
        p.hw            = q.hw;
        p.hh            = q.hh;
        if (const float r = radius[j]; r > 0) {
            // The node on the side of its parent, so that panels radiate out of a cluster.
            // It is in the middle of an open panel, and level with a single line.
            const Place* old  = task.kept(w);
            const float  side = old ? (old->v[2] < 0 ? -1.f : 1.f)
                                    : -sideOf(b, parent, n + j);
            p.v[0] = -side * (w.w + kGap) / 2;
            p.v[1] = w.rows > 0 ? 0 : 12.5f - w.h / 2;
            p.v[2] = side * (r + kGap / 2);
            p.v[3] = r;
        }
        out.panels.push_back(p);
    }
    return homeless == 0;
}

// -------------------------------------------------------------------- marks

enum class Family { Shell, Edit, Read, Search, Web, Agent, Mcp, Other };

Family familyOf(std::string_view tool)
{
    struct Known {
        std::string_view name;
        Family           family;
    };
    static constexpr std::array<Known, 15> kKnown{{
        {"Bash", Family::Shell}, {"BashOutput", Family::Shell}, {"KillShell", Family::Shell},
        {"PowerShell", Family::Shell}, {"Edit", Family::Edit}, {"MultiEdit", Family::Edit},
        {"Write", Family::Edit}, {"NotebookEdit", Family::Edit}, {"Read", Family::Read},
        {"Grep", Family::Search}, {"Glob", Family::Search}, {"WebFetch", Family::Web},
        {"WebSearch", Family::Web}, {"Agent", Family::Agent}, {"Task", Family::Agent},
    }};
    for (const Known& k : kKnown)
        if (k.name == tool)
            return k.family;
    // The scene has the short name, without the server. Claude Code's own tools begin with
    // a capital, those of servers hardly ever do.
    return !tool.empty() && tool[0] >= 'a' && tool[0] <= 'z' ? Family::Mcp : Family::Other;
}

// Draws in a square from -1 to 1 around a place.
struct Mark {
    Canvas& g;
    V3      at;
    float   half, pen;
    Col     c;

    V3   p(float x, float y) const { return at + V3{x * half, y * half, 0}; }
    void line(float x0, float y0, float x1, float y1) const { g.line(p(x0, y0), p(x1, y1), pen, pen, c); }
    void ring(float x, float y, float r) const { g.arc(p(x, y), kX, kY, r * half, pen / 2, 0, kTau, c); }
    void dot(float x, float y, float r) const { g.rect(p(x, y), kX, kY, r * half, r * half, r * half, 0, c, 1, 0); }
    void bow(float x0, float x1, float peak) const
    {
        const V3 a = p(x0, 0), b = p(x1, 0), m = p((x0 + x1) / 2, peak);
        stroke(g, {a, mix(a, m, 2 / 3.f), mix(b, m, 2 / 3.f), b}, 10, pen, pen, c, 1, 1);
    }
};

void toolMark(const Mark& m, Family f)
{
    switch (f) {
    case Family::Shell:
        m.line(-.70f, -.50f, -.15f, 0);
        m.line(-.15f, 0, -.70f, .50f);
        m.line(.05f, .55f, .70f, .55f);
        break;
    case Family::Edit:
        m.line(-.62f, .42f, .30f, -.50f);
        m.line(.30f, -.50f, .55f, -.25f);
        m.line(.55f, -.25f, -.37f, .67f);
        m.line(-.37f, .67f, -.68f, .73f);
        m.line(-.68f, .73f, -.62f, .42f);
        break;
    case Family::Read:
        m.bow(-.85f, .85f, -.80f);
        m.bow(-.85f, .85f, .80f);
        m.dot(0, 0, .24f);
        break;
    case Family::Search:
        m.ring(-.15f, -.15f, .48f);
        m.line(.20f, .20f, .72f, .72f);
        break;
    case Family::Web:
        m.ring(0, 0, .78f);
        m.g.arc(m.at, kX * .41f, kY, .78f * m.half, m.pen / 2, 0, kTau, m.c);
        m.line(-.78f, 0, .78f, 0);
        break;
    case Family::Agent:
        m.ring(-.28f, .28f, .42f);
        m.line(.04f, -.04f, .28f, -.28f);
        m.dot(.48f, -.48f, .22f);
        break;
    case Family::Mcp:
        m.line(-.25f, -.82f, -.25f, -.45f);
        m.line(.25f, -.82f, .25f, -.45f);
        m.line(0, .18f, 0, .82f);
        m.g.rect(m.p(0, -.135f), kX, kY, .52f * m.half, .315f * m.half, .18f * m.half, m.pen, m.c, 0, 0);
        break;
    case Family::Other: m.dot(0, 0, .20f); break;
    }
}

// ------------------------------------------------------------------ drawing

// About how wide a letter of Mono is, for wrap(). The canvas does not hand out its
// metrics, and it cuts a line that is a little too long after all.
class Cells : public Metrics {
public:
    float advance(Font, char32_t c) const override { return c < 0x1100 ? .6f : 1.1f; }
};

// Pops in past its size and is drawn in again before it goes.
float popOf(const Life& life, std::int64_t now)
{
    if (life.goneMs != 0) {
        const float u = sat(static_cast<float>(now - life.goneMs) / 260);
        return 1 - u * u * (2.7f * u - 1.7f);
    }
    return life.bornMs == 0 ? 1.f : over(static_cast<float>(now - life.bornMs) / 340, 2);
}

float seconds(std::int64_t ms) { return static_cast<float>(ms) / 1000; }

struct Node {
    V3    p;
    float r = 0;   // at the moment, 0 when there is nothing to see
};

struct Item {
    Drawable d;
    Node     node;      // of a terminal: where its link ends, with r 0
    V3       panel;     // the middle of it
    Node     from;      // its parent
    bool     major = true;   // hangs on a session
};

class Picture {
public:
    explicit Picture(Frame& f) : f_(f), g_(f.g), c_(pal()), all_(beats(f.scene, f.now)) {}
    void draw();

private:
    void style();
    void find();
    V3   ride(Key session, float behind) const;
    void link(const Item& i);
    void pulse(const Item& i, float u, float light, bool back);
    void calls();
    void node(const Item& i);
    void panels();
    void session(std::size_t i);
    void segments(std::size_t i, V3 p, float r, float ink);
    void name(std::size_t i);
    void together();
    void paths();
    void messages();
    void pending();
    std::optional<Curve> flightPath(const Flight& q) const;

    void disc(V3 p, float r, Col fill, float ink = 1)
    {
        // A filled rect is lighter at its top. An arc as wide as its radius is flat.
        fill   = fill * ink;
        fill.a = ink;
        g_.arc(p, kX, kY, r / 2, r / 2, 0, kTau, fill);
    }
    // Flat, with square corners, for below a rim.
    void slab(V3 c, float hw, float hh, Col fill)
    {
        g_.quad(c - V3{hw, hh, 0}, kX * (2 * hw), kY * (2 * hh), fill, 1, 1, 1, 1, 1);
    }
    void rim(V3 p, float r, float w, Col c, bool dashed = false)
    {
        const float n = dashed ? std::max(6.f, std::round(kTau * r / (4.4f * w))) : 0;
        g_.arc(p, kX, kY, r, w / 2, 0, kTau, c, n, 2.4f / 4.4f);
    }
    // Of a disc and its name. Those of a session at rest are dark gray already and would
    // be gone with a fifth of their light, so they lose less than the rest.
    float levelOf(std::size_t session) const
    {
        return std::max(f_.level(static_cast<int>(session)), std::sqrt(f_.quiet));
    }
    void dashes(V3 a, V3 b, float w, Col c, float period, float phase)
    {
        g_.line(a, b, w, w, c, 1, 1, len(b - a) / period);
        g_.inst.back().prm[3] = phase - std::floor(phase);
    }

    Frame&            f_;
    Canvas&           g_;
    const Palette&    c_;
    std::vector<Beat> all_;
    std::vector<Node> sessions_;   // like those of the scene
    std::vector<Node> agents_;
    std::vector<Item> items_;
};

void Picture::style()
{
    // The colors are those of the original, so nothing bends or lifts them.
    Style& s     = f_.style;
    s.bloom      = 0;
    s.aberration = 0;
    s.vignette   = 0;
}

V3 Picture::ride(Key session, float behind) const
{
    const float a = h01(session + 3) * kTau - behind;
    return {kFloat * std::sin(turn(f_.t, 13) + a), kFloat * std::cos(turn(f_.t, 17) + a * 1.7f), 0};
}

void Picture::find()
{
    const Scene& s = f_.scene;
    sessions_.resize(s.sessions.size());
    agents_.resize(s.agents.size());
    for (std::size_t i = 0; i < s.sessions.size(); ++i)
        if (const Place* p = f_.layout.session(s.sessions[i].key))
            sessions_[i] = {V3{p->x, p->y, 0} + ride(p->key, 0), kSessionR * popOf(s.sessions[i].life, f_.now)};

    for (const Drawable& d : drawables(f_)) {
        const Place&   p    = *d.place;
        const Session& q    = s.sessions[static_cast<std::size_t>(d.session)];
        const V3       at   = V3{p.x, p.y, 0} + ride(q.key, kBehind);
        const auto     k    = static_cast<std::size_t>(d.index);
        const Life&    life = d.kind == PanelKind::Agent  ? s.agents[k].life
                              : d.kind == PanelKind::Work ? s.work[k].life
                              : d.kind == PanelKind::Tasks ? s.tasks[k].life
                                                           : q.life;
        Item i;
        i.d     = d;
        i.panel = at + V3{p.v[2], 0, 0};
        i.node  = {at + V3{p.v[0], p.v[1], 0},
                   p.v[3] * std::min(popOf(life, f_.now), popOf(q.life, f_.now))};
        if (d.kind == PanelKind::Agent)
            agents_[k] = i.node;
        items_.push_back(i);
    }
    for (Item& i : items_) {
        const Node& home = sessions_[static_cast<std::size_t>(i.d.session)];
        const Node* up   = i.d.agent >= 0 ? &agents_[static_cast<std::size_t>(i.d.agent)] : nullptr;
        i.major          = !up || up->r <= 0;
        i.from           = i.major ? home : *up;
        if (i.d.kind == PanelKind::Terminal) {
            const Place& p = *i.d.place;
            i.node.p       = {std::clamp(home.p.x, i.panel.x - p.w / 2, i.panel.x + p.w / 2),
                              std::clamp(home.p.y, i.panel.y - p.h / 2, i.panel.y + p.h / 2), 0};
        }
    }

    // A new node starts on the way from its parent and swings into its place on its link:
    // the spring and the damping of the original meet almost without an overshoot.
    for (Item& i : items_) {
        const auto  k    = static_cast<std::size_t>(i.d.index);
        const Life* life = i.d.kind == PanelKind::Agent  ? &s.agents[k].life
                           : i.d.kind == PanelKind::Work ? &s.work[k].life
                                                         : nullptr;
        if (!life || life->bornMs == 0 || f_.now - life->bornMs > 3000)
            continue;
        const float x = std::max(0.f, seconds(f_.now - life->bornMs)) * 5;
        i.node.p      = mix(i.node.p, i.from.p, .55f * (1 + x) * std::exp(-x));
        if (i.d.kind == PanelKind::Agent)
            agents_[k].p = i.node.p;
    }
}

void Picture::link(const Item& i)
{
    const V3    d = i.node.p - i.from.p;
    const float L = len(d);
    if (i.from.r <= 0 || i.from.r + i.node.r + 2 >= L)
        return;
    const AtLevel level(g_, i.d.level);
    const V3    u = d * (1 / L);
    const float w = (i.major ? 1.6f : 1.1f) * kS;
    g_.line(i.from.p + u * i.from.r, i.node.p - u * i.node.r, w, w,
            (i.major ? c_.linkMajor : c_.linkMinor) * i.d.presence);
}

// A short bright stretch that runs along a link.
void Picture::pulse(const Item& i, float u, float light, bool back)
{
    const V3    d = i.node.p - i.from.p;
    const float L = len(d);
    if (u <= 0 || u >= 1 || i.from.r <= 0 || i.from.r + i.node.r + 2 >= L)
        return;
    const V3    n = d * (1 / L);
    const V3    a = i.from.p + n * i.from.r, b = i.node.p - n * i.node.r;
    const float h = back ? 1 - ease(u) : ease(u);
    const float s = std::sin(u * kPi) * light * i.d.presence;
    g_.line(mix(a, b, std::max(0.f, h - .18f)), mix(a, b, std::min(1.f, h + .18f)), 2 * kS, 2 * kS, c_.fg1 * s);
}

// A call runs out to its box, or to the subagent or the terminal it is written in, and
// its result runs back.
void Picture::calls()
{
    constexpr float kRun = .45f;
    for (const Beat& e : all_) {
        const bool call = e.kind == EventKind::CallStarts, result = e.kind == EventKind::ResultArrives,
                   ends = e.kind == EventKind::AgentFinishes, born = e.kind == EventKind::AgentBorn;
        if (e.age >= kRun || !(call || result || ends || born))
            continue;
        const Item* to = nullptr;
        for (const Item& i : items_) {
            if (i.d.session != e.session)
                continue;
            if (i.d.kind != PanelKind::Terminal && i.d.place->key == e.subject) {
                to = &i;
                break;
            }
            if (call && (e.agent >= 0 ? i.d.kind == PanelKind::Agent && i.d.index == e.agent
                                      : i.d.kind == PanelKind::Terminal))
                to = &i;
        }
        const AtLevel level(g_, callLevel(f_, e.session, e.age));
        if (to)
            pulse(*to, e.age / kRun, e.room, result || ends);
    }
}

void Picture::node(const Item& i)
{
    const V3    p = i.node.p;
    const float r = i.node.r, ink = i.d.presence;
    if (r < .5f || ink <= .01f)
        return;
    const AtLevel level(g_, i.d.level);
    const auto  k   = static_cast<std::size_t>(i.d.index);
    const float pop = r / i.d.place->v[3];

    if (i.d.kind == PanelKind::Agent) {
        const Agent& a = f_.scene.agents[k];
        disc(p, r, a.running ? c_.elevated : c_.surface);
        rim(p, r, 1.3f * kS, (a.running ? c_.fg2 : c_.fg4) * ink, a.failed);
        return;
    }

    const auto box = [&](Col fill, Col line, float w, bool dashed) {
        slab(p, r - w / 2, r - w / 2, fill);
        if (dashed)
            g_.dashedRect(p, kX, kY, r, r, w, line * ink, 0, 0, 4.4f * w);
        else
            g_.rect(p, kX, kY, r, r, kCorner, w, line * ink, 0, 0);
    };
    if (i.d.kind == PanelKind::Tasks) {
        box(c_.surface, c_.fg3, 1.2f * kS, true);
        const Mark m{g_, p, r * .42f, 1.3f * pop, c_.fg3 * ink};
        m.line(-.25f, -1, -.45f, 1);
        m.line(.45f, -1, .25f, 1);
        m.line(-.9f, -.35f, .9f, -.35f);
        m.line(-.9f, .35f, .9f, .35f);
        return;
    }
    const Work& w = f_.scene.work[k];
    if (w.kind == WorkKind::Tool) {
        box(c_.surface, c_.fg3, 1.2f * kS, false);
        toolMark({g_, p, r * .64f, 1.35f * pop, c_.fg2 * ink}, familyOf(w.tool.str()));
        return;
    }
    const bool shell = w.kind == WorkKind::Shell;
    box(shell ? c_.elevated : c_.surface, c_.fg2, 1.2f * kS, !shell);
    const Mark m{g_, p, r * .5f, 2 * pop, c_.fg2 * ink};
    if (shell) {
        m.line(-.5f, -.7f, .55f, 0);
        m.line(.55f, 0, -.5f, .7f);
    } else {
        const V3 a = m.p(-.8f, .2f), b = m.p(.8f, -.2f);
        stroke(g_, {a, m.p(-.3f, -1), m.p(.3f, 1), b}, 10, m.pen, m.pen, m.c, 1, 1);
    }
}

void Picture::panels()
{
    PanelInk pane;
    pane.frame   = c_.fg2 * .77f;   // the core draws the title a little brighter than the frame
    pane.command = c_.info * 1.1f;
    pane.prose   = c_.fg2;
    pane.quiet   = ink(0x777777);
    // The rim and the title bar are much darker than the title, which has the color of
    // the frame in the core, so they are drawn here. With a border below 0 the core draws
    // none at rest, and still one while a line comes in.
    pane.fill   = 0;
    pane.occ    = 0;
    pane.header = 0;
    pane.radius = 3 * kS;
    pane.border = -1.2f / g_.scale();

    PanelInk list = pane;
    list.command  = c_.fg1;
    list.prose    = c_.fg3;
    list.quiet    = ink(0x5A5A5A);

    const Col edge = ink(0x2A2A2A);
    for (const Item& i : items_) {
        const Place& p     = *i.d.place;
        const float  there = i.d.presence;
        const AtLevel level(g_, i.d.level);
        const bool   tasks = i.d.kind == PanelKind::Tasks, line = p.rows == 0;
        // It opens as the core opens its frame.
        const float hw = p.w / 2 * out3(there * 2.6f), hh = p.h / 2 * sat(there * 1.25f);
        if (there > .004f) {
            g_.rect(i.panel, kX, kY, hw, hh, pane.radius, pane.border, {}, 0, .94f * sat(there * 3));
            // What hangs on a node is bare text when folded. The link of a session's own
            // terminal ends at the pane, so that one keeps its title bar.
            if (!tasks && (!line || i.d.kind == PanelKind::Terminal)) {
                const float bar = std::min(hh - 1, 11.f);
                if (there > .8f)
                    slab(i.panel - kY * (hh - 1 - bar), hw - 1, bar, c_.elevated * there);
                g_.rect(i.panel, kX, kY, hw, hh, pane.radius, kS, edge * there, 0, 0);
            }
        }
        panel(f_, i.d, i.panel, kX, kY, tasks ? list : pane);
    }
}

// One segment for each subagent of the session: hollow with a light that travels along it
// while it runs, solid when it is done, broken when it failed.
void Picture::segments(std::size_t s, V3 p, float r, float ink)
{
    constexpr float kWidth = 2.5f * kS;
    struct Slot {
        const Agent* a;
        float        size;
    };
    std::vector<Slot> slots;
    float             lanes = 0;
    for (const Agent& a : f_.scene.agents) {
        if (a.session != static_cast<int>(s))
            continue;
        const float in  = a.life.bornMs == 0 ? 1 : ease(seconds(f_.now - a.life.bornMs) / .35f);
        const float out = a.life.goneMs == 0 ? 0 : ease((static_cast<float>(f_.now - a.life.goneMs) - kExitMs + 500) / 450);
        slots.push_back({&a, std::max(in - out, 0.f)});
        lanes += slots.back().size;
    }
    if (lanes < .01f)
        return;

    // The ring opens with the first segment and closes with the last one.
    ink *= std::min(lanes, 1.f);
    const float whole = kTau / std::max(lanes, 1.f), gap = std::min(2.6f * kS / r, whole * .35f);
    float       from  = 0;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const float span = whole * slots[i].size - gap, a0 = from + gap / 2;
        from += whole * slots[i].size;
        if (span <= 0)
            continue;
        const Agent& a    = *slots[i].a;
        const AtLevel level(g_, agentLevel(f_, static_cast<int>(slots[i].a - f_.scene.agents.data())));
        const bool   live = a.running && a.life.goneMs == 0;
        g_.arc(p,kX, kY, r, kS / 2, a0, a0 + span, (live ? c_.fg3 : c_.fg4) * ink);
        if (live) {
            const float u    = static_cast<float>(std::fmod(f_.t * .55 + static_cast<double>(i) * .137, 1.0));
            const float size = span * .38f, head = -size + u * (span + size);
            const float b0 = std::max(0.f, head), b1 = std::min(span, head + size);
            if (b1 > b0)
                g_.arc(p,kX, kY, r, kWidth * .35f, a0 + b0, a0 + b1, c_.fg2 * ((.12f + .6f * std::sin(u * kPi)) * ink));
        } else {
            const float dashes = a.failed ? std::round(kTau * r / (3 * kWidth)) : 0;
            g_.arc(p,kX, kY, r, kWidth / 2, a0, a0 + span, (a.failed ? c_.fg3 : c_.fg2) * ink, dashes, .53f);
        }
    }
}

void Picture::session(std::size_t i)
{
    const Session& s = f_.scene.sessions[i];
    const V3       p = sessions_[i].p;
    const float    r = sessions_[i].r;
    if (!f_.layout.session(s.key))
        return;
    const AtLevel level(g_, levelOf(i));

    // The outline of one that ended, as long as the scene still has it.
    if (s.life.goneMs) {
        const float u = seconds(f_.now - s.life.goneMs) / seconds(kExitMs);
        rim(p, kSessionR * .9f, kS, c_.fg4 * (sat(u * 8) * (1 - ease(u)) * 1.3f), true);
    }
    const float ink = s.life.goneMs ? presence(s.life, f_.now) : sat(r / kSessionR);
    if (r < 1 || ink <= .01f)
        return;

    float flash = 0;
    for (const Beat& e : all_)
        if (e.session == static_cast<int>(i) && e.kind == EventKind::CallStarts)
            flash = std::max(flash, e.flash * e.room * hit(e.age, .05f, 5));

    const auto rimOf = [&](State q) {
        switch (q) {
        case State::Working: return c_.fg2;
        case State::NeedsYou: return c_.red;
        case State::Awaiting: return c_.fg3;
        default: return c_.fg4;
        }
    };
    const std::int64_t since = sinceSeen(f_.scene, s.stateMs, f_.now);
    const float        turned = sat(seconds(std::min<std::int64_t>(since, 60'000)) / .5f);
    // From red it goes to the next color at once: it no longer waits.
    Col rimColor = s.before == State::NeedsYou ? rimOf(s.state) : mix(rimOf(s.before), rimOf(s.state), turned);
    // Slow and shallow: still here, not doing anything.
    constexpr std::int64_t kStallMs = 600'000;
    const bool stalled = s.state == State::Working && s.lastMs != 0 && f_.now - s.lastMs >= kStallMs;
    if (s.state == State::Idle || stalled)
        rimColor = rimColor * (1 - .45f * breathe(f_.t, 6.4f, h01(s.key) * kTau));
    if (s.state != State::NeedsYou)
        rimColor = rimColor * (1 + .5f * flash);

    disc(p, r, c_.surface);
    rim(p, r, 2 * kS, rimColor * ink, s.state == State::Awaiting);

    // How full its context is, inside the rim.
    if (s.context >= 0) {
        const float inner = r - std::max(3 * kS, .17f * r);
        float       full  = sat(s.context);
        if (const Beat* e = newest(all_, EventKind::SessionCompacts, static_cast<int>(i)))
            full += (1 - full) * (1 - out3(e->age / 1.4f));
        const Col k = mix(c_.fg3, c_.warning, sat((full - .75f) / .10f));
        g_.arc(p, kX, kY, inner, .65f * kS, 0, kTau, c_.borderHi * ink);
        if (full > .004f)
            g_.arc(p, kX, kY, inner, .65f * kS, 0, kTau * full, k * ink);
    }

    bool ringed = false;
    for (const Agent& a : f_.scene.agents)
        ringed |= a.session == static_cast<int>(i);
    if (ringed)
        segments(i, p, r + 2.75f * kS, ink);

    if (s.state == State::NeedsYou && !s.life.goneMs) {
        const float at = r + (ringed ? 4 * kS : 0);
        rim(p, at + 3 * kS, kS, c_.red * (.16f * ink));
        rim(p, at + 6 * kS, kS, c_.red * (.05f * ink));
        const auto ripple = [&](float age, float light) {
            const float u = age / .9f;
            if (u >= 0 && u < 1)
                rim(p, at + 5 * kS + 44 * out3(u), (1 + .6f * (1 - u)) * kS, c_.red * (light * (1 - u) * (1 - u) * ink));
        };
        if (since < 900)
            ripple(seconds(since), .8f);
        else   // it goes on asking, quietly
            ripple(static_cast<float>(std::fmod(f_.t + h01(s.key) * 5, 5.0)), .22f);
    }
}

void Picture::name(std::size_t i)
{
    const Session& s  = f_.scene.sessions[i];
    const Place*   at = f_.layout.session(s.key);
    const float    ink = presence(s.life, f_.now);
    if (!at || ink <= .01f)
        return;
    const AtLevel level(g_, levelOf(i));
    const float most = 2 * (at->hw - kFloat) - 8;
    const V3    p    = sessions_[i].p;

    const float plain = g_.width(Font::Head, kName, s.name);
    int         letters = 0;
    Canvas::forEach(s.name.str(), [&](char32_t) { ++letters; });
    // Tracked like in the original, as far as there is room for it.
    const float track = letters > 1 ? std::clamp((most - plain) / static_cast<float>(letters - 1), 0.f, kNameTracking * kName) : 0;
    const float w     = std::min(most, plain + track * static_cast<float>(std::max(letters - 1, 0)));

    const Text              state = s.state == State::NeedsYou && !s.attention.empty() ? s.attention : stateLine(s, f_.now);
    const std::vector<Text> lines = wrap(Cells(), Font::Mono, kSmall, state, most, kStateLines);

    float wide = w;
    for (const Text& t : lines)
        wide = std::max(wide, g_.width(Font::Mono, kSmall, t));
    const float top    = kSessionR + kGap;
    const float height = kName + 4 + static_cast<float>(lines.size()) * kSmallLine;
    const V3    mid    = p + V3{0, top + height / 2, 0};
    // No link runs through the letters.
    g_.rect(mid, kX, kY, std::min(wide, most) / 2 + 4, height / 2, 3, 0, {}, 0, .92f * ink);
    if (!s.life.goneMs)
        g_.claim(mid, kX, kY, std::min(wide, most) / 2, height / 2);

    const Col strong = (s.state == State::Idle ? c_.fg3 : s.state == State::Awaiting ? c_.fg2 : c_.fg1) * ink;
    g_.still = true;
    g_.busy  = s.state == State::Working && !s.life.goneMs;
    const V3 o = p + V3{-w / 2, top + kName * .82f, 0};
    if (track > 0) {
        int k = 0;
        g_.pathText(Font::Head, kName, strong, s.name, [&](float pen, float, Canvas::Pen& q) {
            q = {o + kX * (pen + track * static_cast<float>(k++)), kX, kY, 1};
            return true;
        });
    } else {
        g_.text(Font::Head, kName, o, kX, kY, strong, s.name, most);
    }
    const Col soft = (s.state == State::NeedsYou ? c_.red : c_.fg3) * ink;
    float     y    = top + kName + 4 + kSmallLine * .72f;
    for (const Text& t : lines) {
        const float tw = std::min(most, g_.width(Font::Mono, kSmall, t));
        g_.text(Font::Mono, kSmall, p + V3{-tw / 2, y, 0}, kX, kY, soft, t, most);
        y += kSmallLine;
    }
    g_.busy  = false;
    g_.still = false;
}

// Sessions on one file, dashes that creep and the name of the file, and sessions in one
// repository, a dotted thread. The original has the first in red, which here means only
// that a session waits.
void Picture::together()
{
    constexpr float kLabel = 13, kMost = 250;
    struct Area {
        float x, y, hw, hh;
    };
    std::vector<Area> taken;
    for (const Place& p : f_.layout.sessions)
        taken.push_back({p.x, p.y + kBoxDown, p.hw, p.hh});
    for (const Place& p : f_.layout.panels)
        taken.push_back({p.x, p.y, p.hw, p.hh});
    const float bottom = LayoutTask::kStreamH * f_.layout.ui / g_.scale();
    taken.push_back({0, -f_.H / 2 + bottom / 2, f_.W, bottom / 2});

    for (const bool file : {false, true}) {
        for (const Conflict& x : f_.scene.conflicts) {
            if (x.sameFile != file)
                continue;
            const auto     ia = static_cast<std::size_t>(x.a), ib = static_cast<std::size_t>(x.b);
            const Session &sa = f_.scene.sessions[ia], &sb = f_.scene.sessions[ib];
            const Place *  pa = f_.layout.session(sa.key), *pb = f_.layout.session(sb.key);
            const float    ink = std::min(presence(sa.life, f_.now), presence(sb.life, f_.now));
            if (!pa || !pb || ink <= .01f)
                continue;
            const AtLevel level(g_, std::max(f_.level(x.a), f_.level(x.b)));
            const V3    a = sessions_[ia].p, d = sessions_[ib].p - a;
            const float L = len(d), trim = kSessionR + 9 * kS;
            if (2 * trim + 12 * kS >= L)
                continue;
            const V3 u = d * (1 / L), from = a + u * trim, to = a + u * (L - trim);
            if (!file) {
                dashes(from, to, kS, c_.fg4 * (1.2f * ink), 3 * kS, 0);
                continue;
            }
            const float period = 8 * kS;
            dashes(from, to, 1.2f * kS, c_.sameFile * ink, period,
                   static_cast<float>(std::fmod(f_.t * 7 * kS / period, 1.0)));

            // Its name at the free place nearest to the middle. Behind panels nobody could
            // read it, and on top of them it would hide something.
            const float w = std::min(kMost, g_.width(Font::Mono, kLabel, x.name));
            const float hw = w / 2 + 6, hh = 11;
            for (int k = 0; k < 41; ++k) {
                const float s   = .5f + (k & 1 ? -.02f : .02f) * static_cast<float>((k + 1) / 2);
                const V3    at  = mix(V3{pa->x, pa->y, 0}, V3{pb->x, pb->y, 0}, s);
                const float ex = hw + kFloat + 3, ey = hh + kFloat + 3;
                const bool  free =
                    std::fabs(at.x) + ex < f_.W / 2 && at.y + ey < f_.H / 2 &&
                    std::none_of(taken.begin(), taken.end(), [&](const Area& q) {
                        return std::fabs(q.x - at.x) < q.hw + ex && std::fabs(q.y - at.y) < q.hh + ey;
                    });
                if (!free)
                    continue;
                taken.push_back({at.x, at.y, ex, ey});
                const V3 m = mix(a, sessions_[ib].p, s);
                g_.rect(m, kX, kY, hw, hh, kCorner, 0, {}, 0, 1);
                g_.rect(m, kX, kY, hw, hh, kCorner, kS, c_.sameFile * (.35f * ink), 0, 0);
                g_.text(Font::Mono, kLabel, m + V3{-w / 2, 4.5f, 0}, kX, kY, c_.sameFile * ink, x.name, kMost);
                if (!sa.life.goneMs && !sb.life.goneMs)
                    g_.claim(m, kX, kY, hw, hh);
                break;
            }
        }
    }
}

// From rim to rim, with a bow to the right of whoever sends.
std::optional<Curve> Picture::flightPath(const Flight& q) const
{
    const auto  ia = static_cast<std::size_t>(q.from), ib = static_cast<std::size_t>(q.to);
    const auto& s = f_.scene.sessions;
    if (!f_.layout.session(s[ia].key) || !f_.layout.session(s[ib].key))
        return {};
    const V3    a = sessions_[ia].p, b = sessions_[ib].p, d = b - a;
    const float L = len(d), trim = kSessionR + 7 * kS;
    if (L < 2 * trim + 6)
        return {};
    const V3    right = V3{-d.y, d.x, 0} * (1 / L);
    const V3    m     = mix(a, b, .5f) + right * (2 * std::min(L * .14f, 38 * kS));
    const V3    p = a + norm(m - a) * trim, r = b + norm(m - b) * trim;
    return Curve{p, mix(p, m, 2 / 3.f), mix(r, m, 2 / 3.f), r};
}

void Picture::paths()
{
    for (const Flight& q : flightsOf(f_)) {
        const std::optional<Curve> c = flightPath(q);
        if (!c)
            continue;
        const float there = std::min(presence(f_.scene.sessions[static_cast<std::size_t>(q.from)].life, f_.now),
                                     presence(f_.scene.sessions[static_cast<std::size_t>(q.to)].life, f_.now));
        // Strong while it flies, then a thread that is gone after a minute.
        const FlightTime t    = flightTime(q.age);
        const float      warm = std::max(0.f, 1 - static_cast<float>(q.old) / kWarmMs);
        float            ink  = .22f * warm;
        if (q.flies)
            ink = std::max(ink, t.landed < 0 ? sat(static_cast<float>(q.age) / 180) : 1 - sat(t.landed / .45f));
        const AtLevel level(g_, flightLevel(f_, q));
        if (ink * there > .01f)
            stroke(g_, *c, 32, kS, kS, c_.path * (ink * there), 1, 1);
    }
}

void Picture::messages()
{
    const AtLevel level(g_, 1);
    for (const Flight& q : flightsOf(f_)) {
        const std::optional<Curve> c = q.flies ? flightPath(q) : std::nullopt;
        if (!c)
            continue;
        const Message&   m     = f_.scene.messages[static_cast<std::size_t>(q.index)];
        const Node&      from  = sessions_[static_cast<std::size_t>(q.from)];
        const Node&      to    = sessions_[static_cast<std::size_t>(q.to)];
        const float      there = std::min(sat(from.r / kSessionR), sat(to.r / kSessionR));
        const FlightTime t     = flightTime(q.age);
        const float      edge  = kSessionR + 7 * kS;
        if (t.launch < 0) {
            // What the receiver answers with, the other way round.
            rim(from.p, edge + 14 * kS * (1 - out3(t.charge)), 1.5f * kS, c_.success * (.8f * t.charge * there));
        } else if (t.landed < 0) {
            const V3 at = c->at(t.head);
            g_.rect(at, kX, kY, 7.6f * kS, 7.6f * kS, 7.6f * kS, 0, c_.success, .08f * there, 0);
            g_.rect(at, kX, kY, 4 * kS, 4 * kS, 4 * kS, 0, c_.success, there, there);
        } else if (t.landed < .45f) {
            const float u = t.landed / .45f;
            rim(to.p, edge + 14 * kS * out3(u), (2 - u) * kS, c_.success * (.9f * (1 - u) * there));
        }
        if (t.launch >= 0 && t.landed < .3f) {
            float L = 0;
            for (int i = 0; i < 24; ++i)
                L += len(c->at((i + 1) / 24.f) - c->at(i / 24.f));
            flightWords(f_, m, [&](float u) { return c->at(u); }, L, t.head,
                        c_.success * (there * (1 - sat(t.landed / .3f))), 15, 20);
        }
    }
}

// One that was sent and that nothing has confirmed yet: it waits at the rim, and when it
// is refused, it falls apart there.
void Picture::pending()
{
    const AtLevel level(g_, 1);
    for (const Beat& e : all_) {
        if (e.kind != EventKind::MessageCharges || e.session < 0)
            continue;
        const auto& known = f_.scene.messages;
        if (std::any_of(known.begin(), known.end(), [&](const Message& m) { return m.key == e.subject; }))
            continue;
        const Node& n = sessions_[static_cast<std::size_t>(e.session)];
        if (n.r <= 0)
            continue;
        const Beat* fail = newest(all_, EventKind::MessageFails, e.session, e.subject);
        const float edge = kSessionR + 7 * kS;
        const float ink  = sat(e.age / .6f) * (1 - sat((e.age - 9) / 2)) * sat(n.r / kSessionR);
        if (!fail)
            rim(n.p, edge + 14 * kS * (1 - out3(e.age / .6f)), 1.5f * kS,
                c_.success * (ink * (.35f + .3f * breathe(f_.t, 1.6f))));
        else if (fail->age < .7f)
            rim(n.p, edge + 8 * kS * out3(fail->age / .7f), 1.5f * kS,
                c_.success * (.7f * ink * (1 - fail->age / .7f)), true);
    }
}

void Picture::draw()
{
    style();
    find();
    together();
    paths();
    for (const Item& i : items_)
        link(i);
    calls();
    for (std::size_t i = 0; i < sessions_.size(); ++i)
        session(i);
    for (const Item& i : items_)
        node(i);
    for (std::size_t i = 0; i < sessions_.size(); ++i)
        name(i);
    panels();
    pending();
    messages();
    stream(f_, c_.fg2, c_.fg3);
}

void draw(Frame& f) { Picture(f).draw(); }

constexpr PanelSize kSize{420, 330, 310, 310, 14, 18, 33, 9, 4, 5, 4, 10};

} // namespace

const Look kClassic{"classic", L"Classic", kSize, layout, draw, kBg_classic};

} // namespace cx::wet
