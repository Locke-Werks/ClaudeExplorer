#include "draw/kit.h"
#include "looks/looks.h"
#include "looks/symbiont/layout_boxes.h"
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
#include <functional>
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
// Of a line of text, not of light: kRed itself is too dark to read at this size.
constexpr Col kRedInk{1.7f, .17f, .145f, 1};
const Text    kNoText;
constexpr Col kSulfur{1.f, .74f, .10f, 1};    // failures. Never red
constexpr Col kAmber{1.f, .62f, .12f, 1};     // task lists
constexpr Col kSpark{1.f, .92f, .62f, 1};     // messages and results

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
    void  buds();
    void  tasks();
    void  shared();
    void  nodes();
    void  findTexts();
    float clearOf(int session, V3 p) const;
    Curve way(V3 from, V3 to, float bend, int session) const;
    void  later(std::function<void()> words) { words_.push_back({g_.level, std::move(words)}); }
    void  names();
    float backing(Font font, float size, V3 at, const Text& text, float most, float amount, bool header = false);
    void  shadows(bool above);
    void  messages();
    void  moments();
    Emitter motes(const Beat& b, V3 at, Col c, int count, float life) const;
    Organ& of(int session) { return organs_[static_cast<std::size_t>(session)]; }

    Frame&             f_;
    Canvas&            g_;
    Solids&            s_;
    float              t_;
    std::vector<Beat>  beats_;
    std::vector<Organ> organs_;
    std::vector<V3>    budAt_;   // by agent, z is 1 when it has a place
    std::vector<float> budR_;
    // Areas of text by session. Stalks go around them, spores get small there.
    std::vector<std::vector<Area>> texts_;
    // All text, drawn last and in front of the solids, at the level of its body.
    std::vector<std::pair<float, std::function<void()>>> words_;
    // What lies behind a line of text sinks into shadow.
    struct Shadow {
        V3    c;
        float hw, hh, amount;
        bool  header;
    };
    std::vector<Shadow> shadows_;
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
    l.ao        = 0;
    l.sunSize   = 3;
    // Organs overlap and are dear to light. They glow by themselves, and lamps for all of
    // them cost more than a millisecond without a difference that one could see.
    l.lamps      = 0;
    l.depthFirst = true;
    l.shadowTaps = 4;
    l.shadowSize = 2048;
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

void Picture::findTexts()
{
    texts_.assign(organs_.size(), {});
    const auto add = [&](int session, const Area& a) { texts_[static_cast<std::size_t>(session)].push_back(a); };
    for (std::size_t i = 0; i < organs_.size(); ++i)
        if (organs_[i].s && !organs_[i].s->life.goneMs)
            add(static_cast<int>(i), nameArea(*organs_[i].place));
    for (const Agent& a : f_.scene.agents)
        if (const Place* p = f_.layout.panel(a.key); p && !a.life.goneMs && p->v[kBudLines] > 0)
            add(a.session, budArea(*p));
    for (const TaskList& t : f_.scene.tasks)
        if (const Place* p = f_.layout.panel(t.key); p && !t.life.goneMs && p->v[kBudLines] > 0)
            add(t.session, budArea(*p));
    for (const Node& n : f_.scene.nodes)
        if (const Place* p = f_.layout.node(n.key); p && p->v[kTitled] > 0 && p->v[kLetGo] <= 0)
            add(n.session, titleArea(*p));
}

