#include "replay_timeline.h"

#include "claude_files.h"
#include "message_finder.h"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace cx::gui {
namespace {

// A session the registry no longer knows, and which has said nothing for this
// long before the playhead, is drawn as gone. The log cannot tell a session
// that was killed from one left idle, and an idle one costs a node while a
// dead one drawn for an hour is a lie about the machine.
constexpr std::int64_t kIdlePresenceMs = 30 * 60 * 1000;

// A shell whose output file has since been deleted left no record of its end.
// Drawn this long after it started, which is about what a background build
// takes, rather than for ever or not at all.
constexpr std::int64_t kShellFallbackMs = 2 * 60 * 1000;

// How much of a sender's transcript is searched for the results of its sends.
// The first is for the sends of the whole hour when replay begins, the second for
// one that is new since. After that only what was added is read, and a little
// more, because a line may have been half written before.
constexpr std::int64_t kSenderBytes  = 32 * 1024 * 1024;
constexpr std::int64_t kNewSendBytes = 8 * 1024 * 1024;
constexpr std::int64_t kOverlapBytes = 256 * 1024;

bool turnStart(const AgentEvent& ev)
{
    // A subagent's call is not its parent's turn, but a parent with a subagent
    // running is busy, and that is already covered by its own Agent call.
    return ev.agentId.empty() && (ev.event == "UserPromptSubmit" || ev.event == "PreToolUse");
}

} // namespace

ReplayTimeline::ReplayTimeline() : ReplayTimeline(cf::claudeHome()) {}

ReplayTimeline::ReplayTimeline(fs::path claudeHome)
    : home_(std::move(claudeHome)), reader_(home_ / "projects")
{
}

void ReplayTimeline::load(std::int64_t nowMs)
{
    load(readRegistry(sessionRegistryDir()), readEvents(eventLogPath()), nowMs);
}

void ReplayTimeline::load(std::vector<RegistryEntry> registry, std::vector<AgentEvent> events,
                          std::int64_t nowMs)
{
    events_.clear();
    liveNow_.clear();
    identity_.clear();
    learned_.clear();
    shellEnd_.clear();
    unconfirmed_.clear();
    delivered_.clear();
    monitorExit_.clear();
    names_ = registry;

    for (RegistryEntry& e : registry) {
        if (!e.sessionId.empty())
            liveNow_.emplace(e.sessionId, std::move(e));
    }

    absorb(std::move(events));
    endMs_ = nowMs;
    confirmSends();
}

void ReplayTimeline::refresh(std::int64_t nowMs)
{
    const std::int64_t mark = events_.empty() ? 0 : events_.back().tsMs;
    std::vector<AgentEvent> fresh = readEvents(eventLogPath(), mark);

    // The lines at exactly the mark are re-read alongside anything new. They
    // come back in the order they were first read, so the count already held
    // is the count to skip.
    std::size_t held = 0;
    for (auto it = events_.rbegin(); it != events_.rend() && it->tsMs == mark; ++it)
        ++held;
    std::size_t skip = 0;
    while (skip < fresh.size() && skip < held && fresh[skip].tsMs == mark)
        ++skip;
    fresh.erase(fresh.begin(), fresh.begin() + static_cast<std::ptrdiff_t>(skip));

    absorb(std::move(fresh));
    endMs_ = std::max(endMs_, nowMs);
    if (!unconfirmed_.empty()) {
        // A name can have changed hands since replay began.
        names_ = readRegistry(sessionRegistryDir());
        confirmSends();
    }
}

