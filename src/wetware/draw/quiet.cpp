#include "draw/core.h"
#include "draw/motion.h"

#include <algorithm>

// "Dim what is quiet": how much light everything keeps. Like all motion it follows
// from the clock and the scene, so a frame can start at any moment.
namespace cx::wet {
namespace {

constexpr float kLeft    = .20f;   // of its light, for what is quiet. The eye sees about half
constexpr float kFade    = .8f;    // seconds from one state to the other
constexpr float kWaiting = .45f;   // the panels of a session that waits for the user

struct Awake {
    float body = 0, panels = 0;
};

Awake awakeIn(State s)
{
    switch (s) {
    case State::Working:  return {1, 1};
    case State::NeedsYou: return {1, kWaiting};
    default:              return {0, 0};
    }
}

float toward(float from, float to, float by)
{
    return from < to ? std::min(to, from + by) : std::max(to, from - by);
}

float secondsSince(std::int64_t atMs, std::int64_t now) { return static_cast<float>(now - atMs) / 1000; }

std::int64_t shownAt(const Event& e) { return e.seenMs != 0 ? e.seenMs : e.atMs; }

// A quiet session that something happens to is lit while it does. Slow enough at both
// ends that events in a row hold the light instead of making it flicker.
float lift(float age, float hold)
{
    constexpr float kUp = .25f, kDown = 1.5f;
    return age < 0 ? 0 : age < hold ? ease(age / kUp) : ease(1 - (age - hold) / kDown);
}

// Through all changes of state that are still in the scene, so that one that comes in
// the middle of a fade goes on from where the light is.
Awake follow(const Scene& scene, int session, std::int64_t now)
{
    const Session& s = scene.sessions[static_cast<std::size_t>(session)];
    Awake          at = awakeIn(s.state), to = at;
    std::int64_t   last  = 0;
    bool           first = true;
    for (const Event& e : scene.events) {
        const bool rests = e.kind == EventKind::SessionRests, wakes = e.kind == EventKind::SessionWakes,
                   waits = e.kind == EventKind::SessionWaits;
        if (e.session != session || shownAt(e) > now || !(rests || wakes || waits))
            continue;
        if (first)
            at = to = awakeIn(shownAt(e) == s.stateMs || e.atMs == s.stateMs ? s.before
                              : wakes                                      ? State::Idle
                                                                           : State::Working);
        else {
            const float by = secondsSince(last, shownAt(e)) / kFade;
            at             = {toward(at.body, to.body, by), toward(at.panels, to.panels, by)};
        }
        to    = awakeIn(rests ? State::Idle : wakes ? State::Working : State::NeedsYou);
        last  = shownAt(e);
        first = false;
    }
    if (!first) {
        // What the session is now counts, whatever its events said.
        to             = awakeIn(s.state);
        const float by = secondsSince(last, now) / kFade;
        at             = {toward(at.body, to.body, by), toward(at.panels, to.panels, by)};
    }
    return {ease(at.body), at.panels};
}

} // namespace

void dimQuiet(Frame& f, float dim)
{
    dim = sat(dim);
    if (dim <= 0)
        return;
    f.quiet         = 1 - dim * (1 - kLeft);
    f.g.level = f.g.solids.level = f.quiet;
    f.style.ambient = f.quiet;

    const Scene&       s = f.scene;
    std::vector<Awake> all;
    for (std::size_t i = 0; i < s.sessions.size(); ++i)
        all.push_back(follow(s, static_cast<int>(i), f.now));

    const auto raise = [&](int session, float by) {
        if (session >= 0 && static_cast<std::size_t>(session) < all.size())
            all[static_cast<std::size_t>(session)].body =
                std::max(all[static_cast<std::size_t>(session)].body, by);
    };
    for (const Event& e : s.events) {
        const float age = secondsSince(shownAt(e), f.now);
        switch (e.kind) {
        case EventKind::SessionAppears:
        case EventKind::SessionEnds:
        case EventKind::SessionCompacts: raise(e.session, lift(age, 3)); break;
        case EventKind::CallStarts:      raise(e.session, lift(age, 1.5f)); break;
        default: break;
        }
    }
    for (const Message& m : s.messages) {
        if (m.seenMs == 0)
            continue;
        const float age = secondsSince(m.seenMs, f.now), flies = kFlyMs / 1000.f;
        raise(m.from, lift(age, flies));
        raise(m.to, lift(age - flies + .2f, 2));
    }

    f.levels.clear();
    for (const Awake& a : all)
        f.levels.push_back({f.quiet + (1 - f.quiet) * a.body, f.quiet + (1 - f.quiet) * a.panels});
}

float agentLevel(const Frame& f, int agent)
{
    const Agent& a    = f.scene.agents[static_cast<std::size_t>(agent)];
    const float  full = f.panelLevel(a.session);
    if (f.levels.empty())
        return full;
    float runs = a.running ? 1.f : 0.f;
    for (const Event& e : f.scene.events)
        if (e.subject == a.key && e.kind == (a.running ? EventKind::AgentBorn : EventKind::AgentFinishes)) {
            const float u = ease(secondsSince(shownAt(e), f.now) / kFade);
            runs          = a.running ? u : 1 - u;
        }
    return f.quiet + (full - f.quiet) * runs;
}

float callLevel(const Frame& f, int session, float age)
{
    const float fresh = age < 0 ? 0 : ease(1 - (age - 3) / 3);
    return std::max(f.level(session), f.quiet + (1 - f.quiet) * fresh);
}

float flightLevel(const Frame& f, const Flight& q)
{
    if (!q.flies)
        return f.quiet;
    const float landed = (static_cast<float>(q.age) - kFlyMs) / 1000;
    return f.quiet + (1 - f.quiet) * ease(1 - (landed - .4f) / 2);
}

} // namespace cx::wet
