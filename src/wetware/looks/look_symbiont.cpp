#include "draw/kit.h"
#include "looks/looks.h"
#include "looks/symbiont/parts.h"

#include <windows.h>

#include "kBake_symbiont.h"
#include "kBg_symbiont.h"
#include "kGlass_symbiont.h"
#include "kSolid_symbiont.h"
#include "kVsShadow_symbiont.h"
#include "kVsSolid_symbiont.h"

// Two old macros of windows.h.
#undef near
#undef far

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

// Symbiont: the inside of one alien body. Every session is an organ in a chamber of its
// own, everything that it did in the last hour is a node on a stalk or a spore in its
// mantle. What each sign means is in docs/superpowers/specs/2026-12-30-wetware-symbiont.md.
namespace cx::wet {
namespace {

using namespace symbiont;

constexpr Col kLiving{.42f, 1.f, .22f, 1};    // light of a working organ
constexpr Col kDusk{.42f, .30f, 1.f, 1};      // of a resting one
constexpr Col kCalmLight{.10f, .62f, .72f, 1};// waiting on its background work
constexpr Col kInk{.90f, .95f, .90f, 1};      // names
constexpr Col kSulfur{1.f, .74f, .10f, 1};    // failures. Never red

float seconds(std::int64_t ms) { return static_cast<float>(ms) / 1000.f; }

// An organ as it is drawn now.
struct Organ {
    const Session* s     = nullptr;
    const Place*   place = nullptr;
    V3             at;
    float          R = 0, M = 0;
    float          here = 1;      // presence
    Col            light;
    OrganLook      look;
    float          power = 0, since = 99;   // of the last call
    float          squeeze = 0;
    float          struck = 99, struckPower = 0, leaves = 0;
    std::size_t    nodes = 0;
};

class Picture {
public:
    explicit Picture(Frame& f) : f_(f), g_(f.g), s_(solids(f)), t_(static_cast<float>(std::fmod(f.t, 3600.0)))
    {
    }
    void draw();

private:
    void  light();
    void  findOrgans();
    void  tissues();
    void  organs();
    void  agents();
    void  tasks();
    void  nodes();
    void  names();
    void  messages();
    void  moments();
    Organ& of(int session) { return organs_[static_cast<std::size_t>(session)]; }

