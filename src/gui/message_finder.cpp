#include "message_finder.h"

#include "claude_files.h"
#include "json.h"
#include "strutil.h"

#include <algorithm>
#include <system_error>
#include <utility>

namespace cx::gui {
namespace {

using cf::stringField;

constexpr std::string_view kSend  = "SendMessage";
constexpr std::string_view kInbox = "uds:";

// The first look at a call takes in much of the transcript, since the board may
// have been busy elsewhere while the session went on. Later ones read what was
// added, and a little more, because a line may have been half written before.
constexpr std::int64_t kFirstBytes   = 8 * 1024 * 1024;
constexpr std::int64_t kOverlapBytes = 256 * 1024;

std::string trimmed(const std::string& s)
{
    const std::size_t from = s.find_first_not_of(" \t\r\n");
    if (from == std::string::npos)
        return {};
    return s.substr(from, s.find_last_not_of(" \t\r\n") - from + 1);
}

// "name [83c80b]" without the reference. The same string when it has none.
std::string withoutReference(const std::string& to)
{
    const std::size_t open = to.rfind(" [");
    if (open == std::string::npos || to.back() != ']' || to.size() - open < 4)
        return to;
    const bool hex = std::all_of(to.begin() + static_cast<std::ptrdiff_t>(open) + 2, to.end() - 1,
                                 [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
    return hex ? trimmed(to.substr(0, open)) : to;
}

// The text of a tool result, which is a string or a list of blocks.
std::string resultText(const json::Value& block)
{
    const json::Value* content = block.find("content");
    if (!content)
        return {};
    if (content->type == json::Value::Type::String)
        return content->string;
    for (const json::Value& part : content->array) {
        if (stringField(&part, "type") == "text")
            return stringField(&part, "text");
    }
    return {};
}

bool isTrue(const json::Value* object, const char* key)
{
    const json::Value* v = object->find(key);
    return v && v->type == json::Value::Type::Bool && v->boolean;
}

bool tookIt(const json::Value& root, const json::Value& block)
{
    json::Value said;
    std::string error;
    if (isTrue(&block, "is_error") || !json::parse(resultText(block), &said, &error)
        || said.type != json::Value::Type::Object)
        return false;
    return isTrue(&said, "success") && !stringField(&said, "msg_id").empty()
        && stringField(root.find("toolUseResult"), "sentToSession").empty();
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

std::map<std::string, Delivery> deliveriesIn(std::string_view             transcript,
                                             const std::set<std::string>& ids)
{
    std::map<std::string, Delivery> out;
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
            if (kind == "tool_use") {
                if (const std::string id = stringField(&block, "id"); ids.contains(id))
                    out[id].to = stringField(block.find("input"), "to");
            } else if (kind == "tool_result") {
                const std::string id = stringField(&block, "tool_use_id");
                if (!ids.contains(id))
                    continue;
                Delivery& d = out[id];
                d.state     = tookIt(root, block) ? Delivery::State::Delivered : Delivery::State::No;
                d.atMs      = cf::iso8601Ms(stringField(&root, "timestamp"));
            }
        }
    }
    return out;
}

fs::path senderTranscript(const fs::path& claudeHome, const fs::path& cwd,
                          const std::string& sessionId, const std::string& agentId)
{
    const fs::path project = claudeHome / "projects" / widen(cf::projectSlug(cwd));
    if (agentId.empty())
        return project / widen(sessionId + ".jsonl");
    return project / widen(sessionId) / "subagents" / widen("agent-" + agentId + ".jsonl");
}

std::string recipientOf(const std::string& to, std::int64_t calledMs,
                        const std::vector<RegistryEntry>& registry, bool past)
{
    const std::string wanted = trimmed(to);
    if (wanted.empty())
        return {};

    // An inbox and an id each belong to one session.
    for (const RegistryEntry& e : registry) {
        if (e.sessionId.empty())
            continue;
        if (wanted == e.sessionId || (!e.inbox.empty() && wanted.starts_with(kInbox)
                                      && std::string_view(wanted).substr(kInbox.size()) == e.inbox))
            return e.sessionId;
    }

    const auto named = [&](const std::string& name) {
        std::set<std::string> found;
        for (const RegistryEntry& e : registry) {
            if (e.sessionId.empty() || e.name.empty() || trimmed(e.name) != name)
                continue;
            if (e.nameSinceMs > calledMs || (past && e.nameSinceMs == 0))
                continue;
            found.insert(e.sessionId);
        }
        return found;
    };

    std::set<std::string> found = named(wanted);
    if (found.empty() && !past) {
        if (const std::string bare = withoutReference(wanted); bare != wanted)
            found = named(bare);
    }
    return found.size() == 1 ? *found.begin() : std::string();
}

bool onBoard(const AgentList& board, const std::string& sessionId)
{
    return !sessionId.empty() && std::any_of(board.begin(), board.end(), [&](const AgentCard& c) {
        return c.sessionId == sessionId && c.column != AgentColumn::Done;
    });
}

void MessageFinder::readOn(Call& call, const AgentEvent& e, const fs::path& cwd, Delivery& out) const
{
    const fs::path file = senderTranscript(home_, cwd, e.sessionId, e.agentId);

    std::error_code    ec;
    const std::int64_t size = static_cast<std::int64_t>(fs::file_size(file, ec));
    if (ec || size == call.readTo)
        return;
    const std::int64_t added = size > call.readTo ? size - call.readTo : size;
    const std::int64_t bytes =
        call.readTo == 0 ? kFirstBytes : std::min(added + kOverlapBytes, kFirstBytes);
    call.readTo = size;

    const auto found = deliveriesIn(cf::readShared(file, bytes), {e.toolUseId});
    const auto at    = found.find(e.toolUseId);
    if (at == found.end())
        return;
    if (!at->second.to.empty())
        call.to = at->second.to;
    out = at->second;
}

MessageLook MessageFinder::look(const std::vector<AgentEvent>&    events,
                                const std::vector<RegistryEntry>& registry,
                                const AgentList& board, std::int64_t nowMs)
{
    if (!sinceMs_)
        sinceMs_ = nowMs;
    std::erase_if(calls_, [&](const auto& c) { return nowMs - c.second.atMs > 2 * kCallMs; });

    MessageLook out;
    for (const AgentEvent& e : events) {
        if (e.tool != kSend || e.event != "PreToolUse" || e.toolUseId.empty() || e.tsMs < *sinceMs_
            || nowMs - e.tsMs > kCallMs)
            continue;

        Call& call = calls_[e.toolUseId];
        call.atMs  = e.tsMs;
        if (call.settled)
            continue;

        // Where the session was started, which is what its files are filed under.
        // The hook reports where it is now.
        const auto sender = std::find_if(registry.begin(), registry.end(), [&](const RegistryEntry& r) {
            return r.sessionId == e.sessionId;
        });
        Delivery d;
        readOn(call, e, sender != registry.end() && !sender->cwd.empty() ? sender->cwd : e.cwd, d);
        if (d.state == Delivery::State::Unknown) {
            out.pending = out.pending || nowMs - e.tsMs < kHurryMs;
            continue;
        }

        call.settled = true;
        const std::int64_t at = d.atMs > 0 ? d.atMs : e.tsMs;
        if (d.state != Delivery::State::Delivered || nowMs - at > kFreshMs)
            continue;
        const std::string to = recipientOf(call.to, e.tsMs, registry, false);
        if (to != e.sessionId && onBoard(board, to) && onBoard(board, e.sessionId))
            out.messages.push_back({e.toolUseId, e.sessionId, to, at});
    }

    std::stable_sort(out.messages.begin(), out.messages.end(),
                     [](const AgentMessage& a, const AgentMessage& b) { return a.atMs < b.atMs; });
    if (out.messages.size() > kMost)
        out.messages.erase(out.messages.begin(),
                           out.messages.end() - static_cast<std::ptrdiff_t>(kMost));
    return out;
}

} // namespace cx::gui
