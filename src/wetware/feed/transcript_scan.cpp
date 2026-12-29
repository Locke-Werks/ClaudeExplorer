#include "feed/transcript_scan.h"

#include "claude_files.h"
#include "feed/hook_logs.h"
#include "json.h"
#include "message_finder.h"
#include "transcript_text.h"

#include <algorithm>
#include <limits>
#include <system_error>
#include <utility>

namespace cx::wet {
namespace {

using gui::cf::stringField;

// For a call from before the file was first observed.
constexpr std::int64_t kFirstBytes = 2 * 1024 * 1024;
constexpr std::int64_t kMostBytes  = 16 * 1024 * 1024;

// The record of a call can be written a little before its hook runs.
constexpr std::int64_t kBeforeMs = 3000;
constexpr std::int64_t kSeenMs   = 60'000;

std::int64_t sizeOf(const fs::path& file)
{
    std::error_code ec;
    const auto      size = fs::file_size(file, ec);
    return ec ? -1 : static_cast<std::int64_t>(size);
}

} // namespace

void TranscriptScan::observe(const fs::path& file, std::int64_t nowMs)
{
    const std::int64_t size = sizeOf(file);
    if (size < 0)
        return;
    std::deque<Seen>& seen = seen_[file];
    seen.push_back({nowMs, size});
    // One that is older than the limit stays, to know the size at the limit.
    while (seen.size() > 1 && seen[1].atMs < nowMs - kSeenMs)
        seen.pop_front();
}

void TranscriptScan::want(const fs::path& file, const std::string& toolUseId, bool isMessage,
                          std::int64_t calledMs)
{
    if (toolUseId.empty() || file.empty() || wanted_.contains(toolUseId))
        return;
    Wanted w;
    w.file      = file;
    w.isMessage = isMessage;
    w.calledMs  = calledMs;
    wanted_.emplace(toolUseId, std::move(w));
}

std::int64_t TranscriptScan::startFor(const Wanted& w, std::int64_t size) const
{
    if (w.readTo >= 0)
        return w.readTo <= size ? w.readTo : 0;

    std::int64_t from = std::max<std::int64_t>(0, size - kFirstBytes);
    if (const auto at = seen_.find(w.file); at != seen_.end()) {
        for (const Seen& s : at->second) {
            if (s.atMs <= w.calledMs - kBeforeMs && s.size <= size)
                from = s.size;
        }
    }
    return from;
}

bool TranscriptScan::poll(std::int64_t nowMs)
{
    std::erase_if(wanted_, [&](const auto& entry) {
        const Wanted& w = entry.second;
        return nowMs - w.calledMs > (w.isMessage ? kMessageMs + kToolMs : kToolMs);
    });
    std::erase_if(seen_, [&](const auto& entry) { return nowMs - entry.second.back().atMs > kSeenMs; });

    // The calls of one file that start at the same place are read in one go.
    std::map<std::pair<fs::path, std::int64_t>, std::set<std::string>> reads;
    std::map<fs::path, std::int64_t>                                   sizes;
    for (const auto& [id, w] : wanted_) {
        if (w.record.hasResult)
            continue;
        const auto [at, added] = sizes.try_emplace(w.file, 0);
        if (added)
            at->second = sizeOf(w.file);
        const std::int64_t size = at->second;
        if (size < 0 || size == w.readTo)
            continue;
        reads[{w.file, startFor(w, size)}].insert(id);
    }

    bool changed = false;
    for (const auto& [where, ids] : reads)
        changed = readOn(where.first, ids, where.second, sizes[where.first]) || changed;
    return changed;
}

bool TranscriptScan::readOn(const fs::path& file, const std::set<std::string>& ids, std::int64_t from,
                            std::int64_t size)
{
    from                   = std::max(from, size - kMostBytes);
    const std::string text = readPart(file, from, size);
    const std::size_t end  = text.rfind('\n');
    if (end == std::string::npos)
        return false;   // one line that is still being written
    const std::string_view lines = std::string_view(text).substr(0, end + 1);

    std::set<std::string> messages, returned;
    for (const std::string& id : ids) {
        Wanted& w = wanted_.at(id);
        w.readTo  = from + static_cast<std::int64_t>(end) + 1;
        if (w.isMessage)
            messages.insert(id);
    }

    bool changed = false;
    gui::eachCallBlock(lines, ids, [&](const json::Value& root, const json::Value& block) {
        const bool        call = stringField(&block, "type") == "tool_use";
        const std::string id   = stringField(&block, call ? "id" : "tool_use_id");
        CallRecord&       r    = wanted_.at(id).record;
        if (call) {
            if (!messages.contains(id))
                return;
            r.to    = stringField(block.find("input"), "to");
            changed = true;
            return;
        }
        const json::Value* error = block.find("is_error");
        r.hasResult = true;
        r.failed    = error && error->type == json::Value::Type::Bool && error->boolean;
        r.resultMs  = gui::cf::iso8601Ms(stringField(&root, "timestamp"));
        returned.insert(id);
        changed = true;
    });
    if (!changed)
        return false;

    for (auto& [id, rows] : gui::toolResults(lines, returned, kRows))
        wanted_.at(id).record.rows = std::move(rows);
    if (!messages.empty()) {
        for (auto& [id, words] : gui::messageWords(lines, messages))
            wanted_.at(id).record.words = std::move(words);
        for (const auto& [id, delivery] : gui::deliveriesIn(lines, messages)) {
            if (delivery.state != gui::Delivery::State::Unknown)
                wanted_.at(id).record.failed = delivery.state == gui::Delivery::State::No;
        }
    }
    return true;
}

bool TranscriptScan::waiting(std::int64_t sinceMs) const
{
    return std::any_of(wanted_.begin(), wanted_.end(), [&](const auto& entry) {
        return !entry.second.record.hasResult && entry.second.calledMs > sinceMs;
    });
}

const CallRecord* TranscriptScan::find(const std::string& toolUseId) const
{
    const auto at = wanted_.find(toolUseId);
    return at == wanted_.end() ? nullptr : &at->second.record;
}

} // namespace cx::wet
