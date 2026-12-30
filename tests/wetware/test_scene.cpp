#include "check.h"
#include "feed/scene_keeper.h"
#include "scene/text_maker.h"
#include "scenes.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace cx;
using namespace cx::wet;

namespace {

constexpr std::int64_t T0 = 1'797'000'000'000;

gui::AgentCard card(const std::string& id, gui::AgentColumn column = gui::AgentColumn::Working)
{
    gui::AgentCard c;
    c.sessionId      = id;
    c.name           = "name of " + id;
    c.cwd            = fs::path(L"C:\\made-up\\folder-" + std::wstring(id.begin(), id.end()));
    c.column         = column;
    c.live           = true;
    c.startedAtMs    = T0 - 1000;
    c.lastActivityMs = T0 - 500;
    return c;
}

gui::SubAgent agent(const std::string& id, std::int64_t startedMs)
{
    gui::SubAgent a;
    a.id             = id;
    a.type           = "Explore";
    a.description    = "look around";
    a.state          = gui::AgentState::Running;
    a.startedAtMs    = startedMs;
    a.lastActivityMs = startedMs;
    return a;
}

gui::AgentEvent call(const std::string& session, const std::string& id, std::int64_t atMs,
                     const std::string& tool = "Read", const std::string& agentId = {})
{
    gui::AgentEvent e;
    e.tsMs      = atMs;
    e.event     = "PreToolUse";
    e.sessionId = session;
    e.agentId   = agentId;
    e.tool      = tool;
    e.detail    = "detail " + id;
    e.text      = "text " + id;
    e.toolUseId = id;
    return e;
}

gui::AgentEvent line(const std::string& session, const std::string& event, std::int64_t atMs,
                     const std::string& detail = {})
{
    gui::AgentEvent e;
    e.tsMs      = atMs;
    e.event     = event;
    e.sessionId = session;
    e.detail    = detail;
    return e;
}

std::vector<gui::OutputLine> lines(std::initializer_list<const char*> texts)
{
    std::vector<gui::OutputLine> out;
    for (const char* t : texts)
        out.push_back({t, gui::OutputLine::Tone::Plain});
    return out;
}

// What every scene has to keep, whoever made it.
void checkSound(const Scene& s, const std::string& where)
{
    const int sessions = static_cast<int>(s.sessions.size());
    const int agents   = static_cast<int>(s.agents.size());
    const auto in      = [](int i, int count) { return i >= 0 && i < count; };
    const auto maybe   = [](int i, int count) { return i >= -1 && i < count; };
    const auto stays   = [&](int i) { return in(i, sessions) && s.sessions[static_cast<std::size_t>(i)].life.goneMs == 0; };

    std::set<Key> keys;
    for (const Session& x : s.sessions) {
        CHECK_NOTE(keys.insert(x.key).second, where);
        CHECK_NOTE(std::is_sorted(x.calls.begin(), x.calls.end()), where);
        CHECK_NOTE(x.lastCallMs == (x.calls.empty() ? 0 : x.calls.back()) || x.life.goneMs != 0, where);
    }
    for (const Agent& x : s.agents) {
        CHECK_NOTE(keys.insert(x.key).second, where);
        CHECK_NOTE(in(x.session, sessions) && maybe(x.parent, agents), where);
        int up = x.parent, steps = 0;
        while (up >= 0 && steps++ <= agents)
            up = s.agents[static_cast<std::size_t>(up)].parent;
        CHECK_NOTE(up < 0, where);
    }
    for (const Work& x : s.work) {
        CHECK_NOTE(keys.insert(x.key).second, where);
        CHECK_NOTE(in(x.session, sessions) && maybe(x.agent, agents), where);
    }
    for (const TaskList& x : s.tasks) {
        CHECK_NOTE(keys.insert(x.key).second, where);
        CHECK_NOTE(in(x.session, sessions), where);
        CHECK_NOTE(x.done == std::count_if(x.items.begin(), x.items.end(),
                                           [](const Todo& t) { return t.state == TodoState::Done; }), where);
    }
    for (std::size_t i = 0; i < s.calls.size(); ++i) {
        CHECK_NOTE(s.calls[i].session == -1 || stays(s.calls[i].session), where);
        CHECK_NOTE(maybe(s.calls[i].agent, agents), where);
        CHECK_NOTE(i == 0 || s.calls[i - 1].atMs <= s.calls[i].atMs, where);
    }
    for (const Message& x : s.messages)
        CHECK_NOTE(stays(x.from) && stays(x.to) && x.from != x.to, where);
    for (const Conflict& x : s.conflicts)
        CHECK_NOTE(stays(x.a) && stays(x.b) && x.a != x.b, where);

    std::set<Key>              nodes;
    std::map<int, std::size_t> nodesOf;
    for (std::size_t i = 0; i < s.nodes.size(); ++i) {
        const Node& x = s.nodes[i];
        CHECK_NOTE(x.key != 0 && nodes.insert(x.key).second, where);
        CHECK_NOTE(in(x.session, sessions) && maybe(x.agent, agents), where);
        CHECK_NOTE(maybe(x.work, static_cast<int>(s.work.size())), where);
        CHECK_NOTE(i == 0 || s.nodes[i - 1].atMs <= x.atMs, where);
        CHECK_NOTE(!x.name.empty(), where);
        ++nodesOf[x.session];
    }
    for (const auto& [session, count] : nodesOf)
        CHECK_NOTE(count <= kMostNodes, where);

    std::set<std::pair<Key, EventKind>> told;
    for (std::size_t i = 0; i < s.events.size(); ++i) {
        const Event& e = s.events[i];
        CHECK_NOTE(in(e.session, sessions) && maybe(e.agent, agents) && maybe(e.to, sessions), where);
        CHECK_NOTE(e.atMs >= s.quietBeforeMs && s.madeMs - e.atMs <= kEventMs, where);
        CHECK_NOTE(i == 0 || s.events[i - 1].atMs <= e.atMs, where);
        CHECK_NOTE(e.subject != 0, where);
        const bool flies = e.kind == EventKind::MessageLaunches || e.kind == EventKind::MessageLands;
        CHECK_NOTE((e.to >= 0) == flies, where);
        if (e.kind >= EventKind::AgentBorn)
            CHECK_NOTE(told.insert({e.subject, e.kind}).second, where);
    }
}

// A keeper with the clock and the reading that it is given next.
struct World {
    SceneKeeper keeper;
    Reading     r;

    explicit World(std::int64_t startMs = T0) { r.nowMs = startMs; }

    Scene at(std::int64_t ms)
    {
        r.nowMs = ms;
        Scene s = keeper.update(r);
        r.log.clear();
        r.messages.clear();
        checkSound(s, "at " + std::to_string(ms - T0));
        return s;
    }
};

int count(const Scene& s, EventKind kind)
{
    return static_cast<int>(std::count_if(s.events.begin(), s.events.end(), [&](const Event& e) { return e.kind == kind; }));
}

const Event* first(const Scene& s, EventKind kind)
{
    const auto at = std::find_if(s.events.begin(), s.events.end(), [&](const Event& e) { return e.kind == kind; });
    return at == s.events.end() ? nullptr : &*at;
}

std::vector<std::int64_t> times(const std::vector<Row>& rows)
{
    std::vector<std::int64_t> out;
    for (const Row& r : rows)
        out.push_back(r.atMs - (r.atMs ? T0 : 0));
    return out;
}

using Times = std::vector<std::int64_t>;

} // namespace

// ------------------------------------------------------------ made up scenes

