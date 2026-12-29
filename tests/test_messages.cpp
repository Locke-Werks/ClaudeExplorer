// How a message between two sessions is recognised, live and in replay. The
// sessions, their names and their transcripts are all made up.
#include "claude_files.h"
#include "message_finder.h"
#include "replay_timeline.h"

#include <QDateTime>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace cx::gui;

namespace {

const std::string kA = "a0000000-0000-4000-8000-000000000001";
const std::string kB = "b0000000-0000-4000-8000-000000000002";
const std::string kC = "c0000000-0000-4000-8000-000000000003";
const std::string kD = "d0000000-0000-4000-8000-000000000004";
const fs::path    kCwd = L"C:\\made up\\projects";

// Something long after a result, as a picture is.
const std::string kPicture = R"({"type":"user","x":")" + std::string(3'000'000, 'x') + "\"}";

const std::string kTaken = R"({"success":true,"message":"x","msg_id":"11111111-1111-4111-8111-111111111111"})";

std::string quoted(const std::string& s) { return cx::json::dump(cx::json::makeString(s)); }

std::string pipeOf(const std::string& id) { return "\\\\.\\pipe\\LOCAL\\cc-msg-" + id.substr(0, 8); }

struct Rig {
    QTemporaryDir              dir;
    fs::path                   home = dir.path().toStdWString();
    MessageFinder              finder{home};
    std::int64_t               now = 1'797'897'600'000;
    std::vector<RegistryEntry> registry;
    std::vector<AgentEvent>    log;
    int                        calls = 0;

    Rig()
    {
        session(kA, "anvil-08");
        session(kB, "bellows [new]");
        session(kC, "crucible");
        look();   // what was before is history
    }

    void session(const std::string& id, const std::string& name)
    {
        RegistryEntry e;
        e.sessionId   = id;
        e.name        = name;
        e.cwd         = kCwd;
        e.status      = "busy";
        e.nameSinceMs = now - 3'600'000;
        e.inbox       = pipeOf(id);
        registry.push_back(e);

        // Replay knows a session by what it has logged.
        AgentEvent prompt;
        prompt.event     = "UserPromptSubmit";
        prompt.sessionId = id;
        prompt.cwd       = kCwd;
        prompt.tsMs      = now - 1000;
        log.push_back(prompt);
    }

    AgentList board() const { return buildBoard(registry, log, {}, {}, {}, now); }

    void write(const std::string& from, const std::string& agent, const std::string& line) const
    {
        const fs::path file = senderTranscript(home, kCwd, from, agent);
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary | std::ios::app) << line << "\n";
    }

    // What the hook logs, and the transcript has, before the call runs.
    std::string send(const std::string& from, const std::string& to, const std::string& agent = {})
    {
        AgentEvent e;
        e.event     = "PreToolUse";
        e.tool      = "SendMessage";
        e.sessionId = from;
        e.agentId   = agent;
        e.cwd       = L"C:\\made up\\projects\\elsewhere";   // it changed its folder since
        e.tsMs      = now;
        e.toolUseId = "toolu_" + std::to_string(++calls);
        log.push_back(e);
        write(from, agent,
              R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":")" + e.toolUseId
                  + R"(","name":"SendMessage","input":{"to":)" + quoted(to) + R"(,"message":"x"}}]}})");
        return e.toolUseId;
    }

    void result(const std::string& from, const std::string& id, const std::string& text,
                const std::string& more = {}, const std::string& agent = {},
                const std::string& around = {})
    {
        const std::string at = QDateTime::fromMSecsSinceEpoch(now, QTimeZone::UTC)
                                   .toString(Qt::ISODateWithMs).toStdString();
        write(from, agent,
              R"({"type":"user","timestamp":")" + at + "\"" + around
                  + R"(,"message":{"content":[{"type":"tool_result","tool_use_id":")" + id + "\"" + more
                  + R"(,"content":[{"type":"text","text":)" + quoted(text) + "}]}]}}");
    }

    void sent(const std::string& from, const std::string& to) { result(from, send(from, to), kTaken); }

    MessageLook               look() { return finder.look(log, registry, board(), now); }
    std::vector<AgentMessage> found() { return look().messages; }
};

bool is(const std::vector<AgentMessage>& all, const std::string& from, const std::string& to)
{
    return all.size() == 1 && all[0].from == from && all[0].to == to && !all[0].id.empty();
}

