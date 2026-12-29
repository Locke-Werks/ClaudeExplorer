// Which column a session is in, live and in replay, and when that raises an
// alert. All sessions here are made up.
#include "agent_board.h"
#include "attention_watch.h"
#include "replay_timeline.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <cstdint>
#include <string>
#include <vector>

using namespace cx::gui;

namespace {

constexpr std::int64_t kNow    = 1'797'897'600'000;
constexpr std::int64_t kMinute = 60'000;

const std::string kIdleNotice = "Claude is waiting for your input";
const std::string kPermission = "Claude needs your permission to use Bash";

AgentEvent logged(const std::string& name, std::int64_t agoMs, const std::string& agent = {})
{
    AgentEvent e;
    e.event     = name;
    e.sessionId = "s";
    e.cwd       = L"C:\\made up\\anvil";
    e.agentId   = agent;
    e.tsMs      = kNow - agoMs;
    return e;
}

AgentEvent notification(const std::string& text, std::int64_t agoMs, const std::string& agent = {})
{
    AgentEvent e = logged("Notification", agoMs, agent);
    e.detail     = text;
    return e;
}

AgentEvent call(const std::string& tool, const std::string& detail, std::int64_t agoMs,
                const std::string& text = {})
{
    AgentEvent e = logged("PreToolUse", agoMs);
    e.tool       = tool;
    e.detail     = detail;
    e.text       = text;
    return e;
}

// A live session, what the log and its files say of it, and the card of that.
struct Session {
    RegistryEntry           entry;
    std::vector<AgentEvent> events;
    SessionFiles            files;
    std::int64_t            now = kNow;

    explicit Session(const std::string& status = "idle")
    {
        entry.pid               = 4242;
        entry.sessionId         = "s";
        entry.status            = status;
        entry.statusUpdatedAtMs = kNow - 2 * kMinute;
        files.sessionId         = "s";
    }

    // A background command or a monitor, as the hooks log it and with its file.
    void task(const std::string& id, const std::string& tool, std::int64_t ttlMs = 0)
    {
        AgentEvent pre  = call(tool, "ctest", 5 * kMinute);
        pre.toolUseId   = "toolu_" + id;
        pre.ttlMs       = ttlMs;
        AgentEvent post = logged("PostToolUse", 5 * kMinute);
        post.tool       = tool;
        post.toolUseId  = pre.toolUseId;
        post.task       = id;
        events.push_back(pre);
        events.push_back(post);
        BackgroundTask t;
        t.id      = id;
        t.writing = tool != "Monitor";
        files.tasks.push_back(t);
    }

    AgentList board() const { return buildBoard({entry}, events, {files}, {}, {}, now); }
    AgentCard card() const { return board().at(0); }
};

bool awaiting(const AgentCard& c)
{
    return c.column == AgentColumn::Awaiting && !c.awaits.empty() && c.attention.empty();
}
bool needsYou(const AgentCard& c)
{
    return c.column == AgentColumn::NeedsYou && !c.attention.empty() && c.awaits.empty();
}

} // namespace

class TestBoard : public QObject {
    Q_OBJECT

private slots:
    void theCardNamesWhatRuns()
    {
        Session s;
        s.events = {logged("SubagentStart", kMinute, "a1"), logged("SubagentStart", kMinute, "a2")};
        s.task("b1", "Bash");
        s.task("b2", "Monitor", 30 * kMinute);
        s.events.push_back(
            call("ScheduleWakeup", "", 3 * kMinute, R"({"delaySeconds":1200,"reason":"x"})"));
        s.events.push_back(logged("Stop", 2 * kMinute));
        QCOMPARE(s.card().awaits, std::string("waiting on background work: 2 agents, 1 monitor, "
                                              "1 scheduled wakeup, 1 background command"));
        QVERIFY(awaiting(s.card()));
    }

