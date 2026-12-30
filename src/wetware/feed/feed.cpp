#include "feed/feed.h"

#include "claude_files.h"
#include "feed/session_feed.h"
#include "message_finder.h"
#include "strutil.h"
#include "transcript_text.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <iterator>
#include <utility>

namespace cx::wet {
namespace {

// Lines of the log can come a little late, behind younger ones. SceneKeeper
// takes each only once, so reading some again does no harm.
constexpr std::int64_t kLateMs = 30'000;

std::int64_t unixNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

fs::path settingsPath()
{
    if (const fs::path test = gui::cf::testFolder(L"CX_HOOK_ROOT"); !test.empty())
        return test / "settings.json";
    const fs::path home = gui::cf::claudeHome();
    return home.empty() ? fs::path() : home / "settings.json";
}

} // namespace

std::unique_ptr<Feed> Feed::start(Sink sink)
{
    return std::make_unique<SessionFeed>(
        FeedFiles{gui::eventLogPath(L"Wetware"), gui::eventLogPath(), settingsPath()}, std::move(sink));
}

SessionFeed::SessionFeed(FeedFiles files, Sink sink)
    : sink_(std::move(sink)),
      logs_(files.ownLog, files.otherLog, files.settings),
      startMs_(unixNowMs())
{
    gui::BoardWatch::Options options;
    options.eventLog  = files.ownLog;
    options.secondLog = files.otherLog == files.ownLog ? fs::path() : files.otherLog;
    options.readLog   = [this](std::int64_t nowMs) {
        std::vector<gui::AgentEvent> log = logs_.read(nowMs);
        hooks_                           = logs_.hooks();
        return log;
    };
    watch_ = std::make_unique<gui::BoardWatch>(
        std::move(options), [this](gui::BoardWatch::Update&& u) { deliver(std::move(u)); });

    thread_ = std::thread(&SessionFeed::run, this);
    watch_->start();
}

SessionFeed::~SessionFeed()
{
    watch_->shutdown();
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_one();
    thread_.join();
}

void SessionFeed::setWatched(bool watched)
{
    {
        const std::lock_guard lock(mutex_);
        if (watched_ == watched)
            return;
        watched_ = watched;
    }
    wake_.notify_one();
}

void SessionFeed::deliver(gui::BoardWatch::Update&& u)
{
    {
        const std::lock_guard lock(mutex_);
        // One that was not taken yet is replaced, but for what is told once.
        if (mail_)
            u.messages.insert(u.messages.begin(), std::make_move_iterator(mail_->messages.begin()),
                              std::make_move_iterator(mail_->messages.end()));
        mail_ = std::move(u);
    }
    wake_.notify_one();
}

void SessionFeed::run()
{
    bool ready  = false;   // there is a board
    bool failed = false;
    for (;;) {
        std::optional<gui::BoardWatch::Update> mail;
        bool                                   watched = true;
        std::int64_t                           sceneAt = 0;   // when one is due by itself
        {
            std::unique_lock lock(mutex_);
            const auto       called = [&] {
                return stop_ || mail_ || (ready && shown_ && *shown_ != watched_);
            };

            const std::int64_t now  = unixNowMs();
            std::int64_t       next = keeper_.nextChange();
            if (scan_.waiting(now - SceneKeeper::kToolMs))
                next = next == 0 ? now + kResultPollMs : std::min(next, now + kResultPollMs);
            sceneAt = next;
            if (recordsAtMs_ != 0)
                next = next == 0 ? recordsAtMs_ : std::min(next, recordsAtMs_);

            if (!ready || next == 0)
                wake_.wait(lock, called);
            else if (next > now)
                wake_.wait_for(lock, std::chrono::milliseconds(next - now), called);

            if (stop_)
                return;
            mail    = std::exchange(mail_, std::nullopt);
            watched = watched_;
        }

        // A file that is odd in a new way must not end the wallpaper. The next
        // round reads it again.
        try {
            const std::int64_t woke = unixNowMs();
            const bool         turns = shown_ && *shown_ != watched;
            bool due = std::exchange(failed, false) || mail || turns || (sceneAt != 0 && woke >= sceneAt);
            if (mail) {
                take(std::move(*mail));
                ready = true;
            }
            if (ready) {
                // The transcripts of an hour take a while to read. The first scene
                // does not wait for them.
                const bool look = recordsAtMs_ != 0 && woke >= recordsAtMs_;
                if (!shown_)
                    recordsAtMs_ = woke;
                else if (look || turns || (due && watched))
                    due = readRecords(woke, watched) || due;
                if (due) {
                    const std::int64_t now = unixNowMs();
                    readTranscripts(now);
                    publish(now, watched);
                }
            }
        } catch (const std::exception&) {
            failed = true;
            std::unique_lock lock(mutex_);
            wake_.wait_for(lock, std::chrono::seconds(1), [this] { return stop_; });
        }
    }
}

void SessionFeed::take(gui::BoardWatch::Update&& u)
{
    const auto from =
        logUpToMs_ == 0
            ? u.events.begin()
            : std::lower_bound(u.events.begin(), u.events.end(), logUpToMs_ - kLateMs,
                               [](const gui::AgentEvent& e, std::int64_t ms) { return e.tsMs < ms; });
    if (!u.events.empty())
        logUpToMs_ = std::max(logUpToMs_, u.events.back().tsMs);

    for (auto e = from; e != u.events.end(); ++e) {
        if (!e->agentId.empty()) {
            std::int64_t& last = agentsAt_[{e->sessionId, e->agentId}];
            last               = std::max(last, e->tsMs);
        }
        if (e->event != "PreToolUse" || e->toolUseId.empty())
            continue;
        const bool isMessage = e->tool == "SendMessage" && e->tsMs >= startMs_;
        if (!isMessage && u.nowMs - e->tsMs > SceneKeeper::kToolMs)
            continue;
        if (std::none_of(open_.begin(), open_.end(), [&](const OpenCall& c) { return c.id == e->toolUseId; }))
            open_.push_back({e->toolUseId, e->sessionId, e->agentId, e->tsMs, isMessage});
    }

    // An exception may have kept what came before from being published.
    reading_.log.insert(reading_.log.end(), from, u.events.end());
    logs_.giveBack(std::move(u.events));
    reading_.messages.insert(reading_.messages.end(), std::make_move_iterator(u.messages.begin()),
                             std::make_move_iterator(u.messages.end()));
    reading_.board     = std::move(u.board);
    reading_.conflicts = gui::findConflicts(reading_.board, u.nowMs);
    registry_          = std::move(u.registry);
    findSources(u.nowMs);
}

// The transcripts of the sessions on the board, and those of their subagents that did
// anything within the hour.
void SessionFeed::findSources(std::int64_t nowMs)
{
    const std::int64_t hour = nowMs - RecordReader::kHourMs;
    std::erase_if(agentsAt_, [hour](const auto& a) { return a.second <= hour; });

    sources_.clear();
    const fs::path home = gui::cf::claudeHome();
    if (home.empty())
        return;
    std::set<std::string> known;
    for (const gui::AgentCard& card : reading_.board) {
        if (card.column == gui::AgentColumn::Done || card.sessionId.empty() || card.cwd.empty()
            || !known.insert(card.sessionId).second)
            continue;
        const std::string& id = card.sessionId;
        sources_.push_back({gui::senderTranscript(home, card.cwd, id, {}), id, {}});

        std::set<std::string> agents;
        for (const gui::SubAgent& a : card.agents) {
            const auto logged = agentsAt_.find({id, a.id});
            if (a.id.empty() || !agents.insert(a.id).second
                || (a.state != gui::AgentState::Running && a.lastActivityMs <= hour && logged == agentsAt_.end()))
                continue;
            fs::path file = gui::senderTranscript(home, card.cwd, id, a.id);
            // Those of a workflow have a folder for each run.
            if (!a.workflowRun.empty())
                file = file.parent_path() / "workflows" / widen(a.workflowRun) / file.filename();
            sources_.push_back({std::move(file), id, a.id});
        }
        for (auto a = agentsAt_.lower_bound({id, {}}); a != agentsAt_.end() && a->first.first == id; ++a) {
            if (agents.insert(a->first.second).second)
                sources_.push_back({gui::senderTranscript(home, card.cwd, id, a->first.second), id, a->first.second});
        }
    }
}

// True when there is something new in them.
bool SessionFeed::readRecords(std::int64_t nowMs, bool watched)
{
    const bool changed = records_.poll(sources_, nowMs);
    reading_.records.clear();
    for (const RecordReader::Source& s : sources_) {
        if (const std::vector<Record>* list = records_.of(s.session, s.agent))
            reading_.records.push_back({s.session, s.agent, list});
    }

    const bool works = std::any_of(reading_.board.begin(), reading_.board.end(), [](const gui::AgentCard& c) {
        return c.column == gui::AgentColumn::Working
            || (c.column != gui::AgentColumn::Done
                && std::any_of(c.agents.begin(), c.agents.end(),
                               [](const gui::SubAgent& a) { return a.state == gui::AgentState::Running; }));
    });
    if (works)
        workedMs_ = nowMs;

    // Otherwise the board is read again every few seconds, and that is soon enough.
    if (records_.more())
        recordsAtMs_ = nowMs + kMoreMs;
    else if (!watched)
        recordsAtMs_ = nowMs + kUnwatchedMs;
    else if (nowMs - workedMs_ < kAfterWorkMs)
        recordsAtMs_ = nowMs + kRecordPollMs;
    else
        recordsAtMs_ = 0;
    return changed;
}

void SessionFeed::readTranscripts(std::int64_t nowMs)
{
    const fs::path home = gui::cf::claudeHome();
    if (home.empty())
        return;

    std::map<std::string, fs::path>                     folders;
    std::map<std::string, std::vector<gui::OutputLine>> rows;
    for (const gui::AgentCard& card : reading_.board) {
        if (card.column == gui::AgentColumn::Done || card.sessionId.empty() || card.cwd.empty())
            continue;
        folders.emplace(card.sessionId, card.cwd);
        const fs::path file = gui::senderTranscript(home, card.cwd, card.sessionId, {});
        scan_.observe(file, nowMs);
        rows[card.sessionId] = gui::transcriptTail(file, kTerminalRows);
        for (const gui::SubAgent& a : card.agents) {
            if (a.state == gui::AgentState::Running)
                scan_.observe(gui::senderTranscript(home, card.cwd, card.sessionId, a.id), nowMs);
        }
    }
    reading_.rows = std::move(rows);

    std::erase_if(open_, [nowMs](const OpenCall& c) {
        return nowMs - c.atMs > (c.isMessage ? TranscriptScan::kMessageMs : TranscriptScan::kToolMs);
    });
    for (const OpenCall& c : open_) {
        // A session can call something before its registry file is there.
        if (const auto at = folders.find(c.session); at != folders.end())
            scan_.want(gui::senderTranscript(home, at->second, c.session, c.agent), c.id, c.isMessage, c.atMs);
    }
    scan_.poll(nowMs);

    reading_.results.clear();
    reading_.sends.clear();
    for (const OpenCall& c : open_) {
        const CallRecord* record = scan_.find(c.id);
        if (!record)
            continue;
        if (record->hasResult)
            reading_.results[c.id] = {record->rows, record->resultMs};
        if (c.isMessage)
            reading_.sends[c.id] = judge(c, *record);
    }
}

Send SessionFeed::judge(const OpenCall& call, const CallRecord& record) const
{
    Send out;
    out.words = record.words;
    if (record.to.empty())
        return out;
    const std::string to = gui::recipientOf(record.to, call.atMs, registry_, false);
    if (to.empty() || to == call.session || !gui::onBoard(reading_.board, to)) {
        out.way = Send::Way::Other;
        return out;
    }
    out.way = record.hasResult && record.failed ? Send::Way::Failed : Send::Way::Away;
    if (out.way == Send::Way::Failed)
        out.atMs = record.resultMs;
    return out;
}

void SessionFeed::publish(std::int64_t nowMs, bool watched)
{
    reading_.nowMs   = nowMs;
    reading_.watched = watched;
    auto scene       = std::make_shared<const Scene>(keeper_.update(reading_));
    reading_.log.clear();
    reading_.messages.clear();

    const std::uint64_t print = fingerprint(*scene);
    if (shown_ == watched && print == print_)
        return;
    shown_ = watched;
    print_ = print;
    if (sink_)
        sink_(std::move(scene));
}

} // namespace cx::wet
