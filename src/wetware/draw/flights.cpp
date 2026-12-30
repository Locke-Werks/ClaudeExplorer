#include "draw/core.h"
#include "draw/motion.h"

#include <algorithm>
#include <cmath>

namespace cx::wet {
namespace {

constexpr std::int64_t kRingMs = 2400;   // from the impact until all of it has died away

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

// The sender draws light in from around it.
void charge(Canvas& g, const FlightInk& ink, V3 at, float age, float u, float there, Key seed)
{
    Emitter e;
    e.at       = at;
    e.ball     = 210;
    e.target   = at;
    e.pull     = 1;
    e.swirl    = .5f;
    e.count    = 260;
    e.life     = .5f;
    e.vary     = .3f;
    e.age      = age;
    e.stagger  = .32f;
    e.size     = 2.2f;
    e.sizeEnd  = 1.2f;
    e.stretch  = .05f;
    e.color    = ink.hot * (.25f * there);
    e.colorEnd = ink.hot * (.9f * there);
    e.seed     = seed;
    g.emit(e);

    g.glow(at, 40 + 40 * u * u, ink.hot * (.5f * u * u * there), 2.6f);
}

// A core that is there for a few frames. What stands around it shows the hit.
void core(Canvas& g, V3 at, float age, Col hot)
{
    if (age < .09f)
        g.glow(at, 26, hot * (1.6f * hit(age, .02f, 30)), 1.8f);
}

void launch(Canvas& g, const FlightInk& ink, V3 at, float age, float there)
{
    g.shock({at, age, ink.front * .55f * there, 1500, 110, 2.4f});
    core(g, at, age, ink.hot * (.7f * there));
}

// `u` is how much of the time of its flight has passed.
void comet(Canvas& g, const FlightInk& ink, const Curve& c, float head, float u, float there,
           Key seed)
{
    const float w    = ink.width;
    const float tail = std::max(0.f, head - .30f - .15f * u);
    const Col   hot  = ink.hot * there;
    stroke(g, c, 46, .5f, w * 2.6f, hot, 0, 1, tail, head);
    stroke(g, c, 30, .5f, w * 11, hot * .10f, 0, 1, tail + (head - tail) * .4f, head);
    const V3 p = c.at(head);
    g.glow(p, w * 26, hot * .45f, 3.4f);
    g.glow(p, w * 5, hot * 1.8f, 2);

    Emitter e;
    e.at       = p;
    e.along    = true;
    e.curve    = c;
    e.from     = std::max(0.f, head - .5f);
    e.to       = head;
    e.width    = 7;
    e.outward  = 34;
    e.wander   = 16;
    e.gravity  = {0, 40, 0};
    e.count    = 420;
    e.life     = .8f;
    e.size     = 2;
    e.sizeEnd  = .6f;
    e.color    = hot * .45f;
    e.colorEnd = ink.cold * (.4f * there);
    e.twinkle  = .6f;
    e.seed     = seed + 1;
    g.emit(e);
}

void impact(Canvas& g, const FlightInk& ink, const Curve& c, float age, float there, Key seed)
{
    const V3  at  = c.at(1);
    const Col hot = ink.hot * there;
    g.shock({at, age, ink.front * there, 1500, 150, 1.5f});
    core(g, at, age, hot);

    Emitter e;
    e.at       = at;
    e.ball     = 14;
    e.drag     = 3.2f;
    e.gravity  = {0, 60, 0};
    e.count    = 140;
    e.life     = 1.5f;
    e.vary     = .6f;
    e.age      = age;
    e.size     = 2.6f;
    e.sizeEnd  = .8f;
    e.stretch  = .035f;
    e.color    = hot * .9f;
    e.colorEnd = ink.cold * (.3f * there);
    // At one speed they would stand on the shell of a ball.
    const V3 on = norm(at - c.at(.94f));
    for (int i = 0; i < 3; ++i) {
        const float fast = 1 - .33f * static_cast<float>(i);
        e.outward        = 760 * fast;
        e.velocity       = on * (620 - 240 * fast);
        e.wander         = 24 + 14 * static_cast<float>(i);
        e.seed           = seed + 2 + static_cast<Key>(i);
        g.emit(e);
    }
}

// The words of a past message, which begin with its time, upright above the head and
// above all panels. On the path they would turn with it, pass below what lies there
// and have no room on a short one.
void pastLabel(Frame& f, const Message& m, V3 head, Col c, float size)
{
    constexpr float kLetters = 34;

    Canvas&     g    = f.g;
    const float w    = std::min(g.width(Font::Mono, size, m.words), size * .6f * kLetters);
    const float most = std::max({c.r, c.g, c.b, 1e-4f});
    const float on   = std::min(1.f, most * 3);   // goes out with the flight
    // All of it stays in the picture.
    const float grow = std::max(.1f, 1 + head.z * g.scale() / f.style.dist);
    const float edge = std::max(0.f, f.W / 2 * grow - w / 2 - size * 1.5f);
    const V3    mid{std::clamp(head.x, -edge, edge), head.y - size * 1.9f, head.z};

    const std::size_t from = g.inst.size();
    g.rect(mid, kX, kY, w / 2 + size * .5f, size * .8f, size * .25f, 1.5f, c * (.8f * on / most), .05f, .88f * on);
    g.text(Font::Mono, size, mid + V3{-w / 2, size * .34f, 0}, kX, kY, c * (.85f * on / most), m.words, w + 1);
    g.raise(from);
}

} // namespace

std::vector<Flight> flightsOf(const Frame& f)
{
    std::vector<Flight> out;
    for (std::size_t i = 0; i < f.scene.messages.size(); ++i) {
        const Message&     m   = f.scene.messages[i];
        const std::int64_t age = f.now - (m.seenMs != 0 ? m.seenMs : m.atMs);
        const std::int64_t old = m.past ? f.now - m.atMs : age;
        if (age < 0 || old > kLinkMs)
            continue;
        Flight q;
        q.index = static_cast<int>(i);
        q.from  = m.from;
        q.to    = m.to;
        q.age   = age;
        q.old   = old;
        q.flies = m.seenMs != 0 && age < kFlyMs + kRingMs;
        out.push_back(q);
    }
    std::stable_partition(out.begin(), out.end(), [&](const Flight& q) {
        return !q.flies || !f.scene.messages[static_cast<std::size_t>(q.index)].past;
    });
    return out;
}

void flightWords(Frame& f, const Message& m, const std::function<V3(float)>& at, float L,
                 float head, Col c, float size, float clearStart)
{
    constexpr std::size_t kLetters = 90;

    const AtLevel level(f.g, 1);
    if (m.past) {
        // At least this large on the screen in every look, whatever its scale. A look
        // without room for words here draws its own.
        if (clearStart < 1e8f)
            pastLabel(f, m, at(head), c, std::max(size * 1.25f, 22 * f.layout.ui / f.g.scale()));
        return;
    }

    std::vector<char32_t> letters;
    Canvas::forEach(m.words.str(), [&](char32_t ch) {
        if (letters.size() < kLetters)
            letters.push_back(ch);
    });

    // Read from left to right in both directions: on the way to the left the
    // first letter is at the head, on the way to the right the last one is. The
    // words are only as long as the space behind the head, and never cut a
    // letter in two places.
    const bool left = at(1).x < at(0).x;
    float      room = head * L - clearStart;
    if (room <= 0 || letters.empty())
        return;

    f.g.pathText(Font::Mono, size, c, m.words, [&](float pen, float adv, Canvas::Pen& p) {
        const float total = static_cast<float>(letters.size()) * adv;
        const float shown = std::min(total, room);
        // Distance behind the head of the letter's start.
        const float behind = left ? pen : shown - pen;
        if (pen + adv > shown || behind > room)
            return false;
        const float t  = head - behind / std::max(L, 1.f);
        const float e  = .004f;
        const V3    u  = norm(at(std::min(1.f, t + e)) - at(std::max(0.f, t - e))) * (left ? -1.f : 1.f);
        const V3    v  = norm(V3{-u.y, u.x, 0});
        p.o     = at(t) + v * -9.f;
        p.ux    = u;
        p.uy    = v;
        p.light = std::max(0.f, 1 - behind / std::max(L, 1.f) * 1.6f);
        return true;
    });
}

void flights(Frame& f, const FlightInk& ink, const std::function<Curve(const Flight&)>& path)
{
    Canvas&                 g   = f.g;
    const std::vector<Beat> all = beats(f.scene, f.now);
    for (const Flight& q : flightsOf(f)) {
        const Session& a = f.scene.sessions[static_cast<std::size_t>(q.from)];
        const Session& b = f.scene.sessions[static_cast<std::size_t>(q.to)];
        if (!f.layout.session(a.key) || !f.layout.session(b.key))
            continue;

        const Message&   m     = f.scene.messages[static_cast<std::size_t>(q.index)];
        const Curve      c     = path(q);
        const float      w     = ink.width;
        const float      there = std::min(presence(a.life, f.now), presence(b.life, f.now));
        const FlightTime t     = flightTime(q.age);
        const float      reach = q.flies ? t.head : 1;

        // The trace: warm for a minute, then faint for the rest of the hour. It is
        // only as long as the message has come.
        const float warm = std::max(0.f, 1 - q.old / static_cast<float>(kWarmMs));
        const float hour = 1 - q.old / static_cast<float>(kLinkMs);
        if (reach > 0) {
            const AtLevel level(g, flightLevel(f, q));
            stroke(g, c, 40, w * .5f, w * .5f, ink.link * hour + ink.cold * (.55f * warm * warm),
                   there, there, 0, reach);
        }
        if (!q.flies || there <= 0)
            continue;
        const AtLevel level(g, 1);

        constexpr float kChargeGoes = .1f, kWordsGo = .2f;   // seconds
        const float     room        = there * roomOf(all, m.key);
        if (t.launch < kChargeGoes)
            charge(g, ink, c.at(0), static_cast<float>(q.age) / 1000, t.charge,
                   room * (1 - std::max(0.f, t.launch) / kChargeGoes), m.key);
        if (t.launch >= 0)
            launch(g, ink, c.at(0), t.launch, room);
        if (t.launch >= 0 && t.landed < 0)
            comet(g, ink, c, t.head, t.launch * 1000 / (kFlyMs - kChargeMs), room, m.key);
        if (t.landed >= 0)
            impact(g, ink, c, t.landed, room, m.key);
        if (t.launch >= 0 && t.landed < kWordsGo)
            flightWords(f, m, [&](float u) { return c.at(u); }, lengthOf(c), t.head,
                        ink.hot * (.5f * there * (1 - std::max(0.f, t.landed) / kWordsGo)), 17,
                        ink.clearStart);
    }
}

void conflicts(Frame& f, Col calm, const std::function<Curve(int a, int b)>& path)
{
    constexpr int kDashes = 40;
    for (const Conflict& x : f.scene.conflicts) {
        const Session& a = f.scene.sessions[static_cast<std::size_t>(x.a)];
        const Session& b = f.scene.sessions[static_cast<std::size_t>(x.b)];
        if (!f.layout.session(a.key) || !f.layout.session(b.key))
            continue;
        const float there = std::min(presence(a.life, f.now), presence(b.life, f.now));
        const Curve c     = path(x.a, x.b);
        const Col   k     = (x.sameFile ? kConflict : calm) * there;
        const float w     = x.sameFile ? 2.2f : 1.2f;
        const auto  run   = static_cast<float>(std::fmod(f.t * .6, 1.0));
        const AtLevel level(f.g, std::max(f.level(x.a), f.level(x.b)));
        for (int i = 0; i < kDashes; ++i) {
            const float s = (i + run) / kDashes;
            stroke(f.g, c, 1, w, w, k, 1, 1, s, std::min(1.f, s + .012f));
        }
        f.g.text(Font::Mono, 14, c.at(.5f) + V3{8, -8, 0}, kX, kY, k * 1.3f, x.name, 260);
    }
}

} // namespace cx::wet
