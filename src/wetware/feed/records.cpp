#include "feed/records.h"

#include "claude_files.h"
#include "feed/clean_text.h"
#include "json.h"
#include "strutil.h"
#include "tool_summary.h"
#include "transcript_text.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <deque>
#include <functional>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace cx::wet {
namespace {

using gui::cf::intField;
using gui::cf::iso8601Ms;
using gui::cf::stringField;
using json::Value;

constexpr std::size_t kMostObject  = 80;   // bytes
constexpr std::size_t kMostName    = 60;
constexpr std::size_t kMostRecords = 2000;

constexpr std::size_t kChunk    = 1u << 20;
constexpr std::size_t kMostLine = 32u << 20;

// Records are written when they are done and carry the time they began, so a file is
// only roughly in the order of time.
constexpr std::int64_t kSlackMs = 10 * 60'000;

constexpr std::int64_t kProbe      = 64 * 1024;
constexpr int          kMostProbes = 16;   // in a row, when a long line has no time in it

// A compaction writes a boundary and a summary. Both are the same event.
constexpr std::int64_t kSameCompactionMs = 60'000;

// ------------------------------------------------------------------- files

struct CloseHandleOf {
    void operator()(HANDLE h) const { CloseHandle(h); }
};
using OpenFile = std::unique_ptr<std::remove_pointer_t<HANDLE>, CloseHandleOf>;

OpenFile openShared(const fs::path& file)
{
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    return OpenFile(h == INVALID_HANDLE_VALUE ? nullptr : h);
}

std::string readAt(HANDLE h, std::int64_t from, std::int64_t bytes)
{
    LARGE_INTEGER seek{};
    seek.QuadPart = from;
    if (bytes <= 0 || !SetFilePointerEx(h, seek, nullptr, FILE_BEGIN))
        return {};
    std::string text(static_cast<std::size_t>(bytes), '\0');
    std::size_t have = 0;
    while (have < text.size()) {
        const DWORD part = static_cast<DWORD>(std::min(text.size() - have, kChunk));
        DWORD       got  = 0;
        if (!ReadFile(h, text.data() + have, part, &got, nullptr) || got == 0)
            break;
        have += got;
    }
    text.resize(have);
    return text;
}

// The newest time of a record in the bytes from `at` on. 0 when none is near.
std::int64_t newestAt(HANDLE h, std::int64_t at, std::int64_t end, std::size_t& budget)
{
    constexpr std::string_view kKey = "\"timestamp\":\"";
    for (int i = 0; i < kMostProbes && at < end; ++i, at += kProbe) {
        const std::string text = readAt(h, at, std::min(kProbe, end - at));
        budget -= std::min(budget, text.size());
        std::int64_t newest = 0;
        for (std::size_t p = text.find(kKey); p != std::string::npos; p = text.find(kKey, p)) {
            p += kKey.size();
            const std::size_t close = text.find('"', p);
            if (close != std::string::npos && close - p < 40)
                newest = std::max(newest, iso8601Ms(text.substr(p, close - p)));
        }
        if (newest > 0)
            return newest;
    }
    return 0;
}

// A place, in the middle of a line or not, before which everything is older.
std::int64_t startOf(HANDLE h, std::int64_t size, std::int64_t oldestMs, std::size_t& budget)
{
    std::int64_t from = 0;
    std::int64_t to   = size;
    while (to - from > 4 * kProbe) {
        const std::int64_t middle = from + (to - from) / 2;
        const std::int64_t newest = newestAt(h, middle, to, budget);
        if (newest > 0 && newest < oldestMs)
            from = middle;
        else
            to = middle;
    }
    return from;
}

// ------------------------------------------------------------------- words

std::string words(std::string_view s) { return cleanText(trim(s), kMostObject); }

std::string firstLine(std::string_view text)
{
    while (!text.empty()) {
        const std::size_t      end  = text.find('\n');
        const std::string_view line = trim(text.substr(0, end));
        if (!line.empty())
            return words(line);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    return {};
}

// What the assistant says is Markdown, and its marks are not words.
std::string saidWords(std::string_view text)
{
    const std::size_t from = text.find_first_not_of("#*>-` \t\r\n");
    return from == std::string_view::npos ? std::string() : firstLine(text.substr(from));
}

std::string fileName(std::string_view path)
{
    path = trim(path);
    while (path.size() > 1 && (path.back() == '/' || path.back() == '\\'))
        path.remove_suffix(1);
    const std::size_t at = path.find_last_of("/\\");
    if (at != std::string_view::npos && at + 1 < path.size())
        path.remove_prefix(at + 1);
    return words(path);
}

std::string hostOf(std::string_view url)
{
    url                      = trim(url);
    const std::size_t scheme = url.find("://");
    if (scheme == std::string_view::npos || url.substr(0, scheme).find(' ') != std::string_view::npos)
        return words(url);   // a query
    url.remove_prefix(scheme + 3);
    url = url.substr(0, url.find_first_of("/?#\\ "));
    if (const std::size_t at = url.rfind('@'); at != std::string_view::npos)
        url.remove_prefix(at + 1);
    if (!url.starts_with('['))
        url = url.substr(0, url.find(':'));
    if (url.starts_with("www."))
        url.remove_prefix(4);
    return words(url);
}

// The end of the first word, with what is quoted in it as a part of it.
std::size_t wordEnd(std::string_view s, std::string_view stops)
{
    char quote = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (quote) {
            if (s[i] == quote)
                quote = 0;
        } else if (s[i] == '"' || s[i] == '\'') {
            quote = s[i];
        } else if (stops.find(s[i]) != std::string_view::npos) {
            return i;
        }
    }
    return s.size();
}

// "NAME=value" and "$env:NAME = value".
bool assigns(std::string_view s)
{
    const bool powerShell = s.starts_with("$");
    if (powerShell)
        s.remove_prefix(s.starts_with("$env:") ? 5 : 1);
    std::size_t i = 0;
    while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_'))
        ++i;
    if (i == 0 || std::isdigit(static_cast<unsigned char>(s[0])))
        return false;
    while (powerShell && i < s.size() && s[i] == ' ')
        ++i;
    return i < s.size() && s[i] == '=';
}

std::string commandWords(std::string_view command)
{
    const std::string_view all = trim(command);
    std::string_view       s   = all;
    for (;;) {
        s = trim(s);
        std::size_t end = 0;
        if (s.starts_with('#')) {
            end = std::min(s.find('\n'), s.size());
        } else if (s.starts_with("cd ") || s.starts_with("pushd ") || s.starts_with("Set-Location ") ||
                   s.starts_with("export ") || (s.starts_with('$') && assigns(s))) {
            end = wordEnd(s, ";&\n");
        } else if (assigns(s)) {
            end = wordEnd(s, "; &\n");
        } else {
            break;
        }
        const std::size_t next = s.find_first_not_of(";& \r\n\t", end);
        if (next == std::string_view::npos)
            return firstLine(all);   // there is nothing else in it
        s.remove_prefix(next);
    }
    return firstLine(s);
}

std::string lengthOf(std::int64_t ms)
{
    const std::int64_t s = std::max<std::int64_t>(0, ms) / 1000;
    if (s < 60)
        return std::to_string(s) + "s";
    if (s < 3600)
        return std::to_string(s / 60) + "m " + std::to_string(s % 60) + "s";
    return std::to_string(s / 3600) + "h " + std::to_string(s / 60 % 60) + "m";
}

// ------------------------------------------------------------------- JSON

bool isTrue(const Value* object, std::string_view key)
{
    const Value* v = object ? object->find(key) : nullptr;
    return v && v->type == Value::Type::Bool && v->boolean;
}

const Value* member(const Value* object, std::string_view key)
{
    return object ? object->find(key) : nullptr;
}

const Value* firstOf(const Value* array)
{
    return array && array->type == Value::Type::Array && !array->array.empty() ? &array->array.front()
                                                                               : nullptr;
}

std::string stringOf(const Value* v)
{
    return v && v->type == Value::Type::String ? v->string : std::string();
}

// The text of content that is a string or a list of blocks.
std::string textOf(const Value* content)
{
    if (!content || content->type != Value::Type::Array)
        return stringOf(content);
    for (const Value& block : content->array) {
        if (stringField(&block, "type") == "text")
            return stringField(&block, "text");
    }
    return {};
}

std::string hashOf(std::string_view s) { return std::to_string(std::hash<std::string_view>{}(s)); }

// ------------------------------------------------------------------- calls

struct Family {
    std::string_view tool;
    NodeKind         kind;
};

constexpr Family kFamilies[] = {
    {"Read", NodeKind::Read},
    {"NotebookRead", NodeKind::Read},
    {"Edit", NodeKind::Edit},
    {"MultiEdit", NodeKind::Edit},
    {"NotebookEdit", NodeKind::Edit},
    {"Write", NodeKind::Write},
    {"Grep", NodeKind::Search},
    {"Glob", NodeKind::Search},
    {"LSP", NodeKind::Search},
    {"ToolSearch", NodeKind::Search},
    {"Bash", NodeKind::Shell},
    {"PowerShell", NodeKind::Shell},
    {"Monitor", NodeKind::Monitor},
    {"WebFetch", NodeKind::Web},
    {"WebSearch", NodeKind::Web},
    {"Skill", NodeKind::Skill},
    {"Agent", NodeKind::Spawn},
    {"Task", NodeKind::Spawn},
    {"Workflow", NodeKind::Spawn},
    {"SendMessage", NodeKind::Send},
    {"SendUserFile", NodeKind::Send},
    {"PushNotification", NodeKind::Send},
    {"TaskCreate", NodeKind::Tasks},
    {"TaskUpdate", NodeKind::Tasks},
    {"TaskList", NodeKind::Tasks},
    {"TaskGet", NodeKind::Tasks},
    {"TaskStop", NodeKind::Tasks},
    {"TaskOutput", NodeKind::Tasks},
    {"TodoWrite", NodeKind::Tasks},
    {"EnterPlanMode", NodeKind::Plan},
    {"ExitPlanMode", NodeKind::Plan},
    {"AskUserQuestion", NodeKind::Question},
    {"ScheduleWakeup", NodeKind::Wakeup},
    {"CronCreate", NodeKind::Wakeup},
    {"CronDelete", NodeKind::Wakeup},
    {"CronList", NodeKind::Wakeup},
    {"RemoteTrigger", NodeKind::Wakeup},
};

// The whole input is there, so nothing has to be guessed from a cut line.
std::string objectOfCall(const std::string& tool, const Value* input)
{
    const auto field = [&](const char* key) { return stringField(input, key); };
    const auto first = [&](std::initializer_list<const char*> keys) {
        for (const char* key : keys) {
            if (std::string s = field(key); !s.empty())
                return s;
        }
        return std::string();
    };

    std::string s;
    switch (kindOfTool(tool)) {
    case NodeKind::Read:
    case NodeKind::Edit:
    case NodeKind::Write:   return fileName(first({"file_path", "notebook_path"}));
    case NodeKind::Search:  s = first({"pattern", "query"}); break;
    case NodeKind::Shell:   return commandWords(field("command"));
    case NodeKind::Monitor:
        s = field("description");
        if (s.empty())
            return commandWords(field("command"));
        break;
    case NodeKind::Web:     return hostOf(first({"url", "query"}));
    case NodeKind::Skill:   s = field("skill"); break;
    case NodeKind::Spawn:   s = first({"description", "name"}); break;
    case NodeKind::Plan:    return {};
    case NodeKind::Send:
        if (tool == "SendUserFile")
            return fileName(stringOf(firstOf(member(input, "files"))));
        s = first({"to", "recipient", "message"});
        break;
    case NodeKind::Tasks:
        s = field("subject");
        if (const Value* todos = member(input, "todos"); todos && todos->type == Value::Type::Array) {
            for (const Value& todo : todos->array) {
                if (s.empty() || stringField(&todo, "status") == "in_progress")
                    s = stringField(&todo, "content");
            }
        }
        break;
    case NodeKind::Question: s = stringField(firstOf(member(input, "questions")), "question"); break;
    case NodeKind::Wakeup:
        s = first({"reason", "cron"});
        if (const std::int64_t delay = intField(input, "delaySeconds"); s.empty() && delay > 0)
            s = "in " + lengthOf(delay * 1000);
        break;
    default: break;
    }
    if (s.empty())
        s = claude::toolSummary(tool, input);
    return firstLine(s);
}

// Whether a failed result is one that nobody let run, by the word that newer versions
// add to the record or by the text that Claude Code puts there itself.
bool wasDenied(const Value& record, std::string_view text)
{
    const std::string kind = stringField(&record, "toolDenialKind");
    if (!kind.empty())
        return kind != "interrupted";
    return text.starts_with("The user doesn't want to ") || text.starts_with("Permission for this action ") ||
           text.starts_with("Permission to use ");
}

// ------------------------------------------------------------------- not shown

bool isOneOf(std::string_view s, std::initializer_list<std::string_view> names)
{
    return std::find(names.begin(), names.end(), s) != names.end();
}

// The list "Not shown" of the spec, for what is the type of a record.
bool hiddenType(std::string_view type)
{
    return type.starts_with("api-request") || type.starts_with("data-flow-") ||
           isOneOf(type, {"last-prompt", "custom-title", "ai-title", "agent-name", "session-owner",
                          "file-history-snapshot", "file-history-delta", "cost-state", "call-started",
                          "declined-call", "tools-used", "bridge-session", "agent-setting",
                          "derived-from", "fork-context-ref", "progress", "atis-latch"});
}

bool hiddenAttachment(std::string_view type)
{
    return type.starts_with("deferred_tools_") || type.starts_with("output_style") ||
           isOneOf(type, {"skill_listing", "mcp_instructions_delta", "environment", "date",
                          "session_context", "total_tokens_reminder", "thinking_drop",
                          "command_permissions", "read_truncation_notice", "remote_session_change",
                          "critical_system_reminder", "silent_turn_reminder", "hook_success",
                          "prompt_snapshot", "credential_org", "agent_listing_delta"});
}

// Those lines are most of a transcript, up to megabytes each. Their type is at the
// front, so they need no parser.
bool hiddenLine(std::string_view line)
{
    constexpr std::string_view kType = "{\"type\":\"";
    if (line.starts_with(kType)) {
        const std::string_view rest = line.substr(kType.size(), 60);
        const std::size_t      end  = rest.find('"');
        return end != std::string_view::npos && hiddenType(rest.substr(0, end));
    }
    return line.substr(0, 1000).find("\"attachment\":{\"type\":\"hook_success\"") != std::string_view::npos;
}

// "claude-x-1-20260101" and "claude-x-1[1m]" are the model "claude-x-1".
std::string modelName(std::string id)
{
    id.resize(std::min(id.find('['), id.size()));
    const std::size_t dash = id.rfind('-');
    if (dash != std::string::npos && id.size() - dash == 9 &&
        id.find_first_not_of("0123456789", dash + 1) == std::string::npos)
        id.resize(dash);
    return id;
}

} // namespace