void ReplayTimeline::absorb(std::vector<AgentEvent> fresh)
{
    // Two sessions append independently and their clocks are read a moment
    // apart, so the log is nearly in order rather than exactly. Stable, so
    // lines sharing a millisecond keep the order they were written in.
    std::stable_sort(fresh.begin(), fresh.end(),
                     [](const AgentEvent& a, const AgentEvent& b) { return a.tsMs < b.tsMs; });

    for (const AgentEvent& ev : fresh) {
        if (!ev.agentId.empty() && !ev.sessionId.empty())
            learnSession(ev.sessionId, ev.cwd);
        if (ev.event == "PostToolUse" && !ev.task.empty())
            learnTask(ev);
        if (ev.event == "PreToolUse" && ev.tool == "SendMessage" && !ev.toolUseId.empty())
            unconfirmed_.push_back({ev.toolUseId, ev.sessionId, ev.agentId, ev.cwd, ev.tsMs});
    }

    const bool ordered = events_.empty() || fresh.empty() || fresh.front().tsMs >= events_.back().tsMs;
    events_.insert(events_.end(), std::make_move_iterator(fresh.begin()),
                   std::make_move_iterator(fresh.end()));
    if (!ordered) {
        std::stable_sort(events_.begin(), events_.end(),
                         [](const AgentEvent& a, const AgentEvent& b) { return a.tsMs < b.tsMs; });
    }

    if (!events_.empty()) {
        startMs_ = std::max(events_.front().tsMs, events_.back().tsMs - kReplayWindowMs);
        endMs_   = std::max(endMs_, events_.back().tsMs);
    }
}

void ReplayTimeline::learnSession(const std::string& sessionId, const fs::path& cwd)
{
    if (!learned_.insert(sessionId).second)
        return;

    SessionFiles f = reader_.read(sessionId, cwd);
    for (SubAgent& a : f.agents) {
        // What the files know of state is what is true now, which in replay is
        // the future. Only the hooks speak for the past.
        a.state          = AgentState::Spawned;
        a.failed         = false;
        a.lastActivityMs = 0;
        a.recent.clear();
    }
    identity_[sessionId] = std::move(f.agents);
}

void ReplayTimeline::learnTask(const AgentEvent& ev)
{
    const std::string key = ev.sessionId + "/" + ev.task;
    if (shellEnd_.contains(key))
        return;

    std::int64_t   end  = ev.tsMs + kShellFallbackMs;
    const fs::path root = claudeTempRoot();
    if (!root.empty() && !ev.cwd.empty()) {
        const fs::path file =
            root / cf::projectSlug(ev.cwd) / ev.sessionId / "tasks" / (ev.task + ".output");
        if (cf::writerHoldsOpen(file))
            end = std::numeric_limits<std::int64_t>::max();
        else if (const std::int64_t written = cf::fileWriteTimeMs(file); written > 0)
            end = std::max(written, ev.tsMs);

        if (ev.tool == "Monitor") {
            std::string text = cf::readShared(file, 4096);
            text.erase(text.find_last_not_of("\r\n") + 1);
            if (std::string last = text.substr(text.rfind('\n') + 1); last.starts_with("[exited with code "))
                monitorExit_.emplace(key, std::move(last));
        }
    }
    shellEnd_.emplace(key, end);
}