// A bow from one point to the other that keeps out of text: of a session, or of all with -1.
// The bows it chooses from are weighed and not picked, so that it glides when a title comes
// or goes.
Curve Picture::way(V3 from, V3 to, float bend, int session) const
{
    constexpr float kBows[] = {0, -.16f, .16f, -.32f, .32f, -.5f, .5f};
    constexpr int   kSteps  = 11;
    constexpr float kClear  = 12;
    const V3        d = to - from, n{d.y, -d.x, 0};
    const auto      bow = [&](float b) { return Curve{from, from + d * .33f + n * b, from + d * .66f + n * b, to}; };

    // Only what the widest bow can reach.
    const float       reach = .4f * len(d) + 12;
    const float       x0 = std::min(from.x, to.x) - reach, x1 = std::max(from.x, to.x) + reach;
    const float       y0 = std::min(from.y, to.y) - reach, y1 = std::max(from.y, to.y) + reach;
    std::vector<Area> near;
    for (std::size_t i = 0; i < texts_.size(); ++i)
        if (session < 0 || static_cast<std::size_t>(session) == i)
            for (const Area& a : texts_[i])
                if (a.x1 > x0 && a.x0 < x1 && a.y1 > y0 && a.y0 < y1)
                    near.push_back(a);
    float sum = 0, all = 0;
    for (const float side : kBows) {
        const float b    = bend + side;
        const Curve c    = bow(b);
        float       cost = 5 * b * b;
        for (int i = 1; i < kSteps; ++i) {
            const V3 p = c.at(static_cast<float>(i) / kSteps);
            // Inside the picture as well.
            cost += .1f * std::max({0.f, std::abs(p.x) - f_.W / 2 + 20, std::abs(p.y) - f_.H / 2 + 20});
            for (const Area& a : near) {
                if (p.x < a.x0 - kClear || p.x > a.x1 + kClear || p.y < a.y0 - kClear || p.y > a.y1 + kClear)
                    continue;
                const float dx = std::max({a.x0 - p.x, p.x - a.x1, 0.f}), dy = std::max({a.y0 - p.y, p.y - a.y1, 0.f});
                cost += 1 - smooth(0, kClear, std::sqrt(dx * dx + dy * dy));
            }
        }
        const float w = std::exp(-6 * std::min(cost, 12.f));
        sum += w * b;
        all += w;
    }
    return bow(sum / all);
}

// 1 away from all text of a session, falling to 0 inside: spores there get small and dark
// instead of shining through letters.
float Picture::clearOf(int session, V3 p) const
{
    float free = 1;
    for (const Area& a : texts_[static_cast<std::size_t>(session)]) {
        const float dx = std::max({a.x0 - p.x, p.x - a.x1, 0.f}), dy = std::max({a.y0 - p.y, p.y - a.y1, 0.f});
        free           = std::min(free, smooth(2, 16, std::sqrt(dx * dx + dy * dy)));
    }
    return free;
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
            StalkLook   k;
            k.hue   = nodeHue(n.kind);
            k.r0    = 4;
            k.r1    = 1.6f;
            k.grown = ease(seen / .4f) * (1 - sink) * o.here;
            // At rest it is a dark cord. Light in it means that something runs.
            k.light = .35f * l.glow;
            k.flow  = n.outcome == Outcome::Running ? 1.f : 0.f;
            if (n.endSeenMs && f_.now - n.endSeenMs < 420)
                k.bead = 1 - seconds(f_.now - n.endSeenMs) / .42f;
            if (k.grown > .02f)
                stalk(s_, way(root, at, .12f * (seed - .5f), n.session), k);
            s_.mesh(nodeForm(s_, n.kind, r * s_.unit() < kSmallNode ? Detail::Small : Detail::Near), at, a,
                    V3{1, 1, 1} * (r * o.here * std::max(.05f, l.open)), nodeMat(n.kind, l), true);
            if (p->v[kTitled] > 0 && sink <= 0 && o.here > .02f) {
                const float       x = p->x + p->v[kNodeTextX], y = p->y + p->v[kNodeTextY], w = p->v[kNodeTextW];
                const float in = ease((seen - .35f) / .3f) * o.here;
                // With its alpha: ink that only gets darker ends as black letters on the flesh.
                Col c = mix(kInk, nodeHue(n.kind), .4f) * (.82f * in), pale = kInk * (.7f * in);
                c.a    = in;
                pale.a = in;
                // Nearly everything here has a title, so of a quiet session they fade sooner.
                const AtLevel soon(g_, callLevel(f_, n.session, 2.5f * age));
                later([this, &n, x, y, w, c, pale] {
                    const float done = g_.text(Font::SansSemi, kTitleSize, {x, y, 0}, kX, kY, c, n.name, w);
                    if (!n.object.empty() && done + kTitleGap + 12 < w)
                        g_.text(Font::Body, kTitleSize, {x + done + kTitleGap, y, 0}, kX, kY, pale,
                                n.object, w - done - kTitleGap);
                });
                const float done = backing(Font::SansSemi, kTitleSize, {x, y, 0}, n.name, w, in) + kTitleGap;
                if (done + 12 < w)
                    backing(Font::Body, kTitleSize, {x + done, y, 0}, n.object, w - done, in);
                const Area area = titleArea(*p);
                g_.claim(area.middle(), kX, kY, area.w() / 2, area.h() / 2);
            }
        } else {
            const float free = clearOf(n.session, at);
            l.glow           = (.10f + .35f * std::exp(-age / 240)) * free;
            r *= (.4f + .6f * free) * o.here;
            Mat m  = nodeMat(n.kind, l);
            m.shadow = false;
            s_.mesh(nodeForm(s_, n.kind, Detail::Far), at, a, V3{1, 1, 1} * r, m, true);
        }
    }
}