// ----------------------------------------------------------------------- tools

NodeKind kindOfTool(std::string_view tool)
{
    if (tool.starts_with("mcp__"))
        return NodeKind::Mcp;
    for (const Family& f : kFamilies) {
        if (f.tool == tool)
            return f.kind;
    }
    return NodeKind::Tool;
}

std::string nameOfTool(std::string_view tool)
{
    if (tool.starts_with("mcp__")) {
        const std::string_view rest = tool.substr(5);
        const std::size_t      at   = rest.rfind("__");
        if (at != std::string_view::npos && at > 0 && at + 2 < rest.size())
            return cleanText(std::string(rest.substr(0, at)) + ": " + std::string(rest.substr(at + 2)),
                             kMostObject);
    }
    return cleanText(tool, kMostObject);
}

std::string objectOfTool(std::string_view tool, std::string_view summary)
{
    constexpr std::string_view kCut = " ...";

    summary        = trim(summary);
    const bool cut = summary.ends_with(kCut);
    if (cut)
        summary = trim(summary.substr(0, summary.size() - kCut.size()));

    switch (kindOfTool(tool)) {
    case NodeKind::Read:
    case NodeKind::Edit:
    case NodeKind::Write:
        // What a cut path ends with is not the name of the file.
        return cut ? std::string() : fileName(summary);
    case NodeKind::Shell: return commandWords(summary);
    case NodeKind::Web:   return hostOf(summary);
    case NodeKind::Plan:  return {};
    case NodeKind::Search:
        // The hook writes "pattern in folder".
        if (const std::size_t at = summary.rfind(" in "); at != std::string_view::npos && at > 0 &&
            summary.find_first_of("/\\", at) != std::string_view::npos)
            summary = summary.substr(0, at);
        break;
    default:
        if (tool == "SendUserFile")
            return cut ? std::string() : fileName(summary);
        break;
    }
    return firstLine(summary);
}