void ReplayTimeline::confirmSends()
{
    std::erase_if(unconfirmed_, [this](const Send& s) { return s.calledMs < startMs_; });
    if (unconfirmed_.empty())
        return;

    // One read for each transcript, whatever the number of calls in it.
    struct Asked {
        std::set<std::string> ids;
        std::int64_t          size = 0, bytes = 0;
    };
    std::map<fs::path, Asked> asked;
    const bool first = std::all_of(unconfirmed_.begin(), unconfirmed_.end(),
                                   [](const Send& s) { return s.readTo == 0; }) && delivered_.empty();
    const auto fileOf = [this](const Send& s) {
        const auto     live = liveNow_.find(s.from);
        const fs::path cwd  = live != liveNow_.end() && !live->second.cwd.empty() ? live->second.cwd : s.cwd;
        return senderTranscript(home_, cwd, s.from, s.agentId);
    };
    for (Send& s : unconfirmed_) {
        const fs::path     file = fileOf(s);
        std::error_code    ec;
        const auto [at, fresh] = asked.try_emplace(file);
        Asked& a               = at->second;
        if (fresh) {
            const std::uintmax_t size = fs::file_size(file, ec);
            a.size                    = ec ? 0 : static_cast<std::int64_t>(size);
        }
        if (a.size == s.readTo)
            continue;
        a.ids.insert(s.id);
        const std::int64_t most = first ? kSenderBytes : kNewSendBytes;
        a.bytes  = std::max(a.bytes, s.readTo == 0 || s.readTo > a.size
                                         ? most
                                         : std::min(a.size - s.readTo + kOverlapBytes, most));
        s.readTo = a.size;
    }

    std::map<std::string, Delivery> known;
    for (const auto& [file, a] : asked) {
        if (!a.ids.empty())
            known.merge(deliveriesIn(cf::readShared(file, a.bytes), a.ids));
    }

    std::erase_if(unconfirmed_, [&](Send& s) {
        const auto at = known.find(s.id);
        if (at != known.end() && !at->second.to.empty())
            s.wanted = at->second.to;
        if (at == known.end() || at->second.state == Delivery::State::Unknown)
            return endMs_ - s.calledMs > MessageFinder::kCallMs;
        if (at->second.state == Delivery::State::Delivered) {
            s.to   = recipientOf(s.wanted, s.calledMs, names_, true);
            s.atMs = at->second.atMs > 0 ? at->second.atMs : s.calledMs;
            if (!s.to.empty() && s.to != s.from)
                delivered_.push_back(s);
        }
        return true;
    });
    std::stable_sort(delivered_.begin(), delivered_.end(),
                     [](const Send& a, const Send& b) { return a.atMs < b.atMs; });
}

std::vector<AgentMessage> ReplayTimeline::messagesBetween(std::int64_t from, std::int64_t to) const
{
    std::vector<AgentMessage> out;
    for (const Send& s : delivered_) {
        if (s.atMs > from && s.atMs <= to)
            out.push_back({s.id, s.from, s.to, s.atMs});
    }
    if (out.empty())
        return out;
    const AgentList board = boardAt(to);
    std::erase_if(out, [&](const AgentMessage& m) {
        return !onBoard(board, m.from) || !onBoard(board, m.to);
    });
    return out;
}

