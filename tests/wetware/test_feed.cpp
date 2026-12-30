// The files behind the scenes. Everything here is made up and in a temporary
// folder.
#include "check.h"
#include "claude_files.h"
#include "feed/clean_text.h"
#include "feed/hook_logs.h"
#include "feed/session_feed.h"
#include "feed/transcript_scan.h"
#include "json.h"
#include "message_finder.h"
#include "strutil.h"
#include "transcript_text.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

using namespace cx;
using namespace cx::wet;
using gui::AgentEvent;

namespace {

const std::string kA   = "a0000000-0000-4000-8000-000000000001";
const std::string kB   = "b0000000-0000-4000-8000-000000000002";
const fs::path    kCwd = L"C:\\made up\\anvil";

constexpr std::int64_t T0 = 1'797'000'000'000;

std::int64_t unixNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// A folder that goes with the test.
class Folder {
public:
    Folder()
    {
        static std::atomic<int> count{0};
        path = fs::temp_directory_path()
             / ("wetware-feed-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++count));
        fs::create_directories(path);
    }
    ~Folder()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    Folder(const Folder&)            = delete;
    Folder& operator=(const Folder&) = delete;

    fs::path path;
};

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

void write(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

void add(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::app) << text;
}

std::string quoted(const std::string& s)
{
    return json::dump(json::makeString(s));
}

std::string logLine(std::int64_t ts, const std::string& id, const std::string& event = "PreToolUse",
                    const std::string& tool = "Read", const std::string& session = kA)
{
    return R"({"ts":)" + std::to_string(ts) + R"(,"event":")" + event + R"(","session":")" + session
         + R"(","cwd":)" + quoted(narrow(kCwd.wstring())) + R"(,"tool":")" + tool
         + R"(","detail":"about )" + id + R"(","text":"all about )" + id + R"(","toolUse":")" + id + "\"}\n";
}

AgentEvent event(std::int64_t ts, const std::string& id, const std::string& what = "PreToolUse")
{
    AgentEvent e;
    e.tsMs      = ts;
    e.event     = what;
    e.sessionId = kA;
    e.toolUseId = id;
    return e;
}

std::string ids(const std::vector<AgentEvent>& log)
{
    std::string out;
    for (const AgentEvent& e : log)
        out += (e.toolUseId.empty() ? e.event : e.toolUseId) + " ";
    return out;
}

std::string stamp(std::int64_t ms)
{
    const std::time_t seconds = ms / 1000;
    std::tm           tm{};
    gmtime_s(&tm, &seconds);
    char text[40];
    std::snprintf(text, sizeof(text), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms % 1000));
    return text;
}

std::string used(const std::string& id, const std::string& tool, const std::string& input, std::int64_t atMs)
{
    return R"({"type":"assistant","timestamp":")" + stamp(atMs)
         + R"(","message":{"role":"assistant","content":[{"type":"tool_use","id":")" + id + R"(","name":")" + tool
         + R"(","input":)" + input + "}]}}\n";
}

std::string returned(const std::string& id, const std::string& text, std::int64_t atMs, bool error = false)
{
    return R"({"type":"user","timestamp":")" + stamp(atMs)
         + R"(","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":")" + id
         + R"(","is_error":)" + (error ? "true" : "false") + R"(,"content":)" + quoted(text) + "}]}}\n";
}

const std::string kTaken = R"({"success":true,"msg_id":"made-up"})";

} // namespace

// ---------------------------------------------------------------------- text

TEST(textIsCleaned)
{
    CHECK(cleanText("one\ntwo\tthree\r\n") == "one two three");
    CHECK(cleanText("\x1b[0;31mred\x1b[0m \x07" "bell\x7f") == "red bell");
    CHECK(cleanText("a\xE2\x80\xAE" "b\xE2\x81\xA6" "c") == "abc");         // turns the writing
    CHECK(cleanText("a\xC2\x85" "b") == "ab");                              // a control character of two bytes
    CHECK(cleanText("a\xFF\xC3" "b\xE4\xB8") == "ab");                      // no UTF-8
    CHECK(cleanText("a\xED\xA0\x80" "b\xC0\x80" "c") == "abc");             // a surrogate, a long zero
    CHECK(cleanText("\xC3\xA4\xE4\xB8\xAD\xF0\x9F\x8C\x8A") == "\xC3\xA4\xE4\xB8\xAD\xF0\x9F\x8C\x8A");
    CHECK(cleanText("\x1b[").empty() && cleanText("\x1b").empty() && cleanText("").empty());

    std::string longText(399, 'x');
    longText += "\xE4\xB8\xAD tail";
    CHECK(cleanText(longText) == std::string(399, 'x'));
    CHECK(cleanText(std::string(5000, 'y')).size() == kMostText);
}