// ------------------------------------------------------------------------ File

struct RecordReader::File {
    std::string session, agent;

    // Where reading stands. `pos` is always the start of a line, but for `skipping`.
    std::uint64_t fileId   = 0;
    std::int64_t  pos      = 0;
    std::int64_t  size     = -1;   // when it was last read
    std::size_t   chunk    = kChunk;
    bool          started  = false;
    bool          skipping = false;   // up to the next line break
    bool          complete = false;

    std::vector<Record>                          records;
    std::unordered_map<std::string, std::size_t> index;   // of records, by id

    // What the next records are compared with.
    struct Early {
        std::int64_t atMs = 0;
        bool         failed = false, background = false;
    };
    struct Queued {
        std::string at, text;   // its time as written, and the hash of its words
    };
    std::unordered_map<std::string, Early>       early;      // results before their calls
    std::unordered_map<std::string, std::string> subjects;   // of tasks, by id
    std::unordered_map<std::string, std::string> others;     // hash of the last one of a type
    std::deque<Queued>                           queue;
    std::string  model, mode, permission, cwd;
    std::int64_t lastMs       = 0;
    std::int64_t compactionMs = 0;
    bool         changed      = false;

    bool poll(const fs::path& path, std::int64_t nowMs, std::size_t& budget);

private:
    void restart();
    void read(HANDLE h, std::int64_t nowMs, std::size_t& budget);
    void tidy(std::int64_t nowMs);