TEST(madeUpScenesAreSound)
{
    for (int n = 0; n <= 14; ++n) {
        const Scene s = check::madeUp(n);
        CHECK(static_cast<int>(s.sessions.size()) == n);
        checkSound(s, "madeUp " + std::to_string(n));
        CHECK(fingerprint(s) == fingerprint(check::madeUp(n)));

        const Scene more = check::withOneMoreTool(s);
        checkSound(more, "one more tool " + std::to_string(n));
        CHECK(more.work.size() == s.work.size() + (n > 0 ? 1 : 0));

        if (n >= 4) {
            std::set<State> states;
            for (const Session& x : s.sessions)
                states.insert(x.state);
            CHECK(states.size() == 4);
        }
        if (n >= 5) {
            std::set<EventKind> kinds;
            for (const Event& e : s.events) {
                kinds.insert(e.kind);
                CHECK(e.atMs <= s.madeMs + 3000);
            }
            CHECK(kinds.size() == 14);
            const auto leaves = [&](const auto& list) {
                return std::any_of(list.begin(), list.end(), [&](const auto& x) {
                    return x.life.goneMs != 0 && s.madeMs - x.life.goneMs < kExitMs;
                });
            };
            CHECK(leaves(s.sessions) && leaves(s.agents) && leaves(s.work));
        }
    }
    checkSound(check::quiet(), "quiet");
    CHECK(check::quiet().events.empty());
    CHECK(check::quiet().sessions.size() == 2);
}

// ----------------------------------------------------------------- identity

TEST(startIsQuiet)
{
    World w;
    w.r.board = {card("a", gui::AgentColumn::NeedsYou), card("b")};
    w.r.board[1].agents = {agent("x", T0 - 4000)};
    w.r.log   = {call("b", "c1", T0 - 5000), call("b", "c2", T0 - 1000), line("a", "SessionStart", T0 - 900, "compact")};
    const Scene s = w.at(T0);
    CHECK(s.quietBeforeMs == T0);
    CHECK(s.events.empty());
    CHECK(s.sessions.size() == 2 && s.agents.size() == 1 && s.work.size() == 2 && s.calls.size() == 2);
    for (const Session& x : s.sessions)
        CHECK(x.life.bornMs == 0 && x.life.goneMs == 0 && x.stateMs == 0);
    CHECK(s.work[0].life.bornMs == 0);
    CHECK(w.at(T0 + 100).events.empty());
}

TEST(orderAndKeysStay)
{
    World w;
    w.r.board = {card("a"), card("b"), card("c")};
    const Scene one = w.at(T0);
    std::reverse(w.r.board.begin(), w.r.board.end());
    w.r.board.insert(w.r.board.begin(), card("0"));
    const Scene two = w.at(T0 + 1000);
    CHECK(two.sessions.size() == 4);
    for (std::size_t i = 0; i < 3; ++i)
        CHECK(one.sessions[i].key == two.sessions[i].key);
    CHECK(two.sessions[3].life.bornMs == T0 + 1000);
    CHECK(count(two, EventKind::SessionAppears) == 1);
    CHECK(first(two, EventKind::SessionAppears)->session == 3);
}

TEST(appearsAtTheTimeOfItsRecord)
{
    World w;
    w.at(T0);
    w.r.board = {card("a")};
    w.r.board[0].startedAtMs = T0 + 400;
    CHECK(first(w.at(T0 + 1000), EventKind::SessionAppears)->atMs == T0 + 400);
    CHECK(count(w.at(T0 + 2000), EventKind::SessionAppears) == 1);
}

TEST(finishedSessionsAreNotThere)
{
    World w;
    w.r.board = {card("a"), card("b", gui::AgentColumn::Done)};
    CHECK(w.at(T0).sessions.size() == 1);
}

TEST(sessionLeavesWithEverything)
{
    World w;
    w.r.board = {card("a"), card("b")};
    w.r.board[0].agents = {agent("x", T0 - 100)};
    w.r.board[0].todos  = {{"1", "one", "", "pending", {}, {}}};
    w.r.log   = {call("a", "c1", T0 - 100), call("b", "c2", T0 - 50)};
    w.r.conflicts = {{"a", "b", gui::ConflictKind::Collision, "file.txt", 0, ""}};
    CHECK(w.at(T0).conflicts.size() == 1);

    w.r.board = {card("b")};
    w.r.log   = {line("a", "SessionEnd", T0 + 700)};
    Scene s   = w.at(T0 + 1000);
    CHECK(s.sessions.size() == 2);
    CHECK(s.sessions[0].life.goneMs == T0 + 1000);
    CHECK(s.agents[0].life.goneMs == T0 + 1000 && !s.agents[0].running);
    CHECK(s.tasks[0].life.goneMs == T0 + 1000);
    CHECK(s.calls[0].session == -1 && s.calls[1].session == 1);
    CHECK(s.calls[0].who.str() == "name of a");
    CHECK(s.sessions[0].calls.empty());
    CHECK(s.conflicts.empty());
    CHECK(first(s, EventKind::SessionEnds)->atMs == T0 + 700);
    CHECK(w.keeper.nextChange() == T0 + 1000 + kExitMs);

    CHECK(w.at(T0 + 1000 + kExitMs - 1).sessions.size() == 2);
    s = w.at(T0 + 1000 + kExitMs);
    CHECK(s.sessions.size() == 1 && s.agents.empty() && s.tasks.empty() && s.work.size() == 1);
    CHECK(s.calls.size() == 2 && s.calls[1].session == 0);
    CHECK(count(s, EventKind::SessionEnds) == 0);   // nowhere left for it to happen
}

TEST(missingForAMomentIsNotGone)
{
    World w;
    w.r.board = {card("a")};
    w.at(T0);
    w.r.board.clear();
    CHECK(w.at(T0 + 1000).sessions[0].life.goneMs == 0);
    CHECK(w.keeper.nextChange() == T0 + 1000 + SceneKeeper::kMissingMs);
    w.r.board = {card("a")};
    Scene s = w.at(T0 + 2000);
    CHECK(s.sessions[0].life.goneMs == 0 && s.events.empty());

    w.r.board.clear();
    w.at(T0 + 3000);
    s = w.at(T0 + 3000 + SceneKeeper::kMissingMs);
    CHECK(s.sessions[0].life.goneMs == s.madeMs && count(s, EventKind::SessionEnds) == 1);

    // Back while it was leaving.
    w.r.board = {card("a")};
    s = w.at(T0 + 5000);
    CHECK(s.sessions.size() == 1 && s.sessions[0].life.goneMs == 0 && s.sessions[0].life.bornMs == T0 + 5000);
    CHECK(count(s, EventKind::SessionAppears) == 1);
}

// -------------------------------------------------------------------- states