TEST(toolNamesAreShort)
{
    CHECK(shortTool("mcp__some_server__report") == "report");
    CHECK(shortTool("Read") == "Read");
    CHECK(shortTool("odd__") == "odd__");
    CHECK(shortTool("") == "");
    CHECK(shortToolLine("mcp__a_b__report  some__thing") == "report  some__thing");
    CHECK(shortToolLine("Bash  ls") == "Bash  ls");
}

// ----------------------------------------------------------------- hook logs

TEST(ownLogWinsFromItsFirstLine)
{
    const std::vector<AgentEvent> other = {event(100'000, "a"), event(200'000, "b"), event(300'000, "c")};
    CHECK(ids(joinLogs(other, {})) == "a b c ");
    CHECK(ids(joinLogs({}, {event(5, "x")})) == "x ");
    CHECK(ids(joinLogs(other, {event(200'000, "b"), event(300'100, "c")})) == "a b c ");
    CHECK(ids(joinLogs(other, {event(250'000, "x")})) == "a b x ");
    CHECK(ids(joinLogs(other, {event(50'000, "x")})) == "x ");
}

TEST(theSameMomentCountsOnce)
{
    // Both hooks ran for the call b, Claude Explorer's a little sooner.
    std::vector<AgentEvent> other = {event(100'000, "a"), event(199'990, "b"), event(199'995, "", "Stop")};
    std::vector<AgentEvent> own   = {event(200'000, "b"), event(200'010, "", "Stop")};
    CHECK(ids(joinLogs(other, own)) == "a b Stop ");
    // Another moment of the same kind stays.
    other.insert(other.begin(), event(90'000, "", "Stop"));
    CHECK(ids(joinLogs(other, own)) == "Stop a b Stop ");
    // PreToolUse and PostToolUse share an id and are two things.
    other.push_back(event(199'999, "b", "PostToolUse"));
    CHECK(joinLogs(other, own).size() == 5);
}

TEST(readerFindsWhatReadEventsFinds)
{
    const Folder   dir;
    const fs::path file = dir.path / "events.jsonl";
    add(dir.path / "events.1.jsonl", logLine(T0 - 900, "r1") + logLine(T0 - 800, "r2"));
    add(file, logLine(T0 - 700, "one") + "no json\n\n[1]\n" + logLine(T0 - 500, "three") + logLine(T0 - 600, "two"));
    add(file, R"({"ts":1796999999600,"event":"PostToolUse","session":"s","cwd":"C:\\x","tool":"Bash","agent":"g","agentType":"Explore","toolUse":"four","task":"t9","ttl":77})"
              "\r\n");

    LogReader reader(file);
    const auto same = [&] {
        // The order is the one thing they differ in: BoardWatch asks for that
        // of time, and readEvents has that of the file.
        std::vector<AgentEvent> want = gui::readEvents(file);
        std::stable_sort(want.begin(), want.end(), [](const auto& a, const auto& b) { return a.tsMs < b.tsMs; });
        const std::vector<AgentEvent>& have = reader.read(T0);
        CHECK_NOTE(ids(want) == ids(have), ids(want) + "/ " + ids(have));
        for (std::size_t i = 0; i < std::min(want.size(), have.size()); ++i) {
            const AgentEvent &a = want[i], &b = have[i];
            CHECK(a.tsMs == b.tsMs && a.event == b.event && a.sessionId == b.sessionId && a.cwd == b.cwd);
            CHECK(a.tool == b.tool && a.detail == b.detail && a.text == b.text && a.agentId == b.agentId);
            CHECK(a.agentType == b.agentType && a.toolUseId == b.toolUseId && a.task == b.task && a.ttlMs == b.ttlMs);
        }
    };
    same();
    CHECK(reader.read(T0).size() == 6);

    std::uint64_t version = reader.version();
    reader.read(T0);
    CHECK(reader.version() == version);
    add(file, logLine(T0 - 300, "five"));
    same();
    CHECK(reader.version() != version);

    // Rolled: the file gets the other name, and a new one begins.
    fs::rename(file, dir.path / "events.1.jsonl");
    add(file, logLine(T0 - 200, "six"));
    same();
    CHECK(ids(reader.read(T0)).ends_with("five six "));
}

TEST(readerWaitsForTheEndOfALine)
{
    const Folder      dir;
    const fs::path    file = dir.path / "events.jsonl";
    const std::string line = logLine(T0, "late");
    LogReader         reader(file);
    CHECK(reader.read(T0).empty());
    add(file, logLine(T0 - 1, "first") + line.substr(0, 40));
    CHECK(ids(reader.read(T0)) == "first ");
    add(file, line.substr(40));
    CHECK(ids(reader.read(T0)) == "first late ");
}

TEST(oldTextIsNotKept)
{
    const Folder   dir;
    const fs::path file = dir.path / "events.jsonl";
    add(file, logLine(T0 - 3 * 3'600'000, "old") + logLine(T0 - 1000, "new"));
    LogReader   reader(file);
    const auto& log = reader.read(T0);
    CHECK(log.size() == 2 && log[0].text.empty() && !log[0].detail.empty() && !log[1].text.empty());
}

TEST(whichLogCounts)
{
    const Folder   dir;
    const fs::path own = dir.path / "own" / "events.jsonl", other = dir.path / "other" / "events.jsonl";
    const fs::path settings = dir.path / "settings.json";
    add(other, logLine(T0 - 9000, "o1") + logLine(T0 - 2000, "o2"));

    HookLogs logs(own, other, settings);
    CHECK(ids(logs.read(T0)) == "o1 o2 ");   // nobody is registered, but it is there
    CHECK(logs.hooks() == Feed::Hooks::None);

    write(settings, R"({"hooks":{"Stop":[{"hooks":[{"command":"C:/x/cxhook.exe"}]}]}})");
    CHECK(ids(logs.read(T0)) == "o1 o2 ");
    CHECK(logs.hooks() == Feed::Hooks::ClaudeExplorer);

    // Registered now, and nothing written yet.
    write(settings, R"({"hooks":{"Stop":[{"hooks":[{"command":"C:/x/cxhook.exe"},{"command":"C:/y/wethook.exe"}]}]}})");
    CHECK(ids(logs.read(T0)) == "o1 o2 ");
    CHECK(logs.hooks() == Feed::Hooks::Own);

    add(own, logLine(T0 - 1000, "x1"));
    add(other, logLine(T0 - 1003, "x1") + logLine(T0 - 500, "x2"));
    add(own, logLine(T0 - 498, "x2"));
    CHECK_NOTE(ids(logs.read(T0)) == "o1 o2 x1 x2 ", ids(logs.read(T0)));

    // Its registration gone, the old own lines do not count beside the others.
    write(settings, R"({"hooks":{"Stop":[{"hooks":[{"command":"C:/x/cxhook.exe"}]}]}, "more":1})");
    CHECK(ids(logs.read(T0)) == "o1 o2 x1 x2 ");
    CHECK(logs.hooks() == Feed::Hooks::ClaudeExplorer);

    // One path for both, as under CX_HOOK_ROOT.
    HookLogs single(own, own, settings);
    CHECK(ids(single.read(T0)) == "x1 x2 ");
    CHECK(single.hooks() == Feed::Hooks::ClaudeExplorer);
}

// --------------------------------------------------------------- transcripts

TEST(resultIsFound)
{
    const Folder   dir;
    const fs::path file = dir.path / "t.jsonl";
    add(file, used("t0", "Read", "{}", T0 - 90'000) + returned("t0", "old", T0 - 89'000));

    TranscriptScan scan;
    scan.observe(file, T0 - 10'000);
    scan.want(file, "t1", false, T0);
    CHECK(!scan.poll(T0 + 10) && scan.waiting(T0 - 1) && !scan.waiting(T0));
    CHECK(scan.find("t1") && !scan.find("t1")->hasResult && !scan.find("t2"));

    add(file, used("t1", "Read", "{}", T0));
    CHECK(!scan.poll(T0 + 20));
    const std::string line = returned("t1", "one\ntwo", T0 + 1234);
    add(file, line.substr(0, 50));
    CHECK(!scan.poll(T0 + 30));
    add(file, line.substr(50));
    CHECK(scan.poll(T0 + 1300));
    const CallRecord* r = scan.find("t1");
    CHECK(r && r->hasResult && !r->failed && r->resultMs == T0 + 1234 && !r->rows.empty());
    CHECK(!scan.waiting(0) && !scan.poll(T0 + 1400));

    // Forgotten when nobody can show it any more.
    scan.poll(T0 + TranscriptScan::kToolMs + 1);
    CHECK(!scan.find("t1"));
}

TEST(messageRecordIsFound)
{
    const Folder   dir;
    const fs::path file = dir.path / "t.jsonl";
    TranscriptScan scan;
    scan.want(file, "m1", true, T0);
    scan.want(file, "m2", true, T0);
    CHECK(!scan.poll(T0));   // no such file yet
    add(file, used("m1", "SendMessage", R"({"to":"bellows","message":"made up words"})", T0)
                  + used("m2", "SendMessage", R"({"to":"tongs","message":"others"})", T0));
    CHECK(scan.poll(T0 + 100));
    CHECK(scan.find("m1")->to == "bellows" && scan.find("m1")->words == "made up words" && !scan.find("m1")->hasResult);
    add(file, returned("m1", kTaken, T0 + 200) + returned("m2", "no such agent", T0 + 200, true));
    CHECK(scan.poll(T0 + 300));
    CHECK(scan.find("m1")->hasResult && !scan.find("m1")->failed && scan.find("m1")->words == "made up words");
    CHECK(scan.find("m2")->hasResult && scan.find("m2")->failed && scan.find("m2")->to == "tongs");
}

// ------------------------------------------------------------------ the feed

namespace {

struct Home {
    Folder    dir;
    FeedFiles files{dir.path / "own" / "agents" / "events.jsonl", dir.path / "other" / "agents" / "events.jsonl",
                    dir.path / "claude" / "settings.json"};
    Variable  claude{L"CX_CLAUDE_HOME", dir.path / "claude"};
    Variable  hooks{L"CX_HOOK_ROOT", {}};
    Variable  tmp{L"TMP", dir.path};   // where the output of background commands is

    Home()
    {
        write(files.settings, R"({"hooks":{"Stop":[{"hooks":[{"command":"C:/y/wethook.exe"}]}]}})");
        session(kA, "anvil-08");
    }
    void session(const std::string& id, const std::string& name) const
    {
        write(dir.path / "claude" / "sessions" / (id + ".json"),
              R"({"pid":)" + std::to_string(GetCurrentProcessId()) + R"(,"sessionId":")" + id + R"(","name":")" + name
                  + R"(","status":"busy","cwd":)" + quoted(narrow(kCwd.wstring())) + "}");
    }
    fs::path transcript(const std::string& id) const
    {
        return gui::senderTranscript(dir.path / "claude", kCwd, id, {});
    }
};

class Scenes {
public:
    Feed::Sink sink()
    {
        return [this](ScenePtr s) {
            const std::lock_guard lock(mutex_);
            all_.push_back(std::move(s));
            came_.notify_all();
        };
    }
    // The first scene, from the one after the last found, that is as wanted.
    ScenePtr wait(const std::function<bool(const Scene&)>& wanted, int ms = 8000)
    {
        std::unique_lock lock(mutex_);
        ScenePtr         found;
        came_.wait_for(lock, std::chrono::milliseconds(ms), [&] {
            for (; next_ < all_.size() && !found; ++next_) {
                if (wanted(*all_[next_]))
                    found = all_[next_];
            }
            return found != nullptr;
        });
        return found;
    }
    std::size_t count()
    {
        const std::lock_guard lock(mutex_);
        return all_.size();
    }

private:
    std::mutex              mutex_;
    std::condition_variable came_;
    std::vector<ScenePtr>   all_;
    std::size_t             next_ = 0;
};

const Event* told(const Scene& s, EventKind kind)
{
    const auto at = std::find_if(s.events.begin(), s.events.end(), [&](const Event& e) { return e.kind == kind; });
    return at == s.events.end() ? nullptr : &*at;
}

} // namespace

TEST(feedShowsACallAndItsResult)
{
    Home   h;
    Scenes got;
    add(h.files.ownLog, logLine(unixNowMs() - 60'000, "before"));
    add(h.transcript(kA), used("before", "Read", "{}", unixNowMs() - 60'000));
    SessionFeed feed(h.files, got.sink());

    const ScenePtr start = got.wait([](const Scene& s) { return s.sessions.size() == 1; });
    CHECK(start && start->events.empty() && start->calls.size() == 1 && start->work.empty());
    CHECK(start && start->sessions[0].name.str() == "anvil-08" && !start->sessions[0].rows.empty());
    CHECK(feed.hooks() == Feed::Hooks::Own);

    const std::int64_t at = unixNowMs();
    add(h.transcript(kA), used("c1", "Read", "{}", at));
    add(h.files.ownLog, logLine(at, "c1"));
    const ScenePtr called = got.wait([](const Scene& s) { return !s.work.empty(); });
    CHECK(called && told(*called, EventKind::CallStarts) && called->work[0].label.str() == "about c1");

    // Nothing but the transcript changes now, and no watch covers it.
    const std::int64_t back = unixNowMs();
    add(h.transcript(kA), returned("c1", "made up result", back));
    const ScenePtr result = got.wait([](const Scene& s) { return !s.work.empty() && !s.work[0].rows.empty(); }, 3500);
    CHECK(result && result->work[0].rows[0].text.str() == "made up result" && result->work[0].rows[0].atMs >= back);
    // The rows count from when they were seen, the event keeps the time of the record.
    const Event* const arrives = result ? told(*result, EventKind::ResultArrives) : nullptr;
    CHECK(arrives && arrives->atMs == back && arrives->seenMs == result->work[0].rows[0].atMs);

    h.session(kB, "bellows");
    CHECK(got.wait([](const Scene& s) { return s.sessions.size() == 2 && told(s, EventKind::SessionAppears); }));
}

TEST(feedReadsTheTranscriptsByItself)
{
    Home               h;
    Scenes             got;
    const std::int64_t before = unixNowMs() - 60'000;
    add(h.files.ownLog, logLine(before, "c0"));
    add(h.transcript(kA), used("c0", "Read", R"({"file_path":"C:\\made-up\\one.txt"})", before)
                              + returned("c0", "made up", before + 10));
    SessionFeed feed(h.files, got.sink());

    const auto done = [](const Scene& s, std::size_t count) {
        return s.nodes.size() == count && s.nodes.back().outcome == Outcome::Done;
    };
    const ScenePtr old = got.wait([&](const Scene& s) { return done(s, 1); });
    CHECK(old && old->events.empty() && old->nodes[0].endSeenMs == 0 && old->nodes[0].endMs == before + 10);

    // A call that takes longer than its box stays, or one without a line in the log:
    // only the transcript grows.
    Sleep(300);
    const std::int64_t at = unixNowMs();
    add(h.transcript(kA), used("c1", "Read", R"({"file_path":"C:\\made-up\\two.txt"})", at));
    const ScenePtr called = got.wait([](const Scene& s) { return s.nodes.size() == 2; }, 2500);
    CHECK(called && called->nodes[1].outcome == Outcome::Running && called->nodes[1].seenMs >= at);
    add(h.transcript(kA), returned("c1", "made up", unixNowMs()));
    const ScenePtr back = got.wait([&](const Scene& s) { return done(s, 2); }, 2500);
    CHECK(back && back->nodes[1].endSeenMs != 0 && told(*back, EventKind::ResultArrives));
    CHECK(back && back->nodes[1].object.str() == "two.txt");
}

TEST(feedIsStillWhenNothingChanges)
{
    Home   h;
    Scenes got;
    add(h.transcript(kA), used("c0", "Read", "{}", unixNowMs() - 60'000));
    SessionFeed feed(h.files, got.sink());
    CHECK(got.wait([](const Scene& s) { return s.nodes.size() == 1; }));
    Sleep(500);
    const std::size_t count = got.count();
    Sleep(3000);
    CHECK_NOTE(got.count() == count, std::to_string(got.count() - count));
}

TEST(feedShowsAMessage)
{
    Home h;
    h.session(kB, "bellows");
    Scenes      got;
    SessionFeed feed(h.files, got.sink());
    CHECK(got.wait([](const Scene& s) { return s.sessions.size() == 2; }));

    const std::int64_t at = unixNowMs();
    add(h.transcript(kA), used("m1", "SendMessage", R"({"to":"bellows","message":"made up words"})", at));
    add(h.files.ownLog, logLine(at, "m1", "PreToolUse", "SendMessage"));
    const ScenePtr charged = got.wait([](const Scene& s) { return told(s, EventKind::MessageCharges); });
    CHECK(charged && charged->messages.empty());

    add(h.transcript(kA), returned("m1", kTaken, unixNowMs()));
    const ScenePtr sent = got.wait([](const Scene& s) { return !s.messages.empty(); });
    CHECK(sent && sent->messages[0].words.str() == "made up words");
    CHECK(sent && told(*sent, EventKind::MessageLaunches) && told(*sent, EventKind::MessageLands));
    CHECK(sent && charged
          && told(*sent, EventKind::MessageLaunches)->subject == told(*charged, EventKind::MessageCharges)->subject);
}

TEST(feedRefusedMessageFails)
{
    Home h;
    h.session(kB, "bellows");
    Scenes      got;
    SessionFeed feed(h.files, got.sink());
    CHECK(got.wait([](const Scene& s) { return s.sessions.size() == 2; }));
    const std::int64_t at = unixNowMs();
    add(h.transcript(kA), used("m1", "SendMessage", R"({"to":"bellows","message":"made up"})", at)
                              + returned("m1", "refused", at + 1, true));
    add(h.files.ownLog, logLine(at, "m1", "PreToolUse", "SendMessage"));
    const ScenePtr failed = got.wait([](const Scene& s) { return told(s, EventKind::MessageFails); });
    CHECK(failed && failed->messages.empty());
}

TEST(feedPausesAndResumes)
{
    Home        h;
    Scenes      got;
    SessionFeed feed(h.files, got.sink());
    CHECK(got.wait([](const Scene& s) { return s.sessions.size() == 1; }));

    feed.setWatched(false);
    CHECK(got.wait([](const Scene& s) { return s.events.empty(); }, 1000));
    add(h.files.ownLog, logLine(unixNowMs(), "unseen"));
    const ScenePtr unseen = got.wait([](const Scene& s) { return s.calls.size() == 1; });
    CHECK(unseen && unseen->events.empty() && unseen->work[0].life.bornMs == 0);

    const std::int64_t back = unixNowMs();
    feed.setWatched(true);
    const ScenePtr resumed = got.wait([&](const Scene& s) { return s.quietBeforeMs >= back; }, 1000);
    CHECK(resumed && resumed->events.empty() && resumed->calls.size() == 1);
    Sleep(20);
    add(h.files.ownLog, logLine(unixNowMs(), "seen"));
    const ScenePtr seen = got.wait([](const Scene& s) { return s.calls.size() == 2; });
    CHECK(seen && seen->events.size() == 1);
}

TEST(feedEndsAtOnceAndForGood)
{
    Home   h;
    Scenes got;
    for (int i = 0; i < 5; ++i) {
        SessionFeed feed(h.files, got.sink());
        Sleep(static_cast<DWORD>(i * 15));
    }
    std::int64_t took = 0;
    {
        SessionFeed feed(h.files, got.sink());
        CHECK(got.wait([](const Scene& s) { return s.sessions.size() == 1; }));
        took = unixNowMs();
    }
    CHECK(unixNowMs() - took < 1500);
    const std::size_t count = got.count();
    add(h.files.ownLog, logLine(unixNowMs(), "late"));
    Sleep(400);
    CHECK(got.count() == count);
}
