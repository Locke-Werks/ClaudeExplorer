#include "draw/core.h"
#include "looks/looks.h"

#include <algorithm>
#include <cmath>

// Cortex: every session is a nerve cell. Its filaments are the calls of its last
// hour, its panels hang in the space around it, messages run between the cells.
namespace cx::wet {
namespace {

constexpr Col kCyan{.10f, .72f, 1.0f};
constexpr Col kIce{.62f, .86f, 1.0f};
constexpr Col kViolet{.42f, .26f, 1.0f};
constexpr Col kAmber{1.0f, .50f, .10f};
constexpr Col kHot{1.0f, .42f, .75f};

// All depths and distances are for a picture 2940 pixels wide and grow with it,
// so that the perspective is the same on every monitor.
constexpr float kWide = 2940;
constexpr float kDist = 2600;   // of the camera

constexpr Sway  kSway{.035f, .022f, .425f};
constexpr float kLabel  = 30;     // how far the name moves the box of a cell down
constexpr float kGolden = 2.39996f;

// Where a point of depth z has to be so that it lands on (x, y).
V3 behind(float x, float y, float z, float dist)
{
    const float k = (dist + z) / dist;
    return {x * k, y * k, z};
}

float radiusOf(const Session& s) { return 26 + 9 * std::log2(1 + s.calls.size() / 8.f); }

// ------------------------------------------------------------------- places

// The box of a cell with its name and state below it.
Box cellBox(float x, float y, float r, float z, float dist, float half)
{
    Box b;
    reach(b, 2 * std::max(r + 60, 196.f), 2 * ((r + 26) * 1.55f + 46), z, dist, half,
          {kSway.yaw, kSway.pitch, 0});
    b.x     = x;
    b.y     = y + kLabel;
    b.fixed = true;
    return b;
}

bool layout(LayoutTask& task, Layout& out)
{
    const std::size_t n = task.sessions.size();
    if (n == 0) {
        out.scale = task.fitScale(1, .5f, 1.35f);
        return true;
    }

    const auto at = [&](int session) {
        return static_cast<int>(std::find(task.sessions.begin(), task.sessions.end(), session) -
                                task.sessions.begin());
    };
    const auto session = [&](std::size_t i) -> const Session& {
        return task.scene.sessions[static_cast<std::size_t>(task.sessions[i])];
    };

    std::vector<float> load(n, 90'000);
    float              area = 90'000.f * n;
    for (const Wanted& w : task.wanted) {
        const float a = (w.w + 30) * (w.h + 30);
        load[static_cast<std::size_t>(at(w.session))] += a;
        area += a;
    }

    out.scale = task.previous ? task.previous->scale
                              : task.fitScale(area, n < 3 ? .34f : .50f, 1.35f);
    const float K = out.scale;
    const float view = task.W / kWide / K;
    const float D    = kDist * view;
    Room        room;
    room.W   = task.W / K;
    room.H   = task.H / K;
    room.top = (task.streamH() + 14 * task.ui) / K;
    room.margin = 24 + edgeSway(room, D, kSway);

    // Cells first, each in the middle of what belongs to it.
    std::vector<Box>   b;
    std::vector<float> z(n), r(n);
    if (task.previous) {
        for (std::size_t i = 0; i < n; ++i) {
            const Place* p = task.previous->session(session(i).key);
            z[i]           = p->z;
            r[i]           = p->v[0];
            b.push_back(cellBox(p->x, p->y, r[i], z[i], D, room.W / 2));
        }
    } else {
        const std::vector<Box> t = territories(load, room);
        for (std::size_t i = 0; i < n; ++i) {
            z[i] = n < 3 ? 0 : (h01(session(i).key) - .32f) * 1000 * view;
            r[i] = radiusOf(session(i));
            b.push_back(cellBox(t[i].x, t[i].y, r[i], z[i], D, room.W / 2));
        }
    }

    // Panels around them, on a spiral that starts somewhere else for each cell.
    std::vector<float> pz;
    std::vector<int>   count(n, 0);
    for (const Wanted& w : task.wanted) {
        const auto  s = static_cast<std::size_t>(at(w.session));
        const int   k = count[s]++;
        const Key   key = session(s).key;
        Box         q;
        float       depth;
        if (const Place* p = task.kept(w)) {
            depth   = p->z;
            q.x     = p->x;
            q.y     = p->y;
            q.fixed = true;
        } else {
            const float a = k * kGolden + h01(key + 5) * kTau;
            const float R = r[s] + 190 + 24 * k;
            depth         = z[s] + (h01(w.key) - .62f) * 420 * view;
            q.x           = b[s].x + 1.35f * R * std::cos(a);
            q.y           = b[s].y - kLabel + R * std::sin(a);
        }
        reach(q, w.w, w.h, depth, D, room.W / 2, kSway);
        q.ax    = b[s].x;
        q.ay    = b[s].y - kLabel;
        q.pull  = .006f;
        q.owner = static_cast<int>(s);
        pz.push_back(depth);
        b.push_back(q);
    }

    int homeless = 0;
    if (task.previous) {
        homeless = pack(b, room);
    } else {
        relax(b, 900, room);
        room.gap = 18;
        homeless = spread(b, n < 3, room);
    }

    for (std::size_t i = 0; i < n; ++i) {
        Place p;
        p.key  = session(i).key;
        p.x    = b[i].x;
        p.y    = b[i].y - kLabel;
        p.hw   = b[i].hw;
        p.hh   = b[i].hh;
        p.z    = z[i];
        p.v[0] = r[i];
        out.sessions.push_back(p);
    }
    for (std::size_t j = 0; j < task.wanted.size(); ++j) {
        Place p = placeFor(task.wanted[j]);
        p.x     = b[n + j].x;
        p.y     = b[n + j].y;
        p.hw    = b[n + j].hw;
        p.hh    = b[n + j].hh;
        p.z     = pz[j];
        out.panels.push_back(p);
    }
    return homeless == 0;
}

// ------------------------------------------------------------------ drawing

struct Cell {
    const Session* s = nullptr;
    const Place*   place = nullptr;
    V3             p;
    float          r     = 0;
    float          there = 0;   // its presence
    float          awake = 0;   // 1 working, 0 not, in between while it changes
};

float awakeOf(const Frame& f, const Session& s)
{
    const auto  level = [](State q) { return q == State::Working ? 1.f : q == State::Awaiting ? .45f : 0.f; };
    const float u     = ease(sinceSeen(f.scene, s.stateMs, f.now) / 900.f);
    return level(s.before) + (level(s.state) - level(s.before)) * u;
}

void filaments(Frame& f, const Cell& c)
{
    const Col base = mix(kViolet * .55f, kCyan, c.awake) * c.there;

    // They all start at the cell and their light adds up there. After a busy hour
    // each is dimmer, or the middle would burn out and take the name with it.
    const float share = std::min(1.f, std::pow(120.f / std::max<std::size_t>(c.s->calls.size(), 1), .7f));
    for (const std::int64_t h : c.s->calls) {
        if (h > f.now)
            continue;
        // One for each call. It grows and dims over its hour.
        const float age = (f.now - h) / 3'600'000.f;
        if (age >= 1)
            continue;
        const std::uint64_t k = c.s->key ^ (static_cast<std::uint64_t>(h) * 2654435761u);
        const float u = h01(k) * 2 - 1, a = h01(k + 1) * kTau, q = std::sqrt(1 - u * u);
        const V3    d{q * std::cos(a), q * std::sin(a), u};
        const V3    w = norm(V3{h01(k + 2) - .5f, h01(k + 3) - .5f, h01(k + 4) - .5f});
        const float grown = ease(sinceSeen(f.scene, h, f.now) / 700.f);
        const float R = c.r, L = R * (1.2f + 6.5f * age) * grown;
        const Curve v{c.p + d * (R * .55f), c.p + d * (R + L * .35f) + w * (L * .18f),
                      c.p + d * (R + L * .7f) - w * (L * .22f), c.p + d * (R + L)};
        const float light = (.09f + .60f * std::pow(1 - age, 1.8f)) * share;
        stroke(f.g, v, 9, 2.0f, .7f, mix(base, kIce * c.there, std::pow(1 - age, 6.f)) * light, 1,
               .25f);
        f.g.glow(v.d, 4 + 3 * (1 - age), base * (light * 1.6f), 2);
    }
}

void cell(Frame& f, const Cell& c)
{
    Canvas&        g    = f.g;
    const Session& s    = *c.s;
    const V3       p    = c.p;
    const float    r    = c.r;
    const float    w    = c.awake;
    const bool     need = s.state == State::NeedsYou;
    const Col      base = mix(kViolet, kCyan, w) * c.there;
    const Col      ice  = kIce * c.there;
    const Col      red  = kRed * c.there;

    g.glow(p, r * 3.2f, base * (.10f + .10f * w), 3);
    g.glow(p, r, mix(base, ice, .1f + .25f * w) * (.30f + .45f * w), 1.6f);
    g.glow(p, r * .42f, ice * (.25f + .85f * w), 1.6f);

    if (const std::int64_t age = sinceSeen(f.scene, s.lastCallMs, f.now); age < 900) {
        const float u = age / 900.f;
        g.arc(p, kX, kY, r * (1.1f + 1.6f * ease(u)), 2.2f * (1 - u) + .3f, 0, kTau,
              ice * ((1 - u) * (1 - u)));
    }

    // A tilted ring, so that the cell reads as a body in space.
    const float a = 1 + .5f * h01(s.key + 9), b = h01(s.key + 10) * kTau;
    const V3    u1 = norm(V3{std::cos(b), std::sin(b) * .5f, std::sin(b)});
    const V3    v1 = norm(V3{-std::sin(b) * std::cos(a), std::cos(a) * .9f, std::cos(b)});
    g.arc(p, u1, v1, r * 1.55f, .9f, 0, kTau, base * .7f);

    // Closed while it works or needs you, open while it rests. With work still
    // going on in the background the open ring turns.
    const bool  open = s.state == State::Idle || s.state == State::Awaiting;
    const float turn = s.state == State::Awaiting ? static_cast<float>(std::fmod(f.t * .12, 1.0)) * kTau : 0;
    g.arc(p, V3{std::cos(turn), std::sin(turn), 0}, V3{-std::sin(turn), std::cos(turn), 0},
          r * 1.22f, 1, 0, kTau, base * .55f, open ? 60.f : 0.f);

    if (s.context >= 0) {
        const Col k = (s.context > .8f ? kAmber : kIce) * c.there;
        g.arc(p, kX, kY, r * 1.34f, 2.6f, 0, kTau * std::min(1.f, s.context), k * 1.1f);
        g.arc(p, kX, kY, r * 1.34f, .6f, 0, kTau, k * .18f);
    }
    if (need) {
        g.arc(p, kX, kY, r * 1.7f, 1.3f, 0, kTau, red * 1.2f);
        g.arc(p, kX, kY, r * 1.85f, 1.3f, 0, kTau, red * .9f);
    }

    const float size = 27, most = 360;
    const float y    = r * 1.6f;
    const float tw   = std::min(most, g.width(Font::Head, size, s.name));
    g.busy           = s.state == State::Working;
    g.text(Font::Head, size, p + V3{-tw / 2, y + 34, 0}, kX, kY,
           need ? red * .9f : ice * (.5f + .75f * w), s.name, most);
    const Text  line = need && !s.attention.empty() ? s.attention : stateLine(s, f.now);
    const float lw   = std::min(most, g.width(Font::Mono, 14.5f, line));
    g.text(Font::Mono, 14.5f, p + V3{-lw / 2, y + 54, 0}, kX, kY, mix(ice * .4f, base, w) * .9f,
           line, most);
    g.busy = false;
    if (!s.life.goneMs) {
        const float seen = f.style.dist / f.layout.scale;
        const float k    = (seen + p.z) / seen;
        g.claim({p.x, p.y + (y + 44), p.z}, kX, kY, std::max(tw, lw) / 2, 22 * std::min(k, 1.f));
    }
}

// From a cell to the near edge of one of its panels, and what runs along it.
void link(Frame& f, const Cell& c, const Drawable& d, V3 to)
{
    const V3    p  = c.p;
    const float dx = p.x - to.x, dy = p.y - to.y;
    const float k  = std::min({1.f, d.place->w / 2 / std::max(1.f, std::fabs(dx)),
                              d.place->h / 2 / std::max(1.f, std::fabs(dy))});
    const V3    e  = to + V3{dx * k, dy * k, 0};
    const Curve v{p, mix(p, e, .4f) + V3{dy * .10f, -dx * .10f, -60},
                  mix(p, e, .75f) + V3{-dy * .06f, dx * .06f, -30}, e};
    const Col   base = d.kind == PanelKind::Agent  ? kCyan
                       : d.kind == PanelKind::Work ? kAmber
                                                   : kIce * .6f;
    stroke(f.g, v, 18, 5, 1.4f, base * (.30f * d.presence), 1, .8f, 0, d.presence);

    const bool agent = d.kind == PanelKind::Agent;
    if (!agent && d.kind != PanelKind::Terminal)
        return;
    const std::int64_t last =
        agent ? f.scene.agents[static_cast<std::size_t>(d.index)].lastCallMs : c.s->lastCallMs;
    const std::int64_t age = sinceSeen(f.scene, last, f.now);
    if (age >= 1600)
        return;
    const float u = agent ? 1 - ease(age / 1600.f) : ease(age / 1600.f);
    stroke(f.g, v, 10, 1, 5, kIce * 1.4f, 0, 1, std::clamp(u - .25f, 0.f, 1.f), u);
    f.g.glow(v.at(u), 34, kIce * .9f, 3);
}

PanelInk inkFor(const Frame& f, const Drawable& d)
{
    PanelInk i;
    i.accent  = true;
    i.prose   = kIce * .55f;
    i.quiet   = kIce * .22f;
    i.frame   = kCyan;
    const Session& s = f.scene.sessions[static_cast<std::size_t>(d.session)];
    switch (d.kind) {
    case PanelKind::Terminal:
        if (s.state != State::Working) {
            i.frame  = kViolet * .8f;
            i.bright = .6f;
        }
        break;
    case PanelKind::Agent:
        if (!f.scene.agents[static_cast<std::size_t>(d.index)].running)
            i.bright = .4f;
        break;
    case PanelKind::Work: i.frame = kAmber; break;
    case PanelKind::Tasks:
        i.frame  = kIce * .6f;
        i.header = 0;
        i.accent = false;
        break;
    }
    i.command = d.kind == PanelKind::Tasks ? kCyan * 1.5f : i.frame * 1.15f;
    return i;
}

void draw(Frame& f)
{
    Style& st     = f.style;
    st            = {};
    st.dist       = kDist * f.layout.W / kWide;
    st.yaw        = kSway.yaw * static_cast<float>(std::sin(f.t * .045));
    st.pitch      = kSway.pitch * static_cast<float>(std::sin(f.t * .037 + 1));
    st.fogLen     = 1500 * f.layout.W / kWide;
    st.blur       = .0011f * kWide / f.layout.W;
    st.haze0      = {.0016f, .0022f, .0075f};
    st.haze1      = {.010f, .0015f, .013f};
    st.bloom      = .34f;
    st.aberration = .0022f;
    st.vignette   = .85f;

    Canvas&     g = f.g;
    const float D = st.dist / f.layout.scale;

    std::vector<Cell> cells(f.scene.sessions.size());
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const Session& s = f.scene.sessions[i];
        const Place*   p = f.layout.session(s.key);
        if (!p)
            continue;
        Cell& c = cells[i];
        c.s     = &s;
        c.place = p;
        c.p     = behind(p->x, p->y, p->z, D);
        c.there = presence(s.life, f.now);
        c.r     = p->v[0];
        c.awake = awakeOf(f, s);
        g.lights.push_back({c.p * f.layout.scale, (420 + c.r * 4) * f.layout.scale,
                            mix(kViolet * .012f, kCyan * .030f, c.awake) * c.there});
    }
    const auto place = [&](int i) { return cells[static_cast<std::size_t>(i)].p; };

    for (const Cell& c : cells)
        if (c.s)
            filaments(f, c);

    conflicts(f, kIce * .13f, [&](int a, int b) {
        const V3 p = place(a), q = place(b);
        return Curve{p, mix(p, q, .3f) + V3{0, 120, 100}, mix(p, q, .7f) + V3{0, 120, 100}, q};
    });

    std::vector<Drawable> panels = drawables(f);
    std::erase_if(panels, [&](const Drawable& d) {
        return !cells[static_cast<std::size_t>(d.session)].s;
    });
    const auto centre = [&](const Drawable& d) {
        return behind(d.place->x, d.place->y, d.place->z, D);
    };
    for (const Drawable& d : panels)
        link(f, cells[static_cast<std::size_t>(d.session)], d, centre(d));

    for (const Cell& c : cells)
        if (c.s)
            cell(f, c);

    FlightInk ink;
    ink.hot  = kHot * 2.4f;
    ink.cold = kHot * .9f;
    ink.link = kHot * .05f;
    flights(f, ink, [&](const Flight& m) {
        const V3    p = place(m.from), q = place(m.to);
        const V3    d = q - p;
        const float L = len(d);
        const V3    s = norm(V3{-d.y, d.x, 0}) * (L * .20f);
        return Curve{p, p + d * .3f + s + V3{0, 0, -160}, p + d * .7f + s + V3{0, 0, -160}, q};
    });

    std::stable_sort(panels.begin(), panels.end(), [](const Drawable& a, const Drawable& b) {
        return a.place->z > b.place->z;
    });
    for (const Drawable& d : panels) {
        const float yaw = -(d.place->x / f.W) * .85f;
        const V3    ux{std::cos(yaw), 0, std::sin(yaw)};
        const V3    p = centre(d);
        panel(f, d, p, ux, kY, inkFor(f, d));
        if (d.kind == PanelKind::Agent) {
            const float br = d.presence * (f.scene.agents[static_cast<std::size_t>(d.index)].running ? 1.f : .4f);
            const V3    k  = p - ux * (d.place->w / 2 + 2);
            g.glow(k, 26, kCyan * (.8f * br), 2.5f);
            g.arc(k, kX, kY, 9, 1.2f, 0, kTau, kIce * br);
        }
    }

    stream(f, kCyan * 1.1f, kIce * .7f);
}

} // namespace

const Look kCortex{"cortex", L"Cortex", {}, layout, draw, {}};

} // namespace cx::wet