    void theIdleNoticeGivesWayToRunningWork_data()
    {
        QTest::addColumn<int>("work");
        QTest::newRow("a subagent") << 0;
        QTest::newRow("a background command") << 1;
        QTest::newRow("a monitor") << 2;
    }
    void theIdleNoticeGivesWayToRunningWork()
    {
        QFETCH(int, work);
        Session s;
        if (work == 0)
            s.events = {logged("SubagentStart", 3 * kMinute, "a1")};
        else
            s.task("b1", work == 1 ? "Bash" : "Monitor", work == 1 ? 0 : 30 * kMinute);
        s.events.push_back(logged("Stop", 2 * kMinute));
        s.events.push_back(notification(kIdleNotice, kMinute));
        QVERIFY(awaiting(s.card()));

        // Over: the same notice is for the user now.
        if (work == 0)
            s.events.push_back(logged("SubagentStop", kWakeMs, "a1"));
        else if (work == 1)
            s.files.tasks[0].writing = false;
        else
            s.now += 30 * kMinute;
        QVERIFY(needsYou(s.card()));
        QVERIFY(s.card().idleNotice);
    }

    void aSessionWhoseTurnIsOverIsNotAtWork()
    {
        // Claude Code calls it busy for as long as the subagent runs.
        Session s("busy");
        s.events = {logged("SubagentStart", 20 * kMinute, "a1")};
        QCOMPARE(s.card().column, AgentColumn::Working);
        s.events.push_back(logged("Stop", 15 * kMinute));
        QVERIFY(awaiting(s.card()));
        // Woken by it.
        s.events.push_back(logged("UserPromptSubmit", kMinute));
        QCOMPARE(s.card().column, AgentColumn::Working);
    }

    void aQuestionWinsOverBackgroundWork()
    {
        Session base;
        base.task("b1", "Bash");
        base.events.push_back(logged("Stop", 2 * kMinute));
        QVERIFY(awaiting(base.card()));

        Session s      = base;
        s.entry.status = "waiting";
        QCOMPARE(s.card().column, AgentColumn::NeedsYou);
        s.entry.waitingFor = "permission prompt";
        s.events.push_back(notification(kIdleNotice, kMinute));
        QCOMPARE(s.card().attention, std::string("permission prompt"));

        s                  = base;
        s.entry.waitingFor = "input needed";   // whatever its status
        QVERIFY(needsYou(s.card()));

        s = base;   // the idle notice does not hide the question before it
        s.events.push_back(notification(kPermission, kMinute));
        s.events.push_back(notification(kIdleNotice, kMinute / 2));
        QVERIFY(needsYou(s.card()));
        QCOMPARE(s.card().attention, kPermission);

        s = base;   // a notice this does not know
        s.events.push_back(notification("Claude Code needs your input", kMinute));
        QVERIFY(needsYou(s.card()));
    }