AgentList ReplayTimeline::boardAt(std::int64_t t) const
{
    const auto cut = std::upper_bound(events_.begin(), events_.end(), t,
                                      [](std::int64_t v, const AgentEvent& e) { return v < e.tsMs; });
    const std::vector<AgentEvent> upto(events_.begin(), cut);

    struct Seen {
        fs::path     cwd;
        std::int64_t first     = 0;
        std::int64_t last      = 0;   // any line but SessionEnd
        std::int64_t ended     = 0;
        std::int64_t turn      = 0;
        std::int64_t stopped   = 0;
        std::unordered_set<std::string> agents;
        std::vector<const AgentEvent*>  tasks;
    };
    std::unordered_map<std::string, Seen> seen;

    for (const AgentEvent& ev : upto) {
        if (ev.sessionId.empty())
            continue;
        Seen& s = seen[ev.sessionId];
        if (s.first == 0)
            s.first = ev.tsMs;
        if (!ev.cwd.empty())
            s.cwd = ev.cwd;

        if (ev.event == "SessionEnd") {
            s.ended = ev.tsMs;
            continue;
        }
        s.last = ev.tsMs;
        if (ev.event == "Stop")
            s.stopped = ev.tsMs;
        else if (turnStart(ev))
            s.turn = ev.tsMs;
        if (!ev.agentId.empty())
            s.agents.insert(ev.agentId);
        if (ev.event == "PostToolUse" && !ev.task.empty())
            s.tasks.push_back(&ev);
    }

    // A subagent that says something later was running all the while, however
    // quiet. Live, the registry says so.
    std::unordered_map<std::string, std::unordered_set<std::string>> goingOn;
    std::unordered_set<std::string>                                  restarted;
    for (auto it = cut; it != events_.end(); ++it) {
        if (!it->agentId.empty()) {
            if (!restarted.contains(it->sessionId))
                goingOn[it->sessionId].insert(it->agentId);
        } else if (it->event == "SessionEnd" || (it->event == "SessionStart" && it->detail != "compact")) {
            restarted.insert(it->sessionId);
        }
    }

    std::vector<RegistryEntry> registry;
    std::vector<SessionFiles>  files;

    for (const auto& [id, s] : seen) {
        // A SessionStart after an end is a resume under the same id.
        if (s.ended >= s.last)
            continue;

        const auto live = liveNow_.find(id);
        if (live == liveNow_.end() && t - s.last > kIdlePresenceMs)
            continue;

        RegistryEntry e;
        e.sessionId   = id;
        e.cwd         = s.cwd;
        e.status      = s.turn > s.stopped ? "busy" : "idle";
        e.startedAtMs = s.first;
        e.updatedAtMs = s.last;
        if (live != liveNow_.end()) {
            e.pid  = live->second.pid;
            e.name = live->second.name;
            if (e.cwd.empty())
                e.cwd = live->second.cwd;
        }
        registry.push_back(std::move(e));

        SessionFiles f;
        f.sessionId = id;
        if (const auto known = identity_.find(id); known != identity_.end()) {
            for (const SubAgent& a : known->second) {
                if (s.agents.contains(a.id))
                    f.agents.push_back(a);
            }
        }
        for (const std::string& agent : goingOn[id]) {
            if (!s.agents.contains(agent))
                continue;
            auto at = std::find_if(f.agents.begin(), f.agents.end(),
                                   [&](const SubAgent& a) { return a.id == agent; });
            if (at == f.agents.end()) {
                at        = f.agents.emplace(f.agents.end());
                at->id    = agent;
                at->state = AgentState::Spawned;
            }
            at->lastActivityMs = t;
        }
        for (const AgentEvent* ev : s.tasks) {
            BackgroundTask task;
            task.id           = ev->task;
            task.lastOutputMs = ev->tsMs;
            const auto end    = shellEnd_.find(id + "/" + ev->task);
            task.writing      = end != shellEnd_.end() && t < end->second;
            if (const auto exit = monitorExit_.find(id + "/" + ev->task);
                exit != monitorExit_.end() && end != shellEnd_.end() && t >= end->second) {
                task.tail         = exit->second;
                task.lastOutputMs = end->second;
            }
            f.tasks.push_back(std::move(task));
        }
        files.push_back(std::move(f));
    }

    return buildBoard(registry, upto, files, {}, {}, t);
}

std::vector<LoggedCall> ReplayTimeline::callsBetween(std::int64_t from, std::int64_t to) const
{
    std::vector<LoggedCall> out;
    auto it = std::upper_bound(events_.begin(), events_.end(), from,
                               [](std::int64_t v, const AgentEvent& e) { return v < e.tsMs; });
    for (; it != events_.end() && it->tsMs <= to; ++it) {
        if (it->event == "PreToolUse")
            out.push_back({it->tsMs, it->tool, it->text.empty() ? it->detail : it->text});
    }
    return out;
}

std::vector<int> ReplayTimeline::density(std::int64_t from, std::int64_t to, int bins) const
{
    std::vector<int> out(static_cast<std::size_t>(std::max(bins, 0)), 0);
    if (bins <= 0 || to <= from)
        return out;

    auto it = std::lower_bound(events_.begin(), events_.end(), from,
                               [](const AgentEvent& e, std::int64_t v) { return e.tsMs < v; });
    const double span = static_cast<double>(to - from);
    for (; it != events_.end() && it->tsMs < to; ++it) {
        const auto bin = static_cast<std::size_t>(static_cast<double>(it->tsMs - from) / span * bins);
        out[std::min(bin, out.size() - 1)]++;
    }
    return out;
}

} // namespace cx::gui