// One record of the registry, under the process that runs this test.
fs::path writeRegistry(const fs::path& home)
{
    const fs::path sessions = home / "sessions";
    fs::create_directories(sessions);
    std::ofstream(sessions / "1.json")
        << R"({"pid":)" << QCoreApplication::applicationPid() << R"(,"sessionId":")" << kA
        << R"(","name":"anvil-08","nameSince":5,"messagingSocketPath":)" << quoted(pipeOf(kA)) << "}";
    return sessions;
}

} // namespace

class TestMessages : public QObject {
    Q_OBJECT

private slots:
    void aMessageCountsOnceItsResultIsThere()
    {
        Rig               r;
        const std::string id = r.send(kA, "crucible");
        MessageLook       l  = r.look();
        QVERIFY(l.messages.empty());
        QVERIFY(l.pending);
        r.now += 700;
        r.result(kA, id, kTaken);
        l = r.look();
        QVERIFY(is(l.messages, kA, kC));
        QCOMPARE(l.messages[0].atMs, r.now);
        QVERIFY(!l.pending);
        QVERIFY(r.found().empty());
    }

    void anyTwoSessionsCan()
    {
        Rig                                    r;
        const std::vector<std::string>         ids{kA, kB, kC};
        for (const std::string& from : ids) {
            for (const std::string& to : ids) {
                if (from == to)
                    continue;
                r.sent(from, "uds:" + pipeOf(to));
                QVERIFY(is(r.found(), from, to));
            }
        }
    }

    void theRecipientIsFoundByNameReferenceInboxOrId()
    {
        Rig r;
        for (const std::string& to : {std::string("crucible"), std::string(" crucible "),
                                      std::string("crucible [83c80b]"), "uds:" + pipeOf(kC), kC}) {
            r.sent(kA, to);
            QVERIFY2(is(r.found(), kA, kC), to.c_str());
        }
        r.sent(kA, "bellows [new]");   // brackets of its own
        QVERIFY(is(r.found(), kA, kB));
    }

    void nothingIsDrawnWhenTheRecipientIsNotCertain()
    {
        Rig r;
        r.session(kD, "crucible");
        for (const std::string& to : {std::string("crucible"), std::string("crucible [83c80b]"),
                                      std::string("Crucible"), std::string("cruc"), std::string("nobody"),
                                      std::string("uds:\\\\.\\pipe\\LOCAL\\cc-msg-gone"), std::string()}) {
            r.sent(kA, to);
            const MessageLook l = r.look();
            QVERIFY2(l.messages.empty(), to.c_str());
            QVERIFY(!l.pending);
        }
        r.sent(kA, "uds:" + pipeOf(kD));   // that one is certain
        QVERIFY(is(r.found(), kA, kD));
    }

    void aNameTakenAfterTheCallIsNotTheRecipients()
    {
        Rig r;
        r.registry[2].nameSinceMs = r.now + 1;
        r.sent(kA, "crucible");
        QVERIFY(r.found().empty());
    }

    void aCallThatDidNotDeliverIsNoMessage()
    {
        Rig r;
        r.result(kA, r.send(kA, "crucible"), "No such agent", R"(,"is_error":true)");
        r.result(kA, r.send(kA, "crucible"), kTaken, R"(,"is_error":true)");
        r.result(kA, r.send(kA, "crucible"), R"({"success":false,"message":"x"})");
        r.result(kA, r.send(kA, "crucible"), "Not JSON at all");
        // To a subagent that has the name of a session.
        r.result(kA, r.send(kA, "crucible"), R"({"success":true,"message":"x","pin":{"id":"a1"}})");
        // To a session on another machine that has the name of one here.
        r.result(kA, r.send(kA, "crucible"), kTaken, {}, {},
                 R"(,"toolUseResult":{"success":true,"sentToSession":"session_x"})");
        r.sent(kA, "anvil-08");   // to itself
        const MessageLook l = r.look();
        QVERIFY(l.messages.empty());
        QVERIFY(!l.pending);
    }

