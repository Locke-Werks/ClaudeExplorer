// What cx_sessions offers to every app that shows sessions: whose a logged call
// is, the words in a transcript, conflicts, and the watch that reads it all.
// Everything here is made up and in a temporary folder.
#include "agent_board.h"
#include "board_watch.h"
#include "board_watcher.h"
#include "claude_files.h"
#include "conflict_edges.h"
#include "message_finder.h"
#include "strutil.h"
#include "transcript_text.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace cx::gui;

namespace {

const std::string kA   = "a0000000-0000-4000-8000-000000000001";
const std::string kB   = "b0000000-0000-4000-8000-000000000002";
const fs::path    kCwd = L"C:\\made up\\anvil";

constexpr std::int64_t kNow    = 1'797'897'600'000;
constexpr std::int64_t kMinute = 60'000;

// Well below the five seconds after which the watch looks without being woken.
constexpr int kWokenMs = 3500;

std::string quoted(const std::string& s) { return cx::json::dump(cx::json::makeString(s)); }

void append(const fs::path& file, const std::string& line)
{
    fs::create_directories(file.parent_path());
    // A program that looks at every new file can have it open for itself.
    for (int tries = 0; tries < 100; ++tries) {
        if (std::ofstream out(file, std::ios::binary | std::ios::app); out << line << "\n" << std::flush)
            return;
        qInfo("could not write to %s, error %lu", file.filename().string().c_str(), GetLastError());
        QThread::msleep(20);
    }
    qFatal("a made-up file cannot be written");
}

// An environment variable for as long as this lives.
class Variable {
public:
    Variable(const wchar_t* name, const fs::path& value) : name_(name)
    {
        const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
        if (n > 0) {
            before_.resize(n);
            before_.resize(GetEnvironmentVariableW(name, before_.data(), n));
        }
        SetEnvironmentVariableW(name, value.empty() ? nullptr : value.c_str());
    }
    ~Variable() { SetEnvironmentVariableW(name_, before_.empty() ? nullptr : before_.c_str()); }

    Variable(const Variable&)            = delete;
    Variable& operator=(const Variable&) = delete;

private:
    const wchar_t* name_;
    std::wstring   before_;
};

AgentEvent call(const std::string& id, std::int64_t tsMs, const std::string& agent = {})
{
    AgentEvent e;
    e.event     = "PreToolUse";
    e.tool      = "Bash";
    e.detail    = "ctest";
    e.sessionId = kA;
    e.agentId   = agent;
    e.toolUseId = id;
    e.tsMs      = tsMs;
    return e;
}

std::string logLine(const std::string& id, std::int64_t tsMs, const std::string& tool = "Bash")
{
    return R"({"ts":)" + std::to_string(tsMs) + R"(,"event":"PreToolUse","session":")" + kA
         + R"(","cwd":)" + quoted(cx::narrow(kCwd.wstring())) + R"(,"tool":")" + tool
         + R"(","detail":"ctest","toolUse":")" + id + "\"}";
}

// ---- transcripts ----

std::string said(const std::string& text)
{
    return R"({"type":"assistant","message":{"content":[{"type":"text","text":)" + quoted(text) + "}]}}";
}

std::string used(const std::string& id, const std::string& tool, const std::string& input)
{
    return R"({"type":"assistant","message":{"content":[{"type":"tool_use","id":")" + id
         + R"(","name":")" + tool + R"(","input":)" + input + "}]}}";
}

std::string returned(const std::string& id, const std::string& content)
{
    return R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":")" + id
         + R"(","content":)" + content + "}]}}";
}

std::vector<std::string> texts(const std::vector<OutputLine>& rows)
{
    std::vector<std::string> out;
    for (const OutputLine& r : rows)
        out.push_back(r.text);
    return out;
}

using Lines = std::vector<std::string>;

// ---- conflicts ----

FileWrite wrote(const fs::path& file, std::int64_t agoMs)
{
    FileWrite w;
    w.name = cx::narrow(file.filename().wstring());
    w.key  = cx::toLower(cx::narrow(file.generic_wstring()));
    w.tsMs = kNow - agoMs;
    return w;
}

AgentCard working(const std::string& id, std::vector<FileWrite> writes)
{
    AgentCard c;
    c.sessionId = id;
    c.column    = AgentColumn::Working;
    c.writes    = std::move(writes);
    return c;
}

// ---- the watch ----