// Before the text itself is drawn. Gives its width.
float Picture::backing(Font font, float size, V3 at, const Text& text, float most, float amount, bool header)
{
    const float w = text.empty() ? 0 : std::min(most, g_.widthOf(font, size, text.str()));
    if (w > 0 && amount > .01f)
        shadows_.push_back({at + V3{w / 2, -.3f * size, 0}, w / 2 + 5, .6f * size, amount, header});
    return w;
}

// Twice: wide and behind the bodies, so that the tissue sinks away and the nodes stay as
// they are, and close to the line and in front of all, for the cords that cross it.
void Picture::shadows(bool above)
{
    for (const Shadow& s : shadows_)
        if (above) {
            // Two of them, a narrow and a wide one, or the edge would show as that of a box.
            g_.shade(s.c, s.hw, s.hh, s.header ? 13.f : 8.f, (s.header ? .84f : .80f) * s.amount);
            g_.shade(s.c, s.hw - 4, .5f * s.hh, s.header ? 34.f : 24.f, (s.header ? .84f : .80f) * s.amount);
        } else {
            g_.shade(s.c + V3{0, 0, 14}, s.hw, s.hh, s.header ? 48.f : 32.f, (s.header ? .55f : .40f) * s.amount);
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
        const float x = p.x + p.v[kNameX], y = p.y + p.v[kNameY], w = p.v[kNameW], size = p.v[kNameSize];
        const bool  red = o.s->state == State::NeedsYou, busy = o.s->state == State::Working;
        const Text  state = stateLine(*o.s, f_.now);
        // The one line of running text: what it wants, or the last thing on its terminal.
        const Text& last = !red && !busy ? kNoText : red ? o.s->attention : o.s->rows.empty() ? o.s->activity : o.s->rows.back().text;
        backing(Font::Head, size, {x, y, 0}, o.s->name, w, o.here, true);
        backing(Font::Body, kStateSize, {x, y + kStateLine, 0}, state, w, o.here, true);
        backing(Font::Body, kTitleSize, {x, y + 2 * kStateLine, 0}, last, w, o.here, true);
        later([this, &o, &last, state, x, y, w, size, red, busy] {
            g_.busy  = busy;
            g_.still = true;
            g_.text(Font::Head, size, {x, y, 0}, kX, kY, kInk * .95f, o.s->name, w);
            g_.text(Font::Body, kStateSize, {x, y + kStateLine, 0}, kX, kY, red ? kRedInk : kInk * .7f, state, w);
            g_.text(Font::Body, kTitleSize, {x, y + 2 * kStateLine, 0}, kX, kY, kInk * (red ? .85f : .65f), last, w);
            g_.busy = g_.still = false;
        });
        const Area area = nameArea(p);
        g_.claim(area.middle(), kX, kY, area.w() / 2, area.h() / 2);
    }
}