    void aResultQuotedInAnotherRecordProvesNothing()
    {
        Rig               r;
        const std::string id = r.send(kA, "crucible");
        r.write(kA, {}, R"({"type":"api-request-blob","message":{"content":[{"type":"tool_result","tool_use_id":")"
                            + id + R"(","content":)" + quoted(kTaken) + "}]}}");
        QVERIFY(r.look().pending);
    }

    void aCallThatWaitsForPermissionIsShownWhenItIsAllowed()
    {
        Rig               r;
        const std::string id = r.send(kA, "crucible");
        QVERIFY(r.look().pending);
        r.now += MessageFinder::kHurryMs + 1;
        QVERIFY(!r.look().pending);
        r.now += 120'000;
        r.result(kA, id, kTaken);
        QVERIFY(is(r.found(), kA, kC));
    }

    void aResultFarBehindTheEndIsStillFound()
    {
        Rig r;
        r.sent(kA, "crucible");
        r.write(kA, {}, kPicture);
        QVERIFY(is(r.found(), kA, kC));

        const std::string id = r.send(kA, "crucible");
        QVERIFY(r.look().pending);
        r.result(kA, id, kTaken);
        r.write(kA, {}, kPicture);
        QVERIFY(is(r.found(), kA, kC));
    }

    void aSubagentSpeaksForItsSession()
    {
        Rig r;
        r.result(kA, r.send(kA, "crucible", "a1"), kTaken, {}, "a1");
        QVERIFY(is(r.found(), kA, kC));
        r.result(kA, r.send(kA, "main", "a1"), R"({"success":true,"message":"x"})", {}, "a1");
        QVERIFY(r.found().empty());
    }

    void bothEndsHaveToBeOnTheBoard()
    {
        Rig r;
        r.sent(kA, "crucible");
        const RegistryEntry gone = r.registry.back();
        AgentList           board = r.board();
        for (AgentCard& c : board) {
            if (c.sessionId == kC)
                c.column = AgentColumn::Done;
        }
        QVERIFY(r.finder.look(r.log, r.registry, board, r.now).messages.empty());
        QVERIFY(r.found().empty());   // nor does it turn up later
    }

    void whatIsOldIsNotNews()
    {
        Rig r;
        r.now -= 1;
        r.sent(kA, "crucible");   // before the first look
        r.now += 1;
        QVERIFY(r.found().empty());

        r.sent(kA, "crucible");
        r.now += MessageFinder::kFreshMs + 1;   // the computer slept
        QVERIFY(r.found().empty());
    }

    void aBurstIsCutToItsNewestInOrder()
    {
        Rig r;
        for (std::size_t i = 0; i < MessageFinder::kMost + 5; ++i)
            r.sent(kA, i % 2 ? "crucible" : "uds:" + pipeOf(kB));
        const auto all = r.found();
        QCOMPARE(all.size(), MessageFinder::kMost);
        QCOMPARE(all.back().id, "toolu_" + std::to_string(r.calls));
        QVERIFY(r.found().empty());
    }

    void theRegistryHasNameAndInbox()
    {
        Rig        r;
        const auto read = readRegistry(writeRegistry(r.home));
        QCOMPARE(read.size(), std::size_t(1));
        QCOMPARE(read[0].nameSinceMs, std::int64_t(5));
        QCOMPARE(read[0].inbox, pipeOf(kA));
    }

    // ---- replay ----

    void theReplayShowsTheSameMessages()
    {
        Rig                r;
        const std::int64_t start = r.now;
        r.sent(kA, "crucible");
        r.now += 60'000;
        const std::string slow = r.send(kB, "uds:" + pipeOf(kA));
        r.now += 5'000;
        r.result(kB, slow, kTaken);
        r.now += 60'000;
        r.result(kA, r.send(kA, "crucible"), R"({"success":false,"message":"x"})");
        r.sent(kA, "crucible [83c80b]");   // whoever else had the name may be gone
        r.now += 60'000;

        ReplayTimeline replay(r.home);
        replay.load(r.registry, r.log, r.now);
        QVERIFY(is(replay.messagesBetween(start - 1, start), kA, kC));
        QVERIFY(replay.messagesBetween(start, start + 64'999).empty());
        QVERIFY(is(replay.messagesBetween(start + 60'000, start + 65'000), kB, kA));
        QCOMPARE(replay.messagesBetween(start - 1, r.now).size(), std::size_t(2));
    }

    void theReplayDoesNotGuessWhoHadAName()
    {
        Rig                r;
        const std::int64_t start = r.now;
        r.sent(kA, "crucible");
        r.now += 60'000;

        ReplayTimeline             replay(r.home);
        std::vector<RegistryEntry> registry = r.registry;
        registry[2].nameSinceMs             = start + 1;   // took it later
        replay.load(registry, r.log, r.now);
        QVERIFY(replay.messagesBetween(start - 1, r.now).empty());
        registry[2].nameSinceMs = 0;   // nobody knows when
        replay.load(registry, r.log, r.now);
        QVERIFY(replay.messagesBetween(start - 1, r.now).empty());
        registry.pop_back();   // closed
        replay.load(registry, r.log, r.now);
        QVERIFY(replay.messagesBetween(start - 1, r.now).empty());
        replay.load(r.registry, r.log, r.now);
        QVERIFY(is(replay.messagesBetween(start - 1, r.now), kA, kC));
    }
};

QTEST_GUILESS_MAIN(TestMessages)
#include "test_messages.moc"
