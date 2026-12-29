#pragma once

#include "agent_board.h"
#include "message_finder.h"
#include "transcript_usage.h"

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <thread>
#include <vector>

// Reads what is running, on a thread of its own, and hands the result over.
//
// Not a poll loop with a timer on it. ReadDirectoryChangesW watches do the
// waking, one on Claude Code's session registry and one on the directory the
// hook appends to, with a 5s timeout behind them as a ceiling rather than as
// the driver. That is what makes a session appearing on screen feel immediate
// while a machine with nothing happening costs nothing at all.
//
// No Qt: BoardWatcher wraps this for the viewer.
namespace cx::gui {

class BoardWatch {
public:
    struct Options {
        // The app's own hook log, see eventLogPath. Its directory is made when
        // it is not there, since one that is missing cannot be watched.
        fs::path eventLog;

        // The hook log of another app. Its directory is watched as well and
        // never made. Nothing is read from it here: that is for readLog. Empty
        // for none.
        fs::path secondLog;

        // Takes the place of reading eventLog. Called on the worker once per
        // rebuild. What it returns has to be in the order of time.
        std::function<std::vector<AgentEvent>(std::int64_t nowMs)> readLog;
    };

    // One rebuild.
    struct Update {
        AgentList                  board;
        std::vector<AgentMessage>  messages;   // new since the last one, oldest first
        std::vector<LoggedCall>    calls;      // the same, only from after start()
        std::vector<AgentEvent>    events;     // the whole log, as read
        std::vector<RegistryEntry> registry;
        std::int64_t               nowMs = 0;  // what the board was judged by
    };

    // Called on the worker, and must not call start() or shutdown().
    using Callback = std::function<void(Update&&)>;

    BoardWatch(Options options, Callback callback);
    ~BoardWatch();

    BoardWatch(const BoardWatch&)            = delete;
    BoardWatch& operator=(const BoardWatch&) = delete;

    // Starts the worker, or restarts it. Safe to call on a running watch.
    void start();

    // Signals the worker and joins it. There is no callback after it returns.
    // The destructor calls it.
    void shutdown();

private:
    void run();
    void rebuild();

    const Options  options_;
    const Callback callback_;

    std::thread worker_;

    // A Win32 HANDLE, held as void* so windows.h stays out of this header.
    void* cancel_ = nullptr;

    // None is thread-safe, and none needs to be: only the worker touches
    // them, and there is exactly one worker.
    SessionFileReader     sessions_;
    TaskReader            tasks_;
    TranscriptUsageReader usage_;
    MessageFinder         messages_;
    bool                  messagePending_ = false;

    // takeNewCalls' cursor. Starts at the worker's start time.
    std::int64_t          loggedUpToMs_ = 0;
    std::set<std::string> loggedAtMark_;
};

} // namespace cx::gui
