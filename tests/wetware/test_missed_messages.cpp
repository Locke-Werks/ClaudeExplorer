// Messages delivered while nobody could see the picture: they fly when somebody
// can again, and are told apart from live ones. Everything here is made up.
#include "check.h"
#include "claude_files.h"
#include "draw/core.h"
#include "draw/motion.h"
#include "feed/scene_keeper.h"
#include "feed/session_feed.h"
#include "json.h"
#include "scenes.h"
#include "strutil.h"
#include "transcript_text.h"

#include <windows.h>

#include <algorithm>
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

namespace {

constexpr std::int64_t T0   = 1'797'000'000'000;
constexpr std::int64_t kMin = 60'000;

constexpr std::int64_t kWait = SceneKeeper::kPastWaitMs;
constexpr std::int64_t kGap  = SceneKeeper::kPastGapMs;

gui::AgentCard card(const std::string& id)
{
    gui::AgentCard c;
    c.sessionId      = id;
    c.name           = "name of " + id;
    c.cwd            = fs::path(L"C:\\made-up\\folder-" + std::wstring(id.begin(), id.end()));
    c.column         = gui::AgentColumn::Working;
    c.live           = true;
    c.startedAtMs    = T0 - 1000;
    c.lastActivityMs = T0 - 500;
    return c;
}

// A keeper with sessions a, b and c, watched since T0.
struct World {
    SceneKeeper keeper;
    Reading     r;

    World()
    {
        r.board = {card("a"), card("b"), card("c")};
        at(T0);
    }
    Scene at(std::int64_t ms)
    {
        r.nowMs = ms;
        Scene s = keeper.update(r);
        r.log.clear();
        r.messages.clear();
        return s;
    }
    Scene setWatched(bool watched, std::int64_t ms)
    {
        r.watched = watched;
        return at(ms);
    }
    void deliver(const std::string& id, std::int64_t ms, const std::string& from = "a", const std::string& to = "b")
    {
        r.messages.push_back({id, from, to, ms});
        r.sends[id] = {Send::Way::Away, 0, "words of " + id};
    }
};

const Message* find(const Scene& s, const std::string& id)
{
    const Key  key = keyOf("message:" + id);
    const auto at  = std::find_if(s.messages.begin(), s.messages.end(), [&](const Message& m) { return m.key == key; });
    return at == s.messages.end() ? nullptr : &*at;
}

bool isPast(const Scene& s, const std::string& id, std::int64_t startsMs)
{
    const Message* m = find(s, id);
    return m && m->past && m->seenMs == startsMs;
}

bool isQuiet(const Scene& s, const std::string& id)
{
    const Message* m = find(s, id);
    return m && !m->past && m->seenMs == 0;
}

int pasts(const Scene& s)
{
    return static_cast<int>(std::count_if(s.messages.begin(), s.messages.end(), [](const Message& m) { return m.past; }));
}

} // namespace

// ----------------------------------------------------------------- the keeper

TEST(missedMessageFliesOnReturn)
{
    World w;
    w.setWatched(false, T0 + 1000);
    w.deliver("m", T0 + 2000);
    CHECK(isQuiet(w.at(T0 + 2100), "m"));

    const std::int64_t back = T0 + 10 * kMin;
    const Scene        s    = w.setWatched(true, back);
    CHECK(isPast(s, "m", back + kWait));
    CHECK(s.messages[0].atMs == T0 + 2000);
    CHECK(s.events.empty());   // it does not happen now
}

TEST(pastMessageSaysWhenItWas)
{
    World w;
    w.setWatched(false, T0 + 1000);
    w.deliver("m", T0 + 2000);
    w.r.messages.push_back({"silent", "a", "b", T0 + 3000});
    w.at(T0 + 3100);
    const Scene s = w.setWatched(true, T0 + 5 * kMin);

    const std::time_t at = (T0 + 2000) / 1000;
    std::tm           local{};
    localtime_s(&local, &at);
    char time[16];
    std::strftime(time, sizeof time, "%H:%M", &local);
    CHECK(find(s, "m")->words.str() == std::string("earlier ") + time + "  words of m");
    CHECK(find(s, "silent")->words.str().starts_with("earlier ") && find(s, "silent")->words.str().size() == 13);
}

