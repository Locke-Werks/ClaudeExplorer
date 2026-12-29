#include "transcript_text.h"

#include "claude_files.h"
#include "message_finder.h"
#include "strutil.h"
#include "tool_summary.h"

#include <algorithm>
#include <cstdint>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace cx::gui {
namespace {

using cf::anyString;
using cf::fileWriteTimeMs;
using cf::readShared;
using cf::stringField;

// The first non-empty line of a block, trimmed.
std::string firstLine(std::string_view text)
{
    while (!text.empty()) {
        const std::size_t nl   = text.find('\n');
        const std::string_view line = cx::trim(text.substr(0, nl));
        if (!line.empty())
            return std::string(line);
        if (nl == std::string_view::npos)
            break;
        text.remove_prefix(nl + 1);
    }
    return {};
}

// Claude Code wraps what it puts into a user turn itself in tags. The tags are the
// format of the session and say nothing. Only the names it uses count: a prompt may
// begin with markup of its own.
struct Tag {
    std::string_view name;
    std::size_t      length = 0;   // 0 when there is none
    bool             closes = false;
};

Tag tagAt(std::string_view text)
{
    if (!text.starts_with('<'))
        return {};
    Tag               t;
    const std::size_t from = text.starts_with("</") ? 2 : 1;
    const std::size_t to   = text.find_first_of(" >\n", from);
    const std::size_t end  = text.find('>');
    if (to == std::string_view::npos || end == std::string_view::npos)
        return {};
    t.name   = text.substr(from, to - from);
    t.length = end + 1;
    t.closes = from == 2;
    return t;
}

// The lines of a user turn without that wrapping, trimmed and not empty.
class UserLines {
public:
    explicit UserLines(std::string_view text)
        : rest_(cx::trim(text)), notification_(rest_.starts_with("<task-notification"))
    {
        const Tag t = tagAt(rest_);
        wrapped_    = t.length > 0 && wraps(t.name);
    }

    // Empty at the end.
    std::string_view next()
    {
        for (;;) {
            rest_ = cx::trim(rest_);
            if (rest_.empty())
                return {};
            if (const Tag t = tagAt(rest_); t.length > 0) {
                if (!t.closes && hides(t.name)) {
                    const std::string end = "</" + std::string(t.name) + ">";
                    const std::size_t at  = rest_.find(end);
                    rest_ = at == std::string_view::npos ? std::string_view()
                                                         : rest_.substr(at + end.size());
                    continue;
                }
                if (hides(t.name) || wraps(t.name)) {
                    rest_.remove_prefix(t.length);
                    continue;
                }
            }

            // A tag ends the line only in a turn that is wrapped: elsewhere a person may
            // write about one.
            std::size_t end = std::min(rest_.find('\n'), rest_.size());
            if (wrapped_)
                end = std::min(end, nextTag(end));
            const std::string_view line = cx::trim(rest_.substr(0, end));
            rest_.remove_prefix(end);
            if (!line.empty())
                return line;
            // Half a tag at a cut.
            if (end == 0)
                return {};
        }
    }

private:
    // The first known tag before `end`, or what is left of one where the text was cut.
    std::size_t nextTag(std::size_t end) const
    {
        for (std::size_t at = rest_.find('<'); at < end; at = rest_.find('<', at + 1)) {
            const Tag t = tagAt(rest_.substr(at));
            if (t.length > 0 ? hides(t.name) || wraps(t.name)
                             : rest_.find('>', at) == std::string_view::npos)
                return at;
        }
        return end;
    }

    // What is in these is for Claude or for the program, not for a reader.
    bool hides(std::string_view name) const
    {
        if (name == "system-reminder" || name == "local-command-caveat")
            return true;
        return notification_ && (name == "task-id" || name == "tool-use-id" ||
                                 name == "output-file" || name == "status" || name == "note");
    }
    bool wraps(std::string_view name) const
    {
        constexpr std::string_view kNames[] = {
            "task-notification",    "fork-boilerplate", "cross-session-message",
            "agent-message",
            "local-command-stdout", "command-name",     "command-message",
            "command-args",         "bash-input",       "bash-stdout",
            "bash-stderr"};
        if (std::find(std::begin(kNames), std::end(kNames), name) != std::end(kNames))
            return true;
        return notification_ && (name == "summary" || name == "event" || name == "result");
    }

    std::string_view rest_;
    bool             notification_;
    bool             wrapped_ = false;
};

std::string cutTo(std::string s, std::size_t max)
{
    if (s.size() <= max)
        return s;
    s.resize(max);
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80)
        s.pop_back();
    if (!s.empty())
        s.pop_back();
    return s + "...";
}