    Record* find(const std::string& recordId);
    void    add(std::string recordId, NodeKind kind, std::string name, std::string object, std::int64_t atMs,
                Outcome outcome = Outcome::None);
    void    addOther(const std::string& type, std::string_view line, const std::string& uuid, std::int64_t atMs);
    void    callsEnd();
    void    changeTo(std::string& last, const std::string& value, NodeKind kind, const char* name,
                     std::string object, const std::string& recordId, std::int64_t atMs);

    void line(std::string_view text);
    void assistant(const Value& r, const std::string& uuid, std::int64_t atMs);
    void user(const Value& r, const std::string& uuid, std::int64_t atMs, bool aside);
    void userText(const Value& r, const std::string& text, const std::string& recordId, std::int64_t atMs,
                  bool aside);
    void result(const Value& r, const Value& block, std::int64_t atMs);
    void system(const Value& r, const std::string& uuid, std::int64_t atMs, bool aside);
    void attachment(const Value& r, std::string_view text, const std::string& uuid, std::int64_t atMs,
                    bool aside);
    void queueOperation(const Value& r, std::int64_t atMs);
};

void RecordReader::File::restart()
{
    File fresh;
    fresh.session = std::move(session);
    fresh.agent   = std::move(agent);
    fresh.changed = !records.empty();
    *this         = std::move(fresh);
}

bool RecordReader::File::poll(const fs::path& path, std::int64_t nowMs, std::size_t& budget)
{
    changed = false;
    if (const OpenFile h = openShared(path)) {
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileInformationByHandle(h.get(), &info)) {
            const std::uint64_t now = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
            const std::int64_t  bytes =
                (static_cast<std::int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;

            if (started && (now != fileId || bytes < size))
                restart();
            // Written anew and already longer than before.
            else if (started && bytes != size && pos > 0 && !skipping && readAt(h.get(), pos - 1, 1) != "\n")
                restart();
            if (!started) {
                started  = true;
                fileId   = now;
                pos      = startOf(h.get(), bytes, nowMs - kHourMs - kSlackMs, budget);
                skipping = pos > 0;
            }
            if (!complete || bytes != size) {
                size     = bytes;
                complete = false;
                read(h.get(), nowMs, budget);
            }
        }
    }
    tidy(nowMs);
    return changed;
}

void RecordReader::File::read(HANDLE h, std::int64_t nowMs, std::size_t& budget)
{
    while (pos < size) {
        if (budget == 0)
            return;
        const std::string text = readAt(h, pos, std::min(size - pos, static_cast<std::int64_t>(chunk)));
        budget -= std::min(budget, text.size());
        if (text.empty())
            break;
        const bool       atEnd = pos + static_cast<std::int64_t>(text.size()) >= size;
        std::string_view lines = text;
        if (skipping) {
            const std::size_t end = lines.find('\n');
            if (end == std::string_view::npos) {
                pos += static_cast<std::int64_t>(lines.size());
                continue;
            }
            lines.remove_prefix(end + 1);
            pos += static_cast<std::int64_t>(end) + 1;
            skipping = false;
        }

        const std::size_t last = lines.rfind('\n');
        if (last == std::string_view::npos) {
            if (text.size() >= kMostLine) {
                pos += static_cast<std::int64_t>(lines.size());
                skipping = true;
                chunk    = kChunk;
            } else if (atEnd) {
                break;   // still being written
            } else if (lines.size() == text.size()) {
                chunk = std::min(chunk * 4, kMostLine);
            }
            continue;
        }
        pos += static_cast<std::int64_t>(last) + 1;
        chunk = kChunk;
        lines = lines.substr(0, last + 1);
        while (!lines.empty()) {
            const std::size_t end = lines.find('\n');
            line(trim(lines.substr(0, end)));
            lines.remove_prefix(end + 1);
        }
        // Up to an hour of a long file passes here before the first tidy().
        if (records.size() > 4 * kMostRecords)
            tidy(nowMs);
    }
    complete = true;
}