TEST(pastMessagesComeInOrderAndOneAfterTheOther)
{
    World w;
    w.setWatched(false, T0 + 1000);
    // Not read in the order of time.
    w.deliver("m2", T0 + 3000, "b", "c");
    w.at(T0 + 3100);
    w.deliver("m1", T0 + 2000);
    w.deliver("m3", T0 + 4000, "c", "a");
    w.at(T0 + 4100);
    const std::int64_t back = T0 + kMin;
    const Scene        s    = w.setWatched(true, back);
    CHECK(isPast(s, "m1", back + kWait));
    CHECK(isPast(s, "m2", back + kWait + kGap));
    CHECK(isPast(s, "m3", back + kWait + 2 * kGap));
}

TEST(onlyTheNewestFlyWhenThereAreMany)
{
    World      w;
    const int  most = static_cast<int>(SceneKeeper::kPastMost);
    const auto id   = [](int i) { return "m" + std::to_string(i); };
    w.setWatched(false, T0 + 1000);
    for (int i = 0; i < most + 3; ++i)
        w.deliver(id(i), T0 + 2000 + i * 100);
    const std::int64_t back = T0 + kMin;
    const Scene        s    = w.setWatched(true, back);
    CHECK(pasts(s) == most);
    for (int i = 0; i < 3; ++i)
        CHECK(isQuiet(s, id(i)));
    for (int i = 0; i < most; ++i)
        CHECK(isPast(s, id(3 + i), back + kWait + i * kGap));

    // One that is confirmed late does not add to the number.
    w.deliver("late", T0 + 1500);
    CHECK(pasts(w.at(back + 100)) == most);
    CHECK(isQuiet(w.at(back + 200), "late"));
}

TEST(onlyTheLastHourFlies)
{
    World w;
    w.setWatched(false, T0 + 1000);
    w.deliver("old", T0 + 2000);
    w.deliver("edge", T0 + 10 * kMin);
    w.deliver("new", T0 + 20 * kMin);
    w.at(T0 + 21 * kMin);

    // The hour of "edge" would end before its flight does.
    const std::int64_t back = T0 + 70 * kMin - 1000;
    const Scene        s    = w.setWatched(true, back);
    CHECK(!find(s, "old"));
    CHECK(isQuiet(s, "edge"));
    CHECK(isPast(s, "new", back + kWait));
}

