#include "feed/feed.h"

#include "claude_files.h"
#include "feed/session_feed.h"
#include "message_finder.h"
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
    bool ready = false;   // there is a board
    for (;;) {
        std::optional<gui::BoardWatch::Update> mail;
        bool                                   watched = true;
        {
            std::unique_lock lock(mutex_);
            const auto       called = [&] {
                return stop_ || mail_ || (ready && shown_ && *shown_ != watched_);
            };

            const std::int64_t now  = unixNowMs();
            std::int64_t       next = keeper_.nextChange();
            if (scan_.waiting(now - SceneKeeper::kToolMs))
                next = next == 0 ? now + kResultPollMs : std::min(next, now + kResultPollMs);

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
            if (mail) {
                take(std::move(*mail));
                ready = true;
            }
            if (ready) {
                const std::int64_t now = unixNowMs();
                readTranscripts(now);
                publish(now, watched);
            }
        } catch (const std::exception&) {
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