void RecordReader::File::tidy(std::int64_t nowMs)
{
    const std::int64_t oldest = nowMs - kHourMs;
    std::erase_if(early, [&](const auto& e) { return e.second.atMs < oldest; });

    const auto   past  = [&](const Record& r) { return r.atMs < oldest && r.outcome != Outcome::Running; };
    const bool   gone  = std::erase_if(records, past) > 0;
    if (!changed && !gone)
        return;

    std::stable_sort(records.begin(), records.end(),
                     [](const Record& a, const Record& b) { return a.atMs < b.atMs; });
    if (records.size() > kMostRecords) {
        std::size_t over = records.size() - kMostRecords;
        std::erase_if(records, [&](const Record& r) {
            if (over == 0 || r.outcome == Outcome::Running)
                return false;
            --over;
            return true;
        });
        records.erase(records.begin(), records.begin() + static_cast<std::ptrdiff_t>(over));
    }
    index.clear();
    for (std::size_t i = 0; i < records.size(); ++i)
        index.emplace(records[i].id, i);
}

Record* RecordReader::File::find(const std::string& recordId)
{
    const auto at = index.find(recordId);
    return at == index.end() ? nullptr : &records[at->second];
}

void RecordReader::File::add(std::string recordId, NodeKind kind, std::string name, std::string object,
                             std::int64_t atMs, Outcome outcome)
{
    if (atMs <= 0 || !index.emplace(recordId, records.size()).second)
        return;
    Record r;
    r.id      = std::move(recordId);
    r.kind    = kind;
    r.name    = std::move(name);
    r.object  = std::move(object);
    r.outcome = outcome;
    r.atMs    = atMs;
    records.push_back(std::move(r));
    changed = true;
}

// Some of these are written again and again without a change, as mode and title are.
void RecordReader::File::addOther(const std::string& type, std::string_view text, const std::string& uuid,
                                  std::int64_t atMs)
{
    const std::string name = type.empty() ? "record" : cleanText(type, kMostName);
    if (!uuid.empty()) {
        add(uuid, NodeKind::Other, name, {}, atMs);
        return;
    }
    const std::string hash = hashOf(text);
    if (others.size() > 200)
        others.clear();
    std::string& last = others[name];
    if (last == hash)
        return;
    last = hash;
    add(name + ":" + hash + ":" + std::to_string(atMs), NodeKind::Other, name, {}, atMs);
}

// A new turn, or the end of one, means that no call of the one before still runs. One
// without a result was cut off together with its program.
void RecordReader::File::callsEnd()
{
    for (Record& r : records) {
        if (r.outcome == Outcome::Running) {
            r.outcome = Outcome::Unknown;
            changed   = true;
        }
    }
}

void RecordReader::File::changeTo(std::string& last, const std::string& value, NodeKind kind, const char* name,
                                  std::string object, const std::string& recordId, std::int64_t atMs)
{
    if (value.empty() || value == last)
        return;
    if (!last.empty())
        add(recordId + ":" + name, kind, name, std::move(object), atMs);
    last = value;
}

// --------------------------------------------------------------------- records

void RecordReader::File::line(std::string_view text)
{
    if (text.empty() || text.size() > kMostLine || hiddenLine(text))
        return;
    Value       r;
    std::string error;
    if (!json::parse(text, &r, &error) || r.type != Value::Type::Object)
        return;

    const std::string type = stringField(&r, "type");
    if (hiddenType(type))
        return;
    // Some have no time of their own. They came after the one before them.
    const std::int64_t own  = iso8601Ms(stringField(&r, "timestamp"));
    const std::int64_t atMs = own > 0 ? own : lastMs;
    lastMs                  = atMs;

    std::string uuid = stringField(&r, "uuid");
    // A subagent inside the transcript of its session, as older versions wrote it.
    const bool aside = agent.empty() && isTrue(&r, "isSidechain");
    const std::string mark = !uuid.empty() ? uuid : type + ":" + hashOf(text) + ":" + std::to_string(atMs);

    if (const std::string folder = stringField(&r, "cwd"); !aside)
        changeTo(cwd, folder, NodeKind::Place, "folder", fileName(folder), mark, atMs);

    if (type == "assistant")
        assistant(r, mark, atMs);
    else if (type == "user")
        user(r, mark, atMs, aside);
    else if (type == "system")
        system(r, mark, atMs, aside);
    else if (type == "attachment")
        attachment(r, text, uuid, atMs, aside);
    else if (type == "queue-operation")
        queueOperation(r, atMs);
    else if (type == "mode")
        changeTo(mode, stringField(&r, "mode"), NodeKind::Mode, "mode", words(stringField(&r, "mode")), mark, atMs);
    else if (type == "permission-mode")
        changeTo(permission, stringField(&r, "permissionMode"), NodeKind::Mode, "mode",
                 words(stringField(&r, "permissionMode")), mark, atMs);
    else
        addOther(type, text, uuid, atMs);
}