// The text of a tool_result's content, which is either a string or an array of
// typed blocks: the first text there, or all of it.
std::string resultText(const json::Value* content, bool all)
{
    if (!content)
        return {};
    if (content->type == json::Value::Type::String)
        return content->string;
    if (content->type != json::Value::Type::Array)
        return {};
    std::string out;
    for (const json::Value& block : content->array) {
        if (block.type != json::Value::Type::Object || anyString(&block, "type") != "text")
            continue;
        if (!all)
            return anyString(&block, "text");
        if (!out.empty())
            out += '\n';
        out += anyString(&block, "text");
    }
    return out;
}

// A transcript is append-only JSONL and only the end is wanted, but a single
// line can be enormous: a Read of a screenshot stores the image base64 inline,
// measured at several hundred KB per line on CLI 2.1.330. A small window then
// lands wholly inside one such line and yields nothing, which is what the first
// version of this did. So the window is wide, and any line past kMaxParsedLine
// is not parsed at all: its size alone says it is a payload, not prose.
constexpr std::int64_t kMaxTranscriptTail = 1024 * 1024;
constexpr std::size_t  kMaxParsedLine     = 64 * 1024;

// Holds the size and write time the rows were read at. A transcript that has
// not changed since the last refresh is not read again.
struct TranscriptCache {
    std::int64_t            size    = -1;
    std::int64_t            written = 0;
    std::vector<OutputLine> rows;
};

std::vector<OutputLine> parseWindow(const fs::path& file, std::int64_t window, std::size_t lines)
{
    std::vector<OutputLine> rows;
    const std::string text = readShared(file, window);
    if (text.empty())
        return rows;

    std::string_view rest = text;
    // The window starts mid-line unless it starts at the file's beginning, and
    // a half line does not parse. Drop it.
    if (static_cast<std::int64_t>(text.size()) >= window) {
        const std::size_t nl = rest.find('\n');
        rest = nl == std::string_view::npos ? std::string_view() : rest.substr(nl + 1);
    }

    const auto push = [&rows](std::string s, OutputLine::Tone tone) {
        // A lone "." is what a turn that has nothing to say ends with.
        if (s.find_first_not_of(" .") == std::string::npos)
            return;
        s = cutTo(std::move(s), kTermChars);
        if (!rows.empty() && rows.back().text == s)
            return;
        rows.push_back({std::move(s), tone});
    };

    while (!rest.empty()) {
        const std::size_t nl   = rest.find('\n');
        const std::string_view line = rest.substr(0, nl);
        rest = nl == std::string_view::npos ? std::string_view() : rest.substr(nl + 1);
        if (line.empty())
            continue;

        if (line.size() > kMaxParsedLine) {
            // Only a user turn carries a tool result this size.
            if (line.find("\"tool_result\"") != std::string_view::npos)
                push("  [large result]", OutputLine::Tone::Quiet);
            continue;
        }

        json::Value doc;
        std::string error;
        if (!json::parse(line, &doc, &error) || doc.type != json::Value::Type::Object)
            continue;

        const std::string type = anyString(&doc, "type");
        if (type != "assistant" && type != "user")
            continue;
        const json::Value* msg = doc.find("message");
        const json::Value* content = msg ? msg->find("content") : nullptr;
        if (!content)
            continue;

        // A user turn whose content is a bare string is the prompt it was given.
        if (content->type == json::Value::Type::String) {
            if (type == "user")
                push(promptLine(content->string), OutputLine::Tone::Quiet);
            continue;
        }
        if (content->type != json::Value::Type::Array)
            continue;

        for (const json::Value& block : content->array) {
            if (block.type != json::Value::Type::Object)
                continue;
            const std::string kind = anyString(&block, "type");
            if (kind == "text") {
                // Each line of what it said, since a paragraph is what a
                // terminal would scroll.
                std::string_view body = block.find("text") ? std::string_view(block.find("text")->string)
                                                           : std::string_view();
                if (type == "user") {
                    UserLines of(body);
                    for (std::string_view l = of.next(); !l.empty(); l = of.next())
                        push(std::string(l), OutputLine::Tone::Plain);
                    continue;
                }
                while (!body.empty()) {
                    const std::size_t at = body.find('\n');
                    const std::string_view l = cx::trim(body.substr(0, at));
                    if (!l.empty())
                        push(std::string(l), OutputLine::Tone::Plain);
                    if (at == std::string_view::npos)
                        break;
                    body.remove_prefix(at + 1);
                }
            } else if (kind == "tool_use") {
                // Without anything to say about it, the call is its tool. An MCP tool is
                // named after its server first.
                const std::string name = anyString(&block, "name");
                std::string       what = claude::toolSummary(name, block.find("input"));
                if (what.empty()) {
                    const std::size_t at = name.starts_with("mcp__") ? name.rfind("__") + 2 : 0;
                    what                 = name.substr(at);
                }
                push("> " + what, OutputLine::Tone::Command);
            } else if (kind == "tool_result") {
                push("  " + firstLine(resultText(block.find("content"), false)),
                     OutputLine::Tone::Quiet);
            }
        }
        // Bounded as it goes, so a long window never holds more than it shows.
        if (rows.size() > lines * 4)
            rows.erase(rows.begin(), rows.end() - static_cast<std::ptrdiff_t>(lines));
    }

    if (rows.size() > lines)
        rows.erase(rows.begin(), rows.end() - static_cast<std::ptrdiff_t>(lines));
    return rows;
}