// Two lines beside a bud or a pod.
void Picture::buds()
{
    for (std::size_t i = 0; i < budAt_.size(); ++i) {
        if (budR_[i] <= 0)
            continue;
        const Agent&  a = f_.scene.agents[i];
        const AtLevel level(g_, agentLevel(f_, static_cast<int>(i)));
        OrganLook     l;
        l.work = a.running ? 1.f : 0.f;
        l.seed = h01(a.key);
        l.time = t_;
        l.beat = a.running ? .35f * hit(std::fmod(t_ + l.seed * 2, 1.4f), .09f, 6) : 0;
        for (const Beat& b : beats_)
            if (b.agent == static_cast<int>(i)) {
                const float strong = b.kind == EventKind::AgentBorn || b.kind == EventKind::AgentFinishes ? 1.f : .7f;
                l.glow = std::max(l.glow, strong * b.room * hit(b.age, .08f, 2.5f));
            }
        if (a.life.goneMs)
            l.shrivel = ease(seconds(f_.now - a.life.goneMs) / 1.2f);
        const bool nested = a.parent >= 0 && budR_[static_cast<std::size_t>(a.parent)] > 0;
        const V3   from   = nested ? budAt_[static_cast<std::size_t>(a.parent)] : of(a.session).at;
        stalk(s_, way(from, budAt_[i], .18f * (l.seed - .5f), a.session),
              {.hue = kLiving, .r0 = 10, .r1 = 5, .grown = of(a.session).here, .flow = l.work,
               .light = .08f + .14f * l.work + .5f * l.glow});
        bud(s_, budAt_[i], budR_[i], Axes{}.turned(kY, .3f * wave(f_.t, 13, l.seed * 6)), l);

        const Place* p = f_.layout.panel(a.key);
        if (!p || a.life.goneMs || p->v[kBudLines] <= 0)
            continue;
        const V3    at{p->x + p->v[kBudTextX], p->y + p->v[kBudTextY], 0};
        const Text& top = a.type.empty() ? a.task : a.type;
        backing(Font::SansSemi, kTitleSize, at, top, p->v[kBudTextW], 1);
        if (p->v[kBudLines] > 1 && !a.type.empty())
            backing(Font::Body, kTitleSize, at + kY * kBudLine, a.task, p->v[kBudTextW], 1);
        later([this, &a, &top, at, p] {
            g_.text(Font::SansSemi, kTitleSize, at, kX, kY, mix(kInk, kLiving, .35f) * .85f, top, p->v[kBudTextW]);
            if (p->v[kBudLines] > 1 && !a.type.empty())
                g_.text(Font::Body, kTitleSize, at + kY * kBudLine, kX, kY, kInk * .7f, a.task, p->v[kBudTextW]);
        });
        const Area area = budArea(*p);
        g_.claim(area.middle(), kX, kY, area.w() / 2, area.h() / 2);
    }
}

void Picture::tasks()
{
    for (const TaskList& t : f_.scene.tasks) {
        const Place* p = f_.layout.panel(t.key);
        const Organ& o = of(t.session);
        if (!p || !o.s)
            continue;
        const AtLevel level(g_, f_.level(t.session));
        const float   here = presence(t.life, f_.now), seed = h01(t.key);
        const V3      at{p->x, p->y, 0};
        OrganLook     l;
        l.work = o.look.work;
        l.seed = seed;
        l.time = t_;
        stalk(s_, way(o.at, at, .2f * (seed - .5f), t.session),
              {.hue = kAmber, .r0 = 8, .r1 = 2, .grown = here * o.here, .flow = l.work, .light = .12f});
        pod(s_, at, p->v[kBudR] * here, Axes{}.turned(kZ, .25f * (seed - .5f)), static_cast<int>(t.items.size()), t.done, l);
        if (t.life.goneMs || p->v[kBudLines] <= 0)
            continue;
        const auto active = std::find_if(t.items.begin(), t.items.end(),
                                         [](const Todo& i) { return i.state == TodoState::Active; });
        const V3   text{p->x + p->v[kBudTextX], p->y + p->v[kBudTextY], 0};
        backing(Font::SansSemi, kTitleSize, text, doneText(t), p->v[kBudTextW], here);
        if (p->v[kBudLines] > 1 && active != t.items.end())
            backing(Font::Body, kTitleSize, text + kY * kBudLine, active->text, p->v[kBudTextW], here);
        later([this, &t, active, text, p] {
            g_.text(Font::SansSemi, kTitleSize, text, kX, kY, mix(kInk, kAmber, .5f) * .85f, doneText(t), p->v[kBudTextW]);
            if (p->v[kBudLines] > 1 && active != t.items.end())
                g_.text(Font::Body, kTitleSize, text + kY * kBudLine, kX, kY, kInk * .7f, active->text, p->v[kBudTextW]);
        });
        const Area area = budArea(*p);
        g_.claim(area.middle(), kX, kY, area.w() / 2, area.h() / 2);
    }
}