void RecordReader::File::assistant(const Value& r, const std::string& uuid, std::int64_t atMs)
{
    const Value*      message = r.find("message");
    const std::string answer  = stringField(message, "id");
    const std::string request = stringField(&r, "requestId");
    const bool        failed  = isTrue(&r, "isApiErrorMessage");
    const Value*      content = member(message, "content");

    if (const std::string id = modelName(stringField(message, "model"));
        id != "<synthetic>" && !(agent.empty() && isTrue(&r, "isSidechain")))
        changeTo(model, id, NodeKind::Model, "model", words(id), uuid, atMs);

    // One record has one block, and its number in the answer is beside it. A record that
    // is written again has another uuid, but the same number.
    const Value* number = r.find("apiBlockIndex");
    const auto   idOf   = [&](std::string_view kind, std::size_t i, std::string_view text) {
        std::string id = answer.empty() ? uuid : answer;
        id += ':';
        id += kind;
        id += ':';
        if (!answer.empty() && number && number->type == Value::Type::Number)
            return id + std::to_string(number->integer + static_cast<std::int64_t>(i));
        if (!answer.empty() && !text.empty())
            return id + hashOf(text);
        return id + uuid + ":" + std::to_string(i);
    };

    if (failed) {
        add("error:" + (request.empty() ? uuid : request), NodeKind::Error, "error", firstLine(textOf(content)),
            atMs);
        return;
    }
    if (content && content->type == Value::Type::Array) {
        for (std::size_t i = 0; i < content->array.size(); ++i) {
            const Value&      block = content->array[i];
            const std::string type  = stringField(&block, "type");
            if (type == "text") {
                const std::string text = stringField(&block, "text");
                if (!trim(text).empty())
                    add(idOf("text", i, text), NodeKind::Says, "says", saidWords(text), atMs);
            } else if (type == "thinking" || type == "redacted_thinking") {
                // The signature tells two of them apart without a look at the words.
                add(idOf("thinking", i, stringField(&block, "signature")), NodeKind::Thinks, "thinking", {}, atMs);
            } else if (type == "tool_use" || type == "server_tool_use") {
                const std::string id   = stringField(&block, "id");
                const std::string tool = stringField(&block, "name");
                if (id.empty() || find(id))
                    continue;
                const Value* input  = block.find("input");
                std::string  object = objectOfCall(tool, input);
                if (tool == "TaskUpdate" || tool == "TaskGet") {
                    const auto subject = subjects.find(stringField(input, "taskId"));
                    if (subject != subjects.end())
                        object = subject->second;
                }
                add(id, kindOfTool(tool), nameOfTool(tool), std::move(object), atMs, Outcome::Running);
                if (const auto known = early.find(id); known != early.end()) {
                    if (Record* call = find(id)) {
                        call->outcome = known->second.failed ? Outcome::Failed : Outcome::Done;
                        call->endMs   = known->second.atMs;
                        if (known->second.background && call->kind == NodeKind::Shell)
                            call->kind = NodeKind::Background;
                    }
                    early.erase(known);
                    if (Record* denied = find("denied:" + id))
                        denied->object = nameOfTool(tool);
                }
            } else if (!type.empty() && !type.ends_with("_tool_result")) {
                add(idOf(type, i, {}), NodeKind::Other, cleanText(type, kMostName), {}, atMs);
            }
        }
    }

    const std::string stop = stringField(message, "stop_reason");
    if (stop == "refusal" || stop == "max_tokens")
        add("error:" + (request.empty() ? uuid : request), NodeKind::Error, "error",
            stop == "refusal" ? "refused" : "cut off at the token limit", atMs);
}

void RecordReader::File::user(const Value& r, const std::string& uuid, std::int64_t atMs, bool aside)
{
    const Value* content = member(r.find("message"), "content");
    if (isTrue(&r, "isCompactSummary")) {
        if (compactionMs == 0 || std::abs(atMs - compactionMs) > kSameCompactionMs)
            add(uuid, NodeKind::Compaction, "compacted", {}, atMs);
        compactionMs = atMs;
        return;
    }
    if (!content)
        return;
    if (content->type == Value::Type::String) {
        userText(r, content->string, uuid, atMs, aside);
        return;
    }
    if (content->type != Value::Type::Array)
        return;

    bool hasText = false, hasResult = false, hasOther = false;
    for (const Value& block : content->array) {
        const std::string type = stringField(&block, "type");
        if (type == "tool_result") {
            hasResult = true;
            result(r, block, atMs);
        } else if (type == "text") {
            // What was pasted is a block of its own, and the first one has the words.
            const std::string text = stringField(&block, "text");
            if (!hasText && !trim(text).empty()) {
                hasText = true;
                userText(r, text, uuid, atMs, aside);
            }
        } else {
            hasOther = true;
        }
    }
    if (hasOther && !hasText && !hasResult && !isTrue(&r, "isMeta")) {
        const bool told = !agent.empty() || aside;
        if (!aside)
            callsEnd();
        add(uuid, told ? NodeKind::Told : NodeKind::Prompt, told ? "message" : "prompt", "image", atMs);
    }
}

