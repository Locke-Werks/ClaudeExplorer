// What the transcripts say, one record for each thing. Every line in here is made up.
#include "check.h"
#include "feed/records.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace cx;
using namespace cx::wet;

namespace {

constexpr std::int64_t T0   = 1'797'000'000'000;
constexpr std::int64_t kSec = 1000;
constexpr std::int64_t kMin = 60'000;

std::string iso(std::int64_t ms)
{
    const std::time_t s = static_cast<std::time_t>(ms / 1000);
    std::tm           t{};
    gmtime_s(&t, &s);
    char out[40];
    std::snprintf(out, sizeof out, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", t.tm_year + 1900, t.tm_mon + 1,
                  t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, static_cast<int>(ms % 1000));
    return out;
}

// One transcript in a folder of its own, and a reader of it.
struct World {
    fs::path     folder, file;
    RecordReader reader;
    std::string  agent;
    int          count = 0;
    std::int64_t now   = T0;

    explicit World(std::string agentId = {}) : agent(std::move(agentId))
    {
        static int number = 0;
        // Beside the program, so that what is deleted afterwards is only build output.
        wchar_t program[2048]{};
        GetModuleFileNameW(nullptr, program, 2047);
        folder = fs::path(program).parent_path() /
                 ("wetware-records-"+ std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++number));
        fs::create_directories(folder);
        file = folder / "made-up.jsonl";
        write("");
    }
    ~World()
    {
        std::error_code ec;
        fs::remove_all(folder, ec);
    }

    void write(const std::string& text) { std::ofstream(file, std::ios::binary) << text; }
    void append(const std::string& text) { std::ofstream(file, std::ios::binary | std::ios::app) << text; }

    // The start of a record as Claude Code writes it. `rest` are its other members.
    std::string record(const std::string& type, std::int64_t atMs, const std::string& rest)
    {
        return R"({"parentUuid":null,"type":")" + type + R"(","uuid":"u)" + std::to_string(++count) +
               R"(","timestamp":")" + iso(atMs) + "\"," + rest + "}\n";
    }
    std::string user(std::int64_t atMs, const std::string& text, const std::string& more = {})
    {
        return record("user", atMs, R"("message":{"role":"user","content":")" + text + "\"}" + more);
    }
    std::string block(std::int64_t atMs, const std::string& answer, const std::string& json,
                      const std::string& more = {})
    {
        return record("assistant", atMs,
                      R"("message":{"id":")" + answer + R"(","model":"claude-made-1","content":[)" + json + "]}" +
                          more);
    }
    std::string call(std::int64_t atMs, const std::string& id, const std::string& tool, const std::string& input)
    {
        return block(atMs, "m-" + id,
                     R"({"type":"tool_use","id":")" + id + R"(","name":")" + tool + R"(","input":)" + input + "}");
    }
    std::string result(std::int64_t atMs, const std::string& id, bool failed = false,
                       const std::string& text = "fine", const std::string& more = {})
    {
        return record("user", atMs,
                      R"("message":{"role":"user","content":[{"type":"tool_result","tool_use_id":")" + id +
                          R"(","is_error":)" + (failed ? "true" : "false") + R"(,"content":")" + text + "\"}]}" +
                          more);
    }
    std::string system(std::int64_t atMs, const std::string& subtype, const std::string& more = {})
    {
        return record("system", atMs, R"("subtype":")" + subtype + "\"" + more);
    }
    std::string attachment(std::int64_t atMs, const std::string& type, const std::string& more = {})
    {
        return record("attachment", atMs, R"("attachment":{"type":")" + type + "\"" + more + "}");
    }

    bool poll() { return reader.poll({{file, "s", agent}}, now); }
    void pollAll()
    {
        do
            poll();
        while (reader.more());
    }
    const std::vector<Record>& all() const
    {
        static const std::vector<Record> none;
        const auto* found = reader.of("s", agent);
        return found ? *found : none;
    }
    const Record* find(const std::string& id) const
    {
        for (const Record& r : all()) {
            if (r.id == id)
                return &r;
        }
        return nullptr;
    }
    // What one line alone makes, as "name|object" for each record.
    std::string shown(const std::string& text, NodeKind kind)
    {
        const std::size_t before = all().size();
        append(text);
        poll();
        std::string out;
        for (std::size_t i = before; i < all().size(); ++i) {
            const Record& r = all()[i];
            out += (out.empty() ? "" : ", ") + r.name + "|" + r.object;
            if (r.kind != kind)
                out += " of another kind";
        }
        return out;
    }
};