// A Claude Code folder with one live session, which is this process.
struct Home {
    QTemporaryDir dir;
    fs::path      root = dir.path().toStdWString();
    fs::path      own  = root / "own" / "agents" / "events.jsonl";
    fs::path      other = root / "other" / "agents" / "events.jsonl";
    Variable      home{L"CX_CLAUDE_HOME", root / "claude"};
    Variable      tmp{L"TMP", root};   // where the output of background commands is

    Home() { session(kA, "anvil-08"); }

    void session(const std::string& id, const std::string& name) const
    {
        append(root / "claude" / "sessions" / (id + ".json"),
               R"({"pid":)" + std::to_string(QCoreApplication::applicationPid())
                   + R"(,"sessionId":")" + id + R"(","name":")" + name + R"(","status":"busy","cwd":)"
                   + quoted(cx::narrow(kCwd.wstring())) + "}");
    }
};

// Everything a watch has reported.
class Reports {
public:
    BoardWatch::Callback callback()
    {
        return [this](BoardWatch::Update&& u) {
            const std::lock_guard lock(mutex_);
            all_.push_back(std::move(u));
            changed_.notify_all();
        };
    }

    // Whether one so far, or one to come in time, is what is wanted.
    bool wait(const std::function<bool(const BoardWatch::Update&)>& wanted, int ms = kWokenMs)
    {
        std::unique_lock lock(mutex_);
        const bool       came = changed_.wait_for(lock, std::chrono::milliseconds(ms), [&] {
            return std::any_of(all_.begin(), all_.end(), wanted);
        });
        for (std::size_t i = 0; !came && i < all_.size(); ++i) {
            const BoardWatch::Update& u = all_[i];
            qInfo("update %zu at %lld: %zu sessions, %zu events, the last from %lld, %zu calls", i,
                  static_cast<long long>(u.nowMs), u.registry.size(), u.events.size(),
                  static_cast<long long>(u.events.empty() ? 0 : u.events.back().tsMs), u.calls.size());
        }
        return came;
    }

    std::size_t count()
    {
        const std::lock_guard lock(mutex_);
        return all_.size();
    }

    std::size_t callsWith(const std::string& id)
    {
        const std::lock_guard lock(mutex_);
        std::size_t           n = 0;
        for (const BoardWatch::Update& u : all_)
            n += static_cast<std::size_t>(std::count_if(
                u.calls.begin(), u.calls.end(), [&](const LoggedCall& c) { return c.id == id; }));
        return n;
    }

private:
    std::mutex                      mutex_;
    std::condition_variable         changed_;
    std::vector<BoardWatch::Update> all_;
};

bool any(const BoardWatch::Update&) { return true; }

} // namespace

class TestSessions : public QObject {
    Q_OBJECT

private slots:
    // ---- calls ----

    void aLoggedCallSaysWhoseItIs()
    {
        const std::vector<AgentEvent> log = {call("t1", kNow - 1), call("t2", kNow, "agent7")};
        std::int64_t                  mark = kNow - 1;
        std::set<std::string>         at;
        const auto                    calls = takeNewCalls(log, mark, at);
        QCOMPARE(calls.size(), std::size_t(2));
        QCOMPARE(calls[0].id, std::string("t1"));
        QCOMPARE(calls[0].sessionId, kA);
        QVERIFY(calls[0].agentId.empty());
        QCOMPARE(calls[1].agentId, std::string("agent7"));
        QCOMPARE(calls[1].text, std::string("ctest"));
    }

    void callsSinceIsWhatCameAfterInOrder()
    {
        AgentEvent done = call("t2", kNow);
        done.event      = "PostToolUse";
        const std::vector<AgentEvent> log = {call("old", kNow - kMinute), call("edge", kNow - 10),
                                             call("t3", kNow), done, call("t2", kNow - 5)};
        const auto calls = callsSince(log, kNow - 10);
        QCOMPARE(calls.size(), std::size_t(2));
        QCOMPARE(calls[0].id, std::string("t2"));
        QCOMPARE(calls[1].id, std::string("t3"));
    }

    void eachAppHasItsLog()
    {
        const Variable none(L"CX_HOOK_ROOT", {});
        QCOMPARE(eventLogPath(L"Anvil"),
                 cf::localAppData() / "Anvil" / "agents" / "events.jsonl");
        QCOMPARE(eventLogPath(), eventLogPath(L"ClaudeExplorer"));
        const Variable moved(L"CX_HOOK_ROOT", L"C:\\made up");
        const fs::path there = fs::path(L"C:\\made up") / "agents" / "events.jsonl";
        QCOMPARE(eventLogPath(), there);
        QCOMPARE(eventLogPath(L"Anvil"), there);
    }