void RecordReader::File::userText(const Value& r, const std::string& full, const std::string& recordId,
                                  std::int64_t atMs, bool aside)
{
    const std::string_view text = trim(full);
    if (text.empty())
        return;
    if (text.starts_with("[Request interrupted by user")) {
        if (!aside)
            callsEnd();
        add(recordId, NodeKind::Interrupt, "interrupted", {}, atMs);
        return;
    }
    if (text.starts_with("<local-command-") || text.starts_with("<bash-stdout") || text.starts_with("<bash-stderr"))
        return;
    if (text.starts_with("<command-")) {
        const auto inside = [&](std::string_view tag) {
            const std::size_t at = text.find("<" + std::string(tag) + ">");
            if (at == std::string_view::npos)
                return std::string_view();
            const std::string_view rest = text.substr(at + tag.size() + 2);
            return trim(rest.substr(0, rest.find("</")));
        };
        std::string command = cleanText(inside("command-name"), kMostName);
        if (!command.empty()) {
            if (!command.starts_with('/'))
                command.insert(0, "/");
            if (!aside)
                callsEnd();
            add(recordId, NodeKind::Skill, std::move(command), firstLine(inside("command-args")), atMs);
            return;
        }
    }

    const Value*      origin = r.find("origin");
    const std::string from   = origin && origin->type == Value::Type::Object ? stringField(origin, "kind")
                                                                            : stringOf(origin);
    constexpr std::string_view kSkill = "Base directory for this skill:";
    if (isTrue(&r, "isMeta") && from.empty()) {
        // What Claude Code says of a picture or reminds of by itself is no event.
        if (text.starts_with("<system-reminder") || text.starts_with("[Image"))
            return;
        if (text.starts_with(kSkill)) {
            const std::string_view rest = text.substr(kSkill.size());
            add(recordId, NodeKind::Context, "context", fileName(rest.substr(0, rest.find('\n'))), atMs);
            return;
        }
        if (!text.starts_with("Stop hook feedback")) {
            add(recordId, NodeKind::Context, "context", words(gui::promptLine(text)), atMs);
            return;
        }
    }

    const bool byOther = text.starts_with("<task-notification") || text.starts_with("<cross-session-message") ||
                         text.starts_with("<agent-message") || text.starts_with("Another Claude session sent ") ||
                         text.starts_with("Stop hook feedback");
    const bool told = !agent.empty() || aside || (from.empty() ? byOther : from != "human");

    // The message itself is behind a line that only says that there is one.
    std::string_view said = text;
    if (told && said.starts_with("Another Claude session sent ")) {
        const std::size_t tag = std::min(said.find("<cross-session-message"), said.find("<agent-message"));
        if (tag != std::string_view::npos)
            said.remove_prefix(tag);
    }
    if (!aside)
        callsEnd();
    add(recordId, told ? NodeKind::Told : NodeKind::Prompt, told ? "message" : "prompt",
        words(gui::promptLine(said)), atMs);
}

void RecordReader::File::result(const Value& r, const Value& block, std::int64_t atMs)
{
    const std::string id = stringField(&block, "tool_use_id");
    if (id.empty())
        return;
    const Value* more       = r.find("toolUseResult");
    const bool   failed     = isTrue(&block, "is_error");
    const bool   background = !stringField(more, "backgroundTaskId").empty();

    Record* call = find(id);
    if (call && call->endMs == 0) {
        call->outcome = failed ? Outcome::Failed : Outcome::Done;
        call->endMs   = atMs;
        if (background && call->kind == NodeKind::Shell)
            call->kind = NodeKind::Background;
        changed = true;
    } else if (!call) {
        early.try_emplace(id, Early{atMs, failed, background});
    }

    if (const Value* task = member(more, "task")) {
        const std::string subject = stringField(task, "subject");
        if (subjects.size() > 500)
            subjects.clear();
        if (!subject.empty())
            subjects[stringField(task, "id")] = firstLine(subject);
    }
    if (failed && wasDenied(r, textOf(block.find("content"))))
        add("denied:" + id, NodeKind::Denied, "denied", call ? call->name : std::string(), atMs);
}

void RecordReader::File::system(const Value& r, const std::string& uuid, std::int64_t atMs, bool aside)
{
    const std::string subtype = stringField(&r, "subtype");
    const std::string content = stringField(&r, "content");

    if (subtype == "turn_duration") {
        if (!aside)
            callsEnd();
        add(uuid, NodeKind::TurnEnds, "turn ends", lengthOf(intField(&r, "durationMs")), atMs);
    } else if (subtype == "compact_boundary") {
        if (compactionMs == 0 || std::abs(atMs - compactionMs) > kSameCompactionMs)
            add(uuid, NodeKind::Compaction, "compacted", words(stringField(r.find("compactMetadata"), "trigger")),
                atMs);
        compactionMs = atMs;
    } else if (subtype == "stop_hook_summary") {
        const Value* error = firstOf(r.find("hookErrors"));
        if (error || isTrue(&r, "preventedContinuation")) {
            std::string object = firstLine(stringOf(error));
            if (object.empty())
                object = firstLine(stringField(&r, "stopReason"));
            add(uuid, NodeKind::Hook, "hook", object.empty() ? "Stop" : std::move(object), atMs);
        }
    } else if (subtype == "model_refusal_no_fallback" || subtype == "api_error") {
        const std::string request = stringField(&r, "requestId");
        add("error:" + (request.empty() ? uuid : request), NodeKind::Error, "error", firstLine(content), atMs);
    } else if (subtype == "local_command" && trim(content).starts_with('<')) {
        userText(r, content, uuid, atMs, aside);
    } else {
        std::string object = words(gui::promptLine(content));
        if (object.empty()) {
            object = cleanText(subtype, kMostObject);
            std::replace(object.begin(), object.end(), '_', ' ');
        }
        add(uuid, NodeKind::Notice, "notice", std::move(object), atMs);
    }
}