TEST(statesTurnOnce)
{
    World w;
    w.r.board = {card("a")};
    w.at(T0);

    w.r.board[0].column         = gui::AgentColumn::NeedsYou;
    w.r.board[0].attention      = "may I?";
    w.r.board[0].lastActivityMs = T0 + 800;
    Scene s = w.at(T0 + 1000);
    CHECK(first(s, EventKind::SessionWaits)->atMs == T0 + 800);
    CHECK(s.sessions[0].before == State::Working && s.sessions[0].stateMs == T0 + 800);
    CHECK(s.sessions[0].attention.str() == "may I?");
    CHECK(count(w.at(T0 + 1500), EventKind::SessionWaits) == 1);

    w.r.board[0].column = gui::AgentColumn::Working;
    s = w.at(T0 + 9000);   // the record is too old to be the cause
    CHECK(first(s, EventKind::SessionWakes)->atMs == T0 + 9000);
    CHECK(s.sessions[0].attention.empty());

    w.r.board[0].column = gui::AgentColumn::Awaiting;
    w.r.board[0].awaits = "waiting on background work: 1 agent";
    w.at(T0 + 9500);
    s = w.at(T0 + 10'000);
    CHECK(count(s, EventKind::SessionRests) == 1);
    CHECK(s.sessions[0].awaits.str() == "waiting on background work: 1 agent");

    // From one rest to the other nothing turns.
    w.r.board[0].column = gui::AgentColumn::Idle;
    s = w.at(T0 + 11'000);
    CHECK(count(s, EventKind::SessionRests) == 1);
    CHECK(s.sessions[0].before == State::Awaiting && s.sessions[0].awaits.empty());
}

TEST(quickTurnsAreNotShown)
{
    World w;
    w.r.board = {card("a")};
    w.at(T0);
    const auto turn = [&](std::int64_t ms, gui::AgentColumn c) {
        w.r.board[0].column = c;
        return w.at(T0 + ms);
    };
    CHECK(turn(1000, gui::AgentColumn::Awaiting).sessions[0].state == State::Working);
    CHECK(w.keeper.nextChange() == T0 + 1000 + SceneKeeper::kFlipMs);
    CHECK(turn(1300, gui::AgentColumn::Working).sessions[0].state == State::Working);
    CHECK(turn(1500, gui::AgentColumn::Awaiting).sessions[0].state == State::Working);
    Scene s = turn(1850, gui::AgentColumn::Awaiting);
    CHECK(s.sessions[0].state == State::Working && count(s, EventKind::SessionRests) == 0);
    s = turn(1900, gui::AgentColumn::Awaiting);
    CHECK(s.sessions[0].state == State::Awaiting && count(s, EventKind::SessionRests) == 1);
    // Red comes at once.
    CHECK(turn(1950, gui::AgentColumn::NeedsYou).sessions[0].state == State::NeedsYou);
}

TEST(motionCountsFromWhenItWasSeen)
{
    World w;
    w.r.board = {card("a"), card("b")};
    w.at(T0);
    w.r.log = {call("a", "c1", T0 + 100)};
    const Scene s = w.at(T0 + 400);
    CHECK(first(s, EventKind::CallStarts)->atMs == T0 + 100);
    CHECK(first(s, EventKind::CallStarts)->seenMs == T0 + 400);
    CHECK(first(w.at(T0 + 900), EventKind::CallStarts)->seenMs == T0 + 400);
}

TEST(oldNoticeAfterBackgroundWorkIsNotRed)
{
    World w;
    w.r.board = {card("a", gui::AgentColumn::Awaiting)};
    w.r.board[0].awaits = "waiting on background work: 1 agent";
    w.at(T0);
    w.r.board[0].column     = gui::AgentColumn::NeedsYou;
    w.r.board[0].idleNotice = true;
    w.r.board[0].awaits.clear();
    Scene s = w.at(T0 + 1000);
    CHECK(s.sessions[0].state == State::Awaiting && !s.sessions[0].awaits.empty());
    CHECK(w.keeper.nextChange() == T0 + 1000 + gui::kWakeMs);
    CHECK(w.at(T0 + 1000 + gui::kWakeMs).sessions[0].state == State::NeedsYou);

    // A question is never held back.
    w.r.board[0].column = gui::AgentColumn::Awaiting;
    w.at(T0 + 9000);
    w.r.board[0].column     = gui::AgentColumn::NeedsYou;
    w.r.board[0].idleNotice = false;
    CHECK(w.at(T0 + 9100).sessions[0].state == State::NeedsYou);
}

TEST(compactionIsToldOnce)
{
    World w;
    w.r.board = {card("a")};
    w.at(T0);
    w.r.log = {line("a", "SessionStart", T0 + 500, "compact")};
    CHECK(count(w.at(T0 + 1000), EventKind::SessionCompacts) == 1);
    w.r.log = {line("a", "SessionStart", T0 + 500, "compact")};
    CHECK(count(w.at(T0 + 1100), EventKind::SessionCompacts) == 1);

    w.r.log = {line("a", "PreCompact", T0 + 20'000), line("a", "SessionStart", T0 + 21'000, "compact")};
    const Scene s = w.at(T0 + 21'500);
    CHECK(count(s, EventKind::SessionCompacts) == 1);
    CHECK(first(s, EventKind::SessionCompacts)->atMs == T0 + 20'000);
    w.r.log = {line("a", "SessionStart", T0 + 22'000, "startup")};
    CHECK(count(w.at(T0 + 22'500), EventKind::SessionCompacts) == 1);
}

// -------------------------------------------------------------------- agents

TEST(agentsComeAndFinish)
{
    World w;
    w.r.board = {card("a")};
    w.at(T0);
    w.r.board[0].agents = {agent("child", T0 + 600), agent("top", T0 + 500)};
    w.r.board[0].agents[0].parentAgentId = "top";
    Scene s = w.at(T0 + 1000);
    CHECK(s.agents.size() == 2 && count(s, EventKind::AgentBorn) == 2);
    CHECK(s.agents[0].parent == -1 && s.agents[1].parent == 0);
    CHECK(first(s, EventKind::AgentBorn)->atMs == T0 + 500);

    w.r.board[0].agents[1].state          = gui::AgentState::Finished;
    w.r.board[0].agents[1].failed         = true;
    w.r.board[0].agents[1].lastActivityMs = T0 + 1800;
    s = w.at(T0 + 2000);
    CHECK(s.agents[0].life.goneMs == T0 + 2000 && !s.agents[0].running && s.agents[0].failed);
    CHECK(s.agents[1].running && s.agents[1].life.goneMs == 0);
    CHECK(count(s, EventKind::AgentFinishes) == 1);
    CHECK(first(s, EventKind::AgentFinishes)->atMs == T0 + 1800 && first(s, EventKind::AgentFinishes)->agent == 0);

    s = w.at(T0 + 2000 + kExitMs);
    CHECK(s.agents.size() == 1 && s.agents[0].parent == -1);
    CHECK(count(s, EventKind::AgentFinishes) == 1 && first(s, EventKind::AgentFinishes)->agent == -1);
}

TEST(agentsInACircleAreNotFollowed)
{
    World w;
    w.r.board = {card("a")};
    w.r.board[0].agents = {agent("x", T0 - 3), agent("y", T0 - 2), agent("z", T0 - 1)};
    w.r.board[0].agents[0].parentAgentId = "z";
    w.r.board[0].agents[1].parentAgentId = "x";
    w.r.board[0].agents[2].parentAgentId = "y";
    CHECK(w.at(T0).agents.size() == 3);   // checkSound walks up
}

TEST(agentOnlyItsFileKnowsHasToWrite)
{
    World w;
    w.r.board = {card("a")};
    w.r.board[0].agents = {agent("x", T0 - 10'000'000), agent("y", T0 - 1000)};
    for (gui::SubAgent& a : w.r.board[0].agents)
        a.state = gui::AgentState::Spawned;
    CHECK(w.at(T0).agents.size() == 1);
}

TEST(agentWithoutAStopLeavesWhenItIsQuietForLong)
{
    World w;
    w.r.board = {card("a")};
    w.r.board[0].agents = {agent("x", T0)};
    CHECK(w.at(T0).agents.size() == 1);
    CHECK(w.at(T0 + 11 * 60'000).sessions.size() == 1);
    CHECK(w.at(T0 + 11 * 60'000).agents[0].life.goneMs == 0);   // a command may take ten minutes

    const Scene s = w.at(T0 + 20 * 60'000);
    CHECK(s.agents.empty() || s.agents[0].life.goneMs != 0);
    CHECK(count(s, EventKind::AgentFinishes) == 0);   // nobody said that it finished

    World late;
    late.r.board = w.r.board;
    CHECK(late.at(T0 + 7 * 3'600'000).agents.empty());
}

// ----------------------------------------------------------- calls and boxes

TEST(callHasEventBoxAndLine)
{
    World w;
    w.r.board = {card("a")};
    w.r.board[0].agents = {agent("x", T0 - 5000)};
    w.at(T0);
    w.r.log = {call("a", "c1", T0 + 500, "mcp__some_server__report", "x")};
    Scene s = w.at(T0 + 1000);
    CHECK(s.work.size() == 1 && s.calls.size() == 1);
    CHECK(s.work[0].tool.str() == "report" && s.work[0].label.str() == "detail c1");
    CHECK(s.calls[0].tool.str() == "report" && s.calls[0].text.str() == "text c1");
    CHECK(s.work[0].agent == 0 && s.calls[0].agent == 0 && s.agents[0].lastCallMs == T0 + 500);
    CHECK(s.sessions[0].calls == Times{T0 + 500});
    CHECK(s.work[0].startedMs == T0 + 500 && s.work[0].life.bornMs == T0 + 1000);
    CHECK(count(s, EventKind::CallStarts) == 1);
    CHECK(first(s, EventKind::CallStarts)->subject == s.work[0].key && first(s, EventKind::CallStarts)->agent == 0);
    CHECK(w.keeper.nextChange() == T0 + 500 + SceneKeeper::kToolMs);

    // The same line again.
    w.r.log = {call("a", "c1", T0 + 500, "mcp__some_server__report", "x")};
    s = w.at(T0 + 1500);
    CHECK(s.work.size() == 1 && s.calls.size() == 1 && count(s, EventKind::CallStarts) == 1);

    // Its result.
    w.r.results["c1"] = {lines({"one", "two"}), T0 + 1700};
    s = w.at(T0 + 2000);
    // Its rows count from when they came into the scene, like all rows.
    CHECK(s.work[0].rows.size() == 2 && s.work[0].rows[0].atMs == T0 + 2000);
    CHECK(count(s, EventKind::ResultArrives) == 1 && first(s, EventKind::ResultArrives)->atMs == T0 + 1700);
    CHECK(count(w.at(T0 + 2500), EventKind::ResultArrives) == 1);

    s = w.at(T0 + 500 + SceneKeeper::kToolMs);
    CHECK(s.work.size() == 1 && s.work[0].life.goneMs == s.madeMs);
    CHECK(count(s, EventKind::ResultArrives) == 1);
    s = w.at(s.madeMs + kExitMs);
    CHECK(s.work.empty() && s.calls.size() == 1 && s.events.empty());
    CHECK(w.keeper.nextChange() == 0);
}

TEST(callBeforeItsSessionIsThere)
{
    World w;
    w.at(T0);
    w.r.log = {call("a", "c1", T0 + 500)};
    Scene s = w.at(T0 + 1000);
    CHECK(s.calls.size() == 1 && s.calls[0].session == -1 && s.work.empty() && s.events.empty());
    w.r.board = {card("a")};
    s = w.at(T0 + 2000);
    CHECK(s.work.size() == 1 && count(s, EventKind::CallStarts) == 1 && s.calls[0].session == 0);
}

TEST(callsStayAnHourInOrder)
{
    World w;
    w.r.board = {card("a")};
    w.r.log   = {call("a", "old", T0 - SceneKeeper::kHourMs - 1), call("a", "c1", T0 - SceneKeeper::kHourMs + 1000),
                 call("a", "c2", T0 - 3000)};
    CHECK(w.at(T0).calls.size() == 2);
    w.r.log = {call("a", "c4", T0 + 300), call("a", "c3", T0 + 200)};
    CHECK(w.at(T0 + 1000).sessions[0].calls == (Times{T0 - 3000, T0 + 200, T0 + 300}));
    // Not again, once it was forgotten.
    w.r.log = {call("a", "c1", T0 - SceneKeeper::kHourMs + 1000)};
    CHECK(w.at(T0 + 2000).calls.size() == 3);
}

TEST(noMoreThanSoManyBoxes)
{
    World w;
    w.r.board = {card("a")};
    w.at(T0);
    for (int i = 0; i < 20; ++i)
        w.r.log.push_back(call("a", "c" + std::to_string(i), T0 + 100 + i));
    const Scene s = w.at(T0 + 1000);
    CHECK(std::count_if(s.work.begin(), s.work.end(), [](const Work& x) { return x.life.goneMs == 0; })
          == static_cast<int>(SceneKeeper::kToolBoxes));
    CHECK(count(s, EventKind::CallStarts) == 20);
}

TEST(shellsAndMonitors)
{
    World w;
    w.r.board = {card("a")};
    w.at(T0);
    gui::BackgroundTask shell, monitor, unknown;
    shell.id            = "s1";
    shell.kind          = gui::TaskKind::Shell;
    shell.label         = "serve";
    shell.writing       = true;
    shell.lines         = lines({"up"});
    monitor.id          = "m1";
    monitor.kind        = gui::TaskKind::Monitor;
    monitor.expiresAtMs = T0 + 30'000;
    unknown.id          = "u1";
    unknown.writing     = true;
    w.r.board[0].tasks  = {shell, monitor, unknown};
    gui::AgentEvent opened = line("a", "PostToolUse", T0 + 600);
    opened.task = "s1";
    opened.tool = "PowerShell";
    w.r.log     = {opened};
    Scene s = w.at(T0 + 1000);
    CHECK(s.work.size() == 2);
    CHECK(s.work[0].kind == WorkKind::Shell && s.work[0].tool.str() == "PowerShell" && s.work[0].startedMs == T0 + 600);
    CHECK(s.work[1].kind == WorkKind::Monitor);
    CHECK(w.keeper.nextChange() == T0 + 30'000);

    w.r.board[0].tasks[0].writing      = false;
    w.r.board[0].tasks[0].lastOutputMs = T0 + 1900;
    w.r.board[0].tasks[0].lines        = lines({"up", "down"});
    s = w.at(T0 + 2000);
    CHECK(s.work[0].life.goneMs == T0 + 2000 && s.work[0].rows.size() == 2);
    CHECK(count(s, EventKind::ResultArrives) == 1 && first(s, EventKind::ResultArrives)->atMs == T0 + 1900);

    s = w.at(T0 + 30'000);
    CHECK(s.work.size() == 1 && s.work[0].kind == WorkKind::Monitor && s.work[0].life.goneMs == T0 + 30'000);
    CHECK(s.events.empty());
}

TEST(taskListInOrderOfWork)
{
    World w;
    w.r.board = {card("a")};
    w.r.board[0].todos = {
        {"1", "first", "", "completed", {}, {}},
        {"2", "second", "", "pending", {}, {}},
        {"3", "third", "doing the third", "in_progress", {}, {"1"}},
        {"4", "fourth", "", "pending", {}, {"3", "2"}},
        {"5", "fifth", "", "pending", {}, {"3"}},
        {"6", "sixth", "", "pending", {}, {"7"}},   // blocked by one below: no circle
        {"7", "seventh", "", "pending", {}, {"6"}},
    };
    const Scene s = w.at(T0);
    CHECK(s.tasks.size() == 1 && s.tasks[0].done == 1);
    std::string order;
    for (const Todo& t : s.tasks[0].items)
        order += t.text.str() + ":" + std::to_string(t.depth) + " ";
    CHECK_NOTE(order == "first:0 doing the third:1 fifth:2 second:0 fourth:1 sixth:0 seventh:1 ", order);

    for (gui::TodoItem& t : w.r.board[0].todos)
        t.status = "completed";
    CHECK(w.at(T0 + 1000).tasks[0].done == 7);   // stays when all is done
    w.r.board[0].todos.clear();
    CHECK(w.at(T0 + 2000).tasks[0].life.goneMs == T0 + 2000);
    CHECK(w.at(T0 + 2000 + kExitMs).tasks.empty());
}

// ------------------------------------------------------------------ messages

TEST(messageChargesLaunchesAndLands)
{
    World w;
    w.r.board = {card("a"), card("b")};
    w.at(T0);
    w.r.log = {call("a", "m1", T0 + 100, "SendMessage")};
    Scene s = w.at(T0 + 500);
    CHECK(count(s, EventKind::MessageCharges) == 1 && first(s, EventKind::MessageCharges)->to == -1);
    CHECK(s.messages.empty());

    w.r.sends["m1"] = {Send::Way::Away, 0, "hello\nthere"};
    CHECK(count(w.at(T0 + 600), EventKind::MessageCharges) == 1);

    w.r.messages = {{"m1", "a", "b", T0 + 900}};
    s = w.at(T0 + 1000);
    CHECK(s.messages.size() == 1 && s.messages[0].words.str() == "hello there");
    CHECK(count(s, EventKind::MessageCharges) == 1 && count(s, EventKind::MessageLaunches) == 1);
    CHECK(first(s, EventKind::MessageCharges)->subject == s.messages[0].key);
    CHECK(first(s, EventKind::MessageLaunches)->atMs == T0 + 900 && first(s, EventKind::MessageLaunches)->to == 1);
    CHECK(first(s, EventKind::MessageLands)->atMs == T0 + 900 + kFlyMs);

    w.r.messages = {{"m1", "a", "b", T0 + 900}};
    s = w.at(T0 + 1100);
    CHECK(s.messages.size() == 1 && count(s, EventKind::MessageLaunches) == 1);

    // Not between two that are both here any more.
    w.r.board = {card("a")};
    w.r.log   = {line("b", "SessionEnd", T0 + 1900)};
    s = w.at(T0 + 2000);
    CHECK(s.sessions.size() == 2 && s.messages.empty() && count(s, EventKind::MessageLands) == 0);
}

TEST(messageStaysAnHour)
{
    World w;
    w.r.board = {card("a"), card("b")};
    w.at(T0);
    w.r.messages = {{"m1", "a", "b", T0 + 900}};
    w.at(T0 + 1000);
    CHECK(w.at(T0 + SceneKeeper::kHourMs).messages.size() == 1);
    CHECK(w.at(T0 + SceneKeeper::kHourMs + 900).messages.empty());
}

TEST(sendToOwnAgentIsNoMessage)
{
    World w;
    w.r.board = {card("a"), card("b")};
    w.at(T0);
    w.r.log = {call("a", "m1", T0 + 100, "SendMessage"), call("a", "m2", T0 + 200, "SendMessage")};
    w.r.sends["m2"] = {Send::Way::Other, 0, ""};   // known at once
    CHECK(count(w.at(T0 + 500), EventKind::MessageCharges) == 1);
    w.r.sends["m1"] = {Send::Way::Other, 0, ""};   // known late
    const Scene s = w.at(T0 + 1000);
    CHECK(count(s, EventKind::MessageCharges) == 0 && count(s, EventKind::MessageFails) == 0);
    CHECK(count(s, EventKind::CallStarts) == 2);
}

TEST(messageFails)
{
    World w;
    w.r.board = {card("a"), card("b")};
    w.at(T0);
    w.r.log = {call("a", "m1", T0 + 100, "SendMessage")};
    w.r.sends["m1"] = {Send::Way::Failed, T0 + 300, ""};
    for (const std::int64_t ms : {T0 + 500, T0 + 900}) {
        const Scene s = w.at(ms);
        CHECK(count(s, EventKind::MessageCharges) == 1 && count(s, EventKind::MessageFails) == 1);
        CHECK(first(s, EventKind::MessageFails)->atMs == T0 + 300);
        CHECK(first(s, EventKind::MessageFails)->subject == first(s, EventKind::MessageCharges)->subject);
        CHECK(s.messages.empty());
    }
}

// ----------------------------------------------------------- pause and resume

TEST(resumeShowsThePresent)
{
    World w;
    w.r.board = {card("a"), card("b"), card("c")};
    w.at(T0);
    w.r.log = {call("a", "c0", T0 + 500)};
    CHECK(!w.at(T0 + 1000).events.empty());

    w.r.watched = false;
    CHECK(w.at(T0 + 2000).events.empty());
    w.r.board = {card("a", gui::AgentColumn::NeedsYou), card("b"), card("d")};
    w.r.board[0].agents = {agent("x", T0 + 2500)};
    w.r.log      = {call("b", "c1", T0 + 2900), call("b", "m1", T0 + 2950, "SendMessage")};
    w.r.messages = {{"m0", "a", "b", T0 + 2900}};
    Scene s = w.at(T0 + 3000);
    CHECK(s.events.empty() && s.quietBeforeMs == T0 + 3000);
    CHECK(s.sessions.size() == 3);   // c went without an exit
    for (const Session& x : s.sessions)
        CHECK(x.life.bornMs == 0 && x.life.goneMs == 0);
    CHECK(s.sessions[0].stateMs == 0 && s.sessions[0].before == State::Working);
    CHECK(s.messages.size() == 1 && s.calls.size() == 3);

    // The first one after the resume still belongs to what nobody saw.
    w.r.watched = true;
    w.r.log     = {call("b", "c2", T0 + 3900)};
    s = w.at(T0 + 4000);
    CHECK(s.events.empty() && s.quietBeforeMs == T0 + 4000 && s.calls.size() == 4);

    // Confirmed late, but sent and delivered before. It has no events: see
    // test_missed_messages.cpp.
    w.r.messages = {{"m1", "b", "a", T0 + 3950}};
    w.r.log      = {call("b", "c3", T0 + 3990), call("b", "c4", T0 + 4100)};
    s = w.at(T0 + 4500);
    CHECK(s.messages.size() == 2 && s.events.size() == 1);
    CHECK(first(s, EventKind::CallStarts)->atMs == T0 + 4100);
    CHECK(s.quietBeforeMs == T0 + 4000);
}

// ---------------------------------------------------------------------- rows

TEST(rowsKeepTheirTime)
{
    World w;
    w.r.board = {card("a")};
    w.r.rows["a"] = lines({"1", "2", "3"});
    CHECK(times(w.at(T0).sessions[0].rows) == (Times{0, 0, 0}));
    w.r.rows["a"] = lines({"1", "2", "3", "4"});
    CHECK(times(w.at(T0 + 100).sessions[0].rows) == (Times{0, 0, 0, 100}));
    w.r.rows["a"] = lines({"3", "4", "5", "6"});
    CHECK(times(w.at(T0 + 200).sessions[0].rows) == (Times{0, 100, 200, 200}));
    CHECK(times(w.at(T0 + 300).sessions[0].rows) == (Times{0, 100, 200, 200}));
    w.r.rows["a"] = lines({"7", "8", "9", "10"});
    CHECK(times(w.at(T0 + 400).sessions[0].rows) == (Times{400, 400, 400, 400}));
    w.r.watched = false;
    w.r.rows["a"] = lines({"9", "10", "11"});
    CHECK(times(w.at(T0 + 500).sessions[0].rows) == (Times{400, 400, 0}));
}

TEST(equalRowsKeepTheirTime)
{
    World w;
    w.r.board = {card("a")};
    w.at(T0);
    const auto see = [&](std::int64_t ms, std::initializer_list<const char*> texts) {
        w.r.rows["a"] = lines(texts);
        return times(w.at(T0 + ms).sessions[0].rows);
    };
    CHECK(see(100, {"ok"}) == (Times{100}));
    CHECK(see(200, {"ok", "ok"}) == (Times{100, 200}));
    CHECK(see(300, {"ok", "ok", "run"}) == (Times{100, 200, 300}));
    CHECK(see(400, {"ok", "run", "ok"}) == (Times{200, 300, 400}));
    CHECK(see(500, {"run", "ok", "ok"}) == (Times{300, 400, 500}));
    CHECK(see(600, {"ok", "ok", "ok"}) == (Times{400, 500, 600}));
    // The last line of a shell drawn over.
    CHECK(see(700, {"a", "b", "10%"}) == (Times{700, 700, 700}));
    CHECK(see(800, {"a", "b", "20%"}) == (Times{700, 700, 800}));
}

TEST(fingerprintKnowsWhatChanged)
{
    World w;
    w.r.board = {card("a")};
    w.at(T0);
    const std::uint64_t one = fingerprint(w.at(T0 + 100));
    CHECK(one == fingerprint(w.at(T0 + 200)));
    w.r.rows["a"] = lines({"new"});
    CHECK(one != fingerprint(w.at(T0 + 300)));
}

// --------------------------------------------------------------------- nodes

namespace {

Record record(const std::string& id, NodeKind kind, std::int64_t atMs, const std::string& name,
              const std::string& object = {}, Outcome outcome = Outcome::None, std::int64_t endMs = 0)
{
    Record r;
    r.id      = id;
    r.kind    = kind;
    r.name    = name;
    r.object  = object;
    r.outcome = outcome;
    r.atMs    = atMs;
    r.endMs   = endMs;
    return r;
}

gui::AgentEvent opened(const std::string& id, const std::string& task, std::int64_t atMs, const std::string& tool = "Bash")
{
    gui::AgentEvent e = line("a", "PostToolUse", atMs);
    e.toolUseId = id;
    e.task      = task;
    e.tool      = tool;
    return e;
}

gui::AgentEvent with(gui::AgentEvent e, const std::string& tool)
{
    e.tool = tool;
    return e;
}

// A world with one session "a" whose transcript is `said`.
struct Told : World {
    std::vector<Record> said, agentSaid;

    explicit Told(std::int64_t startMs = T0) : World(startMs)
    {
        r.board   = {card("a")};
        r.records = {{"a", "", &said}, {"a", "x", &agentSaid}};
    }
    Told(const Told&)            = delete;
    Told& operator=(const Told&) = delete;
};

std::string kinds(const Scene& s)
{
    std::string out;
    for (const Node& n : s.nodes)
        out += n.name.str() + (n.object.empty() ? "" : "=" + n.object.str()) + ";";
    return out;
}

} // namespace

TEST(callAndItsRecordAreOneNode)
{
    for (const bool logFirst : {true, false}) {
        Told w;
        w.at(T0);
        const auto log = [&] { w.r.log = {call("a", "c1", T0 + 100)}; };
        const auto rec = [&] { w.said = {record("c1", NodeKind::Read, T0 + 600, "Read", "file", Outcome::Running)}; };
        logFirst ? log() : rec();
        Scene s = w.at(T0 + 700);
        CHECK(s.nodes.size() == 1 && s.nodes[0].outcome == Outcome::Running && s.nodes[0].seenMs == T0 + 700);
        const Key key = s.nodes.empty() ? 0 : s.nodes[0].key;

        logFirst ? rec() : log();
        s = w.at(T0 + 900);
        CHECK_NOTE(s.nodes.size() == 1 && s.nodes[0].key == key && s.nodes[0].seenMs == T0 + 700, kinds(s));
        CHECK(s.work.size() == 1 && s.work[0].key == key);
        CHECK(count(s, EventKind::CallStarts) == 1 && count(s, EventKind::ResultArrives) == 0);

        w.said[0].outcome = Outcome::Done;
        w.said[0].endMs   = T0 + 1500;
        s = w.at(T0 + 1600);
        CHECK(s.nodes[0].outcome == Outcome::Done && s.nodes[0].endMs == T0 + 1500 && s.nodes[0].endSeenMs == T0 + 1600);
        CHECK(count(s, EventKind::ResultArrives) == 1 && first(s, EventKind::ResultArrives)->subject == key);

        // The other way of finding the result, and the same lines once more.
        w.r.results["c1"] = {lines({"one"}), T0 + 1500};
        log();
        s = w.at(T0 + 2000);
        CHECK(s.nodes.size() == 1 && count(s, EventKind::ResultArrives) == 1 && s.work[0].rows.size() == 1);
        CHECK(s.nodes[0].endSeenMs == T0 + 1600);
    }
}

TEST(resultIsToldOnceWhoeverFindsIt)
{
    Told w;
    w.at(T0);
    w.r.log           = {call("a", "c1", T0 + 100)};
    w.r.results["c1"] = {lines({"one"}), T0 + 300};
    CHECK(count(w.at(T0 + 400), EventKind::ResultArrives) == 1);
    w.said = {record("c1", NodeKind::Read, T0 + 100, "Read", "file", Outcome::Done, T0 + 300)};
    CHECK(count(w.at(T0 + 500), EventKind::ResultArrives) == 1);

    // Long after its box has gone.
    w.r.log = {call("a", "c2", T0 + 1000)};
    w.at(T0 + 1100);
    w.at(T0 + 1000 + SceneKeeper::kToolMs + kExitMs);
    w.said.push_back(record("c2", NodeKind::Read, T0 + 1000, "Read", "file", Outcome::Done, T0 + 60'000));
    const Scene s = w.at(T0 + 60'500);
    CHECK(s.work.empty() && count(s, EventKind::ResultArrives) == 1);
    CHECK(first(s, EventKind::ResultArrives)->subject == s.nodes[1].key);
}

TEST(failedCall)
{
    Told w;
    w.at(T0);
    w.r.log = {call("a", "c1", T0 + 100, "Bash")};
    w.said  = {record("c1", NodeKind::Shell, T0 + 100, "Bash", "ls", Outcome::Failed, T0 + 200)};
    const Scene s = w.at(T0 + 300);
    CHECK(s.nodes.size() == 1 && s.nodes[0].outcome == Outcome::Failed && s.nodes[0].endMs == T0 + 200);
    CHECK(s.nodes[0].kind == NodeKind::Shell && count(s, EventKind::ResultArrives) == 1);
}

TEST(everyLineOfTheLogHasItsNode)
{
    Told w;
    w.at(T0);
    w.r.log = {line("a", "SessionStart", T0 + 1, "resume"),
               line("a", "UserPromptSubmit", T0 + 2, "count the snails"),
               line("a", "Notification", T0 + 3, "waiting for you"),
               with(line("a", "PermissionRequest", T0 + 4, "rm x"), "Bash"),
               with(line("a", "Elicitation", T0 + 5, "which?"), "almanac"),
               line("a", "ConfigChange", T0 + 6, "C:\\made-up\\settings.json"),
               line("a", "TeammateIdle", T0 + 7, "gardener"),
               line("a", "SubagentStart", T0 + 8),
               line("a", "SubagentStop", T0 + 9),
               line("a", "PostToolUseFailure", T0 + 10),
               line("a", "Stop", T0 + 11),
               line("a", "BrandNewEvent", T0 + 12, "odd")};
    const std::vector<gui::AgentEvent> all = w.r.log;
    const std::string want = "started=resume;prompt=count the snails;notice=waiting for you;permission=Bash;"
                             "asks=almanac;config=settings.json;idle=gardener;turn ends;BrandNewEvent=odd;";
    Scene s = w.at(T0 + 100);
    CHECK_NOTE(kinds(s) == want, kinds(s));
    const std::vector<NodeKind> kind = {NodeKind::Starts, NodeKind::Prompt, NodeKind::Notice, NodeKind::Permission,
                                        NodeKind::Elicit, NodeKind::Config, NodeKind::Notice, NodeKind::TurnEnds,
                                        NodeKind::Other};
    for (std::size_t i = 0; i < std::min(kind.size(), s.nodes.size()); ++i)
        CHECK(s.nodes[i].kind == kind[i] && s.nodes[i].outcome == Outcome::None && s.nodes[i].seenMs == T0 + 100);
    w.r.log = all;
    s       = w.at(T0 + 200);
    CHECK_NOTE(kinds(s) == want, kinds(s));
}

TEST(recordsOfTheTranscriptAreNodes)
{
    Told w;
    w.r.board[0].agents = {agent("x", T0 - 5000)};
    w.at(T0);
    w.said      = {record("u1", NodeKind::Says, T0 + 10, "says", "two of them"), record("u2", NodeKind::Thinks, T0 + 30, "thinking")};
    w.agentSaid = {record("u3", NodeKind::Told, T0 + 20, "message", "look around")};
    const Scene s = w.at(T0 + 100);
    CHECK_NOTE(kinds(s) == "says=two of them;message=look around;thinking;", kinds(s));
    CHECK(s.nodes[0].agent == -1 && s.nodes[1].agent == 0);
    CHECK(fingerprint(s) == fingerprint(w.at(T0 + 200)));
}

TEST(aMessageCutOffInItsTagIsNoPrompt)
{
    Told w;
    w.at(T0);
    w.r.log = {line("a", "UserPromptSubmit", T0 + 100, "<cross-session-message from=\"made-up\" from-session=...")};
    Scene s = w.at(T0 + 200);
    CHECK_NOTE(s.nodes.size() == 1 && s.nodes[0].kind == NodeKind::Told && s.nodes[0].object.empty(), kinds(s));
    w.said = {record("u1", NodeKind::Told, T0 + 300, "message", "the lamp is lit")};
    s      = w.at(T0 + 400);
    CHECK_NOTE(kinds(s) == "message=the lamp is lit;", kinds(s));
}

TEST(promptAndTurnEndAreInBothSources)
{
    for (const bool logFirst : {true, false}) {
        Told w;
        w.at(T0);
        const auto log = [&] {
            w.r.log = {line("a", "UserPromptSubmit", T0 + 100, "count the snails ..."),
                       line("a", "UserPromptSubmit", T0 + 5000, "again"), line("a", "Stop", T0 + 9000)};
        };
        const auto rec = [&] {
            w.said = {record("u1", NodeKind::Prompt, T0 + 300, "prompt", "count the snails in the garden"),
                      record("u2", NodeKind::Prompt, T0 + 5200, "prompt", "again"),
                      record("u3", NodeKind::TurnEnds, T0 + 9100, "turn ends", "4s")};
        };
        logFirst ? log() : rec();
        w.at(T0 + 9500);
        logFirst ? rec() : log();
        const Scene s = w.at(T0 + 9600);
        CHECK_NOTE(s.nodes.size() == 3 && s.nodes[2].object.str() == "4s", kinds(s));
    }
}

TEST(promptsWithOtherWordsAreTwo)
{
    Told w;
    w.at(T0);
    w.r.log = {line("a", "UserPromptSubmit", T0 + 100, "one thing"), line("a", "UserPromptSubmit", T0 + 20'000, "/tidy now")};
    w.said  = {record("u1", NodeKind::Prompt, T0 + 9000, "prompt", "something else"),
               record("u2", NodeKind::Skill, T0 + 20'100, "/tidy", "now")};
    const Scene s = w.at(T0 + 21'000);
    CHECK_NOTE(s.nodes.size() == 3 && s.nodes[2].kind == NodeKind::Skill, kinds(s));
}

TEST(nothingOldIsAnimated)
{
    Told w;
    w.r.log = {call("a", "c1", T0 - 5000), line("a", "Stop", T0 - 100)};
    w.said  = {record("u1", NodeKind::Says, T0 - 9000, "says", "old"),
               record("c1", NodeKind::Read, T0 - 5000, "Read", "f", Outcome::Done, T0 - 4000)};
    Scene s = w.at(T0);
    CHECK(s.nodes.size() == 3 && s.events.empty());
    // The rest of a long transcript comes after the first scene.
    w.said.insert(w.said.begin(), record("u0", NodeKind::Says, T0 - 20'000, "says", "older"));
    s = w.at(T0 + 100);
    CHECK(s.nodes.size() == 4 && s.events.empty());
    for (const Node& n : s.nodes)
        CHECK(n.seenMs == 0 && n.endSeenMs == 0);

    // A session that is resumed brings its hour along.
    std::vector<Record> other = {record("v1", NodeKind::Says, T0 + 1000, "says", "before")};
    w.r.board.push_back(card("b"));
    w.r.records.push_back({"b", "", &other});
    s = w.at(T0 + 100'000);
    CHECK(s.nodes.size() == 5 && s.nodes[4].seenMs == 0);

    w.r.watched = false;
    w.at(T0 + 101'000);
    w.r.log = {line("a", "Notification", T0 + 101'500, "x")};
    w.at(T0 + 102'000);
    w.r.watched = true;
    CHECK(w.at(T0 + 103'000).nodes.back().seenMs == 0);
}

TEST(nodesStayAnHour)
{
    constexpr std::int64_t kHour = SceneKeeper::kHourMs;
    Told w;
    w.r.log = {call("a", "old", T0 - kHour - 1), line("a", "Stop", T0 - kHour + 1000)};
    w.said  = {record("u0", NodeKind::Says, T0 - kHour - 1, "says", "too old"),
               record("u1", NodeKind::Says, T0 - kHour + 2000, "says", "there")};
    CHECK(w.at(T0).nodes.size() == 2);
    CHECK(w.keeper.nextChange() == 0);
    // The half that is dated later does not come back as something new.
    w.said.push_back(record("u2", NodeKind::TurnEnds, T0 - kHour + 1900, "turn ends", "3s"));
    CHECK(kinds(w.at(T0 + 1500)) == "says=there;");
    CHECK(w.at(T0 + 2000).nodes.empty());
}

TEST(nodesAreCapped)
{
    Told w;
    w.at(T0);
    w.r.log = {call("a", "runs", T0 + 1)};
    for (int i = 0; i < 2000; ++i)
        w.said.push_back(record("u" + std::to_string(i), NodeKind::Says, T0 + 10 + i, "says", std::to_string(i)));
    const Scene s = w.at(T0 + 3000);
    CHECK(s.nodes.size() == kMostNodes);
    CHECK(s.nodes.front().outcome == Outcome::Running && s.nodes.back().object.str() == "1999");
    CHECK(s.nodes[1].object.str() == std::to_string(2000 - static_cast<int>(kMostNodes) + 1));
    CHECK(fingerprint(s) == fingerprint(w.at(T0 + 3100)));
}

TEST(backgroundShellRunsOnAfterItsCall)
{
    Told w;
    w.at(T0);
    w.r.log = {call("a", "c1", T0 + 100, "Bash"), opened("c1", "s1", T0 + 300)};
    w.said  = {record("c1", NodeKind::Background, T0 + 100, "Bash", "serve", Outcome::Done, T0 + 300)};
    Scene s = w.at(T0 + 400);
    CHECK(s.nodes.size() == 1 && s.nodes[0].kind == NodeKind::Background && s.nodes[0].outcome == Outcome::Running);
    CHECK(s.nodes[0].work == -1 && w.keeper.nextChange() == T0 + 300 + SceneKeeper::kTaskMs);

    gui::BackgroundTask shell;
    shell.id           = "s1";
    shell.kind         = gui::TaskKind::Shell;
    shell.label        = "serve";
    shell.writing      = true;
    w.r.board[0].tasks = {shell};
    s = w.at(T0 + 60'000);
    CHECK(s.nodes[0].outcome == Outcome::Running && s.nodes[0].endMs == 0);
    CHECK(s.nodes[0].work >= 0 && s.work[static_cast<std::size_t>(s.nodes[0].work)].kind == WorkKind::Shell);
    w.at(T0 + 60'000 + kExitMs);   // the box of the call has left
    CHECK(w.keeper.nextChange() == 0);
    // For longer than an hour.
    s = w.at(T0 + SceneKeeper::kHourMs + 5000);
    CHECK(s.nodes.size() == 1 && s.nodes[0].outcome == Outcome::Running);

    const std::int64_t end = T0 + SceneKeeper::kHourMs + 9000;
    w.r.board[0].tasks[0].writing      = false;
    w.r.board[0].tasks[0].lastOutputMs = end - 200;
    s = w.at(end);
    CHECK(s.nodes.size() == 1 && s.nodes[0].outcome == Outcome::Done && s.nodes[0].endMs == end - 200);
    CHECK(s.nodes[0].endSeenMs == end && s.nodes[0].work == -1);
    CHECK(w.at(end + kExitMs).nodes.empty());

    // One that was over before anybody looked, and one from before the hour.
    Told late;
    shell.id             = "s2";
    late.r.board[0].tasks = {shell};
    late.r.log = {opened("c0", "s2", T0 - SceneKeeper::kHourMs - 100), call("a", "c1", T0 - 90'000, "Bash"),
                  opened("c1", "s1", T0 - 89'000)};
    s = late.at(T0);
    CHECK(s.nodes.size() == 2 && s.nodes[0].outcome == Outcome::Running && s.nodes[0].work == 0);
    CHECK(s.nodes.size() == 2 && s.nodes[1].outcome == Outcome::Done && s.nodes[1].endMs == T0 - 89'000);
}

TEST(compactionRunsAndEnds)
{
    Told w;
    w.at(T0);
    w.r.log = {line("a", "PreCompact", T0 + 100, "auto")};
    Scene s = w.at(T0 + 200);
    CHECK(s.nodes.size() == 1 && s.nodes[0].kind == NodeKind::Compaction && s.nodes[0].outcome == Outcome::Running);
    CHECK(count(s, EventKind::SessionCompacts) == 1);
    const std::vector<Record> boundary = {record("u1", NodeKind::Compaction, T0 + 90'000, "compacted", "auto")};
    w.said = boundary;
    s      = w.at(T0 + 90'100);
    CHECK(s.nodes.size() == 1 && s.nodes[0].outcome == Outcome::Done && s.nodes[0].endMs == T0 + 90'000);
    CHECK(s.nodes[0].endSeenMs == T0 + 90'100);
    w.r.log = {line("a", "SessionStart", T0 + 90'200, "compact"), line("a", "PreCompact", T0 + 100, "auto")};
    CHECK(w.at(T0 + 90'300).nodes.size() == 1);

    // Without the first line, and with the other end first.
    Told old;
    old.at(T0);
    old.r.log = {line("a", "SessionStart", T0 + 90'200, "compact")};
    s = old.at(T0 + 90'300);
    CHECK(s.nodes.size() == 1 && s.nodes[0].outcome == Outcome::Done);
    old.said = boundary;
    CHECK(old.at(T0 + 90'400).nodes.size() == 1);

    // One that nothing ends.
    Told lost;
    lost.at(T0);
    lost.r.log = {line("a", "PreCompact", T0 + 100, "auto")};
    lost.at(T0 + 200);
    lost.r.log = {line("a", "Stop", T0 + 5000)};
    CHECK(lost.at(T0 + 5100).nodes[0].outcome == Outcome::Unknown);
}

TEST(callWithoutAResult)
{
    Told w;
    w.r.board[0].agents = {agent("x", T0 - 5000)};
    w.at(T0);
    w.r.log = {call("a", "c1", T0 + 100), call("a", "c2", T0 + 200, "Read", "x")};
    Scene s = w.at(T0 + 300);
    CHECK(s.nodes[0].outcome == Outcome::Running && s.nodes[1].outcome == Outcome::Running);
    w.r.log = {line("a", "Stop", T0 + 1000)};
    s = w.at(T0 + 1100);
    CHECK(s.nodes[0].outcome == Outcome::Unknown && s.nodes[1].outcome == Outcome::Running);
    w.r.board[0].agents[0].state = gui::AgentState::Finished;
    s = w.at(T0 + 1200);
    CHECK(s.nodes[1].outcome == Outcome::Unknown);
    // It is known after all.
    w.said = {record("c1", NodeKind::Read, T0 + 100, "Read", "f", Outcome::Done, T0 + 900)};
    CHECK(w.at(T0 + 1300).nodes[0].outcome == Outcome::Done);
}

TEST(nodesGoWithTheirSession)
{
    Told w;
    w.said = {record("u1", NodeKind::Says, T0 - 10, "says", "x")};
    w.at(T0);
    w.r.board.clear();
    w.r.log = {line("a", "SessionEnd", T0 + 500)};
    CHECK(w.at(T0 + 1000).nodes.size() == 1);
    CHECK(w.at(T0 + 1000 + kExitMs).nodes.empty());
}

TEST(manyNodesAreCheap)
{
    World w;
    std::vector<std::vector<Record>> said(14);
    for (int i = 0; i < 14; ++i) {
        const std::string id = "s" + std::to_string(i);
        w.r.board.push_back(card(id));
        for (int k = 0; k < 430; ++k) {
            const std::string  name = "toolu_made_up_" + id + "_" + std::to_string(k);
            const std::int64_t at   = T0 - 3'500'000 + k * 8000 + i;
            said[static_cast<std::size_t>(i)].push_back(record(name, NodeKind::Read, at, "Read",
                                                               "a_file_with_a_longer_name.cpp", Outcome::Done, at + 500));
            if (k % 2 == 0)
                w.r.log.push_back(call(id, name, at - 300));
        }
        w.r.records.push_back({id, "", &said[static_cast<std::size_t>(i)]});
    }
    CHECK(w.at(T0).nodes.size() == 14 * 430);

    using Clock = std::chrono::steady_clock;
    double scene = 1e9, print = 1e9;
    for (int i = 1; i <= 20; ++i) {
        w.r.nowMs         = T0 + i;
        const auto  start = Clock::now();
        const Scene s     = w.keeper.update(w.r);
        const auto  made  = Clock::now();
        const auto  sum   = fingerprint(s);
        const auto  end   = Clock::now();
        CHECK(sum != 0);
        scene = std::min(scene, std::chrono::duration<double, std::milli>(made - start).count());
        print = std::min(print, std::chrono::duration<double, std::milli>(end - made).count());
    }
    std::printf("  6020 nodes: scene %.2f ms, fingerprint %.2f ms\n", scene, print);
#ifdef NDEBUG
    CHECK(scene < 15 && print < 5);   // about 5 is meant, the rest is for a busy machine
#endif
}

TEST(fingerprintCoversNodes)
{
    Scene s;
    s.nodes.resize(2);
    const std::uint64_t same = fingerprint(s);
    const auto          other = [&](auto&& change) {
        Scene x = s;
        change(x.nodes[1]);
        CHECK(fingerprint(x) != same);
    };
    other([](Node& n) { n.key = 1; });
    other([](Node& n) { n.kind = NodeKind::Read; });
    other([](Node& n) { n.session = 1; });
    other([](Node& n) { n.agent = 1; });
    other([](Node& n) { n.name = TextMaker::make("x"); });
    other([](Node& n) { n.object = TextMaker::make("x"); });
    other([](Node& n) { n.outcome = Outcome::Done; });
    other([](Node& n) { n.atMs = 1; });
    other([](Node& n) { n.endMs = 1; });
    other([](Node& n) { n.seenMs = 1; });
    other([](Node& n) { n.endSeenMs = 1; });
    other([](Node& n) { n.work = 1; });
}