// Two sessions at the same file or in the same repository have grown together.
void Picture::shared()
{
    for (const Conflict& c : f_.scene.conflicts) {
        const Organ &a = of(c.a), &b = of(c.b);
        if (!a.s || !b.s)
            continue;
        const AtLevel level(g_, std::max(f_.level(c.a), f_.level(c.b)));
        stalk(s_, way(a.at, b.at, -.14f, -1),
              {.hue = c.sameFile ? kConflict : kDusk, .r0 = 9, .r1 = 9, .grown = std::min(a.here, b.here),
               .flow = c.sameFile ? 1.f : 0.f, .light = c.sameFile ? .35f : .08f});
    }
}

void Picture::messages()
{
    const auto path = [&](const Flight& q) { return way(of(q.from).at, of(q.to).at, .18f, -1); };
    // The vessel that a message ran through: it swells around the body that passes, stays
    // warm for a minute and is thin for the rest of the hour.
    for (const Flight& q : flightsOf(f_)) {
        const Organ &a = of(q.from), &b = of(q.to);
        if (!a.s || !b.s)
            continue;
        const FlightTime t    = flightTime(q.age);
        const float      warm = std::max(0.f, 1 - static_cast<float>(q.old) / static_cast<float>(kWarmMs));
        const float      hour = 1 - static_cast<float>(q.old) / static_cast<float>(kLinkMs);
        const bool       runs = q.flies && t.head > .12f && t.head < .94f;
        const float      wide = 2.5f + 2 * hour + 4 * warm;
        const AtLevel    level(g_, flightLevel(f_, q));
        const float      out = q.flies ? t.head : 1.f;
        if (out > .12f)
            stalk(s_, path(q), {.hue = mix(kDusk, kSpark, warm), .r0 = wide, .r1 = wide,
                                .grown = out * std::min(a.here, b.here), .bead = runs ? t.head : -1.f,
                                .flow = warm, .light = .04f + .06f * hour + .3f * warm * warm});
    }
    flights(f_, {.hot = kSpark, .cold = kDusk, .width = 5, .link = {0, 0, 0, 0}}, path);
}

// What leaves or enters a body at `at`. Counts and light follow the room of its beat.
Emitter Picture::motes(const Beat& b, V3 at, Col c, int count, float life) const
{
    Emitter e;
    e.at       = at;
    e.count    = static_cast<int>(static_cast<float>(count) * b.room);
    e.life     = life;
    e.vary     = .5f;
    e.age      = b.age;
    e.size     = 3;
    e.sizeEnd  = 1;
    e.drag     = 2.6f;
    e.wander   = 18;
    e.color    = c * (.8f * b.room);
    e.colorEnd = c * (.15f * b.room);
    e.seed     = b.subject + static_cast<Key>(b.kind) * 97;
    return e;
}