#define SHOWS(text, kind, expected)                                                                \
    do {                                                                                           \
        const std::string got = w.shown(text, kind);                                               \
        CHECK_NOTE(got == (expected), got);                                                        \
    } while (false)

bool uniqueAndSorted(const std::vector<Record>& records)
{
    std::set<std::string> ids;
    for (const Record& r : records)
        ids.insert(r.id);
    return ids.size() == records.size() &&
           std::is_sorted(records.begin(), records.end(),
                          [](const Record& a, const Record& b) { return a.atMs < b.atMs; });
}

} // namespace

TEST(toolFamilies)
{
    CHECK(kindOfTool("NotebookRead") == NodeKind::Read);
    CHECK(kindOfTool("MultiEdit") == NodeKind::Edit);
    CHECK(kindOfTool("Write") == NodeKind::Write);
    CHECK(kindOfTool("ToolSearch") == NodeKind::Search);
    CHECK(kindOfTool("PowerShell") == NodeKind::Shell);
    CHECK(kindOfTool("Monitor") == NodeKind::Monitor);
    CHECK(kindOfTool("WebSearch") == NodeKind::Web);
    CHECK(kindOfTool("mcp__one__two") == NodeKind::Mcp);
    CHECK(kindOfTool("Skill") == NodeKind::Skill);
    CHECK(kindOfTool("Workflow") == NodeKind::Spawn);
    CHECK(kindOfTool("PushNotification") == NodeKind::Send);
    CHECK(kindOfTool("TodoWrite") == NodeKind::Tasks);
    CHECK(kindOfTool("ExitPlanMode") == NodeKind::Plan);
    CHECK(kindOfTool("AskUserQuestion") == NodeKind::Question);
    CHECK(kindOfTool("RemoteTrigger") == NodeKind::Wakeup);
    CHECK(kindOfTool("SomethingNew") == NodeKind::Tool);
    CHECK(kindOfTool("") == NodeKind::Tool);
}

TEST(toolNames)
{
    CHECK(nameOfTool("TaskUpdate") == "TaskUpdate");
    CHECK(nameOfTool("mcp__some_server__do_it") == "some_server: do_it");
    CHECK(nameOfTool("mcp__") == "mcp__");
    CHECK(nameOfTool("mcp__half") == "mcp__half");
}

TEST(toolObjects)
{
    CHECK(objectOfTool("Read", "C:\\made up\\one.cpp") == "one.cpp");
    CHECK(objectOfTool("Edit", "/a/b/two.h") == "two.h");
    CHECK(objectOfTool("Edit", "/a/b/a name that was cu ...").empty());
    CHECK(objectOfTool("Grep", "a in b in C:/folder") == "a in b");
    CHECK(objectOfTool("Grep", "fish in water") == "fish in water");
    CHECK(objectOfTool("Bash", "cd \"C:/a && b\" && X=1 Y='2 3' make all") == "make all");
    CHECK(objectOfTool("Bash", "# why\nexport A=b; ls -l\nsecond") == "ls -l");
    CHECK(objectOfTool("PowerShell", "$env:A = 'b'; Get-Item x") == "Get-Item x");
    CHECK(objectOfTool("Bash", "cd /only") == "cd /only");
    CHECK(objectOfTool("Bash", "A=1") == "A=1");
    CHECK(objectOfTool("WebFetch", "https://me:word@www.example.com:80/a?b") == "example.com");
    CHECK(objectOfTool("WebSearch", "how deep is it") == "how deep is it");
    CHECK(objectOfTool("ExitPlanMode", "the plan").empty());
    CHECK(objectOfTool("Other", "").empty());

    std::string wide;
    for (int i = 0; i < 60; ++i)
        wide += "\xC3\xA9";
    wide.insert(0, "x");
    const std::string cut = objectOfTool("Agent", wide);
    CHECK(cut.size() == 79);
    CHECK(cut.substr(77) == "\xC3\xA9");
}

