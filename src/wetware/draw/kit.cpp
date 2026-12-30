#include "draw/kit.h"

#include "scene/text_maker.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <ctime>
#include <queue>

namespace cx::wet {

Solids& solids(Frame& f)
{
    f.g.solids.use();
    return f.g.solids;
}

void camera(Frame& f, float dist, V3 at, float yaw, float pitch, float roll)
{
    const float unit = f.g.scale();
    f.style.dist     = dist * unit;
    f.style.camX     = at.x * unit;
    f.style.camY     = at.y * unit;
    f.style.camZ     = at.z * unit;
    f.style.yaw      = yaw;
    f.style.pitch    = pitch;
    f.style.roll     = roll;
    f.g.setDist(f.style.dist);
}

// ------------------------------------------------------------------- words

Text countText(std::int64_t n) { return TextMaker::make(std::to_string(n)); }
Text moreText(int n) { return TextMaker::make("+" + std::to_string(n)); }

Text agoText(std::int64_t ms)
{
    const long long s = std::max<std::int64_t>(ms, 0) / 1000;
    char            b[32];
    if (s < 60)
        std::snprintf(b, sizeof b, "%llds", s);
    else if (s < 3600)
        std::snprintf(b, sizeof b, "%lldm", s / 60);
    else
        std::snprintf(b, sizeof b, "%lldh %lldm", s / 3600, s / 60 % 60);
    return TextMaker::make(b);
}

Text percentText(float share)
{
    return TextMaker::make(std::to_string(std::lround(std::clamp(share, 0.f, 9.99f) * 100)) + "%");
}

Text clockText(std::int64_t atMs)
{
    const std::time_t at = static_cast<std::time_t>(atMs / 1000);
    std::tm           local{};
    if (localtime_s(&local, &at) != 0)
        return {};
    char b[16];
    return std::strftime(b, sizeof b, "%H:%M:%S", &local) ? TextMaker::make(b) : Text();
}

Text stateWord(const Session& s)
{
    return TextMaker::make(s.state == State::Working    ? "working"
                           : s.state == State::NeedsYou ? "waiting for you"
                           : s.state == State::Awaiting ? "waiting on background work"
                                                        : "idle");
}

Text joined(const Text& a, const char* between, const Text& b)
{
    return a.empty() ? b : b.empty() ? a : TextMaker::make(a.str() + between + b.str());
}

const Text& label(Label l)
{
    static const std::array<Text, static_cast<std::size_t>(Label::kLabels)> all{
        TextMaker::make("calls, last hour"), TextMaker::make("calls, all sessions"),
        TextMaker::make("context"),          TextMaker::make("agent runs"),
        TextMaker::make("agents run"),       TextMaker::make("in background"),
        TextMaker::make("60 min ago"),       TextMaker::make("now"),
        TextMaker::make("sessions"),         TextMaker::make("session"),
        TextMaker::make("wait"),             TextMaker::make("waits"),
        TextMaker::make("also changed by")};
    return all[static_cast<std::size_t>(l)];
}

// ------------------------------------------------------------------- drawing

int terminal(Frame& f, const std::vector<Row>& rows, V3 o, V3 ux, V3 uy, float w, float size, float line, int n,
             const Inks& k)
{
    const int have  = static_cast<int>(rows.size());
    const int shown = std::min(have, std::max(n, 0));
    float     since = 0;
    for (int i = 0; i < shown; ++i) {
        const auto at = static_cast<std::size_t>(have - shown + i);
        const Row& r  = rows[at];
        // Lines that came together are typed one after the other.
        since           = i > 0 && r.atMs != 0 && r.atMs == rows[at - 1].atMs ? std::min(since + .07f, .35f) : 0;
        const float age = r.atMs == 0 ? 1e6f : static_cast<float>(f.now - r.atMs) / 1000 - since;
        if (age < 0)
            continue;
        const float share = age / std::clamp(static_cast<float>(r.text.str().size()) / 260.f, .10f, .40f);
        const Col   c     = r.tone == Tone::Command ? k.command : r.tone == Tone::Quiet ? k.quiet : k.prose;
        f.g.text(Font::Mono, size, o + uy * (static_cast<float>(i) * line), ux, uy, c, r.text, w, share);
    }
    return shown;
}

// ------------------------------------------------------------------- places

V3 onScreen(const Frame& f, V3 p)
{
    const Style& k = f.style;
    p              = p * f.g.scale() - V3{k.camX, k.camY, k.camZ};
    const float cy = std::cos(k.yaw), sy = std::sin(k.yaw);
    p              = {p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
    const float cp = std::cos(k.pitch), sp = std::sin(k.pitch);
    p              = {p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp};
    const float cr = std::cos(k.roll), sr = std::sin(k.roll);
    p              = {p.x * cr - p.y * sr, p.x * sr + p.y * cr, p.z};
    const float s  = k.dist / std::max(k.dist + p.z, 60.f);
    return {p.x * s + k.ox, p.y * s + k.oy, s * f.g.scale()};
}

Axes facing(const Style& k)
{
    // The turn above, backwards.
    const auto back = [&](V3 p) {
        const float cr = std::cos(k.roll), sr = std::sin(k.roll);
        p              = {p.x * cr + p.y * sr, -p.x * sr + p.y * cr, p.z};
        const float cp = std::cos(k.pitch), sp = std::sin(k.pitch);
        p              = {p.x, p.y * cp + p.z * sp, -p.y * sp + p.z * cp};
        const float cy = std::cos(k.yaw), sy = std::sin(k.yaw);
        return V3{p.x * cy - p.z * sy, p.y, p.x * sy + p.z * cy};
    };
    return {back(kX), back(kY), back(kZ)};
}

// ------------------------------------------------------------------- scene

std::vector<Flying> flying(const Frame& f, float after)
{
    std::vector<Flying> out;
    for (const Flight& q : flightsOf(f))
        // Not Flight::flies, which ends with the rings of the present looks.
        if (f.scene.messages[static_cast<std::size_t>(q.index)].seenMs != 0 &&
            q.age < kFlyMs + static_cast<std::int64_t>(after * 1000))
            out.push_back({&f.scene.messages[static_cast<std::size_t>(q.index)], q, flightTime(q.age)});
    return out;
}

float callHit(const std::vector<Beat>& all, int session, float seconds)
{
    float best = 0;
    for (const Beat& b : all)
        if (b.kind == EventKind::CallStarts && b.session == session)
            best = std::max(best, hit(b.age, .06f, 3 / seconds) * b.room * b.flash);
    return best;
}

float sinceWait(const Frame& f, int session)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(session)];
    return s.state != State::NeedsYou ? 1e6f
           : s.stateMs == 0           ? 1e5f
                                      : static_cast<float>(f.now - s.stateMs) / 1000;
}