TEST(pastMessageFliesOnce)
{
    World w;
    w.setWatched(false, T0 + 1000);
    w.deliver("m", T0 + 2000);
    w.at(T0 + 2100);
    const std::int64_t back = T0 + kMin;
    w.setWatched(true, back);
    CHECK(isPast(w.at(back + 60'000), "m", back + kWait));   // the same start, long over

    w.setWatched(false, back + 70'000);
    CHECK(isPast(w.setWatched(true, back + 80'000), "m", back + kWait));
}

TEST(seenLiveMessageDoesNotFlyAgain)
{
    World w;
    w.deliver("m", T0 + 900);
    CHECK(find(w.at(T0 + 1000), "m")->seenMs == T0 + 1000);
    w.setWatched(false, T0 + 1000 + kFlyMs);
    const Scene s = w.setWatched(true, T0 + kMin);
    CHECK(!find(s, "m")->past && find(s, "m")->seenMs == T0 + 1000);
}

TEST(cutOffFlightCountsAsMissed)
{
    World w;
    w.deliver("m", T0 + 900);
    w.at(T0 + 1000);
    CHECK(isQuiet(w.setWatched(false, T0 + 1500), "m"));
    CHECK(isPast(w.setWatched(true, T0 + kMin), "m", T0 + kMin + kWait));
}

TEST(interruptedReplayGoesOn)
{
    World w;
    w.setWatched(false, T0 + 1000);
    w.deliver("m1", T0 + 2000);
    w.deliver("m2", T0 + 3000);
    w.at(T0 + 3100);
    const std::int64_t back = T0 + kMin;
    w.setWatched(true, back);
    w.setWatched(false, back + kWait + kFlyMs + 100);   // m1 has landed, m2 has not begun
    const std::int64_t again = back + kMin;
    const Scene        s     = w.setWatched(true, again);
    CHECK(isPast(s, "m1", back + kWait));
    CHECK(isPast(s, "m2", again + kWait));
}

TEST(liveMessageDoesNotWaitForTheReplay)
{
    World w;
    w.setWatched(false, T0 + 1000);
    w.deliver("m1", T0 + 2000);
    w.deliver("m2", T0 + 3000);
    w.at(T0 + 3100);
    const std::int64_t back = T0 + kMin;
    w.setWatched(true, back);

    const std::int64_t now = back + kWait + 300;   // m1 is in the air
    w.deliver("live", now - 50, "b", "c");
    const Scene s = w.at(now);
    CHECK(!find(s, "live")->past && find(s, "live")->seenMs == now);
    CHECK(find(s, "live")->words.str() == "words of live");
    CHECK(s.events.size() == 2);
    CHECK(isPast(s, "m1", back + kWait) && isPast(s, "m2", back + kWait + kGap));

    // Its light is what it would be alone.
    const std::vector<Beat> all = beats(s, now + 100);
    CHECK(roomOf(all, find(s, "live")->key) == 1);
    CHECK(roomOf(all, find(s, "m1")->key) == kPastRoom);
}

TEST(lateConfirmationTakesItsPlaceInTheOrder)
{
    World w;
    w.setWatched(false, T0 + 1000);
    w.deliver("m1", T0 + 2000);
    w.deliver("m3", T0 + 4000);
    w.at(T0 + 4100);
    const std::int64_t back = T0 + kMin;
    w.setWatched(true, back);
    w.deliver("m2", T0 + 3000);
    const Scene s = w.at(back + kWait + 100);   // m1 has begun
    CHECK(isPast(s, "m1", back + kWait));
    CHECK(isPast(s, "m2", back + kWait + kGap));
    CHECK(isPast(s, "m3", back + kWait + 2 * kGap));
}

TEST(messageOfAGoneSessionIsLeftOut)
{
    World w;
    w.setWatched(false, T0 + 1000);
    w.deliver("gone", T0 + 2000, "a", "c");
    w.deliver("here", T0 + 3000);
    w.at(T0 + 3100);
    w.r.board = {card("a"), card("b")};
    w.at(T0 + 10'000);
    const Scene s = w.setWatched(true, T0 + kMin);
    CHECK(!find(s, "gone"));
    CHECK(isPast(s, "here", T0 + kMin + kWait));
}

TEST(startReplaysNothing)
{
    SceneKeeper keeper;
    Reading     r;
    r.board    = {card("a"), card("b")};
    r.nowMs    = T0;
    r.messages = {{"m1", "a", "b", T0 - 5000}};
    CHECK(isQuiet(keeper.update(r), "m1"));
    r.nowMs    = T0 + 500;
    r.messages = {{"m2", "a", "b", T0 - 3000}};
    const Scene s = keeper.update(r);
    CHECK(isQuiet(s, "m1") && isQuiet(s, "m2"));
}

// ---------------------------------------------------------------- the drawing

TEST(pastFlightHasFullLightAndKeepsItsAge)
{
    const Scene    s      = check::withPast(check::madeUp(5), 0, 2);
    const Key      key    = keyOf("past-message");
    const Message* m      = nullptr;
    for (const Message& x : s.messages)
        if (x.key == key)
            m = &x;
    CHECK(m && m->past);

    Canvas       g{};
    const Layout layout;
    Style        style;
    const Look   look{};
    const auto   flight = [&](std::int64_t now) {
        Frame                     f{look, g, s, layout, now, 0, 100, 100, style};
        const std::vector<Flight> all = flightsOf(f);
        const auto at = std::find_if(all.begin(), all.end(), [&](const Flight& q) {
            return s.messages[static_cast<std::size_t>(q.index)].key == key;
        });
        // One that flies stands behind all others.
        CHECK(at == all.end() || !at->flies || at + 1 == all.end());
        return at == all.end() ? Flight{-1} : *at;
    };
    CHECK(flight(m->seenMs - 1).index == -1);   // it waits
    const Flight air = flight(m->seenMs + 1000);
    CHECK(air.flies && air.age == 1000 && air.old == m->seenMs + 1000 - m->atMs);
    const Flight over = flight(m->seenMs + 10'000);
    CHECK(over.index >= 0 && !over.flies && over.old > kWarmMs);

    CHECK(roomOf(beats(s, m->seenMs + 1000), key) == kPastRoom);
}

// ------------------------------------------------------------------- the feed

namespace {

const std::string kA   = "a0000000-0000-4000-8000-000000000001";
const std::string kB   = "b0000000-0000-4000-8000-000000000002";
const fs::path    kCwd = L"C:\\made up\\anvil";

std::int64_t unixNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string isoTime(std::int64_t ms)
{
    const std::time_t at = ms / 1000;
    std::tm           utc{};
    gmtime_s(&utc, &at);
    char day[32], out[40];
    std::strftime(day, sizeof day, "%Y-%m-%dT%H:%M:%S", &utc);
    std::snprintf(out, sizeof out, "%s.%03dZ", day, static_cast<int>(ms % 1000));
    return out;
}

void add(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::app) << text;
}

// Two sessions in a temporary folder that goes with the test.
struct Home {
    fs::path  dir = fs::temp_directory_path() / ("wetware-missed-" + std::to_string(GetCurrentProcessId()));
    FeedFiles files{dir / "own" / "agents" / "events.jsonl", dir / "other" / "agents" / "events.jsonl",
                    dir / "claude" / "settings.json"};

    Home()
    {
        SetEnvironmentVariableW(L"CX_CLAUDE_HOME", (dir / "claude").c_str());
        SetEnvironmentVariableW(L"CX_HOOK_ROOT", nullptr);
        add(files.settings, R"({"hooks":{"Stop":[{"hooks":[{"command":"C:/y/wethook.exe"}]}]}})");
        for (const auto& [id, name] : {std::pair{kA, "anvil-08"}, std::pair{kB, "bellows"}})
            add(dir / "claude" / "sessions" / (id + ".json"),
                R"({"pid":)" + std::to_string(GetCurrentProcessId()) + R"(,"sessionId":")" + id + R"(","name":")"
                    + name + R"(","status":"busy","cwd":)" + json::dump(json::makeString(narrow(kCwd.wstring())))
                    + "}");
    }
    ~Home()
    {
        SetEnvironmentVariableW(L"CX_CLAUDE_HOME", nullptr);
        std::error_code ec;
        fs::remove_all(dir, ec);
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
    ScenePtr wait(const std::function<bool(const Scene&)>& wanted)
    {
        std::unique_lock lock(mutex_);
        ScenePtr         found;
        came_.wait_for(lock, std::chrono::seconds(8), [&] {
            for (; next_ < all_.size() && !found; ++next_)
                if (wanted(*all_[next_]))
                    found = all_[next_];
            return found != nullptr;
        });
        return found;
    }

private:
    std::mutex              mutex_;
    std::condition_variable came_;
    std::vector<ScenePtr>   all_;
    std::size_t             next_ = 0;
};

} // namespace

TEST(feedShowsAMissedMessage)
{
    Home        h;
    Scenes      got;
    SessionFeed feed(h.files, got.sink());
    CHECK(got.wait([](const Scene& s) { return s.sessions.size() == 2; }));

    feed.setWatched(false);
    const std::int64_t at         = unixNowMs();
    const fs::path     transcript = gui::senderTranscript(h.dir / "claude", kCwd, kA, {});
    add(transcript,
        R"({"type":"assistant","timestamp":")" + isoTime(at)
            + R"(","message":{"role":"assistant","content":[{"type":"tool_use","id":"m1","name":"SendMessage","input":{"to":"bellows","message":"made up words"}}]}})"
            + "\n");
    add(h.files.ownLog, R"({"ts":)" + std::to_string(at) + R"(,"event":"PreToolUse","session":")" + kA + R"(","cwd":)"
                            + json::dump(json::makeString(narrow(kCwd.wstring())))
                            + R"(,"tool":"SendMessage","detail":"bellows","text":"made up words","toolUse":"m1"})" + "\n");
    add(transcript,
        R"({"type":"user","timestamp":")" + isoTime(at + 5)
            + R"(","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"m1","is_error":false,"content":)"
            + json::dump(json::makeString(R"({"success":true,"msg_id":"made-up"})")) + "}]}}\n");
    const ScenePtr unseen = got.wait([](const Scene& s) { return !s.messages.empty(); });
    CHECK(unseen && unseen->messages[0].seenMs == 0 && !unseen->messages[0].past);

    const std::int64_t back = unixNowMs();
    feed.setWatched(true);
    const ScenePtr shown = got.wait([](const Scene& s) { return !s.messages.empty() && s.messages[0].past; });
    CHECK(shown && shown->messages[0].seenMs >= back + kWait);
    CHECK(shown && shown->messages[0].words.str().ends_with("  made up words"));
}