TEST(callsAndResults)
{
    World w;
    w.append(w.call(T0 - 50 * kSec, "c1", "Bash", R"({"command":"cd /x && make all","description":"d"})"));
    CHECK(w.poll());
    CHECK(w.find("c1") && w.find("c1")->outcome == Outcome::Running);
    CHECK(w.find("c1")->kind == NodeKind::Shell && w.find("c1")->object == "make all");
    CHECK(!w.poll());

    w.append(w.result(T0 - 40 * kSec, "c1"));
    CHECK(w.poll());
    CHECK(w.find("c1")->outcome == Outcome::Done && w.find("c1")->endMs == T0 - 40 * kSec);

    // The result first.
    w.append(w.result(T0 - 30 * kSec, "c2", true));
    w.poll();
    CHECK(!w.find("c2"));
    w.append(w.call(T0 - 35 * kSec, "c2", "Read", R"({"file_path":"C:\\a\\b.txt"})"));
    w.poll();
    CHECK(w.find("c2")->outcome == Outcome::Failed && w.find("c2")->endMs == T0 - 30 * kSec);
    CHECK(w.find("c2")->object == "b.txt");

    w.append(w.call(T0 - 20 * kSec, "c3", "PowerShell", R"({"command":"wait"})") +
             w.result(T0 - 19 * kSec, "c3", false, "started", R"(,"toolUseResult":{"backgroundTaskId":"b1"})"));
    w.append(w.call(T0 - 18 * kSec, "c4", "Monitor", R"({"command":"tail x","description":"the build"})") +
             w.result(T0 - 17 * kSec, "c4", false, "armed", R"(,"toolUseResult":{"taskId":"b2"})"));
    w.poll();
    CHECK(w.find("c3")->kind == NodeKind::Background && w.find("c3")->outcome == Outcome::Done);
    CHECK(w.find("c4")->kind == NodeKind::Monitor && w.find("c4")->object == "the build");
    CHECK(uniqueAndSorted(w.all()));
}