void RecordReader::File::attachment(const Value& r, std::string_view text, const std::string& uuid,
                                    std::int64_t atMs, bool aside)
{
    const Value*      a    = r.find("attachment");
    const std::string type = stringField(a, "type");
    if (hiddenAttachment(type))
        return;
    const std::string id = !uuid.empty() ? uuid : type + ":" + hashOf(text) + ":" + std::to_string(atMs);

    const auto file = [&](const Value* v) {
        for (const char* key : {"displayPath", "filename", "path", "planFilePath"}) {
            if (const std::string s = stringField(v, key); !s.empty())
                return fileName(s);
        }
        return std::string();
    };
    const auto context = [&](std::string object) {
        add(id, NodeKind::Context, "context", std::move(object), atMs);
    };
    // One attachment can hold several. The first one has the title.
    const auto withRest = [](std::string first, const Value* list) {
        if (list && list->array.size() > 1)
            first = cleanText(first, kMostName) + " +" + std::to_string(list->array.size() - 1);
        return first;
    };

    if (type == "queued_command") {
        const std::string prompt = textOf(member(a, "prompt"));
        const std::string at     = stringField(a, "timestamp");
        const std::string hash   = hashOf(prompt);
        // The same thing at the other end of the queue.
        const auto known = std::find_if(queue.begin(), queue.end(), [&](const Queued& q) {
            return (!at.empty() && q.at == at) || (!prompt.empty() && q.text == hash);
        });
        if (known != queue.end())
            queue.erase(known);
        else
            add(id, NodeKind::Queued, "queued", words(gui::promptLine(prompt)), atMs);
    } else if (type == "model") {
        const std::string now = modelName(stringField(member(a, "identity"), "modelId"));
        if (!aside)
            changeTo(model, now, NodeKind::Model, "model", words(now), id, atMs);
    } else if (type == "plan_mode" || type == "plan_mode_reentry" || type == "auto_mode") {
        // The same modes as in the permission-mode records, which come later or, for a
        // subagent, not at all. The one for auto mode is also there while a plan is made.
        const std::string now = type != "auto_mode"     ? "plan"
                                : isTrue(a, "bypass")   ? "bypassPermissions"
                                                        : "auto";
        if (!aside && !(type == "auto_mode" && permission == "plan"))
            changeTo(permission, now, NodeKind::Mode, "mode", now, id, atMs);
    } else if (type == "plan_mode_exit" || type == "auto_mode_exit") {
        const bool plan = type == "plan_mode_exit";
        if (aside || permission != (plan ? "plan" : "auto"))
            return;
        add(id, NodeKind::Mode, "mode", plan ? "plan ends" : "auto ends", atMs);
        permission.clear();   // the next record says which one it is now
    } else if (type == "nested_memory" || type == "compact_file_reference") {
        context(file(a));
    } else if (type == "instructions") {
        const Value* files = member(a, "files");
        context(withRest(file(firstOf(files)), files));
    } else if (type == "invoked_skills") {
        const Value* skills = member(a, "skills");
        context(withRest(words(stringField(firstOf(skills), "name")), skills));
    } else if (type == "task_reminder") {
        context("task reminder");
    } else if (type == "edited_text_file") {
        add(id, NodeKind::FileChange, "file changed", file(a), atMs);
    } else if (type == "task_status") {
        add(id, NodeKind::Told, "message", firstLine(stringField(a, "description")), atMs);
    } else if (type.starts_with("hook_")) {
        std::string hook = words(stringField(a, "hookName"));
        add(id, NodeKind::Hook, "hook", hook.empty() ? words(stringField(a, "hookEvent")) : std::move(hook), atMs);
    } else {
        addOther(type.empty() ? "attachment" : type, text, uuid, atMs);
    }
}

void RecordReader::File::queueOperation(const Value& r, std::int64_t atMs)
{
    // What leaves the queue again has a record of its own.
    if (stringField(&r, "operation") != "enqueue")
        return;
    const std::string content = textOf(r.find("content"));
    const std::string hash    = hashOf(content);
    const std::string at      = stringField(&r, "timestamp");
    add("queued:" + at + ":" + hash, NodeKind::Queued, "queued", words(gui::promptLine(content)), atMs);
    queue.push_back({at, content.empty() ? std::string() : hash});
    if (queue.size() > 200)
        queue.pop_front();
}

// ---------------------------------------------------------------- RecordReader

RecordReader::RecordReader()  = default;
RecordReader::~RecordReader() = default;

bool RecordReader::poll(const std::vector<Source>& sources, std::int64_t nowMs)
{
    std::map<fs::path, std::unique_ptr<File>>      named;
    std::vector<std::pair<const fs::path*, File*>> order;
    for (const Source& s : sources) {
        if (s.file.empty())
            continue;
        const auto [at, added] = named.try_emplace(s.file);
        if (!added)
            continue;
        if (const auto known = files_.find(s.file); known != files_.end())
            at->second = std::move(known->second);
        else
            at->second = std::make_unique<File>();
        at->second->session = s.session;
        at->second->agent   = s.agent;
        order.emplace_back(&at->first, at->second.get());
    }
    files_ = std::move(named);

    // A long first reading must not hold up what the others add meanwhile.
    std::stable_partition(order.begin(), order.end(), [](const auto& f) { return f.second->complete; });

    more_               = false;
    bool        changed = false;
    std::size_t budget  = kBudget;
    for (const auto& [path, file] : order) {
        if (budget == 0) {
            more_ = true;
            break;
        }
        changed = file->poll(*path, nowMs, budget) || changed;
        more_   = more_ || (file->started && !file->complete);
    }
    return changed;
}

bool RecordReader::more() const { return more_; }

const std::vector<Record>* RecordReader::of(const std::string& session, const std::string& agent) const
{
    for (const auto& [path, file] : files_) {
        if (file->started && file->session == session && file->agent == agent)
            return &file->records;
    }
    return nullptr;
}

} // namespace cx::wet