std::vector<int> agentsOf(const Scene& s, int session)
{
    std::vector<int> out;
    for (std::size_t i = 0; i < s.agents.size(); ++i)
        if (s.agents[i].session == session)
            out.push_back(static_cast<int>(i));
    return out;
}

std::vector<int> workOf(const Scene& s, int session)
{
    std::vector<int> out;
    for (std::size_t i = 0; i < s.work.size(); ++i)
        if (s.work[i].session == session)
            out.push_back(static_cast<int>(i));
    return out;
}

const TaskList* tasksOf(const Scene& s, int session)
{
    for (const TaskList& t : s.tasks)
        if (t.session == session && !t.items.empty())
            return &t;
    return nullptr;
}

std::vector<int> perSlice(const Frame& f, const Session& s, int n)
{
    std::vector<int>       out(static_cast<std::size_t>(n));
    constexpr std::int64_t kHour = 3'600'000;
    for (const std::int64_t at : s.calls)
        if (const std::int64_t age = f.now - at; age >= 0 && age < kHour)
            ++out[static_cast<std::size_t>(age * n / kHour)];
    return out;
}

// ------------------------------------------------------------- ways around text

namespace {

Way wayOf(std::vector<V3> points)
{
    Way w;
    w.points = std::move(points);
    for (std::size_t i = 0; i < w.points.size(); ++i) {
        w.length += i ? len(w.points[i] - w.points[i - 1]) : 0;
        w.run.push_back(w.length);
    }
    return w;
}

} // namespace

V3 Way::at(float u) const
{
    if (points.empty())
        return {};
    const float s = std::clamp(u, 0.f, 1.f) * length;
    const auto  i = static_cast<std::size_t>(std::upper_bound(run.begin(), run.end(), s) - run.begin());
    if (i == 0 || i >= points.size())
        return i == 0 ? points.front() : points.back();
    return mix(points[i - 1], points[i], (s - run[i - 1]) / std::max(run[i] - run[i - 1], 1e-5f));
}

V3 Way::along(float u) const
{
    const float e = length > 0 ? std::min(4 / length, .5f) : .5f;
    return norm(at(u + e) - at(u - e));
}