    // ---- transcripts ----

    void theTailHasAsManyLinesAsAsked()
    {
        QTemporaryDir  dir;
        const fs::path file = fs::path(dir.path().toStdWString()) / L"\u00e4mboss \u4e2d.jsonl";
        for (int i = 1; i <= 30; ++i)
            append(file, said("line " + std::to_string(i)));
        append(file, used("t1", "Bash", R"({"command":"ctest"})"));
        append(file, returned("t1", quoted("all passed\nin 3 s")));

        const auto three = transcriptTail(file, 3);
        QCOMPARE(three.size(), std::size_t(3));
        QCOMPARE(three[0].text, std::string("line 30"));
        QCOMPARE(three[1].tone, OutputLine::Tone::Command);
        QCOMPARE(three[2].text, std::string("  all passed"));
        QCOMPARE(three[2].tone, OutputLine::Tone::Quiet);
        const auto twenty = transcriptTail(file, 20);
        QCOMPARE(twenty.size(), std::size_t(20));
        QCOMPARE(twenty[0].text, std::string("line 13"));
        QCOMPARE(transcriptTail(file, 100).size(), std::size_t(32));

        append(file, said("more"));
        QCOMPARE(transcriptTail(file, 3)[2].text, std::string("more"));
        QVERIFY(transcriptTail(file, 0).empty());
        QVERIFY(transcriptTail(dir.path().toStdWString() + L"/none.jsonl", 3).empty());
    }

    void theTagsAroundATurnAreNotShown()
    {
        const std::string note = "<task-notification>\n<task-id>b1</task-id>\n<summary>Monitor event: "
                                 "\"lamps\"</summary>\n<event>7 lit</event>\n</task-notification>";
        QCOMPARE(promptLine(note), std::string("Monitor event: \"lamps\""));
        // As the hook logs it: joined to one line and cut.
        QCOMPARE(promptLine("<task-notification> <task-id>b1</task-id> <summary>Lamps lit</summary> <ev..."),
                 std::string("Lamps lit"));
        QCOMPARE(promptLine("<task-notification> <task-id>b1</task-id> <summary>Lamps li</su..."),
                 std::string("Lamps li"));
        QVERIFY(promptLine("<task-notification> <task-id>b1</ta...").empty());
        QVERIFY(promptLine("<task-notification> <task-...").empty());
        QCOMPARE(promptLine("<cross-session-message from=\"a\">\nTwo lamps\n</cross-session-message>"),
                 std::string("Two lamps"));
        QCOMPARE(promptLine("<system-reminder>\nnot for people\n</system-reminder>\n\n  Light it"),
                 std::string("Light it"));
        QVERIFY(promptLine("<system-reminder>\nnot for people\n</system-reminder>").empty());

        // What a person wrote stays as it is, with tags of its own too.
        for (const char* own : {"<div>why is this red</div>", "<status>is odd</status>", "a < b",
                                "what does <task-notification> mean", "<", "why </summary>"})
            QCOMPARE(promptLine(own), std::string(own));

        QTemporaryDir  dir;
        const fs::path file = fs::path(dir.path().toStdWString()) / L"tags.jsonl";
        append(file, said("<b>said</b> <summary>"));
        append(file, R"({"type":"user","message":{"content":)" + quoted(note) + "}}");
        append(file, R"({"type":"user","message":{"content":[{"type":"text","text":)" + quoted(note)
                         + "}]}}");
        append(file, R"({"type":"user","message":{"content":)"
                         + quoted("<system-reminder>\nnot for people\n</system-reminder>") + "}}");
        append(file, used("t1", "mcp__lamp_shop__count", R"({"after":7})"));
        append(file, used("t2", "Lamps", "{}"));
        QCOMPARE(texts(transcriptTail(file, 9)),
                 (Lines{"<b>said</b> <summary>", "Monitor event: \"lamps\"", "7 lit", "> count",
                        "> Lamps"}));
    }

