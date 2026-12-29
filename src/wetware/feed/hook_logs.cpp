#include "feed/hook_logs.h"

#include "claude_files.h"
#include "json.h"
#include "strutil.h"

#include <windows.h>

#include <algorithm>
#include <memory>
#include <set>
#include <tuple>
#include <type_traits>
#include <utility>

namespace cx::wet {
namespace {

using gui::AgentEvent;

// The hook rolls the log at 4 MB, so this is more than there ever is.
constexpr std::int64_t kMostLog      = 16 * 1024 * 1024;
constexpr std::int64_t kMostSettings = 4 * 1024 * 1024;

constexpr std::int64_t kTextMs = 70 * 60 * 1000;

// How far apart two hooks may write down the same moment.
constexpr std::int64_t kSameMomentMs = 5000;

struct CloseFile {
    void operator()(HANDLE h) const { CloseHandle(h); }
};
using File = std::unique_ptr<std::remove_pointer_t<HANDLE>, CloseFile>;

File openShared(const fs::path& file)
{
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    return File(h == INVALID_HANDLE_VALUE ? nullptr : h);
}

std::string readPart(HANDLE h, std::int64_t from, std::int64_t to)
{
    LARGE_INTEGER seek{};
    seek.QuadPart = from;
    if (to <= from || !SetFilePointerEx(h, seek, nullptr, FILE_BEGIN))
        return {};

    std::string text(static_cast<std::size_t>(to - from), '\0');
    std::size_t have = 0;
    while (have < text.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(text.size() - have, 1u << 20));
        DWORD       got   = 0;
        if (!ReadFile(h, text.data() + have, chunk, &got, nullptr) || got == 0)
            break;
        have += got;
    }
    text.resize(have);
    return text;
}

struct FileState {
    std::uint64_t id   = 0;
    std::int64_t  size = 0;
};

FileState stateOf(HANDLE h)
{
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(h, &info))
        return {};
    return {(static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow,
            (static_cast<std::int64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow};
}

// One line as gui::readEvents reads it. A test holds the two together.
bool parseLine(std::string_view line, AgentEvent& e)
{
    using gui::cf::intField;
    using gui::cf::stringField;

    json::Value doc;
    std::string error;
    if (line.empty() || !json::parse(line, &doc, &error) || doc.type != json::Value::Type::Object)
        return false;

    e.tsMs      = intField(&doc, "ts");
    e.event     = stringField(&doc, "event");
    e.sessionId = stringField(&doc, "session");
    e.tool      = stringField(&doc, "tool");
    e.detail    = stringField(&doc, "detail");
    e.text      = stringField(&doc, "text");
    e.agentId   = stringField(&doc, "agent");
    e.agentType = stringField(&doc, "agentType");
    e.toolUseId = stringField(&doc, "toolUse");
    e.task      = stringField(&doc, "task");
    e.ttlMs     = intField(&doc, "ttl");
    if (const std::string cwd = stringField(&doc, "cwd"); !cwd.empty())
        e.cwd = fs::path(widen(cwd));
    return true;
}

bool earlier(const AgentEvent& a, const AgentEvent& b)
{
    return a.tsMs < b.tsMs;
}

// What two lines about the same moment have in common.
auto moment(const AgentEvent& e)
{
    return std::tie(e.sessionId, e.event, e.agentId, e.toolUseId, e.task, e.detail);
}

} // namespace

std::string readPart(const fs::path& file, std::int64_t from, std::int64_t to)
{
    const File h = openShared(file);
    if (!h)
        return {};
    return readPart(h.get(), from, std::min(to, stateOf(h.get()).size));
}

std::vector<AgentEvent> joinLogs(const std::vector<AgentEvent>& other, const std::vector<AgentEvent>& own)
{
    if (own.empty())
        return other;

    const std::int64_t first = std::min_element(own.begin(), own.end(), earlier)->tsMs;

    using Moment = decltype(moment(own.front()));
    std::set<Moment> both;
    for (const AgentEvent& e : own) {
        if (e.tsMs <= first + kSameMomentMs)
            both.insert(moment(e));
    }

    std::vector<AgentEvent> out;
    out.reserve(own.size() + other.size());
    for (const AgentEvent& e : other) {
        if (e.tsMs < first && !(e.tsMs >= first - kSameMomentMs && both.contains(moment(e))))
            out.push_back(e);
    }
    out.insert(out.end(), own.begin(), own.end());
    std::stable_sort(out.begin(), out.end(), earlier);
    return out;
}

// ------------------------------------------------------------------ LogReader

void LogReader::add(std::string_view lines, std::int64_t nowMs)
{
    while (!lines.empty()) {
        const std::size_t end = lines.find('\n');
        AgentEvent        e;
        if (parseLine(trim(lines.substr(0, end)), e)) {
            if (e.tsMs < nowMs - kTextMs)
                std::string().swap(e.text);
            // Hooks of several sessions write at once, so a line can come a
            // little after one that is younger.
            const auto at = std::upper_bound(events_.begin(), events_.end(), e, earlier);
            events_.insert(at, std::move(e));
        }
        if (end == std::string_view::npos)
            break;
        lines.remove_prefix(end + 1);
    }
}

void LogReader::readAll(std::int64_t nowMs)
{
    events_.clear();
    id_     = 0;
    readTo_ = 0;

    const fs::path rolled =
        file_.parent_path() / (file_.stem().wstring() + L".1" + file_.extension().wstring());
    add(gui::cf::readShared(rolled, kMostLog), nowMs);
}

const std::vector<AgentEvent>& LogReader::read(std::int64_t nowMs)
{
    if (file_.empty())
        return events_;

    const File      h     = openShared(file_);
    const FileState state = h ? stateOf(h.get()) : FileState{};

    // Another file behind the same name: the hook has rolled the log. It is rare
    // enough to read both again.
    if (version_ == 0 || (h && state.id != id_) || (h && state.size < readTo_)) {
        readAll(nowMs);
        id_ = state.id;
        ++version_;
    }
    if (!h || state.size <= readTo_)
        return events_;

    // A line without its end is still being written.
    const std::string text = readPart(h.get(), readTo_, state.size);
    const std::size_t end  = text.rfind('\n');
    if (end == std::string::npos)
        return events_;
    add(std::string_view(text).substr(0, end + 1), nowMs);
    readTo_ += static_cast<std::int64_t>(end) + 1;
    ++version_;
    return events_;
}

// ---------------------------------------------------------------- HookEntries

HookEntries::Found HookEntries::read()
{
    std::error_code    ec;
    const auto         bytes   = fs::file_size(file_, ec);
    const std::int64_t size    = ec ? 0 : static_cast<std::int64_t>(bytes);
    const std::int64_t written = gui::cf::fileWriteTimeMs(file_);
    if (size == size_ && written == written_)
        return found_;

    size_    = size;
    written_ = written;
    // An entry is known by the program it runs. The name is all that is needed
    // here, and it is the same however the file is laid out.
    const std::string text = toLower(gui::cf::readShared(file_, kMostSettings));
    found_.wetware         = text.find("wethook.exe") != std::string::npos;
    found_.claudeExplorer  = text.find("cxhook.exe") != std::string::npos;
    return found_;
}

// ------------------------------------------------------------------- HookLogs

HookLogs::HookLogs(fs::path own, fs::path other, fs::path settings)
    : own_(own), other_(other == own ? fs::path() : other), oneFile_(other == own), entries_(std::move(settings))
{
}

void HookLogs::giveBack(std::vector<AgentEvent>&& used)
{
    const std::lock_guard lock(mutex_);
    used_ = std::move(used);
}

// Line for line over the last copy, which is the same but for its end.
std::vector<AgentEvent> HookLogs::copyOf(const std::vector<AgentEvent>& log)
{
    std::vector<AgentEvent> out;
    {
        const std::lock_guard lock(mutex_);
        out.swap(used_);
    }
    out = log;
    return out;
}

std::vector<AgentEvent> HookLogs::read(std::int64_t nowMs)
{
    const HookEntries::Found       entries = entries_.read();
    const std::vector<AgentEvent>& own     = own_.read(nowMs);
    const std::vector<AgentEvent>& other   = other_.read(nowMs);

    if (entries.wetware) {
        hooks_ = Feed::Hooks::Own;
        // Joined again only when one of them has changed.
        if (own_.version() != joinedOwn_ || other_.version() != joinedOther_) {
            joined_      = joinLogs(other, own);
            joinedOwn_   = own_.version();
            joinedOther_ = other_.version();
        }
        return copyOf(joined_);
    }
    if (entries.claudeExplorer) {
        hooks_ = Feed::Hooks::ClaudeExplorer;
        return copyOf(oneFile_ ? own : other);
    }

    // Nobody writes any more, or the settings could not be read. What is there
    // still tells what happened before.
    hooks_ = Feed::Hooks::None;
    if (own.empty() || (!other.empty() && other.back().tsMs > own.back().tsMs))
        return copyOf(other);
    return copyOf(own);
}

} // namespace cx::wet