// Start small and widen only when the tail is one huge line. Nearly always the
// last 64KB holds a full pane, and parsing a megabyte per busy agent per
// rebuild was half the program's CPU.
std::vector<OutputLine> parseTail(const fs::path& file, std::size_t lines)
{
    std::vector<OutputLine> rows;
    for (std::int64_t window = 64 * 1024; window <= kMaxTranscriptTail; window *= 4) {
        rows = parseWindow(file, window, lines);
        if (rows.size() >= lines)
            break;
    }
    return rows;
}

// Whether the line names one of the calls as an id. Every line of a transcript
// passes here, and almost none gets as far as the parser.
bool mentions(std::string_view line, const std::set<std::string>& ids)
{
    constexpr std::string_view key = "id\":\"";
    for (std::size_t at = line.find(key); at != std::string_view::npos; at = line.find(key, at)) {
        at += key.size();
        const std::size_t end = line.find('"', at);
        if (end == std::string_view::npos)
            return false;
        if (ids.contains(std::string(line.substr(at, end - at))))
            return true;
        at = end;
    }
    return false;
}

} // namespace

fs::path sessionTranscript(const std::string& sessionId, const fs::path& cwd)
{
    const fs::path home = cf::claudeHome();
    if (home.empty() || sessionId.empty() || cwd.empty())
        return {};
    return senderTranscript(home, cwd, sessionId, {});
}

std::string promptLine(std::string_view text)
{
    return std::string(UserLines(text).next());
}

std::vector<OutputLine> transcriptTail(const fs::path& transcript, std::size_t lines)
{
    if (lines == 0)
        return {};

    // One for each thread, so that two watches can run in one process.
    thread_local std::map<std::pair<std::wstring, std::size_t>, TranscriptCache> cache;
    if (cache.size() > 512)
        cache.clear();

    std::error_code    ec;
    const std::int64_t size    = static_cast<std::int64_t>(fs::file_size(transcript, ec));
    const std::int64_t written = fileWriteTimeMs(transcript);
    if (ec)
        return {};

    TranscriptCache& slot = cache[{transcript.wstring(), lines}];
    if (slot.size == size && slot.written == written)
        return slot.rows;

    slot.size    = size;
    slot.written = written;
    slot.rows    = parseTail(transcript, lines);
    return slot.rows;
}

void eachCallBlock(std::string_view transcript, const std::set<std::string>& ids,
                   const std::function<void(const json::Value& record, const json::Value& block)>& visit)
{
    while (!transcript.empty()) {
        const std::size_t      end  = transcript.find('\n');
        const std::string_view line = transcript.substr(0, end);
        transcript.remove_prefix(end == std::string_view::npos ? transcript.size() : end + 1);
        if (!mentions(line, ids))
            continue;

        json::Value root;
        std::string error;
        if (!json::parse(line, &root, &error) || root.type != json::Value::Type::Object)
            continue;
        // Other kinds of record repeat the conversation without what is around it.
        const std::string type = stringField(&root, "type");
        if (type != "assistant" && type != "user")
            continue;
        const json::Value* message = root.find("message");
        const json::Value* content = message ? message->find("content") : nullptr;
        if (!content)
            continue;

        for (const json::Value& block : content->array) {
            const std::string kind = stringField(&block, "type");
            const bool        call = kind == "tool_use";
            if ((call || kind == "tool_result")
                && ids.contains(stringField(&block, call ? "id" : "tool_use_id")))
                visit(root, block);
        }
    }
}

std::map<std::string, std::string> messageWords(std::string_view             transcript,
                                                const std::set<std::string>& toolUseIds)
{
    std::map<std::string, std::string> out;
    eachCallBlock(transcript, toolUseIds, [&](const json::Value&, const json::Value& block) {
        if (stringField(&block, "type") != "tool_use" || stringField(&block, "name") != "SendMessage")
            return;
        // It can be an object too, which is a request between programs.
        if (std::string words = stringField(block.find("input"), "message"); !words.empty())
            out[stringField(&block, "id")] = std::move(words);
    });
    return out;
}

std::map<std::string, std::vector<OutputLine>> toolResults(std::string_view             transcript,
                                                           const std::set<std::string>& toolUseIds,
                                                           std::size_t                  lines)
{
    std::map<std::string, std::vector<OutputLine>> out;
    eachCallBlock(transcript, toolUseIds, [&](const json::Value&, const json::Value& block) {
        if (stringField(&block, "type") == "tool_result")
            out[stringField(&block, "tool_use_id")] =
                lastLines(resultText(block.find("content"), true), lines);
    });
    return out;
}

} // namespace cx::gui