    void blankAndRepeatedLinesAreNotShown()
    {
        QTemporaryDir     dir;
        const fs::path    file = fs::path(dir.path().toStdWString()) / L"repeats.jsonl";
        const std::string note = R"({"type":"user","message":{"content":)"
                                 + quoted("<task-notification>\n<summary>Monitor event: \"lamps\""
                                          "</summary>\n</task-notification>")
                                 + "}}";
        const auto result = [](const char* text) {
            return R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1","content":)"
                   + quoted(text) + "}]}}";
        };
        append(file, note);
        append(file, said("."));
        append(file, note);
        append(file, result(""));
        append(file, note);
        append(file, said("Two lamps"));
        append(file, result("  "));
        append(file, said("..."));
        append(file, note);
        append(file, result("Two lamps"));
        QCOMPARE(texts(transcriptTail(file, 9)),
                 (Lines{"Monitor event: \"lamps\"", "Two lamps", "Monitor event: \"lamps\"",
                        "  Two lamps"}));
    }

    void aSessionsTranscriptIsInItsProject()
    {
        const Variable home(L"CX_CLAUDE_HOME", L"C:\\made up\\claude");
        QCOMPARE(sessionTranscript(kA, kCwd), fs::path(L"C:\\made up\\claude") / "projects"
                                                  / "C--made-up-anvil" / (kA + ".jsonl"));
        QVERIFY(sessionTranscript({}, kCwd).empty());
        QVERIFY(sessionTranscript(kA, {}).empty());
    }

    void theWordsOfAMessageAreWhole()
    {
        const std::string words = "first line\nsecond \"line\" " + std::string(5000, 'x');
        const std::string transcript =
            used("t1", "SendMessage", R"({"to":"bellows","message":)" + quoted(words) + "}") + "\n"
            + used("t2", "SendMessage", R"({"to":"bellows","message":"not asked for"})") + "\n"
            + used("t3", "SendMessage", R"({"to":"bellows","message":{"type":"shutdown_request"}})") + "\n"
            + used("t4", "Bash", R"({"command":"x","message":"not a message"})") + "\n"
            + returned("t1", quoted("sent")) + "\n{half a li";
        const auto found = messageWords(transcript, {"t1", "t3", "t4", "t5"});
        QCOMPARE(found.size(), std::size_t(1));
        QCOMPARE(found.at("t1"), words);
    }

    void aResultIsTheEndOfWhatCameBack()
    {
        const std::string transcript =
            used("t1", "Bash", R"({"command":"ctest"})") + "\n"
            + returned("t1", quoted("one\ntwo\r\n\n\x1b[32mthree\x1b[0m\n")) + "\n"
            + returned("t2", R"([{"type":"text","text":"a\nb"},{"type":"image"},{"type":"text","text":"c"}])")
            + "\n" + returned("t3", R"([{"type":"image"}])") + "\n"
            + used("t4", "Bash", R"({"command":"still runs"})") + "\n" + returned("t5", quoted("x"));
        const auto found = toolResults(transcript, {"t1", "t2", "t3", "t4"}, 2);
        QCOMPARE(found.size(), std::size_t(3));
        QCOMPARE(texts(found.at("t1")), (Lines{"two", "three"}));
        QCOMPARE(texts(found.at("t2")), (Lines{"b", "c"}));
        QVERIFY(found.at("t3").empty());
    }

    // ---- conflicts ----

    void aSharedTreeHasItsFoldersName()
    {
        QTemporaryDir  dir;
        const fs::path root  = fs::path(dir.path().toStdWString());
        const fs::path anvil = root / "Anvil Works";
        const fs::path forge = root / "Forge";
        fs::create_directories(anvil / ".git");
        fs::create_directories(anvil / "src");
        fs::create_directories(forge / ".git");

        const AgentCard a = working(kA, {wrote(anvil / "src" / "Horn.cpp", 2 * kMinute),
                                         wrote(forge / "Coal.cpp", 5 * kMinute)});
        auto edges = findConflicts({a, working(kB, {wrote(anvil / "Face.cpp", kMinute)})}, kNow);
        QCOMPARE(edges.size(), std::size_t(1));
        QCOMPARE(edges[0].kind, ConflictKind::SharedTree);
        QCOMPARE(edges[0].tree, std::string("Anvil Works"));
        QVERIFY(edges[0].name.empty());   // which the viewer would draw

        // Both trees, and the other one is where the last write was.
        edges = findConflicts({a, working(kB, {wrote(anvil / "Face.cpp", 3 * kMinute),
                                               wrote(forge / "Air.cpp", kMinute)})}, kNow);
        QCOMPARE(edges.size(), std::size_t(1));
        QCOMPARE(edges[0].tree, std::string("Forge"));

        edges = findConflicts({a, working(kB, {wrote(anvil / "src" / "Horn.cpp", kMinute)})}, kNow);
        QCOMPARE(edges.size(), std::size_t(1));
        QCOMPARE(edges[0].kind, ConflictKind::Collision);
        QCOMPARE(edges[0].name, std::string("Horn.cpp"));
        QVERIFY(edges[0].tree.empty());
    }