TEST(objectsOfCalls)
{
    World      w;
    auto       object = [&, n = 0](const std::string& tool, const std::string& input) mutable {
        const std::string id = "o" + std::to_string(++n);
        w.append(w.call(T0 - kMin, id, tool, input));
        w.poll();
        return w.find(id) ? w.find(id)->object : std::string("nothing");
    };
    CHECK(object("Grep", R"({"pattern":"a in b/c","path":"d"})") == "a in b/c");
    CHECK(object("WebFetch", R"({"url":"https://example.com/x","prompt":"p"})") == "example.com");
    CHECK(object("Skill", R"({"skill":"made-up","args":"a"})") == "made-up");
    CHECK(object("Agent", R"({"prompt":"long","description":"look around"})") == "look around");
    CHECK(object("SendMessage", R"({"summary":"s","to":"other"})") == "other");
    CHECK(object("SendUserFile", R"({"files":["C:/a/pic.png"]})") == "pic.png");
    CHECK(object("AskUserQuestion", R"({"questions":[{"question":"Which one?"}]})") == "Which one?");
    CHECK(object("ScheduleWakeup", R"({"delaySeconds":300})") == "in 5m 0s");
    CHECK(object("TodoWrite", R"({"todos":[{"content":"a","status":"completed"},{"content":"b","status":"in_progress"}]})") == "b");
    CHECK(object("EnterPlanMode", "{}").empty());
    CHECK(object("mcp__x__y", R"({"n":1,"what":"first words"})") == "first words");
    CHECK(object("Bash", "7").empty());

    // A change of a task only has its number. Its name was in the result of the call
    // that made it.
    w.append(w.call(T0 - kMin, "t1", "TaskCreate", R"({"subject":"Paint it"})") +
             w.result(T0 - kMin, "t1", false, "ok", R"(,"toolUseResult":{"task":{"id":"3","subject":"Paint it"}})"));
    CHECK(object("TaskUpdate", R"({"taskId":"3","status":"completed"})") == "Paint it");
}

TEST(denials)
{
    World w;
    w.append(w.call(T0 - 9 * kSec, "c1", "Bash", R"({"command":"x"})") +
             w.result(T0 - 8 * kSec, "c1", true, "The user doesn't want to proceed with this tool use. More."));
    w.append(w.call(T0 - 7 * kSec, "c2", "Write", R"({"file_path":"x"})") +
             w.result(T0 - 6 * kSec, "c2", true,
                      "Permission for this action was denied by the Claude Code auto mode classifier."));
    w.append(w.result(T0 - 4 * kSec, "c3", true, "no", R"(,"toolDenialKind":"permission-rule")"));
    w.append(w.call(T0 - 5 * kSec, "c3", "Edit", R"({"file_path":"x"})"));
    w.append(w.call(T0 - 3 * kSec, "c4", "Bash", R"({"command":"x"})") +
             w.result(T0 - 2 * kSec, "c4", true, "cat: Permission denied"));
    w.poll();
    CHECK(w.find("c1")->outcome == Outcome::Failed);
    CHECK(w.find("denied:c1") && w.find("denied:c1")->kind == NodeKind::Denied);
    CHECK(w.find("denied:c1")->name == "denied" && w.find("denied:c1")->object == "Bash");
    CHECK(w.find("denied:c2") && w.find("denied:c2")->object == "Write");
    CHECK(w.find("denied:c3") && w.find("denied:c3")->object == "Edit");
    CHECK(!w.find("denied:c4"));
}

TEST(whatBeginsATurn)
{
    World w;
    SHOWS(w.user(T0, "  Do this\\nand that"), NodeKind::Prompt, "prompt|Do this");
    SHOWS(w.user(T0, "typed", R"(,"origin":{"kind":"human"},"promptSource":"typed")"), NodeKind::Prompt, "prompt|typed");
    SHOWS(w.user(T0, "<command-name>/tidy</command-name>\\n<command-message>tidy</command-message>\\n<command-args>all of it</command-args>"),
          NodeKind::Skill, "/tidy|all of it");
    SHOWS(w.user(T0, "<command-message>tidy</command-message>\\n<command-name>/tidy</command-name>"), NodeKind::Skill, "/tidy|");
    SHOWS(w.user(T0, "<local-command-stdout>words</local-command-stdout>"), NodeKind::Other, "");
    SHOWS(w.user(T0, "<task-notification>\\n<task-id>x</task-id>\\n<summary>The build ended</summary>\\n</task-notification>",
                 R"(,"origin":{"kind":"task-notification"})"),
          NodeKind::Told, "message|The build ended");
    SHOWS(w.user(T0, "Another Claude session sent a message:\\n<cross-session-message from=\\\"a\\\">\\nHello there\\n</cross-session-message>",
                 R"(,"isMeta":true,"origin":{"kind":"peer"})"),
          NodeKind::Told, "message|Hello there");
    SHOWS(w.user(T0, "[Request interrupted by user for tool use]"), NodeKind::Interrupt, "interrupted|");
    SHOWS(w.user(T0, "<system-reminder>be good</system-reminder>", R"(,"isMeta":true)"), NodeKind::Other, "");
    SHOWS(w.user(T0, "Base directory for this skill: C:\\\\s\\\\made-up\\n\\nText", R"(,"isMeta":true)"),
          NodeKind::Context, "context|made-up");
    SHOWS(w.user(T0, "Go on", R"(,"isMeta":true)"), NodeKind::Context, "context|Go on");
    SHOWS(w.user(T0, "Stop hook feedback:\\nnot yet", R"(,"isMeta":true)"), NodeKind::Told, "message|Stop hook feedback:");
    SHOWS(w.record("user", T0, R"("message":{"content":[{"type":"image","source":{}}]})"), NodeKind::Prompt, "prompt|image");
    SHOWS(w.record("user", T0, R"("message":{"content":[{"type":"text","text":"one"},{"type":"text","text":"two"}]})"),
          NodeKind::Prompt, "prompt|one");
}

TEST(subagents)
{
    World w("a1");
    SHOWS(w.user(T0, "Look at it", R"(,"isSidechain":true)"), NodeKind::Told, "message|Look at it");
    CHECK(w.reader.of("s", "") == nullptr);
    CHECK(w.reader.of("s", "a1") != nullptr);

    World old;
    CHECK(old.shown(old.user(T0, "Look", R"(,"isSidechain":true)"), NodeKind::Told) == "message|Look");
}

TEST(answers)
{
    World w;
    SHOWS(w.block(T0, "m1", R"({"type":"thinking","thinking":"SECRET","signature":"s1"})", R"(,"apiBlockIndex":0)"),
          NodeKind::Thinks, "thinking|");
    SHOWS(w.block(T0, "m1", R"({"type":"text","text":"## Now this\nand more"})", R"(,"apiBlockIndex":1)"),
          NodeKind::Says, "says|Now this");
    // The same again in a record of its own, with and without its number.
    SHOWS(w.block(T0, "m1", R"({"type":"text","text":"## Now this\nand more"})", R"(,"apiBlockIndex":1)"), NodeKind::Says, "");
    SHOWS(w.block(T0, "m2", R"({"type":"text","text":"Again"})"), NodeKind::Says, "says|Again");
    SHOWS(w.block(T0, "m2", R"({"type":"text","text":"Again"})"), NodeKind::Says, "");
    SHOWS(w.block(T0, "m2", R"({"type":"text","text":"Other"})"), NodeKind::Says, "says|Other");
    SHOWS(w.block(T0, "m2", R"({"type":"new_block"})"), NodeKind::Other, "new_block|");
    for (const Record& r : w.all())
        CHECK((r.id + r.name + r.object).find("SECRET") == std::string::npos);

    SHOWS(w.block(T0, "m3", R"({"type":"text","text":"Overloaded"})", R"(,"requestId":"r1","isApiErrorMessage":true)"),
          NodeKind::Error, "error|Overloaded");
    SHOWS(w.system(T0, "model_refusal_no_fallback", R"(,"content":"No","requestId":"r1")"), NodeKind::Error, "");
    SHOWS(w.system(T0, "model_refusal_no_fallback", R"(,"content":"No","requestId":"r2")"), NodeKind::Error, "error|No");
    SHOWS(w.record("assistant", T0, R"("message":{"id":"m4","content":[],"stop_reason":"max_tokens"})"),
          NodeKind::Error, "error|cut off at the token limit");
    SHOWS(w.record("assistant", T0, R"("message":{"id":"m5","content":[],"stop_reason":"refusal"})"), NodeKind::Error, "error|refused");
}

TEST(systemRecords)
{
    World w;
    SHOWS(w.system(T0, "turn_duration", R"(,"durationMs":192000)"), NodeKind::TurnEnds, "turn ends|3m 12s");
    SHOWS(w.system(T0, "compact_boundary", R"(,"compactMetadata":{"trigger":"auto"})"), NodeKind::Compaction, "compacted|auto");
    SHOWS(w.user(T0 + 5, "This session is being continued", R"(,"isCompactSummary":true)"), NodeKind::Compaction, "");
    SHOWS(w.system(T0, "stop_hook_summary", R"(,"hookErrors":[],"preventedContinuation":false)"), NodeKind::Hook, "");
    SHOWS(w.system(T0, "stop_hook_summary", R"(,"hookErrors":["It broke"])"), NodeKind::Hook, "hook|It broke");
    SHOWS(w.system(T0, "stop_hook_summary", R"(,"preventedContinuation":true,"stopReason":"wait")"), NodeKind::Hook, "hook|wait");
    SHOWS(w.system(T0, "informational", R"(,"content":"Mind this")"), NodeKind::Notice, "notice|Mind this");
    SHOWS(w.system(T0, "some_new_thing"), NodeKind::Notice, "notice|some new thing");
    SHOWS(w.system(T0, "local_command", R"(,"content":"<command-name>/model</command-name>")"), NodeKind::Skill, "/model|");
    SHOWS(w.system(T0, "local_command", R"(,"content":"<local-command-stdout>x</local-command-stdout>")"), NodeKind::Skill, "");

    World alone;
    CHECK(alone.shown(alone.user(T0, "Summary", R"(,"isCompactSummary":true)"), NodeKind::Compaction) == "compacted|");
}

TEST(attachments)
{
    World w;
    for (const char* event : {"hook_cancelled", "hook_blocking_error", "hook_non_blocking_error", "hook_additional_context"})
        SHOWS(w.attachment(T0, event, R"(,"hookName":"Stop:x")"), NodeKind::Hook, "hook|Stop:x");
    SHOWS(w.attachment(T0, "nested_memory", R"(,"path":"C:/a/CLAUDE.md")"), NodeKind::Context, "context|CLAUDE.md");
    SHOWS(w.attachment(T0, "instructions", R"(,"files":[{"path":"C:/a/CLAUDE.md"},{"path":"b"}])"), NodeKind::Context, "context|CLAUDE.md +1");
    SHOWS(w.attachment(T0, "invoked_skills", R"(,"skills":[{"name":"made-up"}])"), NodeKind::Context, "context|made-up");
    SHOWS(w.attachment(T0, "compact_file_reference", R"(,"filename":"C:/a/b.cpp")"), NodeKind::Context, "context|b.cpp");
    SHOWS(w.attachment(T0, "task_reminder", R"(,"content":[])"), NodeKind::Context, "context|task reminder");
    SHOWS(w.attachment(T0, "edited_text_file", R"(,"filename":"C:/a/b.cpp","snippet":"x")"), NodeKind::FileChange, "file changed|b.cpp");
    SHOWS(w.attachment(T0, "task_status", R"(,"description":"The build")"), NodeKind::Told, "message|The build");
    SHOWS(w.attachment(T0, "brand_new"), NodeKind::Other, "brand_new|");
    for (const char* type : {"skill_listing", "deferred_tools_delta", "deferred_tools_new", "mcp_instructions_delta",
                             "environment", "date", "session_context", "output_style", "output_style_instructions",
                             "total_tokens_reminder", "thinking_drop", "command_permissions",
                             "read_truncation_notice", "remote_session_change", "critical_system_reminder",
                             "silent_turn_reminder", "hook_success"})
        SHOWS(w.attachment(T0, type), NodeKind::Other, "");
}

TEST(theQueue)
{
    World      w;
    const auto enqueue = [&](std::int64_t at, const std::string& text) {
        return R"({"type":"queue-operation","operation":"enqueue","timestamp":")" + iso(at) + R"(","sessionId":"s","content":")" + text + "\"}\n";
    };
    SHOWS(enqueue(T0, "And this"), NodeKind::Queued, "queued|And this");
    SHOWS(R"({"type":"queue-operation","operation":"dequeue","timestamp":")" + iso(T0) + "\"}\n", NodeKind::Queued, "");
    // The same words when they reach the model, and others that were never queued.
    SHOWS(w.attachment(T0 + 9, "queued_command", R"(,"prompt":"And this")"), NodeKind::Queued, "");
    SHOWS(w.attachment(T0 + 9, "queued_command", R"(,"prompt":"Not seen")"), NodeKind::Queued, "queued|Not seen");
}

TEST(changesOnly)
{
    World      w;
    const auto mode       = [](const std::string& m) { return R"({"type":"mode","mode":")" + m + "\"}\n"; };
    const auto permission = [](const std::string& m) { return R"({"type":"permission-mode","permissionMode":")" + m + "\"}\n"; };
    auto       answer     = [&, n = 0](const std::string& model) mutable {
        return w.record("assistant", T0, R"("message":{"id":"a)" + std::to_string(++n) + R"(","model":")" + model + R"(","content":[]})");
    };
    SHOWS(w.user(T0, "Go", R"(,"cwd":"C:\\one")"), NodeKind::Prompt, "prompt|Go");
    SHOWS(mode("normal") + permission("default") + mode("normal"), NodeKind::Mode, "");
    SHOWS(permission("plan"), NodeKind::Mode, "mode|plan");
    SHOWS(w.attachment(T0, "plan_mode") + permission("plan"), NodeKind::Mode, "");
    SHOWS(w.attachment(T0, "plan_mode_exit"), NodeKind::Mode, "mode|plan ends");
    SHOWS(w.attachment(T0, "auto_mode", R"(,"bypass":false)"), NodeKind::Mode, "");
    SHOWS(permission("default"), NodeKind::Mode, "mode|default");
    SHOWS(w.attachment(T0, "auto_mode", R"(,"bypass":false)"), NodeKind::Mode, "mode|auto");
    SHOWS(mode("other"), NodeKind::Mode, "mode|other");

    SHOWS(answer("claude-made-1-20260101") + answer("claude-made-1") + answer("<synthetic>"), NodeKind::Model, "");
    SHOWS(w.attachment(T0, "model", R"(,"identity":{"modelId":"claude-made-2[1m]"})"), NodeKind::Model, "model|claude-made-2");
    SHOWS(answer("claude-made-2"), NodeKind::Model, "");
    SHOWS(answer("claude-made-1"), NodeKind::Model, "model|claude-made-1");

    SHOWS(w.system(T0, "turn_duration", R"(,"durationMs":1000,"cwd":"C:\\one")"), NodeKind::TurnEnds, "turn ends|1s");
    SHOWS(w.record("attachment", T0, R"("cwd":"C:\\one\\two","attachment":{"type":"date"})"), NodeKind::Place, "folder|two");
}

TEST(unknownAndHiddenTypes)
{
    World w;
    SHOWS(w.user(T0, "Go"), NodeKind::Prompt, "prompt|Go");
    SHOWS(w.record("brand-new", T0, R"("x":1)"), NodeKind::Other, "brand-new|");
    // Without a time, and written again without a change.
    SHOWS("{\"type\":\"latch\",\"v\":1}\n{\"type\":\"latch\",\"v\":1}\n", NodeKind::Other, "latch|");
    SHOWS("{\"type\":\"latch\",\"v\":2}\n", NodeKind::Other, "latch|");
    CHECK(w.all().back().atMs == T0);
    for (const char* type : {"last-prompt", "custom-title", "ai-title", "agent-name", "session-owner",
                             "file-history-snapshot", "file-history-delta", "cost-state", "call-started",
                             "declined-call", "tools-used", "bridge-session", "agent-setting", "derived-from",
                             "fork-context-ref", "data-flow-records", "api-request", "api-request-blob"}) {
        SHOWS("{\"type\":\"" + std::string(type) + "\",\"v\":1}\n", NodeKind::Other, "");
        SHOWS(w.record(type, T0, R"("x":1)"), NodeKind::Other, "");
    }
    SHOWS(w.call(T0, "n1", "BrandNew", "{}"), NodeKind::Tool, "BrandNew|");
}

TEST(growsInPieces)
{
    World             w;
    const std::string text = w.user(T0 - 9, "First \xC3\xA9") + w.call(T0 - 8, "c1", "Read", R"({"file_path":"a"})") +
                             w.result(T0 - 7, "c1") + w.user(T0 - 6, "Last");
    for (std::size_t at = 0; at < text.size(); at += 37) {
        w.append(text.substr(at, 37));
        w.poll();
        CHECK(!w.reader.more());
    }
    CHECK(w.all().size() == 3);
    CHECK(w.all().front().object == "First \xC3\xA9" && w.all().back().object == "Last");
    CHECK(w.find("c1")->outcome == Outcome::Done);
    CHECK(uniqueAndSorted(w.all()));
}

TEST(brokenLines)
{
    World w;
    w.append("\n\r\n{\n{\"type\":\nnull\n[]\n7\n{}\n\xFF\xFE\x01\n{\"type\":5,\"timestamp\":{}}\n");
    w.append("{\"type\":\"user\"}\n{\"type\":\"assistant\",\"message\":7}\n{\"type\":\"attachment\"}\n{\"type\":\"system\"}\n");
    w.append(std::string(5000, '[') + "\n");
    w.append(w.record("user", T0, R"("message":{"content":[7,null,{"type":"tool_result"},{"type":"text"}]})"));
    w.append(w.record("assistant", T0, R"("message":{"content":[7,{"type":"tool_use"},{"type":"text","text":5}]})"));
    w.append(w.user(T0, "a \xFF\xC3 b"));
    w.poll();
    CHECK(!w.all().empty() && w.all().back().object == "a  b");

    fs::remove(w.file);
    w.poll();
    CHECK(!w.all().empty());
    w.reader.poll({}, T0);
    CHECK(w.reader.of("s", "") == nullptr);
    w.reader.poll({{w.folder / "never.jsonl", "n", ""}}, T0);
    CHECK(w.reader.of("n", "") == nullptr);
    CHECK(!w.reader.more());
}

TEST(aLineThatIsTooLong)
{
    World w;
    w.append(w.user(T0 - 2, "Before"));
    w.append(w.user(T0 - 1, std::string(33u << 20, 'x')));
    w.append(w.user(T0, "After"));
    w.pollAll();
    CHECK(w.all().size() == 2);
    CHECK(w.all().back().object == "After");

    // One that is long, but not too long.
    w.append(w.user(T0 + 1, std::string(9u << 20, 'y')) + w.user(T0 + 2, "End"));
    w.pollAll();
    CHECK(w.all().size() == 4);
}

TEST(oneHour)
{
    World w;
    w.append(w.user(T0 - 61 * kMin, "Too old") + w.user(T0 - 59 * kMin, "Old") +
             w.call(T0 - 58 * kMin, "c1", "Bash", R"({"command":"long"})"));
    w.poll();
    CHECK(w.all().size() == 2);

    // A call that still runs stays, and goes when it has ended.
    w.now = T0 + 30 * kMin;
    CHECK(!w.poll());
    CHECK(w.all().size() == 1 && w.find("c1"));
    w.append(w.result(w.now, "c1"));
    CHECK(w.poll());
    CHECK(w.all().empty());
}

TEST(aCallThatWasCutOff)
{
    World w;
    w.append(w.call(T0 - 9, "c1", "Bash", R"({"command":"x"})") + w.user(T0, "Next"));
    w.poll();
    CHECK(w.find("c1")->outcome == Outcome::Unknown);
    w.append(w.result(T0 + 1, "c1"));
    w.poll();
    CHECK(w.find("c1")->outcome == Outcome::Done);
}

TEST(aLongFileInSteps)
{
    World             w;
    const std::string filler(20'000, 'z');
    std::string       text;
    // Three hours, and 30 MB in the last one.
    for (int i = 0; i < 3000; ++i)
        text += w.user(T0 - 180 * kMin + i * 2 * kMin / 50, "old " + filler);
    for (int i = 0; i < 1500; ++i)
        text += w.user(T0 - 50 * kMin + i * kSec, "new " + std::to_string(i) + " " + filler);
    w.write(text);

    int polls = 0;
    do {
        w.poll();
        ++polls;
        CHECK(uniqueAndSorted(w.all()));
        if (polls == 1)
            CHECK(w.reader.more() && !w.all().empty() && w.all().size() < 1000);
    } while (w.reader.more() && polls < 100);
    // The two hours before are never read whole.
    CHECK_NOTE(polls >= 4 && polls <= 6, std::to_string(polls));
    CHECK(w.all().size() == 1500);
    CHECK(w.all().front().object.starts_with("new 0 "));
}

TEST(theOthersGoOnMeanwhile)
{
    World       w;
    const fs::path small = w.folder / "small.jsonl";
    std::ofstream(small, std::ios::binary) << w.user(T0 - 5, "One");
    std::vector<RecordReader::Source> sources = {{small, "small", ""}};
    w.reader.poll(sources, T0);

    std::string text;
    for (int i = 0; i < 1000; ++i)
        text += w.user(T0 - kMin + i, std::string(20'000, 'z'));
    w.write(text);
    sources.insert(sources.begin(), {w.file, "s", ""});
    std::ofstream(small, std::ios::binary | std::ios::app) << w.user(T0 - 4, "Two");
    w.reader.poll(sources, T0);
    CHECK(w.reader.more());
    CHECK(w.reader.of("small", "")->size() == 2);
}

TEST(notMoreThanTheNewest)
{
    World       w;
    std::string text = w.call(T0 - 30 * kMin, "c1", "Bash", R"({"command":"long"})");
    for (int i = 0; i < 2500; ++i)
        text += w.block(T0 - 20 * kMin + i, "m" + std::to_string(i), R"({"type":"text","text":"x"})");
    w.write(text);
    w.pollAll();
    CHECK(w.all().size() == 2000);
    CHECK(w.find("c1"));   // still running
    CHECK(w.all().back().atMs == T0 - 20 * kMin + 2499);
}

TEST(startsAnew)
{
    World w;
    const std::string one = w.user(T0 - 9, "One");
    w.append(one + w.user(T0 - 8, "Two"));
    w.poll();
    const std::string id = w.all().front().id;
    w.write(one);   // shorter
    CHECK(w.poll());
    CHECK(w.all().size() == 1 && w.all().front().id == id);

    // Another file under the same name, and longer.
    const fs::path other = w.folder / "other";
    std::ofstream(other, std::ios::binary) << w.user(T0 - 3, "Three") + w.user(T0 - 2, "Four") + w.user(T0 - 1, "Five");
    fs::rename(other, w.file);
    CHECK(w.poll());
    CHECK(w.all().size() == 3 && w.all().front().object == "Three");
}

TEST(othersMayWriteAndDelete)
{
    World w;
    w.append(w.user(T0, "One"));
    const HANDLE writer = CreateFileW(w.file.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(writer != INVALID_HANDLE_VALUE);
    w.poll();
    CloseHandle(writer);
    CHECK(w.all().size() == 1);
}