    void aSubagentsQuestionStandsWhileItsSessionGoesOn()
    {
        Session s;
        s.task("b1", "Bash");
        s.events.push_back(logged("Stop", 2 * kMinute));
        s.events.push_back(notification(kPermission, kMinute, "a1"));
        s.events.push_back(logged("UserPromptSubmit", 30'000));
        s.events.push_back(logged("Stop", 20'000));
        QVERIFY(needsYou(s.card()));

        Session on = s;
        on.events.push_back(logged("PreToolUse", 10'000, "a1"));
        QVERIFY(awaiting(on.card()));
        Session stopped = s;
        stopped.events.push_back(call("TaskStop", "a1", 10'000));
        stopped.events.push_back(logged("Stop", 9'000));
        QVERIFY(awaiting(stopped.card()));

        Session two = s;   // the answer to one is not the answer to the other
        two.events.push_back(notification(kPermission, 15'000, "a2"));
        two.events.push_back(logged("PreToolUse", 10'000, "a2"));
        QVERIFY(needsYou(two.card()));
        two.events.push_back(logged("PreToolUse", 9'000, "a1"));
        QVERIFY(awaiting(two.card()));
    }

    void aRestartEndsWhatTheOldProcessRan()
    {
        Session s;
        s.events = {logged("SubagentStart", 4 * kMinute, "a1"),
                    call("ScheduleWakeup", "", 4 * kMinute, R"({"delaySeconds":3000})")};
        s.task("b2", "Monitor", 30 * kMinute);
        s.events.push_back(notification(kPermission, 4 * kMinute, "a1"));

        const auto after = [&](const std::string& source) {
            Session    next  = s;
            AgentEvent start = logged("SessionStart", 3 * kMinute);
            start.detail     = source;
            next.events.push_back(start);
            next.events.push_back(logged("Stop", 2 * kMinute));
            next.events.push_back(notification(kIdleNotice, kMinute));
            return next.card();
        };
        QVERIFY(after("resume").idleNotice);
        QCOMPARE(after("compact").attention, kPermission);
    }

    void compactingDoesNotStartATurn()
    {
        Session s("busy");
        s.events         = {logged("SubagentStart", 3 * kMinute, "a1"), logged("Stop", 2 * kMinute)};
        AgentEvent start = logged("SessionStart", kMinute);
        start.detail     = "compact";
        s.events.push_back(start);
        s.events.push_back(notification(kIdleNotice, 1000));
        QVERIFY(awaiting(s.card()));
    }

    void aWakeupIsKnownFromALongCall()
    {
        const std::string cut = R"({"delaySeconds":1200,"prompt":"\"delaySeconds\":1 and so on ...)";
        Session           s;
        s.events = {call("ScheduleWakeup", "", 3 * kMinute, cut), logged("Stop", 2 * kMinute)};
        QVERIFY(awaiting(s.card()));
        s.events[0].text  = R"({"prompt":"\"delaySeconds\":1200 and so on ...)";
        QCOMPARE(s.card().column, AgentColumn::Idle);
        s.events[0].ttlMs = 1'200'000;   // as cxhook logs it now
        QVERIFY(awaiting(s.card()));
    }

    void whatMayBeOverDoesNotHideTheUsersTurn_data()
    {
        QTest::addColumn<int>("which");
        const char* names[] = {"a quiet subagent", "a stopped subagent", "a stopped monitor",
                               "a monitor without an end", "a file no call explains",
                               "an interrupted turn", "a past wakeup", "a wakeup called off"};
        for (int i = 0; i < 8; ++i)
            QTest::newRow(names[i]) << i;
    }
    void whatMayBeOverDoesNotHideTheUsersTurn()
    {
        QFETCH(int, which);
        const AgentEvent stop = logged("Stop", 2 * kMinute);
        Session          s;
        switch (which) {
        case 0: s.events = {logged("SubagentStart", kAgentQuietMs + 1, "a1"), stop}; break;
        case 1:
            s.events = {logged("SubagentStart", 3 * kMinute, "a1"),
                        call("TaskStop", "a1", 3 * kMinute), stop};
            break;
        case 2:
            s.task("b2", "Monitor", 30 * kMinute);
            s.events.push_back(call("TaskStop", "b2", 3 * kMinute));
            s.events.push_back(stop);
            break;
        case 3:
            s.task("b2", "Monitor");
            s.events.push_back(stop);
            break;
        case 4:
            s.task("b1", "Bash");
            s.events = {stop};
            break;
        case 5: s.task("b1", "Bash"); break;
        case 6:
            s.events = {call("ScheduleWakeup", "", 10 * kMinute, R"({"delaySeconds":300})"), stop};
            break;
        case 7:
            s.events = {call("ScheduleWakeup", "", 4 * kMinute, R"({"delaySeconds":3000})"),
                        call("ScheduleWakeup", "", 3 * kMinute, R"({"stop":true})"), stop};
            break;
        }
        QCOMPARE(s.card().column, AgentColumn::Idle);
        s.events.push_back(notification(kIdleNotice, kMinute));
        QVERIFY(needsYou(s.card()));
        QVERIFY(s.card().idleNotice);
    }

    void theRegistrysWordForARunningCommandIsEnough()
    {
        Session s("shell");
        QCOMPARE(s.card().awaits, std::string("waiting on background work: 1 background command"));
        s.events = {logged("Stop", 2 * kMinute), notification(kIdleNotice, kMinute)};
        QVERIFY(awaiting(s.card()));
    }

    void aCommandAloneKeepsTheUserAwayForAnHourAtMost()
    {
        Session s;
        s.task("b1", "Bash");
        s.events.push_back(logged("Stop", 0));
        s.events.push_back(notification(kIdleNotice, 0));
        s.now = kNow + kCommandAwaitMs;
        QVERIFY(awaiting(s.card()));
        s.now += 1;
        QVERIFY(needsYou(s.card()));
        QCOMPARE(s.card().attention,
                 std::string("waiting for you, 1 background command still running"));
        QVERIFY(s.card().overdue);
        QVERIFY(!s.card().idleNotice);

        Session again = s;   // a new turn starts the time again
        again.events.push_back(logged("UserPromptSubmit", -kCommandAwaitMs));
        again.events.push_back(logged("Stop", -kCommandAwaitMs));
        QVERIFY(awaiting(again.card()));

        s.entry.status = "busy";   // an agent has no such limit
        s.events.insert(s.events.begin(), logged("SubagentStart", 0, "a1"));
        QCOMPARE(s.card().awaits,
                 std::string("waiting on background work: 1 agent, 1 background command"));
    }

    void aSessionWithNothingToWaitForIsIdle()
    {
        Session s;
        s.events = {logged("Stop", 2 * kMinute)};
        QCOMPARE(s.card().column, AgentColumn::Idle);
        QVERIFY(s.card().attention.empty() && s.card().awaits.empty());
    }

    // ---- alerts ----

    void backgroundWorkRaisesNoAlertAndAQuestionDoes()
    {
        AttentionWatch watch;
        QSignalSpy     alerts(&watch, &AttentionWatch::startedWaiting);

        Session s("busy");
        s.events = {logged("SubagentStart", 3 * kMinute, "a1")};
        watch.setBoard(s.board(), kNow);
        s.events.push_back(logged("Stop", 2 * kMinute));
        watch.setBoard(s.board(), kNow);
        s.events.push_back(notification(kIdleNotice, kMinute));
        watch.setBoard(s.board(), kNow);
        QCOMPARE(alerts.count(), 0);

        s.events.push_back(notification(kPermission, 1000));
        watch.setBoard(s.board(), kNow);
        QCOMPARE(alerts.count(), 1);
        watch.setBoard(s.board(), kNow + 5000);
        QCOMPARE(alerts.count(), 1);
    }

    void theEndOfTheWorkIsNoAlertWhenItWakesTheSession_data()
    {
        QTest::addColumn<bool>("agent");
        QTest::newRow("a subagent, whose end is logged") << true;
        QTest::newRow("a command, whose end nothing dates") << false;
    }
    void theEndOfTheWorkIsNoAlertWhenItWakesTheSession()
    {
        QFETCH(bool, agent);
        Session s;
        if (agent)
            s.events = {logged("SubagentStart", 3 * kMinute, "a1")};
        else
            s.task("b1", "Bash");
        s.events.push_back(logged("Stop", 2 * kMinute));
        s.events.push_back(notification(kIdleNotice, kMinute));
        const AgentList before = s.board();
        QVERIFY(awaiting(before.at(0)));

        if (agent)
            s.events.push_back(logged("SubagentStop", 0, "a1"));
        else
            s.files.tasks[0].writing = false;
        QCOMPARE(needsYou(s.card()), !agent);   // no rings either where the end is known

        Session woken = s;
        woken.events.push_back(logged("UserPromptSubmit", -500));

        AttentionWatch wakes, stays;
        QSignalSpy     none(&wakes, &AttentionWatch::startedWaiting);
        QSignalSpy     alerts(&stays, &AttentionWatch::startedWaiting);
        wakes.setBoard(before, kNow - 1000);
        wakes.setBoard(s.board(), kNow);
        wakes.setBoard(woken.board(), kNow + 500);
        wakes.setBoard(woken.board(), kNow + 60'000);
        QCOMPARE(none.count(), 0);

        // It did not wake up, so it is the user's turn.
        const auto at = [&](std::int64_t ms) {
            s.now = kNow + ms;
            stays.setBoard(s.board(), s.now);
            return alerts.count();
        };
        stays.setBoard(before, kNow - 1000);
        QCOMPARE(at(0), 0);
        QCOMPARE(at(kWakeMs - 1), 0);
        QCOMPARE(at(kWakeMs), 1);
        QCOMPARE(at(60'000), 1);
    }

    void anIdleSessionWithoutBackgroundWorkIsReportedAtOnce()
    {
        AttentionWatch watch;
        QSignalSpy     alerts(&watch, &AttentionWatch::startedWaiting);
        Session        s;
        s.events = {logged("Stop", 2 * kMinute)};
        watch.setBoard(s.board(), kNow);
        s.events.push_back(notification(kIdleNotice, kMinute));
        watch.setBoard(s.board(), kNow);
        QCOMPARE(alerts.count(), 1);
    }

    // ---- replay ----

    void theReplayAgreesWithTheCanvas()
    {
        QTemporaryDir home;
        Session       s;
        s.events = {logged("UserPromptSubmit", 10 * kMinute),
                    logged("SubagentStart", 9 * kMinute, "a1"), logged("Stop", 8 * kMinute),
                    notification(kIdleNotice, 7 * kMinute), logged("SubagentStop", 5 * kMinute, "a1"),
                    logged("UserPromptSubmit", 5 * kMinute - 300), logged("Stop", 4 * kMinute),
                    notification(kIdleNotice, 3 * kMinute)};
        ReplayTimeline replay(home.path().toStdWString());
        replay.load({s.entry}, s.events, kNow);

        const auto at = [&](std::int64_t agoMs) { return replay.boardAt(kNow - agoMs).at(0); };
        QCOMPARE(at(9 * kMinute).column, AgentColumn::Working);
        QVERIFY(awaiting(at(8 * kMinute)));
        QVERIFY(awaiting(at(6 * kMinute)));
        QCOMPARE(at(6 * kMinute).awaits, std::string("waiting on background work: 1 agent"));
        QCOMPARE(at(5 * kMinute - 1000).column, AgentColumn::Working);
        QCOMPARE(at(4 * kMinute).column, AgentColumn::Idle);
        QVERIFY(needsYou(at(kMinute)));
    }

    void theReplayKnowsAQuietSubagentThatGoesOn()
    {
        QTemporaryDir home;
        Session       s;
        s.events = {logged("SubagentStart", 20 * kMinute, "a1"), logged("Stop", 19 * kMinute),
                    notification(kIdleNotice, 18 * kMinute)};
        ReplayTimeline quiet(home.path().toStdWString());
        quiet.load({s.entry}, s.events, kNow);
        QVERIFY(needsYou(quiet.boardAt(kNow - 5 * kMinute).at(0)));

        s.events.push_back(logged("SubagentStop", 2 * kMinute, "a1"));
        ReplayTimeline goesOn(home.path().toStdWString());
        goesOn.load({s.entry}, s.events, kNow);
        QVERIFY(awaiting(goesOn.boardAt(kNow - 5 * kMinute).at(0)));
        QVERIFY(needsYou(goesOn.boardAt(kNow - kMinute).at(0)));
    }

    void theReplayJudgesAMonitorByThePlayhead()
    {
        QTemporaryDir home;
        Session       s;
        s.task("b2", "Monitor", 3 * kMinute);   // armed five minutes ago
        s.events.push_back(logged("Stop", 4 * kMinute));
        ReplayTimeline replay(home.path().toStdWString());
        replay.load({s.entry}, s.events, kNow);
        QVERIFY(awaiting(replay.boardAt(kNow - 3 * kMinute).at(0)));
        QCOMPARE(replay.boardAt(kNow - kMinute).at(0).column, AgentColumn::Idle);
    }
};

QTEST_GUILESS_MAIN(TestBoard)
#include "test_board.moc"
