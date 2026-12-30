#pragma once

#include "board_watch.h"
#include "feed/feed.h"
#include "feed/hook_logs.h"
#include "feed/records.h"
#include "feed/scene_keeper.h"
#include "feed/transcript_scan.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// The one Feed there is. Its own header so that the tests can hand it other
// files.
namespace cx::wet {

struct FeedFiles {
    fs::path ownLog;      // its folder is made when it is missing
    fs::path otherLog;    // Claude Explorer's, may be empty
    fs::path settings;    // Claude Code's settings.json
};

// Two threads: BoardWatch waits for files and folds the board, this one reads
// the transcripts, keeps the time and makes the scenes. Both sleep otherwise.
class SessionFeed : public Feed {
public:
    SessionFeed(FeedFiles files, Sink sink);
    ~SessionFeed() override;

    SessionFeed(const SessionFeed&)            = delete;
    SessionFeed& operator=(const SessionFeed&) = delete;

    void  setWatched(bool watched) override;
    Hooks hooks() const override { return hooks_.load(); }

private:
    // A call whose transcript has something to add.
    struct OpenCall {
        std::string  id, session, agent;
        std::int64_t atMs      = 0;
        bool         isMessage = false;
    };

    void run();
    void deliver(gui::BoardWatch::Update&& u);
    void take(gui::BoardWatch::Update&& u);
    void readTranscripts(std::int64_t nowMs);
    void findSources(std::int64_t nowMs);
    bool readRecords(std::int64_t nowMs, bool watched);
    Send judge(const OpenCall& call, const CallRecord& record) const;
    void publish(std::int64_t nowMs, bool watched);

    // How often a transcript is looked at while a result is awaited. Nothing
    // else says that one has come.
    static constexpr std::int64_t kResultPollMs = 700;
    static constexpr std::size_t  kTerminalRows = 10;

    // The same for what is new in any of them, while a session works and for a while
    // after: the end of a turn is written down a little later than it is told. A look
    // at a file that has not grown costs no more than asking for its size.
    static constexpr std::int64_t kRecordPollMs = 700;
    static constexpr std::int64_t kAfterWorkMs  = 5000;
    static constexpr std::int64_t kUnwatchedMs  = 15'000;
    static constexpr std::int64_t kMoreMs       = 10;   // between two parts of the first reading

    const Sink sink_;
    HookLogs   logs_;                              // on BoardWatch's thread, but for giveBack
    std::atomic<Hooks> hooks_{Hooks::None};

    std::mutex                              mutex_;
    std::condition_variable                 wake_;
    std::optional<gui::BoardWatch::Update>  mail_;      // the newest, and what the ones before it brought
    bool                                    watched_ = true;
    bool                                    stop_    = false;

    // All of this belongs to the feed's thread.
    SceneKeeper                     keeper_;
    TranscriptScan                  scan_;
    Reading                         reading_;
    std::vector<gui::RegistryEntry> registry_;
    std::vector<OpenCall>           open_;
    RecordReader                    records_;
    std::vector<RecordReader::Source> sources_;
    std::map<std::pair<std::string, std::string>, std::int64_t> agentsAt_;   // by session and id: its last line in the log
    std::int64_t                    recordsAtMs_ = 0;   // when to look at them again, 0 for not by itself
    std::int64_t                    workedMs_    = 0;   // when a session last did
    const std::int64_t              startMs_;
    std::int64_t                    logUpToMs_ = 0;   // 0 before the first reading
    std::uint64_t                   print_     = 0;
    std::optional<bool>             shown_;           // whether the last scene was watched

    std::unique_ptr<gui::BoardWatch> watch_;
    std::thread                      thread_;
};

} // namespace cx::wet