void Picture::moments()
{
    // The bodies themselves show most of it, see findOrgans(), buds() and nodes().
    for (const Beat& b : beats_) {
        if (b.session < 0 || !of(b.session).s)
            continue;
        const Organ& o     = of(b.session);
        const V3     bud   = b.agent >= 0 && budR_[static_cast<std::size_t>(b.agent)] > 0
                                 ? budAt_[static_cast<std::size_t>(b.agent)] : o.at;
        const auto   front = [&](V3 at, float age, float push) { g_.shock({at, age, push * b.room, 900, 110, 1.8f}); };
        const auto   burst = [&](V3 at, Col c, int count, float life, float fast) {
            Emitter e = motes(b, at, c, count, life);
            e.ball    = .5f * o.R;
            e.outward = fast;
            e.stretch = .03f;
            return e;
        };
        switch (b.kind) {
        case EventKind::SessionAppears:
            front(o.at, b.age, 12);
            g_.emit(burst(o.at, kLiving, 420, 2.6f, 520));
            break;
        case EventKind::SessionEnds: {
            // Its light drains into the flesh below.
            Emitter e = motes(b, o.at, kDusk, 380, 2.8f);
            e.ball    = o.R;
            e.gravity = {0, 150, 120};
            e.swirl   = .08f;
            g_.emit(e);
            break;
        }
        case EventKind::SessionWaits: {
            front(o.at, b.age, 14);
            g_.emit(burst(o.at, kRed, 260, 1.8f, 380));
            break;
        }
        case EventKind::SessionRests: {
            Emitter e  = motes(b, o.at, kCalmLight, 160, 3.2f);
            e.ball     = 1.1f * o.R;
            e.velocity = {0, 34, 0};
            g_.emit(e);
            break;
        }
        case EventKind::SessionWakes: {
            // Up through the organ, from its root.
            Emitter e  = motes(b, o.at + V3{0, .8f * o.R, 0}, kLiving, 360, 1.7f);
            e.ball     = .55f * o.R;
            e.stagger  = .6f;
            e.velocity = {0, -420, 0};
            e.swirl    = .12f;
            e.stretch  = .04f;
            g_.emit(e);
            front(o.at, b.age, 7);
            break;
        }
        case EventKind::SessionCompacts: {
            Emitter e = motes(b, o.at, kDusk, 520, 1.2f);
            e.ball    = o.M;
            e.target  = o.at;
            e.pull    = 1;
            e.swirl   = .25f;
            e.stagger = .5f;
            g_.emit(e);
            // It lets go again.
            if (b.age > 1.55f) {
                front(o.at, b.age - 1.55f, 12);
                Emitter back = burst(o.at, kDusk, 300, 1.6f, 460);
                back.age     = b.age - 1.55f;
                back.seed += 1;
                g_.emit(back);
            }
            break;
        }
        case EventKind::AgentBorn:
            front(bud, b.age, 6);
            g_.emit(burst(bud, kLiving, 180, 1.6f, 300));
            break;
        case EventKind::AgentFinishes: {
            Emitter e = motes(b, bud, kLiving, 220, 1.1f);
            e.ball    = .3f * o.R;
            e.target  = o.at;
            e.pull    = 1;
            e.stretch = .05f;
            g_.emit(e);
            break;
        }
        case EventKind::CallStarts: {
            Emitter e = burst(bud, kLiving, static_cast<int>(60 * b.flash), .9f, 260);
            g_.emit(e);
            break;
        }
        case EventKind::ResultArrives: {
            Emitter e = motes(b, bud, kSpark, static_cast<int>(50 * b.flash), .7f);
            e.ball    = 1.2f * o.R;
            e.target  = bud;
            e.pull    = 1;
            g_.emit(e);
            break;
        }
        case EventKind::MessageFails: {
            // It spills over the floor of its own chamber and goes out.
            Emitter e = motes(b, o.at, kSulfur, 320, 2.4f);
            e.ball    = .4f * o.R;
            e.outward = 420;
            e.gravity = {0, 260, 60};
            e.stretch = .03f;
            g_.emit(e);
            break;
        }
        case EventKind::MessageCharges:
        case EventKind::MessageLaunches:
        case EventKind::MessageLands:
            // By flights(), which also knows those of the past. One that has no receiver
            // yet has no flight: its light gathers here.
            if (b.kind == EventKind::MessageCharges) {
                Emitter e = motes(b, o.at, kSpark, 200, .9f);
                e.ball    = 1.6f * o.R;
                e.target  = o.at;
                e.pull    = 1;
                e.swirl   = .4f;
                g_.emit(e);
            }
            break;
        case EventKind::kKinds:
            break;
        }
    }
}

void Picture::draw()
{
    beats_ = beats(f_.scene, f_.now);
    light();
    findOrgans();
    agents();
    findTexts();
    tissues();
    organs();
    shared();
    buds();
    nodes();
    tasks();
    moments();
    messages();
    names();
    shadows(false);
    const std::size_t from = g_.inst.size();
    shadows(true);
    for (const auto& [level, words] : words_) {
        const AtLevel at(g_, level);
        words();
    }
    g_.overlay(from);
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