    Frame&             f_;
    Canvas&            g_;
    Solids&            s_;
    float              t_;
    std::vector<Beat>  beats_;
    std::vector<Organ> organs_;
    std::vector<V3>    budAt_;   // by agent, z is 1 when it has a place
    std::vector<float> budR_;
};

void Picture::light()
{
    camera(f_, kDist, {kShiftX * wave(f_.t, 41, .4f), kShiftY * wave(f_.t, 37, 1.7f), 0}, kYaw * wave(f_.t, 41),
           kPitch * wave(f_.t, 37, 1.1f));
    Studio& l   = s_.studio;
    l.sun       = norm(V3{-.45f, -.75f, -.62f});
    l.sunColor  = {1.25f, 1.12f, 1.35f, 1};
    l.sky       = {.13f, .10f, .20f, 1};
    l.ground    = {.05f, .09f, .07f, 1};
    l.box[0]    = {norm(V3{-.4f, -.8f, -.5f}), .34f, {5.0f, 4.6f, 5.6f, 1}, .18f};
    l.box[1]    = {norm(V3{.9f, .1f, -.35f}), .22f, {.5f, 1.9f, 1.5f, 1}, .3f};
    l.centre    = {0, 0, 0};
    l.radius    = .5f * std::sqrt(f_.W * f_.W + f_.H * f_.H) + 80;
    l.ao        = .8f;
    l.aoRadius  = 34;
    l.sunSize   = 3;
}

void Picture::findOrgans()
{
    organs_.resize(f_.scene.sessions.size());
    for (const Node& n : f_.scene.nodes)
        ++of(n.session).nodes;
    for (std::size_t i = 0; i < organs_.size(); ++i) {
        const Session& s = f_.scene.sessions[i];
        Organ&         o = organs_[i];
        o.place          = f_.layout.session(s.key);
        if (!o.place)
            continue;
        o.s    = &s;
        o.R    = o.place->v[kOrganR];
        o.M    = o.place->v[kMantleR];
        o.here = presence(s.life, f_.now);
        o.at   = {o.place->x, o.place->y, 0};

        const int   session = static_cast<int>(i);
        const float seed    = h01(s.key);
        const float turned  = s.stateMs ? sat(seconds(f_.now - s.stateMs) / 1.2f) : 1.f;
        const auto  is      = [&](State x) {
            return lerp(s.before == x ? 1.f : 0.f, s.state == x ? 1.f : 0.f, ease(turned));
        };
        const float work = is(State::Working), red = is(State::NeedsYou), calm = is(State::Awaiting);
        o.light = kDusk * (.30f * is(State::Idle)) + kCalmLight * (.55f * calm) + kLiving * work + kRed * (1.1f * red);

        // The heart: two strokes, faster while it works.
        const float period = work > .5f ? 1.7f : red > .5f ? 2.6f : calm > .5f ? 3.6f : 5.2f;
        const float u      = std::fmod(t_ + seed * period, period);
        float       beat   = (hit(u, .09f, 7) + .55f * hit(u - .30f, .09f, 7)) * (.35f + .4f * work + .5f * red);

        for (const Beat& b : beats_) {
            if (b.kind == EventKind::MessageLands && b.session == session && b.age < o.struck) {
                o.struck      = b.age;
                o.struckPower = b.room;
            }
            if (b.session != session)
                continue;
            if (b.kind == EventKind::CallStarts && b.age < o.since) {
                o.since = b.age;
                o.power = b.room * b.flash;
            }
            if (b.kind == EventKind::SessionCompacts)
                o.squeeze = std::max(o.squeeze, b.room * smooth(.1f, .9f, b.age) * (1 - over(sat((b.age - 1.55f) / .8f))));
            if (b.kind == EventKind::MessageCharges)
                o.leaves = std::max(o.leaves, b.room * hit(b.age, .6f, 2.5f));
            if (b.kind == EventKind::SessionAppears) {
                o.here *= ease(b.age / 1.6f);
                beat += b.room * hit(b.age - 1.6f, .1f, 4);
            }
        }
        beat += .7f * o.power * hit(o.since, .06f, 6) + .9f * o.struckPower * ringing(o.struck, 2.4f, 2.2f);

        o.look.beat = std::clamp(beat, -.3f, 1.f);
        o.look.work = work;
        o.look.red  = red;
        o.look.calm = calm;
        o.look.glow = std::max({o.power * hit(o.since, .06f, 4), o.leaves, o.struckPower * hit(o.struck, .06f, 1.6f)});
        o.look.seed = seed;
        o.look.time = t_;
        if (s.life.goneMs)
            o.look.shrivel = ease(seconds(f_.now - s.life.goneMs) / 1.4f);
        o.R *= 1 - .42f * o.squeeze;
        o.M *= 1 - .30f * o.squeeze;
    }
}

void Picture::tissues()
{
    std::vector<Vec4> organs, buds;
    for (std::size_t i = 0; i < organs_.size(); ++i) {
        const Organ& o = organs_[i];
        if (!o.s)
            continue;
        const Place& p     = *o.place;
        const float  level = f_.level(static_cast<int>(i));
        organs.push_back({p.v[kChamberX], p.v[kChamberY], p.hw, p.hh});
        organs.push_back({o.at.x, o.at.y, o.R, o.M});
        organs.push_back({o.light.r * level, o.light.g * level, o.light.b * level, level});
        organs.push_back({o.look.red, o.look.calm, o.look.work, o.here * (1 - o.look.shrivel)});
        organs.push_back({o.since, o.power, o.look.seed, o.s->context});
        organs.push_back({o.squeeze, o.struck, o.struckPower, o.leaves});
    }
    for (std::size_t a = 0; a < budAt_.size(); ++a)
        if (budR_[a] > 0) {
            const float l = agentLevel(f_, static_cast<int>(a)) * (f_.scene.agents[a].running ? .8f : .2f);
            buds.push_back({budAt_[a].x, budAt_[a].y, budR_[a], presence(f_.scene.agents[a].life, f_.now)});
            buds.push_back({kLiving.r * l, kLiving.g * l, kLiving.b * l, 0});
        }
    tissue(f_, s_, organs, buds);
}

void Picture::organs()
{
    for (std::size_t i = 0; i < organs_.size(); ++i) {
        const Organ& o = organs_[i];
        if (!o.s || o.here <= .01f)
            continue;
        const AtLevel level(g_, f_.level(static_cast<int>(i)));
        const Axes    a = Axes{}.turned(kY, .25f * wave(f_.t, 23, o.look.seed * 6)).turned(kX, .15f * wave(f_.t, 19, o.look.seed * 9));
        organ(s_, o.at, o.R * o.here, a, o.look);
        g_.light(o.at * g_.scale(), 2.2f * o.R * g_.scale(), o.light * (.5f + .5f * o.look.glow));
    }
}

void Picture::agents()
{
    budAt_.assign(f_.scene.agents.size(), {});
    budR_.assign(f_.scene.agents.size(), 0);
    for (std::size_t i = 0; i < f_.scene.agents.size(); ++i) {
        const Agent& a = f_.scene.agents[i];
        const Place* p = f_.layout.panel(a.key);
        const Organ& o = of(a.session);
        if (!p || !o.s)
            continue;
        const float here = presence(a.life, f_.now);
        const float born = a.life.bornMs ? seconds(f_.now - a.life.bornMs) : 99.f;
        const V3    rest{p->x, p->y, 0};
        budAt_[i] = mix(o.at, rest, a.life.goneMs ? here : over(born / 1.3f, 1.1f));
        budR_[i]  = p->v[kBudR] * (.4f + .6f * here);
    }
}

void Picture::nodes()
{
    for (const Node& n : f_.scene.nodes) {
        const Organ& o = of(n.session);
        if (!o.s || n.atMs > f_.now)
            continue;
        const float   age = seconds(f_.now - n.atMs);
        const AtLevel level(g_, callLevel(f_, n.session, age));
        const float   seed = h01(n.key);
        const Place*  p    = f_.layout.node(n.key);
        NodeLook      l;
        l.seed = seed;
        l.scar = n.outcome == Outcome::Failed ? 1.f : 0.f;
        V3          at = o.at + sporeAt(n.key, age, o.R, o.M);
        float       r  = sporeSize(o.nodes, o.R, o.M);
        const Axes  a  = Axes{}.turned(kZ, (seed - .5f) * .6f).turned(kY, .5f * wave(f_.t, 17, seed * 6));
        if (p) {
            const float seen = n.seenMs ? seconds(f_.now - n.seenMs) : 99.f;
            const float sink = p->v[kLetGo] > 0 ? ease((age - p->v[kLetGo]) / kSinkS) : 0.f;
            const V3    rest{p->x, p->y, 0};
            at     = mix(rest, at, sink);
            r      = p->v[kNodeR] * (1 - sink) + r * sink;
            l.open = over((seen - .2f) / .35f);
            l.glow = n.outcome == Outcome::Running ? .75f + .15f * wave(f_.t, 1.9f, seed * 6) : .22f + .8f * hit(seen - .3f, .15f, 1.2f);
            if (n.endSeenMs)
                l.glow += .6f * hit(seconds(f_.now - n.endSeenMs), .08f, 2);
            const V3 root = n.agent >= 0 && budR_[static_cast<std::size_t>(n.agent)] > 0
                                ? budAt_[static_cast<std::size_t>(n.agent)] : o.at;
            const V3    d   = at - root;
            const V3    out = norm(V3{d.y, -d.x, 0}) * (.12f * len(d) * (seed - .5f));
            StalkLook   k;
            k.hue   = nodeHue(n.kind);
            k.r0    = 5;
            k.r1    = 2;
            k.grown = ease(seen / .4f) * (1 - sink);
            k.light = l.glow;
            k.flow  = n.outcome == Outcome::Running ? 1.f : 0.f;
            if (n.endSeenMs && f_.now - n.endSeenMs < 420)
                k.bead = 1 - seconds(f_.now - n.endSeenMs) / .42f;
            if (k.grown > .02f)
                stalk(s_, {root, root + d * .33f + out, root + d * .66f + out, at}, k);
            s_.mesh(nodeForm(s_, n.kind, true), at, a, V3{1, 1, 1} * (r * std::max(.05f, l.open)), nodeMat(n.kind, l), true);
            if (p->v[kTitled] > 0 && sink <= 0) {
                const float x = p->x + p->v[kNodeTextX], y = p->y + p->v[kNodeTextY], w = p->v[kNodeTextW];
                const float in = ease((seen - .35f) / .3f);
                const Col   c  = mix(kInk, nodeHue(n.kind), .45f) * (.62f * in);
                const float done = g_.text(Font::SansSemi, kTitleSize, {x, y, 0}, kX, kY, c, n.name, w);
                if (!n.object.empty() && done + 24 < w)
                    g_.text(Font::Body, kTitleSize, {x + done + 6, y, 0}, kX, kY, kInk * (.45f * in), n.object, w - done - 6);
                g_.claim({x + w / 2, y - .3f * kTitleSize, 0}, kX, kY, w / 2, .62f * kTitleSize);
            }
        } else {
            l.glow = .10f + .35f * std::exp(-age / 240);
            Mat m  = nodeMat(n.kind, l);
            m.shadow = false;
            s_.mesh(nodeForm(s_, n.kind, false), at, a, V3{1, 1, 1} * r, m, true);
        }
    }
}

void Picture::names()
{
    for (std::size_t i = 0; i < organs_.size(); ++i) {
        const Organ& o = organs_[i];
        if (!o.s || o.s->life.goneMs)
            continue;
        const AtLevel level(g_, f_.level(static_cast<int>(i)));
        const Place&  p = *o.place;
        g_.busy  = o.s->state == State::Working;
        g_.still = true;
        const float x = p.x + p.v[kNameX], y = p.y + p.v[kNameY], w = p.v[kNameW], size = p.v[kNameSize];
        g_.text(Font::Head, size, {x, y, 0}, kX, kY, kInk * .95f, o.s->name, w);
        const bool red = o.s->state == State::NeedsYou;
        g_.text(Font::Body, kStateSize, {x, y + kStateLine, 0}, kX, kY, red ? kRed : kInk * .6f, stateLine(*o.s, f_.now), w);
        g_.claim({x + w / 2, y - .1f * size + 8, 0}, kX, kY, w / 2, .5f * size + 16);
        g_.busy = g_.still = false;
    }
}

void Picture::tasks() {}

void Picture::messages()
{
    flights(f_, {.hot = {1.f, .95f, .7f, 1}, .cold = {.4f, .35f, .8f, 1}, .link = {.05f, .04f, .09f, 1}},
            [&](const Flight& q) {
                const V3 a = of(q.from).at, b = of(q.to).at, d = b - a;
                const V3 n = V3{d.y, -d.x, 0} * .18f;
                return Curve{a, a + d * .3f + n, a + d * .7f + n, b};
            });
}

void Picture::moments()
{
    for (const Beat& b : beats_)
        if (b.session >= 0 && of(b.session).s && loudness(b.kind) >= 5)
            g_.shock({of(b.session).at, b.age, 10 * b.room, 700, 110, 1.6f});
}

void Picture::draw()
{
    beats_ = beats(f_.scene, f_.now);
    light();
    findOrgans();
    agents();
    tissues();
    organs();
    for (std::size_t i = 0; i < budAt_.size(); ++i)
        if (budR_[i] > 0) {
            const Agent&  a = f_.scene.agents[i];
            const AtLevel level(g_, agentLevel(f_, static_cast<int>(i)));
            OrganLook     l;
            l.work = a.running ? 1.f : 0.f;
            l.seed = h01(a.key);
            l.time = t_;
            const V3 from = a.parent >= 0 && budR_[static_cast<std::size_t>(a.parent)] > 0
                                ? budAt_[static_cast<std::size_t>(a.parent)] : of(a.session).at;
            const V3 d = budAt_[i] - from;
            stalk(s_, {from, from + d * .33f, from + d * .66f, budAt_[i]}, {.hue = kLiving, .r0 = 12, .r1 = 7, .light = l.work});
            bud(s_, budAt_[i], budR_[i], Axes{}, l);
            if (const Place* p = f_.layout.panel(a.key); p && !a.life.goneMs)
                g_.text(Font::SansSemi, kTitleSize, {p->x + p->v[kBudTextX], p->y + p->v[kBudTextY], 0}, kX, kY, kInk * .8f,
                        a.task.empty() ? a.type : a.task, p->v[kBudTextW]);
        }
    nodes();
    tasks();
    moments();
    messages();
    names();
}

void drawSymbiont(Frame& f) { Picture(f).draw(); }

} // namespace

const Look kSymbiont{"symbiont",
                     L"Symbiont",
                     symbiont::kSize,
                     symbiont::layout,
                     drawSymbiont,
                     kBg_symbiont,
                     {.solid = kSolid_symbiont, .glass = kGlass_symbiont, .vsSolid = kVsSolid_symbiont,
                      .vsShadow = kVsShadow_symbiont, .bake = kBake_symbiont},
                     false};

} // namespace cx::wet
