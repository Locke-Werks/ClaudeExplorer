#include "draw/core.h"

#include <algorithm>
#include <cmath>

namespace cx::wet {
namespace {

constexpr std::int64_t kRingMs = 900;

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

} // namespace

std::vector<Flight> flightsOf(const Frame& f)
{
    std::vector<Flight> out;
    for (std::size_t i = 0; i < f.scene.messages.size(); ++i) {
        const Message&     m   = f.scene.messages[i];
        const std::int64_t age = f.now - m.atMs;
        if (age < 0 || age > kLinkMs)
            continue;
        Flight q;
        q.index = static_cast<int>(i);
        q.from  = m.from;
        q.to    = m.to;
        q.age   = age;
        q.flies = age < kFlyMs + kRingMs && m.atMs >= f.scene.quietBeforeMs;
        out.push_back(q);
    }
    return out;
}

void flightWords(Frame& f, const Message& m, const std::function<V3(float)>& at, float L,
                 float head, Col c, float size, float clearStart)
{
    constexpr std::size_t kLetters = 90;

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
    Canvas& g = f.g;
    for (const Flight& q : flightsOf(f)) {
        const Session& a = f.scene.sessions[static_cast<std::size_t>(q.from)];
        const Session& b = f.scene.sessions[static_cast<std::size_t>(q.to)];
        if (!f.layout.session(a.key) || !f.layout.session(b.key))
            continue;

        const Curve c     = path(q);
        const float w     = ink.width;
        const float there = std::min(presence(a.life, f.now), presence(b.life, f.now));

        // The trace: warm for a minute, then faint for the rest of the hour.
        const float warm = std::max(0.f, 1 - q.age / static_cast<float>(kWarmMs));
        const float hour = 1 - q.age / static_cast<float>(kLinkMs);
        stroke(g, c, 40, w * .5f, w * .5f, ink.link * hour + ink.cold * (.55f * warm * warm), there,
               there);
        if (!q.flies)
            continue;

        if (q.age < kFlyMs) {
            const float h    = ease(q.age / static_cast<float>(kFlyMs));
            const float tail = std::max(0.f, h - .42f);
            stroke(g, c, 46, .5f, w * 2.4f, ink.hot, 0, 1, tail, h);
            stroke(g, c, 30, .5f, w * 9, ink.hot * .10f, 0, 1, tail + (h - tail) * .4f, h);
            g.glow(c.at(h), w * 20, ink.hot * .55f, 3.5f);
            g.glow(c.at(h), w * 5, ink.hot * 1.8f, 2);
            flightWords(f, f.scene.messages[static_cast<std::size_t>(q.index)],
                        [&](float t) { return c.at(t); }, lengthOf(c), h, ink.hot * .5f, 17,
                        ink.clearStart);
        } else {
            const float u = (q.age - kFlyMs) / static_cast<float>(kRingMs);
            const float r = (1 - u) * (1 - u);
            g.arc(c.at(1), kX, kY, 30 + 120 * ease(u), 2.5f * (1 - u) + .4f, 0, kTau,
                  ink.hot * (1.2f * r));
        }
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
        for (int i = 0; i < kDashes; ++i) {
            const float s = (i + run) / kDashes;
            stroke(f.g, c, 1, w, w, k, 1, 1, s, std::min(1.f, s + .012f));
        }
        f.g.text(Font::Mono, 14, c.at(.5f) + V3{8, -8, 0}, kX, kY, k * 1.3f, x.name, 260);
    }
}

} // namespace cx::wet