    // ---- the watch ----

    void aCommandRunsWhileItsOutputIsOpenForWriting()
    {
        QTemporaryDir  dir;
        const fs::path file = fs::path(dir.path().toStdWString()) / "b1.output";
        append(file, "one line");
        QVERIFY(!cf::writerHoldsOpen(file));

        const auto open = [&](DWORD access, DWORD share) {
            return CreateFileW(file.c_str(), access, share, nullptr, OPEN_EXISTING, 0, nullptr);
        };
        constexpr DWORD kAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

        // Another app that shows the sessions reads the same file.
        const HANDLE reader = open(GENERIC_READ, kAll);
        QVERIFY(reader != INVALID_HANDLE_VALUE);
        QVERIFY(!cf::writerHoldsOpen(file));

        const HANDLE writer = open(FILE_APPEND_DATA, kAll);
        QVERIFY(writer != INVALID_HANDLE_VALUE);
        QVERIFY(cf::writerHoldsOpen(file));
        CloseHandle(writer);
        QVERIFY(!cf::writerHoldsOpen(file));
        CloseHandle(reader);

        // Claude Explorer up to 1.5.0 asks by opening it for itself alone, which
        // lasts a moment.
        std::atomic<bool> stop = false;
        std::thread       other([&] {
            while (!stop) {
                if (const HANDLE h = open(GENERIC_READ, 0); h != INVALID_HANDLE_VALUE)
                    CloseHandle(h);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        int wrong = 0;
        for (int i = 0; i < 300; ++i)
            wrong += cf::writerHoldsOpen(file);
        stop = true;
        other.join();
        QCOMPARE(wrong, 0);
    }

    void aCommandThatHasExitedDoesNotRun()
    {
        BackgroundTask t;
        t.kind    = TaskKind::Shell;
        t.writing = true;
        t.tail    = "42 of 60";
        QVERIFY(t.live(kNow));
        t.tail = "[exited with code 0]";
        QVERIFY(!t.live(kNow));
    }

    void theWatchReportsWhatIsLoggedAtOnce()
    {
        Home               h;
        const std::int64_t before = QDateTime::currentMSecsSinceEpoch() - kMinute;
        append(h.own.parent_path() / "events.1.jsonl", logLine("rolled", before - 1));
        append(h.own, logLine("old", before));

        Reports    got;
        BoardWatch watch({h.own, {}, {}}, got.callback());
        watch.start();
        QVERIFY(got.wait([&](const BoardWatch::Update& u) {
            return u.nowMs > before && u.registry.size() == 1 && u.events.size() == 2
                && u.board.size() == 1 && u.board[0].name == "anvil-08" && u.calls.empty();
        }));

        append(h.own, logLine("new", QDateTime::currentMSecsSinceEpoch()));
        QVERIFY(got.wait([](const BoardWatch::Update& u) {
            return u.calls.size() == 1 && u.calls[0].id == "new" && u.calls[0].sessionId == kA
                && u.events.size() == 3;
        }));
        h.session(kB, "bellows");
        QVERIFY(got.wait([](const BoardWatch::Update& u) { return u.registry.size() == 2; }));

        watch.shutdown();
        const std::size_t count = got.count();
        append(h.own, logLine("late", QDateTime::currentMSecsSinceEpoch()));
        QTest::qWait(700);
        QCOMPARE(got.count(), count);
        QCOMPARE(got.callsWith("new"), std::size_t(1));
        QCOMPARE(got.callsWith("old") + got.callsWith("rolled"), std::size_t(0));

        // It goes on after a restart, with what is new from then on.
        QTest::qWait(5);
        watch.start();
        QVERIFY(got.wait([](const BoardWatch::Update& u) { return u.events.size() == 4; }));
        QCOMPARE(got.callsWith("late"), std::size_t(0));
    }

    void theWatchFindsAMessage()
    {
        Home h;
        h.session(kB, "bellows");
        Reports    got;
        BoardWatch watch({h.own, {}, {}}, got.callback());
        watch.start();
        QVERIFY(got.wait(any));

        const fs::path transcript = sessionTranscript(kA, kCwd);
        append(transcript, used("t1", "SendMessage", R"({"to":")" + kB + R"(","message":"hot iron"})"));
        append(h.own, logLine("t1", QDateTime::currentMSecsSinceEpoch(), "SendMessage"));
        QVERIFY(got.wait([](const BoardWatch::Update& u) { return !u.calls.empty(); }));
        // No watch covers this file. The call that is under way is why it looks.
        append(transcript, returned("t1", quoted(R"({"success":true,"msg_id":"m"})")));

        std::string id;
        QVERIFY(got.wait([&](const BoardWatch::Update& u) {
            if (u.messages.size() != 1 || u.messages[0].from != kA || u.messages[0].to != kB)
                return false;
            id = u.messages[0].id;
            return true;
        }));
        QCOMPARE(messageWords(cf::readShared(transcript, 1 << 20), {id}).at(id), std::string("hot iron"));
    }

    void theWatchMakesOnlyItsOwnFolder()
    {
        Home       h;
        Reports    got;
        BoardWatch watch({h.own, h.other, {}}, got.callback());
        watch.start();
        QVERIFY(got.wait(any));
        QVERIFY(fs::is_directory(h.own.parent_path()));
        QVERIFY(!fs::exists(h.root / "other"));
    }

    void theSecondLogWakesTheWatchAndIsReadByTheApp()
    {
        Home h;
        append(h.other, logLine("first", 1));
        append(h.own, logLine("not read", 1));
        Reports                   got;
        std::atomic<std::int64_t> asked = 0;
        BoardWatch watch({h.own, h.other,
                          [&](std::int64_t nowMs) {
                              asked = nowMs;
                              return readEvents(h.other);
                          }},
                         got.callback());
        watch.start();
        QVERIFY(got.wait([](const BoardWatch::Update& u) {
            return u.events.size() == 1 && u.events[0].toolUseId == "first";
        }));
        QVERIFY(asked > kMinute);
        append(h.other, logLine("second", QDateTime::currentMSecsSinceEpoch()));
        QVERIFY(got.wait([](const BoardWatch::Update& u) {
            return u.calls.size() == 1 && u.calls[0].id == "second";
        }));

        // The other app is uninstalled, and nothing holds on to its folder.
        fs::remove_all(h.root / "other");
        QTRY_VERIFY(!fs::exists(h.root / "other"));
        append(h.own, logLine("x", 1));
        QVERIFY(got.wait([](const BoardWatch::Update& u) { return u.events.empty(); }));
        QVERIFY(!fs::exists(h.root / "other"));
    }

    void theWatchStopsAtOnce()
    {
        Home       h;
        Reports    got;
        BoardWatch watch({h.own, {}, {}}, got.callback());
        watch.start();
        QVERIFY(got.wait(any));
        QElapsedTimer t;
        t.start();
        watch.shutdown();
        watch.shutdown();
        QVERIFY(t.elapsed() < 1500);
    }

    void theViewersWatcherPassesItOnInItsOwnThread()
    {
        Home           h;
        const Variable root(L"CX_HOOK_ROOT", h.root / "own");
        BoardWatcher   watcher;
        QThread* const here = QThread::currentThread();
        QStringList    order;
        std::string    name, called;
        connect(&watcher, &BoardWatcher::boardReady, this, [&](const AgentList& board) {
            QCOMPARE(QThread::currentThread(), here);
            order << QStringLiteral("board");
            name = board.empty() ? std::string() : board[0].name;
        }, Qt::DirectConnection);
        connect(&watcher, &BoardWatcher::toolCallsLogged, this, [&](const std::vector<LoggedCall>& calls) {
            QCOMPARE(QThread::currentThread(), here);
            order << QStringLiteral("calls");
            called = calls.at(0).id;
        }, Qt::DirectConnection);

        watcher.start();
        QTRY_COMPARE_WITH_TIMEOUT(name, std::string("anvil-08"), kWokenMs);
        QVERIFY(!order.contains(QStringLiteral("calls")));
        append(h.own, logLine("t1", QDateTime::currentMSecsSinceEpoch()));
        QTRY_COMPARE_WITH_TIMEOUT(called, std::string("t1"), kWokenMs);
        QCOMPARE(order.at(order.indexOf(QStringLiteral("calls")) - 1), QStringLiteral("board"));
    }
};

QTEST_GUILESS_MAIN(TestSessions)
#include "test_sessions.moc"
