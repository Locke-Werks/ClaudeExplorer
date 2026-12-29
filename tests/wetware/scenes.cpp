#include "scenes.h"

#include "json.h"
#include "scene/text_maker.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <unordered_map>

namespace cx::check {

namespace {

using wet::Scene;
using wet::State;
using wet::Text;
using wet::Tone;
using wet::WorkKind;

constexpr std::int64_t kSecond = 1000;
constexpr std::int64_t kMinute = 60 * kSecond;
constexpr std::int64_t kHour   = 60 * kMinute;
constexpr int          kMost   = 14;

Text text(const std::string& s)
{
    return wet::TextMaker::make(s);
}

// Everything that varies hangs on this and on nothing else, so a scene is the
// same on every run and machine.
std::uint64_t mixed(std::uint64_t x)
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return x;
}

std::size_t pick(std::uint64_t seed, std::size_t count)
{
    return static_cast<std::size_t>(mixed(seed + 0x9E3779B97F4A7C15ULL) % count);
}

struct MadeSession {
    const char*  name;
    const char*  folder;
    const char*  prompt;
    State        state;
    int          calls;        // in the last hour
    int          agents;
    int          tools;
    int          shells;
    int          monitors;
    int          tasks;
    int          rows;
    std::int64_t tokens;       // 0 when unknown
    std::int64_t limit;
    std::int64_t quietFor;     // since its last call
    bool         background;
};

// The first is the one with the most of everything, and each state is there
// once there are four.
constexpr std::array<MadeSession, kMost> kSessions{{
    {"Rebuild the tide table importer for all harbours", "tide-tables",
     "Read the old importer first, then rewrite it so that a broken line costs only that line",
     State::Working, 296, 8, 3, 1, 1, 20, 10, 241'000, 1'000'000, 1200, false},
    {"Lighthouse keeper", "lighthouse",
     "Which of the two lamp schedules should win?",
     State::NeedsYou, 42, 0, 0, 0, 0, 5, 8, 172'000, 200'000, 8600, false},
    {"Vogelzählung Großer Müggelforst", "vogelzählung",
     "Bitte prüfe die Übersetzung der Artenliste, auch die Umlaute",
     State::Awaiting, 118, 2, 0, 1, 1, 0, 9, 96'000, 200'000, 90 * kSecond, false},
    {"kiln", "kiln",
     "Thanks, that is all for now",
     State::Idle, 7, 0, 0, 0, 0, 0, 4, 31'000, 200'000, 38 * kMinute, false},
    {"Orchard planner", "orchard-planner-with-a-rather-long-folder-name-for-a-label",
     "Lay the rows out so that no two trees of one kind stand side by side",
     State::Working, 164, 3, 2, 0, 0, 7, 10, 388'000, 1'000'000, 2600, false},
    {"潮汐表の書き直し", "shiomi",
     "潮汐表を読みやすく書き直してください",
     State::Working, 73, 1, 1, 0, 0, 0, 7, 58'000, 200'000, 4800, false},
    {"Paint shop 🎨 color mixer", "paint-shop",
     "Make the 🎨 button mix two colors and not three",
     State::Working, 91, 0, 2, 1, 0, 4, 10, 129'000, 200'000, 900, false},
    {"nightly-snail-census", "snail-census",
     "Count the snails",
     State::Working, 212, 2, 1, 0, 1, 0, 10, 0, 0, 7200, true},
    {"Marble run", "marble-run",
     "Let the blue marble arrive first",
     State::NeedsYou, 19, 1, 0, 1, 0, 3, 6, 187'000, 200'000, 12 * kMinute, false},
    {"Teapot catalogue, second edition, with drawings of every single lid", "teapots",
     "Sort the lids by the shape of their knob",
     State::Idle, 0, 0, 0, 0, 0, 0, 3, 12'000, 200'000, 3 * kHour, false},
    {"Kite weather", "kite-weather",
     "Warn me two hours before the wind drops",
     State::Working, 55, 1, 1, 0, 0, 0, 8, 77'000, 200'000, 15 * kSecond, false},
    {"moss", "moss",
     "",
     State::Idle, 3, 0, 0, 0, 0, 0, 0, 0, 0, 51 * kMinute, false},
    {"Clockwork heron", "clockwork-heron",
     "The left wing is one tooth behind the right one, find out why",
     State::Awaiting, 134, 3, 0, 0, 1, 6, 9, 204'000, 1'000'000, 3 * kMinute, false},
    {"Bakery rota", "bakery-rota",
     "Nobody bakes on two nights in a row",
     State::Working, 28, 1, 2, 0, 0, 9, 9, 44'000, 200'000, 3300, false},
}};

struct MadeCall {
    const char* tool;
    const char* text;
};

constexpr std::array<MadeCall, 18> kCalls{{
    {"Bash", "cmake --build out/harbour --config Release --target tide_tables"},
    {"Read", "C:\\made-up\\harbours\\northern-coast\\stations\\2031\\readings-by-quarter-hour.csv"},
    {"Edit", "C:\\made-up\\harbours\\src\\importer\\line_reader.cpp"},
    {"Grep", "highWater|lowWater in src/importer"},
    {"Glob", "**/*.tide"},
    {"Write", "C:\\made-up\\lamp\\schedule_winter.toml"},
    {"PowerShell", "Get-ChildItem lamps -Filter *.lamp | Measure-Object"},
    {"Bash", "ctest --test-dir out/harbour --output-on-failure -R import"},
    {"WebFetch", "https://tides.example/format/version-3"},
    {"Agent", "Check the harbour names"},
    {"Read", "Müggelforst/zählung/höckerschwäne.md"},
    {"report", "{\"step\":\"rows checked\",\"count\":4100}"},
    {"Bash", "git diff --stat"},
    {"Edit", "teapots/lids/round_knob.svg"},
    {"Bash", "python tools/count_snails.py --garden=north --garden=south --until=sunrise --verbose"},
    {"Read", "資料/潮汐/一覧.txt"},
    {"SendMessage", "The station list is final, you can build on it"},
    {"TaskUpdate", "7 completed"},
}};

constexpr std::array<const char*, 12> kProse{
    "The reader stops at the first empty field, so every line after it is lost.",
    "I will keep the old format readable and write only the new one.",
    "Two stations share one name. The harbour code tells them apart.",
    "Das Verzeichnis enthält jetzt alle Höhlenbrüter, auch die späten.",
    "All 212 checks pass.",
    "",
    "The wing hits the stop because the spring is wound one turn too far.",
    "表の見出しを短くしました。",
    "That leaves the lids without a knob, which get a page of their own.",
    "Done 🎨 and the third color is gone.",
    "The path is C:\\made-up\\harbours\\northern-coast\\stations\\2031\\corrections\\by-hand\\readings-that-were-entered-twice-and-then-removed-again.csv",
    "Next is the winter schedule.",
};

constexpr std::array<const char*, 10> kResults{
    "  412 lines read, 3 skipped",
    "  [100%] Built target tide_tables",
    "  100% tests passed, 0 tests failed out of 212",
    "",
    "  src/importer/line_reader.cpp:88: highWater = parse(field[3]);",
    "  The file has been updated.",
    "  north 1204  south 977  hedge 31",
    "  schedule_winter.toml  schedule_summer.toml  schedule_storm.toml",
    "  Höckerschwan 14, Zaunkönig 3, Eisvogel 1",
    "  2 files changed, 41 insertions(+), 17 deletions(-)",
};

struct MadeAgent {
    const char* type;
    const char* task;
};

constexpr std::array<MadeAgent, 8> kAgents{{
    {"Explore", "Find every place that reads a tide file"},
    {"general-purpose", "Check the harbour names against the station list"},
    {"reviewer", "Read the new line reader and look for lines it would lose without saying so"},
    {"test-writer", "Write tests for the empty field"},
    {"Explore", "Zähle die Dateien mit Umlauten"},
    {"general-purpose", "Compare the 2030 and 2031 tables"},
    {"Plan", "Order of the steps"},
    {"general-purpose", "Collect the corrections that were made by hand"},
}};

struct MadeTodo {
    const char* text;
    int         depth;
};

constexpr std::array<MadeTodo, 20> kTodos{{
    {"Read the old importer", 0},
    {"List the fields that are used", 1},
    {"Write down what a broken line looks like", 1},
    {"New line reader", 0},
    {"Quoted fields", 1},
    {"Empty fields", 1},
    {"Fields with a comma inside quotes inside a comment", 2},
    {"Station names with umlauts", 1},
    {"Rewrite the table writer so that the columns of all harbours have the same order", 0},
    {"Compare with the tables of the year before", 1},
    {"Explain each difference", 2},
    {"Corrections that were entered by hand", 0},
    {"Ask who made the correction of the third of March", 1},
    {"Speed", 0},
    {"Measure the old one", 1},
    {"Measure the new one", 1},
    {"Tests", 0},
    {"One test for each kind of broken line", 1},
    {"潮汐表の例", 1},
    {"Remove the old importer", 0},
}};

wet::Row row(const std::string& s, Tone tone)
{
    return {text(s), tone};
}

std::vector<wet::Row> terminalRows(std::uint64_t seed, int count)
{
    std::vector<wet::Row> rows;
    for (int i = 0; i < count; ++i) {
        const std::uint64_t at = seed * 131 + static_cast<std::uint64_t>(i);
        switch (i % 3) {
        case 0: rows.push_back(row(kProse[pick(at, kProse.size())], Tone::Plain)); break;
        case 1:
            rows.push_back(row(std::string("> ") + kCalls[pick(at, kCalls.size())].text, Tone::Command));
            break;
        default: rows.push_back(row(kResults[pick(at, kResults.size())], Tone::Quiet)); break;
        }
    }
    return rows;
}

std::vector<wet::Row> outputRows(std::uint64_t seed, int count, Tone tone)
{
    std::vector<wet::Row> rows;
    for (int i = 0; i < count; ++i)
        rows.push_back(row(kResults[pick(seed * 17 + static_cast<std::uint64_t>(i), kResults.size())], tone));
    return rows;
}

// `count` times between an hour ago and `last`, denser towards the end and in
// bursts, as work is.
std::vector<std::int64_t> callTimes(std::uint64_t seed, int count, std::int64_t last)
{
    std::vector<std::int64_t> times;
    const std::int64_t        first = kSceneNow - kHour + 5 * kSecond;
    if (count <= 0 || last <= first)
        return times;
    for (int i = 0; i < count - 1; ++i) {
        const double u     = static_cast<double>(pick(seed * 7919 + static_cast<std::uint64_t>(i), 100'000)) / 100'000;
        const double burst = static_cast<double>(pick(seed * 31 + static_cast<std::uint64_t>(i / 9), 1000)) / 1000;
        const double at    = 1 - (0.35 * u + 0.65 * burst) * (0.35 * u + 0.65 * burst);
        times.push_back(first + static_cast<std::int64_t>(at * static_cast<double>(last - first)));
    }
    times.push_back(last);
    std::sort(times.begin(), times.end());
    return times;
}

std::string awaitsText(const MadeSession& m)
{
    std::string out;
    const auto  add = [&out](int n, const char* word) {
        if (n > 0)
            out += (out.empty() ? "" : ", ") + std::to_string(n) + " " + word + (n > 1 ? "s" : "");
    };
    add(m.agents, "agent");
    add(m.shells, "command");
    add(m.monitors, "monitor");
    return "waiting on background work: " + out;
}

wet::Session makeSession(int index, const MadeSession& m)
{
    const std::string id = "made-up-session-" + std::to_string(index);
    const auto        at = static_cast<std::uint64_t>(index) + 1;

    wet::Session s;
    s.key           = wet::keyOf(id);
    s.name          = text(m.name);
    s.folder        = text(m.folder);
    s.prompt        = text(m.prompt);
    s.state         = m.state;
    s.background    = m.background;
    s.contextTokens = m.tokens;
    s.context       = m.limit > 0 ? static_cast<float>(m.tokens) / static_cast<float>(m.limit) : -1;
    s.lastMs        = kSceneNow - m.quietFor;
    s.rows          = terminalRows(at, m.rows);
    s.calls         = callTimes(at, m.calls, s.lastMs);
    s.lastCallMs    = s.calls.empty() ? 0 : s.calls.back();

    if (m.state == State::Working) {
        const MadeCall& c = kCalls[pick(at * 3, kCalls.size())];
        s.activity        = text(std::string(c.tool) + "  " + c.text);
    } else if (m.state == State::NeedsYou) {
        s.attention = text(index == 1 ? "asks: Which of the two lamp schedules should win?"
                                      : "background command running for 47 minutes");
    } else if (m.state == State::Awaiting) {
        s.awaits = text(awaitsText(m));
    }
    return s;
}

void addAgents(Scene& scene, int session, int count, bool working)
{
    const int first = static_cast<int>(scene.agents.size());
    for (int i = 0; i < count; ++i) {
        const auto       seed = static_cast<std::uint64_t>(session * 100 + i);
        const MadeAgent& m    = kAgents[(static_cast<std::size_t>(session) + static_cast<std::size_t>(i)) % kAgents.size()];

        wet::Agent a;
        a.key     = wet::keyOf("made-up-agent-" + std::to_string(session) + "-" + std::to_string(i));
        a.session = session;
        // The third one was started by the second one, not by the session.
        a.parent  = i == 2 ? first + 1 : -1;
        a.type    = text(m.type);
        a.task    = text(m.task);
        a.running = i < 6 || !working;
        a.failed  = i == 7;
        a.rows    = terminalRows(seed + 1000, i == 3 ? 0 : 3 + i % 4);
        a.lastCallMs  = kSceneNow - (a.running ? 700 + 2300 * i : 40 * kSecond);
        a.life.bornMs = kSceneNow - (2 + 3 * i) * kMinute;
        scene.agents.push_back(std::move(a));
    }
}

void addWork(Scene& scene, int session, WorkKind kind, int index)
{
    const auto  seed = static_cast<std::uint64_t>(session * 1000 + static_cast<int>(kind) * 100 + index);
    wet::Work   w;
    w.key     = wet::keyOf("made-up-work-" + std::to_string(seed));
    w.kind    = kind;
    w.session = session;

    switch (kind) {
    case WorkKind::Tool: {
        const MadeCall& c = kCalls[pick(seed, kCalls.size())];
        w.tool      = text(c.tool);
        w.label     = text(c.text);
        w.startedMs = kSceneNow - 1500 - 3100 * index - 400 * session;
        // The newest one has no result yet.
        if (index > 0)
            w.rows = outputRows(seed, 1 + index * 2, Tone::Quiet);
        break;
    }
    case WorkKind::Shell:
        w.tool      = text("Bash");
        w.label     = text("python tools/count_snails.py --garden=north --follow");
        w.startedMs = kSceneNow - 17 * kMinute;
        w.rows      = outputRows(seed, 5, Tone::Plain);
        break;
    case WorkKind::Monitor:
        w.tool      = text("Monitor");
        w.label     = text("wait until the kiln is below 80 degrees");
        w.startedMs = kSceneNow - 4 * kMinute;
        w.rows      = outputRows(seed, session % 2 == 0 ? 2 : 0, Tone::Plain);
        break;
    }
    w.life.bornMs = w.startedMs;

    // A tool of a subagent hangs on the subagent.
    if (kind == WorkKind::Tool && index == 1) {
        for (std::size_t a = 0; a < scene.agents.size(); ++a) {
            if (scene.agents[a].session == session && scene.agents[a].running) {
                w.agent = static_cast<int>(a);
                break;
            }
        }
    }
    scene.work.push_back(std::move(w));
}

void addTasks(Scene& scene, int session, int count)
{
    if (count == 0)
        return;
    wet::TaskList t;
    t.key     = wet::keyOf("made-up-tasks-" + std::to_string(session));
    t.session = session;
    t.done    = count * 2 / 5;
    for (int i = 0; i < count; ++i) {
        const MadeTodo& m = kTodos[static_cast<std::size_t>(i) % kTodos.size()];
        t.items.push_back({text(m.text),
                           i < t.done    ? wet::TodoState::Done
                           : i == t.done ? wet::TodoState::Active
                                         : wet::TodoState::Open,
                           m.depth});
    }
    t.life.bornMs = kSceneNow - 30 * kMinute;
    scene.tasks.push_back(std::move(t));
}

void addEvent(Scene& scene, wet::EventKind kind, std::int64_t atMs, int session, wet::Key subject,
              int agent = -1, int to = -1)
{
    if (atMs > scene.madeMs - wet::kEventMs)
        scene.events.push_back({kind, atMs, session, agent, to, subject, atMs});
}

// The stream has one line for each call that the sessions count, and a call that
// has a box is the call of that box.
void addCalls(Scene& scene)
{
    for (const wet::Work& w : scene.work) {
        if (w.kind == WorkKind::Tool)
            scene.sessions[static_cast<std::size_t>(w.session)].calls.push_back(w.startedMs);
    }

    for (std::size_t s = 0; s < scene.sessions.size(); ++s) {
        wet::Session& session = scene.sessions[s];
        std::sort(session.calls.begin(), session.calls.end());
        session.lastCallMs = session.calls.empty() ? 0 : session.calls.back();
        session.lastMs     = std::max(session.lastMs, session.lastCallMs);

        // One that is leaving counts for nothing but its own exit.
        const bool gone = session.life.goneMs != 0;
        for (std::size_t i = 0; i < session.calls.size(); ++i) {
            const auto box = std::find_if(scene.work.begin(), scene.work.end(), [&](const wet::Work& w) {
                return w.kind == WorkKind::Tool && w.session == static_cast<int>(s)
                    && w.startedMs == session.calls[i];
            });
            if (box != scene.work.end()) {
                scene.calls.push_back({box->startedMs, box->session, box->agent, session.name, box->tool, box->label});
                addEvent(scene, wet::EventKind::CallStarts, box->startedMs, box->session, box->key, box->agent);
                if (!box->rows.empty())
                    addEvent(scene, wet::EventKind::ResultArrives, box->startedMs + 1300, box->session, box->key,
                             box->agent);
                continue;
            }

            const auto      seed = static_cast<std::uint64_t>(s * 100'000 + i);
            const MadeCall& m    = kCalls[pick(seed, kCalls.size())];

            wet::Call c;
            c.atMs    = session.calls[i];
            c.session = gone ? -1 : static_cast<int>(s);
            c.who     = session.name;
            c.tool    = text(m.tool);
            c.text    = text(m.text);
            if (!gone)
                addEvent(scene, wet::EventKind::CallStarts, c.atMs, c.session,
                         wet::keyOf("made-up-call-" + std::to_string(seed)));
            if (i % 4 == 1 && kSceneNow - c.atMs > wet::kEventMs) {
                for (std::size_t a = 0; a < scene.agents.size(); ++a) {
                    if (scene.agents[a].session == c.session && scene.agents[a].life.goneMs == 0
                        && scene.agents[a].life.bornMs <= c.atMs)
                        c.agent = static_cast<int>(a);
                }
            }
            scene.calls.push_back(std::move(c));
        }
    }
    std::stable_sort(scene.calls.begin(), scene.calls.end(),
                     [](const wet::Call& a, const wet::Call& b) { return a.atMs < b.atMs; });
    for (wet::Call& c : scene.calls)
        c.seenMs = c.atMs;
}

void addMessage(Scene& scene, int from, int to, std::int64_t age, const char* words)
{
    wet::Message m;
    m.key   = wet::keyOf("made-up-message-" + std::to_string(age));
    m.atMs  = kSceneNow - age;
    m.seenMs = m.atMs;
    m.from  = from;
    m.to    = to;
    m.words = text(words);
    addEvent(scene, wet::EventKind::MessageCharges, m.atMs - 700, from, m.key);
    addEvent(scene, wet::EventKind::MessageLaunches, m.atMs, from, m.key, -1, to);
    if (age < wet::kEventMs)
        addEvent(scene, wet::EventKind::MessageLands, m.atMs + wet::kFlyMs, from, m.key, -1, to);
    scene.messages.push_back(std::move(m));
}

// What a busy moment has besides calls and messages: one of every other kind, and
// a session, a subagent and a tool box on their way out.
void addTurns(Scene& scene)
{
    using wet::EventKind;
    if (scene.sessions.size() < 5)
        return;
    const auto key = [&scene](int session) { return scene.sessions[static_cast<std::size_t>(session)].key; };

    // Opened again, and closed.
    wet::Life& visit = scene.sessions[3].life;
    visit            = {kSceneNow - 10'000, kSceneNow - 1500};
    addEvent(scene, EventKind::SessionAppears, visit.bornMs, 3, key(3));
    addEvent(scene, EventKind::SessionEnds, visit.goneMs, 3, key(3));

    addEvent(scene, EventKind::SessionWaits, kSceneNow - 8000, 1, key(1));
    addEvent(scene, EventKind::SessionRests, kSceneNow - 5000, 2, key(2));
    addEvent(scene, EventKind::SessionWakes, kSceneNow - 7000, 4, key(4));
    addEvent(scene, EventKind::SessionCompacts, kSceneNow - 6500, 0, key(0));

    int finished = -1, born = -1;
    for (std::size_t i = 0; i < scene.agents.size(); ++i) {
        if (scene.agents[i].session == 0)
            finished = static_cast<int>(i);
        if (scene.agents[i].session == 4 && born < 0)
            born = static_cast<int>(i);
    }
    wet::Agent& leaving = scene.agents[static_cast<std::size_t>(finished)];
    leaving.running     = false;
    leaving.life.goneMs = kSceneNow - 900;
    addEvent(scene, EventKind::AgentFinishes, leaving.life.goneMs, 0, leaving.key, finished);

    wet::Agent& fresh = scene.agents[static_cast<std::size_t>(born)];
    fresh.life.bornMs = kSceneNow - 4200;
    addEvent(scene, EventKind::AgentBorn, fresh.life.bornMs, 4, fresh.key, born);

    wet::Work box;
    box.key       = wet::keyOf("made-up-work-leaving");
    box.session   = 0;
    box.tool      = text("Grep");
    box.label     = text("lowWater in src/writer");
    box.startedMs = kSceneNow - 12'700;
    box.rows      = outputRows(77, 4, Tone::Quiet);
    box.life      = {box.startedMs, box.startedMs + 12'000};
    scene.work.push_back(std::move(box));

    // One on its way that nothing has confirmed yet, and one that was refused.
    addEvent(scene, EventKind::MessageCharges, kSceneNow - 1200, 0, wet::keyOf("made-up-message-pending"));
    addEvent(scene, EventKind::MessageCharges, kSceneNow - 9000, 4, wet::keyOf("made-up-message-refused"));
    addEvent(scene, EventKind::MessageFails, kSceneNow - 7600, 4, wet::keyOf("made-up-message-refused"));
}

// When the lines came, the last one at `last`, and since when each session has
// been in its state.
void stamp(std::vector<wet::Row>& rows, std::int64_t last, std::int64_t step)
{
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto         back = static_cast<std::int64_t>(rows.size() - 1 - i);
        const std::int64_t at   = last - back * back * step;
        rows[i].atMs            = at > kSceneNow - kHour ? at : 0;
    }
}

void addTimes(Scene& scene)
{
    for (std::size_t i = 0; i < scene.sessions.size(); ++i) {
        wet::Session& s = scene.sessions[i];
        stamp(s.rows, s.lastMs, 2200);
        s.before  = s.state == State::Working ? State::Idle : State::Working;
        s.stateMs = s.state == State::Working ? kSceneNow - static_cast<std::int64_t>(6 + 3 * i) * kMinute : s.lastMs;
        if (s.stateMs < scene.quietBeforeMs)
            s.stateMs = 0;
    }
    for (wet::Agent& a : scene.agents)
        stamp(a.rows, a.lastCallMs, 1500);
    for (wet::Work& w : scene.work)
        stamp(w.rows, w.kind == WorkKind::Tool ? w.startedMs + 1300 : kSceneNow - 5000,
              w.kind == WorkKind::Tool ? 0 : 9000);
    for (const wet::Event& e : scene.events) {
        if (e.kind == wet::EventKind::SessionWaits || e.kind == wet::EventKind::SessionRests
            || e.kind == wet::EventKind::SessionWakes)
            scene.sessions[static_cast<std::size_t>(e.session)].stateMs = e.atMs;
    }
}

void sortEvents(Scene& scene)
{
    std::stable_sort(scene.events.begin(), scene.events.end(),
                     [](const wet::Event& a, const wet::Event& b) { return a.atMs < b.atMs; });
}

void addMessages(Scene& scene, int sessions)
{
    if (sessions < 2)
        return;
    if (sessions >= 13)
        addMessage(scene, 12, 9, 52 * kMinute, "The heron catalogue has a teapot in it, is that yours?");
    if (sessions >= 9)
        addMessage(scene, 8, 4, 33 * kMinute, "Blue arrives first now");
    addMessage(scene, 1, 0, 19 * kMinute,
               "Donaudampfschifffahrtsgesellschaftskapitänsmützenabzeichen is one word and has to fit in the column");
    addMessage(scene, 0, sessions > 2 ? 2 : 1, 4 * kMinute, "Die Stationsliste ist fertig, die Umlaute stimmen jetzt");
    addMessage(scene, 0, sessions > 4 ? 4 : 1, 900,
               "The station list is final. Build on stations_2031 and leave the old table alone, it goes away tomorrow");
}

void addConflicts(Scene& scene, int sessions)
{
    if (sessions >= 5)
        scene.conflicts.push_back({0, 4, true, text("line_reader.cpp")});
    if (sessions >= 7)
        scene.conflicts.push_back({5, 6, false, text("made-up-harbours")});
    if (sessions >= 11)
        scene.conflicts.push_back({7, 10, false, text("garden-and-weather")});
    if (sessions >= 14)
        scene.conflicts.push_back({12, 13, true, text("a_file_with_a_name_that_is_longer_than_most_labels.toml")});
}

// ------------------------------------------------------------ recorded scenes

using json::Value;

std::string stringOf(const Value& o, const char* key)
{
    const Value* v = o.find(key);
    return v && v->type == Value::Type::String ? v->string : std::string();
}

double numberOf(const Value& o, const char* key)
{
    const Value* v = o.find(key);
    return v && v->type == Value::Type::Number ? v->number : 0;
}

std::int64_t timeOf(const Value& o, const char* key)
{
    return static_cast<std::int64_t>(numberOf(o, key));
}

const std::vector<Value>& listOf(const Value& o, const char* key)
{
    static const std::vector<Value> none;
    const Value*                    v = o.find(key);
    return v && v->type == Value::Type::Array ? v->array : none;
}

std::vector<wet::Row> rowsOf(const Value& o)
{
    std::vector<wet::Row> rows;
    for (const Value& v : listOf(o, "term")) {
        const std::string tone = stringOf(v, "tone");
        rows.push_back(row(stringOf(v, "text"), tone == "command" ? Tone::Command
                                                : tone == "quiet" ? Tone::Quiet
                                                                  : Tone::Plain));
    }
    return rows;
}

std::string shortTool(const std::string& name)
{
    const std::size_t at = name.rfind("__");
    return at == std::string::npos || at + 2 >= name.size() ? name : name.substr(at + 2);
}

using Index = std::unordered_map<std::string, int>;

int indexIn(const Index& index, const std::string& id)
{
    const auto it = index.find(id);
    return it == index.end() ? -1 : it->second;
}

void readCall(const Value& v, const Index& sessions, const Index& agents, Scene& out)
{
    wet::Call c;
    c.atMs    = timeOf(v, "ts");
    c.session = indexIn(sessions, stringOf(v, "session"));
    c.agent   = indexIn(agents, stringOf(v, "agent"));
    c.tool    = text(shortTool(stringOf(v, "tool")));
    c.text    = text(stringOf(v, "text"));
    if (c.session >= 0)
        c.who = out.sessions[static_cast<std::size_t>(c.session)].name;
    if (c.agent >= 0) {
        std::int64_t& last = out.agents[static_cast<std::size_t>(c.agent)].lastCallMs;
        last               = std::max(last, c.atMs);
    }
    out.calls.push_back(std::move(c));
}

} // namespace

Scene madeUp(int sessions)
{
    const int count = std::clamp(sessions, 0, kMost);

    Scene scene;
    scene.madeMs        = kSceneNow;
    scene.quietBeforeMs = kSceneNow - kHour;

    for (int i = 0; i < count; ++i)
        scene.sessions.push_back(makeSession(i, kSessions[static_cast<std::size_t>(i)]));

    for (int i = 0; i < count; ++i) {
        const MadeSession& m = kSessions[static_cast<std::size_t>(i)];
        // The first one grows with the scene, so that a single session is not
        // the fullest picture of all.
        const int agents = i == 0 ? std::min(m.agents, 1 + count) : m.agents;
        addAgents(scene, i, agents, m.state == State::Working);
        for (int k = 0; k < m.tools; ++k)
            addWork(scene, i, WorkKind::Tool, k);
        for (int k = 0; k < m.shells; ++k)
            addWork(scene, i, WorkKind::Shell, k);
        for (int k = 0; k < m.monitors; ++k)
            addWork(scene, i, WorkKind::Monitor, k);
        addTasks(scene, i, m.tasks);
    }

    addTurns(scene);
    addCalls(scene);
    addMessages(scene, count);
    addConflicts(scene, count);
    addTimes(scene);
    sortEvents(scene);
    return scene;
}

Scene quiet()
{
    Scene scene;
    scene.madeMs        = kSceneNow;
    scene.quietBeforeMs = kSceneNow - kHour;

    MadeSession first  = kSessions[1];
    MadeSession second = kSessions[8];
    first.calls     = 64;
    first.quietFor  = 24 * kMinute;
    second.calls    = 23;
    second.quietFor = 41 * kMinute;

    scene.sessions.push_back(makeSession(1, first));
    scene.sessions.push_back(makeSession(8, second));
    for (wet::Session& s : scene.sessions)
        s.attention = text("waiting for your input");
    addCalls(scene);
    addTimes(scene);
    return scene;
}

Scene withOneMoreTool(Scene s)
{
    if (s.sessions.empty())
        return s;
    wet::Work w;
    w.key         = wet::keyOf("made-up-extra-tool-" + std::to_string(s.work.size()));
    w.kind        = WorkKind::Tool;
    w.session     = 0;
    w.tool        = text("Read");
    w.label       = text("C:\\made-up\\harbours\\src\\importer\\one_more_file.cpp");
    w.startedMs   = s.madeMs;
    w.life.bornMs = s.madeMs;
    addEvent(s, wet::EventKind::CallStarts, s.madeMs, 0, w.key);
    sortEvents(s);
    s.work.push_back(std::move(w));
    return s;
}

Scene burst(Scene s)
{
    using wet::EventKind;
    if (s.sessions.size() < 5)
        return s;
    const auto key = [&s](int i) { return s.sessions[static_cast<std::size_t>(i)].key; };

    constexpr std::int64_t kStart = kSceneNow - 5000;
    s.events.clear();
    std::erase_if(s.messages, [](const wet::Message& m) { return m.atMs > kSceneNow - wet::kEventMs; });

    s.sessions[3].life          = {kStart, 0};
    s.sessions[1].stateMs       = kStart + 150;
    addEvent(s, EventKind::SessionAppears, kStart, 3, key(3));
    addEvent(s, EventKind::SessionWaits, kStart + 150, 1, key(1));
    addEvent(s, EventKind::SessionCompacts, kStart + 300, 0, key(0));
    addMessage(s, 0, 4, 5000 + wet::kFlyMs - 450, "Three things at once");
    addMessage(s, 4, 2, 5000 + wet::kFlyMs - 700, "And a fourth");
    int agent = -1;
    for (std::size_t i = 0; i < s.agents.size(); ++i)
        if (s.agents[i].session == 4)
            agent = static_cast<int>(i);
    if (agent >= 0) {
        s.agents[static_cast<std::size_t>(agent)].life.bornMs = kStart + 600;
        addEvent(s, EventKind::AgentBorn, kStart + 600, 4, s.agents[static_cast<std::size_t>(agent)].key, agent);
    }
    for (int i = 0; i < 10; ++i) {
        const int          who = i % 3 == 2 ? 4 : 0;
        const std::int64_t at  = kStart + 40 + i * 95;
        s.sessions[static_cast<std::size_t>(who)].calls.push_back(at);
        addEvent(s, EventKind::CallStarts, at, who, wet::keyOf("made-up-burst-" + std::to_string(i)));
    }
    for (wet::Session& q : s.sessions)
        std::sort(q.calls.begin(), q.calls.end());
    sortEvents(s);
    return s;
}

Scene withMessage(Scene s, int from, int to)
{
    using wet::EventKind;
    wet::Message m;
    m.key  = wet::keyOf("replayed-message");
    m.atMs = m.seenMs = s.madeMs + 2000;
    m.from = from;
    m.to   = to;
    for (const wet::Message& old : s.messages)
        if (old.from == from && old.to == to)
            m.words = old.words;
    addEvent(s, EventKind::MessageCharges, m.atMs - 700, from, m.key);
    addEvent(s, EventKind::MessageLaunches, m.atMs, from, m.key, -1, to);
    addEvent(s, EventKind::MessageLands, m.atMs + wet::kFlyMs, from, m.key, -1, to);
    s.messages.push_back(std::move(m));
    sortEvents(s);
    return s;
}

Scene withPast(Scene s, int from, int to)
{
    wet::Message m;
    m.key    = wet::keyOf("past-message");
    m.atMs   = s.madeMs - 20 * 60'000;
    m.seenMs = s.madeMs + 2000;
    m.past   = true;
    m.from   = from;
    m.to     = to;
    std::string said;
    for (const wet::Message& old : s.messages)
        if (old.from == from && old.to == to)
            said = "  " + old.words.str();
    m.words = wet::TextMaker::make("earlier 10:20" + said);
    s.messages.insert(std::upper_bound(s.messages.begin(), s.messages.end(), m.atMs,
                                       [](std::int64_t ms, const wet::Message& x) { return ms < x.atMs; }),
                      std::move(m));
    return s;
}

Scene withArrival(Scene s, int session)
{
    wet::Session&      q  = s.sessions[static_cast<std::size_t>(session)];
    const std::int64_t at = s.madeMs + 500;
    q.life                = {at, 0};
    for (wet::Agent& a : s.agents)
        if (a.session == session)
            a.life.bornMs = std::max(a.life.bornMs, at);
    for (wet::Work& w : s.work)
        if (w.session == session)
            w.life.bornMs = std::max(w.life.bornMs, at);
    for (wet::TaskList& t : s.tasks)
        if (t.session == session)
            t.life.bornMs = std::max(t.life.bornMs, at);
    addEvent(s, wet::EventKind::SessionAppears, at, session, q.key);
    sortEvents(s);
    return s;
}

bool loadScene(const std::string& file, Scene& out, std::string& error)
{
    out = {};

    std::ifstream in(std::filesystem::path(std::u8string(file.begin(), file.end())), std::ios::binary);
    if (!in) {
        error = "cannot open the file";
        return false;
    }
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    Value doc;
    if (!json::parse(bytes, &doc, &error))
        return false;

    out.madeMs        = timeOf(doc, "t");
    out.quietBeforeMs = out.madeMs - kHour;

    Index sessions, agents;
    for (const Value& v : listOf(doc, "sessions")) {
        const std::string id     = stringOf(v, "id");
        const std::string column = stringOf(v, "column");
        const std::string folder = stringOf(v, "cwdLeaf");
        const std::string name   = stringOf(v, "name");

        wet::Session s;
        s.key           = wet::keyOf(id);
        s.name          = text(name.empty() ? folder : name);
        s.folder        = text(folder);
        s.activity      = text(stringOf(v, "activity"));
        s.prompt        = text(stringOf(v, "prompt"));
        s.state         = column == "working" ? State::Working
                          : column == "needs" ? State::NeedsYou
                                              : State::Idle;
        s.background    = stringOf(v, "kind") == "background";
        s.contextTokens = timeOf(v, "contextTokens");
        s.lastMs        = timeOf(v, "lastMs");
        s.rows          = rowsOf(v);
        const double limit = numberOf(v, "contextLimit");
        if (limit > 0 && s.contextTokens > 0)
            s.context = static_cast<float>(static_cast<double>(s.contextTokens) / limit);
        for (const Value& at : listOf(v, "history"))
            s.calls.push_back(static_cast<std::int64_t>(at.number));

        sessions.emplace(id, static_cast<int>(out.sessions.size()));
        out.sessions.push_back(std::move(s));
    }

    std::vector<std::string> parents;
    for (const Value& v : listOf(doc, "agents")) {
        const int session = indexIn(sessions, stringOf(v, "session"));
        if (session < 0)
            continue;
        const std::string id    = stringOf(v, "id");
        const std::string state = stringOf(v, "state");

        wet::Agent a;
        a.key         = wet::keyOf(id);
        a.session     = session;
        a.type        = text(stringOf(v, "type"));
        a.task        = text(stringOf(v, "description"));
        a.running     = state == "running";
        a.failed      = state == "failed";
        a.rows        = rowsOf(v);
        a.life.bornMs = timeOf(v, "startedMs");

        agents.emplace(id, static_cast<int>(out.agents.size()));
        parents.push_back(stringOf(v, "parent"));
        out.agents.push_back(std::move(a));
    }
    for (std::size_t i = 0; i < out.agents.size(); ++i)
        out.agents[i].parent = indexIn(agents, parents[i]);

    for (const Value& v : listOf(doc, "work")) {
        const int session = indexIn(sessions, stringOf(v, "session"));
        if (session < 0)
            continue;
        const std::string kind = stringOf(v, "kind");

        wet::Work w;
        w.key         = wet::keyOf(stringOf(v, "id"));
        w.kind        = kind == "shell"     ? WorkKind::Shell
                        : kind == "monitor" ? WorkKind::Monitor
                                            : WorkKind::Tool;
        w.session     = session;
        w.agent       = indexIn(agents, stringOf(v, "agent"));
        w.tool        = text(shortTool(stringOf(v, "tool")));
        w.label       = text(stringOf(v, "label"));
        w.startedMs   = timeOf(v, "startedMs");
        w.rows        = rowsOf(v);
        w.life.bornMs = w.startedMs;
        out.work.push_back(std::move(w));
    }

    for (const Value& v : listOf(doc, "tasks")) {
        const int session = indexIn(sessions, stringOf(v, "session"));
        if (session < 0)
            continue;
        wet::TaskList t;
        t.key     = wet::keyOf("tasks:" + stringOf(v, "session"));
        t.session = session;
        for (const Value& item : listOf(v, "items")) {
            const std::string status = stringOf(item, "status");
            wet::Todo         todo;
            todo.text  = text(stringOf(item, "subject"));
            todo.depth = static_cast<int>(numberOf(item, "depth"));
            todo.state = status == "completed"     ? wet::TodoState::Done
                         : status == "in_progress" ? wet::TodoState::Active
                                                   : wet::TodoState::Open;
            t.done += todo.state == wet::TodoState::Done;
            t.items.push_back(std::move(todo));
        }
        out.tasks.push_back(std::move(t));
    }

    for (const Value& v : listOf(doc, "calls"))
        readCall(v, sessions, agents, out);
    // What came in the minute after the recorded moment. A picture made for a
    // later time shows it, one for the moment itself has it still to come.
    for (const Value& v : listOf(doc, "after")) {
        if (stringOf(v, "event") != "PreToolUse")
            continue;
        readCall(v, sessions, agents, out);
        if (out.calls.back().session >= 0)
            out.sessions[static_cast<std::size_t>(out.calls.back().session)].calls.push_back(out.calls.back().atMs);
    }
    std::stable_sort(out.calls.begin(), out.calls.end(),
                     [](const wet::Call& a, const wet::Call& b) { return a.atMs < b.atMs; });
    for (wet::Session& s : out.sessions) {
        std::sort(s.calls.begin(), s.calls.end());
        s.lastCallMs = s.calls.empty() ? 0 : s.calls.back();
    }

    for (const Value& v : listOf(doc, "messages")) {
        wet::Message m;
        m.atMs  = timeOf(v, "ts");
        m.seenMs = m.atMs;
        m.from  = indexIn(sessions, stringOf(v, "from"));
        m.to    = indexIn(sessions, stringOf(v, "to"));
        m.words = text(stringOf(v, "text"));
        m.key   = wet::keyOf(stringOf(v, "from") + stringOf(v, "to") + std::to_string(m.atMs));
        if (m.from >= 0 && m.to >= 0 && m.from != m.to)
            out.messages.push_back(std::move(m));
    }
    std::stable_sort(out.messages.begin(), out.messages.end(),
                     [](const wet::Message& a, const wet::Message& b) { return a.atMs < b.atMs; });

    for (const Value& v : listOf(doc, "conflicts")) {
        const int a = indexIn(sessions, stringOf(v, "a"));
        const int b = indexIn(sessions, stringOf(v, "b"));
        if (a >= 0 && b >= 0 && a != b)
            out.conflicts.push_back({a, b, stringOf(v, "kind") == "file", text(stringOf(v, "name"))});
    }
    return true;
}

} // namespace cx::check
