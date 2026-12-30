#include "check.h"
#include "scenes.h"

#include "draw/core.h"

#include <cmath>

// "Dim what is quiet", without a look: which session, panel, call and message keeps
// how much light, and that going from one to the other is a fade.
using namespace cx;
using namespace cx::wet;

namespace {

constexpr std::int64_t kNow = check::kSceneNow;

const Look kNone{};

struct Bench {
    Scene         scene;
    Layout        layout;
    Style         style;
    Canvas        g;

    explicit Bench(Scene s) : scene(std::move(s)) {}
    Frame at(std::int64_t now, float dim = 1)
    {
        style   = {};
        g.level = 1;
        Frame f{kNone, g, scene, layout, now, 0, 1000, 1000, style};
        dimQuiet(f, dim);
        return f;
    }
};

// One session of each state, for which nothing has changed lately.
Scene still()
{
    Scene s;
    for (const State state : {State::Working, State::Idle, State::Awaiting, State::NeedsYou}) {
        Session q;
        q.key   = s.sessions.size() + 1;
        q.state = q.before = state;
        s.sessions.push_back(q);
    }
    return s;
}

Event event(EventKind kind, int session, std::int64_t atMs, Key subject = 0)
{
    Event e;
    e.kind    = kind;
    e.session = session;
    e.atMs    = atMs;
    e.subject = subject;
    return e;
}

bool near(float a, float b) { return std::fabs(a - b) < .001f; }

} // namespace

TEST(offChangesNothing)
{
    Bench       b(still());
    const Frame f = b.at(kNow, 0);
    CHECK(f.quiet == 1 && f.levels.empty() && b.g.level == 1 && b.style.ambient == 1);
    for (int i = 0; i < 4; ++i)
        CHECK(f.level(i) == 1 && f.panelLevel(i) == 1 && f.inBackground(f.level(i)) == 1);
    CHECK(callLevel(f, 1, 100) == 1);
}

TEST(theStateSaysHowMuchLightIsLeft)
{
    Bench       b(still());
    const Frame f = b.at(kNow);
    CHECK(f.quiet > .1f && f.quiet < .4f);
    CHECK(b.g.level == f.quiet && b.style.ambient == f.quiet);
    CHECK(f.level(0) == 1 && f.panelLevel(0) == 1);
    CHECK(f.level(1) == f.quiet && f.panelLevel(1) == f.quiet);
    CHECK(f.level(2) == f.quiet && f.panelLevel(2) == f.quiet);
    CHECK(f.level(3) == 1);
    CHECK(f.panelLevel(3) > f.quiet && f.panelLevel(3) < 1);
    CHECK(f.level(-1) == f.quiet && f.level(4) == f.quiet);
    CHECK(near(f.quiet * f.inBackground(f.level(0)), 1));
}

TEST(halfwayIsHalfway)
{
    Bench       b(still());
    const float full = b.at(kNow).quiet;
    const Frame f    = b.at(kNow, .5f);
    CHECK(near(f.quiet, (1 + full) / 2));
    CHECK(f.level(0) == 1 && f.level(1) == f.quiet);
}

TEST(aChangeOfStateFades)
{
    Scene s = still();
    s.sessions[1].before  = State::Working;
    s.sessions[1].stateMs = kNow;
    s.events.push_back(event(EventKind::SessionRests, 1, kNow, 2));
    Bench       b(std::move(s));
    const float quiet = b.at(kNow).quiet;
    CHECK(near(b.at(kNow).level(1), 1));
    float before = 1;
    for (int ms = 20; ms <= 1000; ms += 20) {
        const float now = b.at(kNow + ms).level(1);
        CHECK_NOTE(now <= before && before - now < .08f, std::to_string(ms));
        before = now;
    }
    CHECK(near(before, quiet));
}

TEST(aChangeInTheMiddleOfAFadeDoesNotJump)
{
    Scene s = still();
    s.sessions[0].before  = State::Idle;
    s.sessions[0].stateMs = kNow + 300;
    s.events.push_back(event(EventKind::SessionRests, 0, kNow, 1));
    s.events.push_back(event(EventKind::SessionWakes, 0, kNow + 300, 1));
    Bench b(std::move(s));
    float before = b.at(kNow + 300).level(0);
    for (int ms = 310; ms <= 1500; ms += 10) {
        const float now = b.at(kNow + ms).level(0);
        CHECK_NOTE(std::fabs(now - before) < .05f, std::to_string(ms));
        before = now;
    }
    CHECK(near(before, 1));
}

TEST(aCallLightsAQuietSessionForAMoment)
{
    Scene s = still();
    s.events.push_back(event(EventKind::CallStarts, 2, kNow));
    Bench       b(std::move(s));
    const float quiet = b.at(kNow).quiet;
    CHECK(near(b.at(kNow).level(2), quiet));
    CHECK(near(b.at(kNow + 1000).level(2), 1));
    CHECK(near(b.at(kNow + 6000).level(2), quiet));
    CHECK(near(b.at(kNow + 1000).level(1), quiet));

    const Frame f = b.at(kNow);
    CHECK(callLevel(f, 1, 0) == 1);   // a new line of the stream, whoever it is from
    CHECK(near(callLevel(f, 1, 60), quiet));
    CHECK(callLevel(f, 0, 60) == 1);
}

TEST(aMessageIsLitWhileItFliesAndSoAreBothEnds)
{
    Scene   s = still();
    Message m;
    m.key    = 9;
    m.from   = 1;
    m.to     = 2;
    m.atMs   = m.seenMs = kNow;
    s.messages.push_back(m);
    Bench       b(std::move(s));
    const Frame out = b.at(kNow + kFlyMs / 2), home = b.at(kNow + kFlyMs + 500), later = b.at(kNow + kFlyMs + 9000);
    CHECK(near(out.level(1), 1));
    CHECK(near(home.level(2), 1));
    CHECK(near(later.level(1), later.quiet) && near(later.level(2), later.quiet));

    Flight q{};
    q.flies = true;
    q.age   = kFlyMs / 2;
    CHECK(near(flightLevel(out, q), 1));
    q.age = kFlyMs + 9000;
    CHECK(near(flightLevel(out, q), out.quiet));
    q.flies = false;
    CHECK(near(flightLevel(out, q), out.quiet));
}

TEST(aFinishedSubagentIsQuiet)
{
    Scene s = still();
    for (const bool running : {true, false}) {
        Agent a;
        a.key     = 20 + s.agents.size();
        a.session = 0;
        a.running = running;
        s.agents.push_back(a);
    }
    s.events.push_back(event(EventKind::AgentFinishes, 0, kNow, 21));
    Bench b(std::move(s));
    CHECK(near(agentLevel(b.at(kNow), 1), 1));
    const Frame f = b.at(kNow + 2000);
    CHECK(near(agentLevel(f, 0), 1));
    CHECK(near(agentLevel(f, 1), f.quiet));
    CHECK(agentLevel(b.at(kNow, 0), 1) == 1);
}