Way wayAround(std::span<const Block> blocks, V3 from, V3 to, float clear, float round)
{
    // Lines beside each block, and those through both ends. The shortest way that keeps
    // away from all blocks runs along these.
    std::vector<float> xs{from.x, to.x}, ys{from.y, to.y};
    constexpr float    kBeside = .5f;   // so that a way on the line is outside of the block
    for (const Block& b : blocks) {
        const float w = b.hw + clear, h = b.hh + clear;
        xs.insert(xs.end(), {b.x - w - kBeside, b.x + w + kBeside});
        ys.insert(ys.end(), {b.y - h - kBeside, b.y + h + kBeside});
    }
    for (auto* v : {&xs, &ys}) {
        std::sort(v->begin(), v->end());
        v->erase(std::unique(v->begin(), v->end()), v->end());
    }
    const int  nx = static_cast<int>(xs.size()), ny = static_cast<int>(ys.size());
    const auto X = [&](int i) { return xs[static_cast<std::size_t>(i)]; };
    const auto Y = [&](int j) { return ys[static_cast<std::size_t>(j)]; };
    const auto inside = [&](float x, float y) {
        return std::any_of(blocks.begin(), blocks.end(), [&](const Block& b) {
            return std::fabs(x - b.x) < b.hw + clear && std::fabs(y - b.y) < b.hh + clear;
        });
    };
    // No line of a block lies between two neighbours, so the middle speaks for all of it.
    std::vector<char> shutX(static_cast<std::size_t>(nx * ny)), shutY = shutX;   // to the next one
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const auto k = static_cast<std::size_t>(j * nx + i);
            shutX[k]     = i + 1 < nx && inside((X(i) + X(i + 1)) / 2, Y(j));
            shutY[k]     = j + 1 < ny && inside(X(i), (Y(j) + Y(j + 1)) / 2);
        }

    // Dijkstra over places and the direction one came in: 0 along x, 1 along y.
    constexpr float kCross = 40;   // times the length, for what cannot be avoided
    const float     turn   = 60 + round;
    const auto      state  = [&](int i, int j, int d) { return (j * nx + i) * 2 + d; };
    const auto      index  = [](const std::vector<float>& v, float x) {
        return static_cast<int>(std::lower_bound(v.begin(), v.end(), x) - v.begin());
    };
    std::vector<float> cost(static_cast<std::size_t>(nx * ny * 2), 1e30f);
    std::vector<int>   came(cost.size(), -1);
    using Step = std::pair<float, int>;
    std::priority_queue<Step, std::vector<Step>, std::greater<>> open;
    const int si = index(xs, from.x), sj = index(ys, from.y), ei = index(xs, to.x), ej = index(ys, to.y);
    for (int d = 0; d < 2; ++d) {
        cost[static_cast<std::size_t>(state(si, sj, d))] = 0;
        open.push({0.f, state(si, sj, d)});
    }
    int end = -1;
    while (!open.empty()) {
        const auto [c, s] = open.top();
        open.pop();
        if (c > cost[static_cast<std::size_t>(s)])
            continue;
        const int d = s % 2, i = s / 2 % nx, j = s / 2 / nx;
        if (i == ei && j == ej) {
            end = s;
            break;
        }
        const auto go = [&](int i2, int j2, int d2) {
            if (i2 < 0 || j2 < 0 || i2 >= nx || j2 >= ny)
                return;
            const auto  k    = static_cast<std::size_t>(std::min(j, j2) * nx + std::min(i, i2));
            const bool  shut = d2 == 0 ? shutX[k] : shutY[k];
            const float l    = std::fabs(X(i2) - X(i)) + std::fabs(Y(j2) - Y(j));
            const float to2  = c + l * (shut ? kCross : 1) + (d2 == d ? 0 : turn);
            const int   s2   = state(i2, j2, d2);
            if (to2 < cost[static_cast<std::size_t>(s2)]) {
                cost[static_cast<std::size_t>(s2)] = to2;
                came[static_cast<std::size_t>(s2)] = s;
                open.push({to2, s2});
            }
        };
        go(i - 1, j, 0);
        go(i + 1, j, 0);
        go(i, j - 1, 1);
        go(i, j + 1, 1);
    }

    std::vector<V3> corners;
    for (int s = end; s >= 0; s = came[static_cast<std::size_t>(s)]) {
        const V3 p{X(s / 2 % nx), Y(s / 2 / nx), 0};
        // Only where it turns.
        if (corners.size() >= 2 && len(cross(norm(corners.back() - corners[corners.size() - 2]),
                                             norm(p - corners.back()))) < 1e-3f)
            corners.back() = p;
        else if (corners.empty() || len(p - corners.back()) > 1e-3f)
            corners.push_back(p);
    }
    std::reverse(corners.begin(), corners.end());
    if (corners.size() < 2)
        corners = {{from.x, from.y, 0}, {to.x, to.y, 0}};

    std::vector<V3> points{corners.front()};
    for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
        const V3    p = corners[i], a = corners[i - 1] - p, b = corners[i + 1] - p;
        const float r = std::min({round, len(a) / 2, len(b) / 2});
        const V3    in = p + norm(a) * r, out = p + norm(b) * r;
        for (int k = 0; k <= 8; ++k) {
            const float u = static_cast<float>(k) / 8;
            points.push_back(in * ((1 - u) * (1 - u)) + p * (2 * u * (1 - u)) + out * (u * u));
        }
    }
    points.push_back(corners.back());
    Way flat = wayOf(std::move(points));
    for (std::size_t i = 0; i < flat.points.size(); ++i)
        flat.points[i].z = lerp(from.z, to.z, flat.length > 0 ? flat.run[i] / flat.length : 0);
    return wayOf(std::move(flat.points));
}

std::vector<Block> claimed(const Frame& f)
{
    std::vector<Block> out;
    const float        dist = f.style.dist, unit = f.g.scale();
    for (const Claim& c : f.g.claims) {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (const V3& p : c.c) {
            const float k = dist / std::max(dist + p.z, 60.f) / unit;
            x0 = std::min(x0, p.x * k), x1 = std::max(x1, p.x * k);
            y0 = std::min(y0, p.y * k), y1 = std::max(y1, p.y * k);
        }
        out.push_back({(x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2});
    }
    return out;
}

} // namespace cx::wet
