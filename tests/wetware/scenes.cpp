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

using wet::NodeKind;
using wet::Outcome;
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
    {"glasshouse", "glasshouse",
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
    {"Teapot handbook, second edition, with drawings of every single lid", "teapots",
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

// `object` is what a node says beside the name of the tool.
struct MadeCall {
    const char* tool;
    const char* text;
    NodeKind    kind;
    const char* object;
};

// Every family of tools is in here, the common ones several times.
constexpr std::array<MadeCall, 38> kCalls{{
    {"Bash", "cmake --build out/harbour --config Release --target tide_tables", NodeKind::Shell, "cmake --build out/harbour"},
    {"Read", "C:\\made-up\\harbours\\northern-coast\\stations\\2031\\readings-by-quarter-hour.csv", NodeKind::Read, "readings-by-quarter-hour.csv"},
    {"Edit", "C:\\made-up\\harbours\\src\\importer\\line_reader.cpp", NodeKind::Edit, "line_reader.cpp"},
    {"Grep", "highWater|lowWater in src/importer", NodeKind::Search, "highWater|lowWater"},
    {"Glob", "**/*.tide", NodeKind::Search, "**/*.tide"},
    {"Write", "C:\\made-up\\lamp\\schedule_winter.toml", NodeKind::Write, "schedule_winter.toml"},
    {"PowerShell", "Get-ChildItem lamps -Filter *.lamp | Measure-Object", NodeKind::Shell, "Get-ChildItem lamps"},
    {"Bash", "ctest --test-dir out/harbour --output-on-failure -R import", NodeKind::Shell, "ctest --test-dir out/harbour"},
    {"WebFetch", "https://tides.example/format/version-3", NodeKind::Web, "tides.example"},
    {"Agent", "Check the harbour names", NodeKind::Spawn, "Check the harbour names"},
    {"Read", "Müggelforst/zählung/höckerschwäne.md", NodeKind::Read, "höckerschwäne.md"},
    {"report", "{\"step\":\"rows checked\",\"count\":4100}", NodeKind::Mcp, "harbour-board"},
    {"Bash", "git diff --stat", NodeKind::Shell, "git diff --stat"},
    {"Edit", "teapots/lids/round_knob.svg", NodeKind::Edit, "round_knob.svg"},
    {"Bash", "python tools/count_snails.py --garden=north --garden=south --until=sunrise --verbose", NodeKind::Shell, "python tools/count_snails.py"},
    {"Read", "資料/潮汐/一覧.txt", NodeKind::Read, "一覧.txt"},
    {"SendMessage", "The station list is final, you can build on it", NodeKind::Send, "Lighthouse keeper"},
    {"TaskUpdate", "7 completed", NodeKind::Tasks, "Quoted fields"},
    {"Read", "C:\\made-up\\harbours\\src\\importer\\line_reader.h", NodeKind::Read, "line_reader.h"},
    {"Edit", "C:\\made-up\\harbours\\src\\writer\\table_writer.cpp", NodeKind::Edit, "table_writer.cpp"},
    {"Bash", "ls -la stations/2031", NodeKind::Shell, "ls -la stations/2031"},
    {"Grep", "parseField in src", NodeKind::Search, "parseField"},
    {"Read", "lamps/north/summer.lamp", NodeKind::Read, "summer.lamp"},
    {"Edit", "lamps/north/summer.lamp", NodeKind::Edit, "summer.lamp"},
    {"Bash", "git log --oneline -20", NodeKind::Shell, "git log --oneline -20"},
    {"Write", "tests/test_empty_field.cpp", NodeKind::Write, "test_empty_field.cpp"},
    {"WebSearch", "height of a spring tide in shallow water", NodeKind::Web, "height of a spring tide"},
    {"moon_phase", "{\"date\":\"2031-03-03\"}", NodeKind::Mcp, "almanac"},
    {"Skill", "tidy-tables", NodeKind::Skill, "tidy-tables"},
    {"ToolSearch", "select:moon_phase", NodeKind::Search, "moon_phase"},
    {"TaskCreate", "One test for each kind of broken line", NodeKind::Tasks, "One test for each kind"},
    {"LSP", "references of readLine", NodeKind::Search, "readLine"},
    {"ExitPlanMode", "First the reader, then the writer", NodeKind::Plan, "First the reader"},
    {"AskUserQuestion", "Which of the two lamp schedules should win?", NodeKind::Question, "Which of the two lamps"},
    {"ScheduleWakeup", "in 20 minutes: look at the tide again", NodeKind::Wakeup, "in 20 minutes"},
    {"Read", "teapots/lids/index.md", NodeKind::Read, "index.md"},
    {"Edit", "tests/test_empty_field.cpp", NodeKind::Edit, "test_empty_field.cpp"},
    {"Weathervane", "north by northeast", NodeKind::Tool, "north by northeast"},
}};

// What a node of each kind says when a scene has to have one of it, in the order of
// NodeKind. One that is not in here yet gets words all the same: see wordsOf().
struct MadeWords {
    const char* name;
    const char* object;
};

constexpr std::array kWords = std::to_array<MadeWords>({
    {"Read", "line_reader.h"},
    {"Edit", "line_reader.cpp"},
    {"Write", "winter.toml"},
    {"Grep", "highWater"},
    {"Bash", "git diff --stat"},
    {"Bash", "count_snails.py"},
    {"Monitor", "glasshouse"},
    {"WebFetch", "tides.example"},
    {"report", "harbour-board"},
    {"Skill", "tidy-tables"},
    {"Agent", "Check the names"},
    {"SendMessage", "Marble run"},
    {"TaskUpdate", "Quoted fields"},
    {"ExitPlanMode", "First the reader"},
    {"AskUserQuestion", "Which lamp?"},
    {"ScheduleWakeup", "in 20 minutes"},
    {"Weathervane", "north"},
    {"prompt", "Count the snails"},
    {"queued", "and the slugs"},
    {"told", "The list is final"},
    {"says", "Two share a name"},
    {"thinking", ""},
    {"started", "resume"},
    {"turn ends", "4m 10s"},
    {"notice", "waiting for you"},
    {"permission", "Bash"},
    {"denied", "Bash"},
    {"interrupt", ""},
    {"error", "overloaded"},
    {"compaction", ""},
    {"model", "opus"},
    {"mode", "plan"},
    {"hook", "format-on-save"},
    {"context", "CLAUDE.md"},
    {"changed", "summer.lamp"},
    {"folder", "stations"},
    {"config", "settings.json"},
    {"asks", "harbour-board"},
    {"new-record", ""},
});

MadeWords wordsOf(NodeKind kind)
{
    const auto i = static_cast<std::size_t>(kind);
    return i < kWords.size() ? kWords[i] : MadeWords{"not named yet", "in the scenes"};
}

bool isCall(NodeKind kind)
{
    return kind <= NodeKind::Tool;
}

// Up to 28 letters, whole words where there are spaces.
std::string firstWords(const std::string& s)
{
    std::size_t end = 0, space = 0;
    for (int letters = 0; end < s.size() && letters < 28; ++letters) {
        if (s[end] == ' ')
            space = end;
        do
            ++end;
        while (end < s.size() && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80);
    }
    return end == s.size() ? s : s.substr(0, space ? space : end);
}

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
        w.label     = text("wait until the glasshouse is below 30 degrees");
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

wet::Node& addNode(Scene& scene, NodeKind kind, wet::Key key, std::int64_t atMs, int session,
                   const std::string& name, const std::string& object, Outcome outcome = Outcome::None,
                   std::int64_t endMs = 0, int agent = -1)
{
    wet::Node n;
    n.key       = key;
    n.kind      = kind;
    n.session   = session;
    n.agent     = agent;
    n.name      = text(name);
    n.object    = text(object);
    n.outcome   = outcome;
    n.atMs      = atMs;
    n.endMs     = endMs;
    n.seenMs    = atMs >= scene.quietBeforeMs ? atMs : 0;
    n.endSeenMs = endMs >= scene.quietBeforeMs ? endMs : 0;
    scene.nodes.push_back(std::move(n));
    return scene.nodes.back();
}

void sortNodes(Scene& scene)
{
    std::stable_sort(scene.nodes.begin(), scene.nodes.end(),
                     [](const wet::Node& a, const wet::Node& b) { return a.atMs < b.atMs; });
}

const MadeCall& callOf(const std::string& tool, const std::string& label)
{
    const auto it = std::find_if(kCalls.begin(), kCalls.end(),
                                 [&](const MadeCall& c) { return tool == c.tool && label == c.text; });
    return it == kCalls.end() ? kCalls.front() : *it;
}

// How long a call of that kind took. Most are over at once, some take a minute.
std::int64_t lengthOf(NodeKind kind, std::uint64_t seed)
{
    const auto part = static_cast<std::int64_t>(pick(seed * 13 + 5, 1000));
    switch (kind) {
    case NodeKind::Shell:    return 300 + part * part * part / 20'000;
    case NodeKind::Web:      return 900 + part * 6;
    case NodeKind::Spawn:    return 20'000 + part * 90;
    case NodeKind::Question: return 8'000 + part * 40;
    default:                 return 80 + part / 2;
    }
}

// The node of a call without a box. The newest one of a working session has no result yet.
void addCallNode(Scene& scene, const MadeCall& m, wet::Key key, std::uint64_t seed, std::int64_t atMs,
                 int session, int agent, bool newest)
{
    const std::int64_t end = atMs + lengthOf(m.kind, seed);
    if (newest || end > scene.madeMs) {
        addNode(scene, m.kind, key, atMs, session, m.tool, m.object, Outcome::Running, 0, agent);
        return;
    }
    addNode(scene, m.kind, key, atMs, session, m.tool, m.object,
            pick(seed * 3 + 1, 100) < 4 ? Outcome::Failed : Outcome::Done, end, agent);
    if (scene.sessions[static_cast<std::size_t>(session)].life.goneMs == 0)
        addEvent(scene, wet::EventKind::ResultArrives, end, session, key, agent);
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
                const std::string tool = box->tool.str(), label = box->label.str();
                const MadeCall&   known = callOf(tool, label);
                const bool        same  = tool == known.tool;
                const bool        over  = !box->rows.empty();
                addNode(scene, same ? known.kind : NodeKind::Search, box->key, box->startedMs, box->session, tool,
                        same ? known.object : label, over ? Outcome::Done : Outcome::Running,
                        over ? box->startedMs + 1300 : 0, box->agent);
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
            addCallNode(scene, m, wet::keyOf("made-up-call-" + std::to_string(seed)), seed, c.atMs,
                        static_cast<int>(s), c.agent,
                        !gone && session.state == State::Working && i + 1 == session.calls.size());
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

    const std::string id = std::to_string(m.key);
    addNode(scene, NodeKind::Send, wet::keyOf("made-up-send-" + id), m.atMs - 700, from, "SendMessage",
            scene.sessions[static_cast<std::size_t>(to)].name.str(), Outcome::Done, m.atMs);
    if (m.atMs + wet::kFlyMs <= scene.madeMs)
        addNode(scene, NodeKind::Told, wet::keyOf("made-up-told-" + id), m.atMs + wet::kFlyMs, to, "told",
                firstWords(words));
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

// Everything between the calls: turns that begin with a prompt and end, what is thought
// and said, and now and then one of the rare things. Goes along the calls that are there,
// so it has their rhythm.
void addMoments(Scene& scene)
{
    constexpr std::array kRare{NodeKind::Queued,     NodeKind::Hook,  NodeKind::Permission, NodeKind::FileChange,
                               NodeKind::Mode,       NodeKind::Error, NodeKind::Notice,     NodeKind::Context,
                               NodeKind::Model,      NodeKind::Place, NodeKind::Denied,     NodeKind::Interrupt,
                               NodeKind::Compaction, NodeKind::Other, NodeKind::Config,     NodeKind::Elicit};
    constexpr std::array<const char*, 6> kPrompts{
        "And the southern harbours?", "Not that file, the other one", "Jetzt bitte die Umlaute",
        "Good, go on",                "Why is the wing late?",        "もう一度お願いします"};

    for (std::size_t i = 0; i < scene.sessions.size(); ++i) {
        const wet::Session s    = scene.sessions[i];
        const int          who  = static_cast<int>(i);
        const std::string  id   = "made-up-moment-" + std::to_string(i) + "-";
        int                made = 0;
        const auto         put  = [&](NodeKind kind, std::int64_t at, const std::string& object) {
            if (at > scene.madeMs - kHour && at <= scene.madeMs)
                addNode(scene, kind, wet::keyOf(id + std::to_string(made++)), at, who, wordsOf(kind).name, object);
        };
        const std::string asked = firstWords(s.prompt.str());

        std::int64_t before = scene.madeMs - kHour + 1;
        for (std::size_t c = 0; c < s.calls.size(); ++c) {
            const std::int64_t at    = s.calls[c];
            const std::int64_t room  = at - before;
            const auto         seed  = static_cast<std::uint64_t>(i * 100'000 + c);
            const auto         part  = [&](int percent) { return before + room * percent / 100; };
            const auto         dice  = pick(seed * 5 + 3, 100);
            if (c == 0) {
                put(NodeKind::Starts, part(90), i % 2 ? "resume" : "startup");
                put(NodeKind::Context, part(91), "CLAUDE.md");
                put(NodeKind::Prompt, part(93), asked);
            } else if (room > 25 * kSecond || c % 29 == 0) {
                put(NodeKind::Says, part(10), firstWords(kProse[pick(seed, 5)]));
                put(NodeKind::TurnEnds, part(12), std::to_string(1 + dice % 9) + "m " + std::to_string(dice % 60) + "s");
                if (dice % 3 == 0)
                    put(NodeKind::Told, part(80), "background command ended");
                else
                    put(NodeKind::Prompt, part(80), kPrompts[pick(seed + 7, kPrompts.size())]);
                put(NodeKind::Thinks, part(90), "");
            } else if (dice < 22) {
                put(NodeKind::Thinks, part(60), "");
            } else if (dice < 32) {
                put(NodeKind::Says, part(50), firstWords(kProse[pick(seed, 5)]));
            } else if (dice < 40) {
                const NodeKind kind = kRare[(c / 3 + i * 5) % kRare.size()];
                put(kind, part(70), wordsOf(kind).object);
            }
            before = at;
        }

        // What its state follows from.
        const std::int64_t turned = s.stateMs ? s.stateMs : s.lastMs;
        if (s.state == State::Working)
            put(NodeKind::Prompt, turned, asked);
        else if (s.state == State::NeedsYou)
            put(NodeKind::Notice, turned, firstWords(s.attention.str()));
        else
            put(NodeKind::TurnEnds, turned, "2m 40s");
    }

    for (const wet::Event& e : std::vector<wet::Event>(scene.events)) {
        const auto key = [&](const char* what) { return wet::keyOf(what + std::to_string(e.subject + 1)); };
        if (e.kind == wet::EventKind::SessionCompacts)
            addNode(scene, NodeKind::Compaction, key("made-up-compaction-"), e.atMs, e.session, "compaction", "",
                    Outcome::Done, e.atMs + 1550);
        if (e.kind == wet::EventKind::SessionAppears)
            addNode(scene, NodeKind::Starts, key("made-up-start-"), e.atMs, e.session, "started", "resume");
    }
}

wet::Key spawnKey(const wet::Agent& a)
{
    return wet::keyOf("made-up-spawn-" + std::to_string(a.key));
}

// What the subagents did last, the calls that they came from, and those of shells and
// monitors, which run as long as their box is there.
void addRunning(Scene& scene)
{
    for (std::size_t i = 0; i < scene.agents.size(); ++i) {
        const wet::Agent a = scene.agents[i];
        addNode(scene, NodeKind::Spawn, spawnKey(a), a.life.bornMs, a.session, "Agent", firstWords(a.task.str()),
                a.running ? Outcome::Running : a.failed ? Outcome::Failed : Outcome::Done,
                a.running ? 0 : std::max(a.life.goneMs, a.lastCallMs), a.parent);
        for (int k = 0; k < 3; ++k) {
            const auto         seed = static_cast<std::uint64_t>(i * 50 + static_cast<std::size_t>(k) + 900);
            const std::int64_t at   = a.lastCallMs - k * 7300;
            if (at < a.life.bornMs)
                break;
            constexpr std::array<std::size_t, 6> kTheirs{1, 3, 10, 14, 18, 21};
            addCallNode(scene, kCalls[kTheirs[pick(seed, kTheirs.size())]],
                        wet::keyOf("made-up-agent-call-" + std::to_string(seed)), seed, at, a.session,
                        static_cast<int>(i), a.running && k == 0);
        }
    }
    for (std::size_t i = 0; i < scene.work.size(); ++i) {
        const wet::Work& w = scene.work[i];
        if (w.kind == WorkKind::Tool)
            continue;
        const bool shell = w.kind == WorkKind::Shell;
        addNode(scene, shell ? NodeKind::Background : NodeKind::Monitor, w.key, w.startedMs, w.session, w.tool.str(),
                shell ? "python tools/count_snails.py" : firstWords(w.label.str()), Outcome::Running, 0, w.agent)
            .work = static_cast<int>(i);
    }
}

void addMessages(Scene& scene, int sessions)
{
    if (sessions < 2)
        return;
    if (sessions >= 13)
        addMessage(scene, 12, 9, 52 * kMinute, "The heron drawing has a teapot in it, is that yours?");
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
    if (c.session >= 0) {
        // How it ended is not in the file.
        const std::string tool = stringOf(v, "tool"), what = c.text.str();
        const auto        same = std::find_if(kCalls.begin(), kCalls.end(),
                                              [&](const MadeCall& m) { return tool == m.tool; });
        const NodeKind    kind = same != kCalls.end()                     ? same->kind
                                 : tool.find("__") != std::string::npos ? NodeKind::Mcp
                                                                          : NodeKind::Tool;
        const std::size_t name = kind == NodeKind::Read || kind == NodeKind::Edit || kind == NodeKind::Write
                                     ? what.find_last_of("/\\") + 1 : 0;   // npos + 1 is 0
        addNode(out, kind, wet::keyOf("recorded-call-" + std::to_string(out.calls.size())), c.atMs, c.session,
                c.tool.str(), firstWords(what.substr(name)), Outcome::Unknown, 0, c.agent);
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
    addMoments(scene);
    addRunning(scene);
    sortEvents(scene);
    sortNodes(scene);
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
    addMoments(scene);
    sortNodes(scene);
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
    addNode(s, NodeKind::Read, w.key, s.madeMs, 0, "Read", "one_more_file.cpp", Outcome::Running);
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
    // With the events goes what they had left behind.
    std::erase_if(s.nodes, [](const wet::Node& n) {
        return n.atMs > kSceneNow - wet::kEventMs
            && (n.kind == NodeKind::Compaction || n.kind == NodeKind::Starts || n.kind == NodeKind::Notice
                || n.object.str() == "Orchard planner");
    });

    s.sessions[3].life          = {kStart, 0};
    s.sessions[1].stateMs       = kStart + 150;
    addEvent(s, EventKind::SessionAppears, kStart, 3, key(3));
    addEvent(s, EventKind::SessionWaits, kStart + 150, 1, key(1));
    addEvent(s, EventKind::SessionCompacts, kStart + 300, 0, key(0));
    addNode(s, NodeKind::Starts, wet::keyOf("made-up-burst-start"), kStart, 3, "started", "resume");
    addNode(s, NodeKind::Notice, wet::keyOf("made-up-burst-notice"), kStart + 150, 1, "notice",
            firstWords(s.sessions[1].attention.str()));
    addNode(s, NodeKind::Compaction, wet::keyOf("made-up-burst-compaction"), kStart + 300, 0, "compaction", "",
            Outcome::Done, kStart + 1850);
    addMessage(s, 0, 4, 5000 + wet::kFlyMs - 450, "Three things at once");
    addMessage(s, 4, 2, 5000 + wet::kFlyMs - 700, "And a fourth");
    int agent = -1;
    for (std::size_t i = 0; i < s.agents.size(); ++i)
        if (s.agents[i].session == 4)
            agent = static_cast<int>(i);
    if (agent >= 0) {
        s.agents[static_cast<std::size_t>(agent)].life.bornMs = kStart + 600;
        addEvent(s, EventKind::AgentBorn, kStart + 600, 4, s.agents[static_cast<std::size_t>(agent)].key, agent);
        const wet::Key spawn = spawnKey(s.agents[static_cast<std::size_t>(agent)]);
        for (wet::Node& n : s.nodes)
            if (n.key == spawn)
                n.atMs = n.seenMs = kStart + 600;
        // It cannot have done anything before it was there.
        std::erase_if(s.nodes, [&](const wet::Node& n) { return n.agent == agent && n.atMs < kStart + 600; });
    }
    for (int i = 0; i < 10; ++i) {
        const int          who = i % 3 == 2 ? 4 : 0;
        const std::int64_t at  = kStart + 40 + i * 95;
        s.sessions[static_cast<std::size_t>(who)].calls.push_back(at);
        const wet::Key     id  = wet::keyOf("made-up-burst-" + std::to_string(i));
        const auto         n   = static_cast<std::size_t>(i);
        addEvent(s, EventKind::CallStarts, at, who, id);
        addCallNode(s, kCalls[n * 3 % kCalls.size()], id, n + 4000, at, who, -1, i == 9);
    }
    // The first session also did much in the seconds around it.
    for (int i = 0; i < 24; ++i) {
        const std::int64_t at   = kSceneNow - 11'800 + i * 480;
        const auto         seed = static_cast<std::uint64_t>(i) + 5000;
        const wet::Key     id   = wet::keyOf("made-up-rush-" + std::to_string(i));
        if (i % 5 == 0) {
            addNode(s, NodeKind::Thinks, id, at, 0, "thinking", "");
        } else if (i % 5 == 3) {
            addNode(s, NodeKind::Says, id, at, 0, "says", firstWords(kProse[pick(seed, 5)]));
        } else {
            s.sessions[0].calls.push_back(at);
            addEvent(s, EventKind::CallStarts, at, 0, id);
            addCallNode(s, kCalls[pick(seed, kCalls.size())], id, seed, at, 0, -1, i == 23);
        }
    }
    for (wet::Session& q : s.sessions)
        std::sort(q.calls.begin(), q.calls.end());
    sortEvents(s);
    sortNodes(s);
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

Scene bare(int sessions, State state)
{
    constexpr std::array<std::size_t, 6> kShort{1, 8, 3, 10, 12, 13};

    Scene scene;
    scene.madeMs        = kSceneNow;
    scene.quietBeforeMs = kSceneNow - kHour;
    for (int i = 0; i < std::min(sessions, static_cast<int>(kShort.size())); ++i) {
        const auto  at = kShort[static_cast<std::size_t>(i)];
        MadeSession m  = kSessions[at];
        m.state        = state;
        m.calls        = 0;
        m.quietFor     = 20 * kSecond;
        wet::Session s = makeSession(static_cast<int>(at), m);
        s.before       = state;
        s.stateMs      = kSceneNow - 9 * kMinute;
        scene.sessions.push_back(std::move(s));
    }
    return scene;
}

Scene withNode(Scene s, int session, NodeKind kind, std::int64_t atMs, Outcome outcome)
{
    const MadeWords    w     = wordsOf(kind);
    const std::string  id    = "made-up-node-" + std::to_string(s.nodes.size()) + "-" + std::to_string(session);
    const wet::Key     key   = wet::keyOf(id);
    const bool         ended = outcome == Outcome::Done || outcome == Outcome::Failed;
    int                work  = -1;
    if (outcome == Outcome::Running && (kind == NodeKind::Background || kind == NodeKind::Monitor)) {
        wet::Work box;
        box.key         = key;
        box.kind        = kind == NodeKind::Monitor ? WorkKind::Monitor : WorkKind::Shell;
        box.session     = session;
        box.tool        = text(w.name);
        box.label       = text(w.object);
        box.startedMs   = atMs;
        box.life.bornMs = atMs;
        work            = static_cast<int>(s.work.size());
        s.work.push_back(std::move(box));
    }
    addNode(s, kind, key, atMs, session, w.name, w.object, outcome, ended ? atMs + 700 : 0).work = work;
    sortNodes(s);
    return s;
}

Scene kinds(int from, int to, int sessions)
{
    Scene s = bare(sessions, State::Working);
    for (int i = from; i < to; ++i) {
        const auto kind = static_cast<NodeKind>(i);
        const bool runs = kind == NodeKind::Background || kind == NodeKind::Monitor;
        s = withNode(std::move(s), (i - from) % std::max(sessions, 1), kind, kSceneNow - 14'000 - (i - from) * 1500,
                     runs ? Outcome::Running : isCall(kind) ? Outcome::Done : Outcome::None);
    }
    return s;
}

Scene readyFor(Scene s, wet::EventKind kind, int session)
{
    if (kind == wet::EventKind::AgentFinishes) {
        wet::Agent a;
        a.key         = wet::keyOf("made-up-finishing-agent");
        a.session     = session;
        a.type        = text(kAgents[0].type);
        a.task        = text(kAgents[0].task);
        a.running     = true;
        a.lastCallMs  = s.madeMs - 20 * kSecond;
        a.life.bornMs = s.madeMs - 2 * kMinute;
        s.agents.push_back(std::move(a));
    } else if (kind == wet::EventKind::ResultArrives) {
        addNode(s, NodeKind::Shell, wet::keyOf("made-up-awaited-call"), s.madeMs - 20 * kSecond, session, "Bash",
                "git diff --stat", Outcome::Running);
        sortNodes(s);
    }
    return s;
}

Scene withEvent(Scene s, wet::EventKind kind, std::int64_t atMs, int session)
{
    using wet::EventKind;
    wet::Session&  q     = s.sessions[static_cast<std::size_t>(session)];
    const int      to    = session == 0 ? 1 : 0;
    const wet::Key key   = wet::keyOf("made-up-event-" + std::to_string(static_cast<int>(kind)));
    const auto     turns = [&](State state) {
        q.before  = state == State::Working ? State::Idle : State::Working;
        q.state   = state;
        q.stateMs = atMs;
    };
    const auto message = [&](std::int64_t launched) {
        wet::Message m;
        m.key  = key;
        m.atMs = m.seenMs = launched;
        m.from = session;
        m.to   = to;
        m.words = text("The station list is final");
        addEvent(s, EventKind::MessageCharges, launched - 700, session, key);
        addEvent(s, EventKind::MessageLaunches, launched, session, key, -1, to);
        addEvent(s, EventKind::MessageLands, launched + wet::kFlyMs, session, key, -1, to);
        s.messages.push_back(std::move(m));
    };

    switch (kind) {
    case EventKind::SessionAppears:
        q.life.bornMs = atMs;
        addEvent(s, kind, atMs, session, q.key);
        break;
    case EventKind::SessionEnds:
        q.life.goneMs = atMs;
        addEvent(s, kind, atMs, session, q.key);
        break;
    case EventKind::SessionWaits:
        turns(State::NeedsYou);
        q.attention = text("asks: Which of the two lamp schedules should win?");
        addEvent(s, kind, atMs, session, q.key);
        break;
    case EventKind::SessionRests:
        turns(State::Idle);
        addEvent(s, kind, atMs, session, q.key);
        break;
    case EventKind::SessionWakes:
        turns(State::Working);
        addEvent(s, kind, atMs, session, q.key);
        break;
    case EventKind::AgentBorn: {
        wet::Agent a;
        a.key         = key;
        a.session     = session;
        a.type        = text(kAgents[1].type);
        a.task        = text(kAgents[1].task);
        a.running     = true;
        a.life.bornMs = atMs;
        addEvent(s, kind, atMs, session, key, static_cast<int>(s.agents.size()));
        s.agents.push_back(std::move(a));
        break;
    }
    case EventKind::AgentFinishes:
        for (std::size_t i = 0; i < s.agents.size(); ++i) {
            wet::Agent& a = s.agents[i];
            if (a.session != session || !a.running)
                continue;
            a.running     = false;
            a.life.goneMs = atMs;
            addEvent(s, kind, atMs, session, a.key, static_cast<int>(i));
            break;
        }
        break;
    case EventKind::CallStarts:
        q.calls.push_back(atMs);
        q.lastMs = q.lastCallMs = atMs;
        addNode(s, NodeKind::Read, key, atMs, session, "Read", "line_reader.cpp", Outcome::Running);
        addEvent(s, kind, atMs, session, key);
        break;
    case EventKind::ResultArrives:
        for (wet::Node& n : s.nodes) {
            if (n.session != session || n.outcome != Outcome::Running || n.work >= 0)
                continue;
            n.outcome = Outcome::Done;
            n.endMs = n.endSeenMs = atMs;
            addEvent(s, kind, atMs, session, n.key, n.agent);
            break;
        }
        break;
    case EventKind::MessageLaunches: message(atMs); break;
    case EventKind::MessageLands:    message(atMs - wet::kFlyMs); break;
    case EventKind::MessageFails:
        addEvent(s, EventKind::MessageCharges, atMs - 1400, session, key);
        addEvent(s, kind, atMs, session, key);
        break;
    default:
        // SessionCompacts, MessageCharges, and one that is new.
        addEvent(s, kind, atMs, session, kind == EventKind::MessageCharges ? key : q.key);
        break;
    }
    sortEvents(s);
    sortNodes(s);
    return s;
}

Scene everyKind()
{
    using wet::EventKind;
    Scene s = kinds(0, wet::kNodeKinds, 6);
    for (int i = 0; i < wet::kEventKinds; ++i) {
        const auto kind = static_cast<EventKind>(i);
        const int  who  = kind == EventKind::SessionWaits     ? 1
                          : kind == EventKind::SessionRests   ? 2
                          : kind == EventKind::SessionAppears ? 3
                          : kind == EventKind::SessionEnds    ? 4
                          : kind == EventKind::SessionWakes   ? 5
                                                              : 0;
        s = withEvent(readyFor(std::move(s), kind, who), kind, kSceneNow - 600 - (i * 700) % 9000, who);
    }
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
    sortNodes(out);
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
