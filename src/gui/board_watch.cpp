#include "board_watch.h"

#include "claude_files.h"

#include <windows.h>

#include <system_error>
#include <utility>

namespace cx::gui {
namespace {

// Rebuild this often whatever the directories say. ReadDirectoryChangesW drops
// changes when its buffer overflows, and there is no way of knowing that
// happened: an empty canvas and a wedged watcher look exactly the same.
constexpr DWORD kPollMs = 5000;

// One action arrives as a burst. The registry file is rewritten, the hook
// appends, and a turn writes several events in a row, so the wait is given a
// moment to go quiet and the whole burst costs one rebuild.
constexpr DWORD kSettleMs = 150;

// The shortest gap between two event-driven rebuilds. Terminal panes want to
// look live; two updates a second reads as live and costs a fraction of what
// rebuilding on every hook write did.
constexpr DWORD kMinRebuildGapMs = 500;

// While a message is under way. What says that it arrived is written to a file
// no watch covers, and five seconds later it is not news.
constexpr DWORD kMessagePollMs = 500;

constexpr DWORD kWatchFlags =
    FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;

// The kernel writes FILE_NOTIFY_INFORMATION records here and nothing ever reads
// them, but the buffer still has to exist and still has to be DWORD aligned,
// which is why it is declared as an array of DWORD rather than of bytes.
constexpr DWORD kNotifyBytes = 8192;

// Cancel is first because WaitForMultipleObjects reports the lowest signalled
// handle: behind churning directories, anything further along would be reached
// late or not at all.
constexpr DWORD kCancelSlot = 0;

// The session registry, the app's own log and somebody else's.
constexpr DWORD kWatches = 3;

// The clock the hook stamps its lines with. std::chrono's runs up to 16 ms ahead
// of it, and a call logged just after the start would count as from before.
std::int64_t unixNowMs()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER t{};
    t.LowPart  = ft.dwLowDateTime;
    t.HighPart = ft.dwHighDateTime;
    return cf::ticksToUnixMs(t.QuadPart);
}

// One watched directory: the handle, the event the wait sleeps on, and the
// buffer the kernel fills. Non-copyable, because the OVERLAPPED holds a pointer
// into this object for as long as a read is in flight.
class DirWatch {
public:
    DirWatch() = default;
    ~DirWatch() { close(); }

    DirWatch(const DirWatch&)            = delete;
    DirWatch& operator=(const DirWatch&) = delete;

    bool open(const fs::path& dir)
    {
        dir_ = CreateFileW(dir.wstring().c_str(), FILE_LIST_DIRECTORY,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
                           nullptr);
        if (dir_ == INVALID_HANDLE_VALUE) {
            dir_ = nullptr;
            return false;
        }

        // Manual reset, so a completion that lands while the wait is off
        // rebuilding is still signalled when the wait comes back.
        ov_.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ov_.hEvent)
            return false;

        arm();
        return true;
    }

    bool   valid() const { return dir_ != nullptr && ov_.hEvent != nullptr; }
    HANDLE event() const { return ov_.hEvent; }

    // Completes the read that just fired and starts the next one.
    void rearm()
    {
        DWORD bytes = 0;
        GetOverlappedResult(dir_, &ov_, &bytes, FALSE);
        arm();
    }

    void close()
    {
        if (dir_) {
            // Drain the read in flight before the buffer goes. It is a member of
            // this object and the kernel still holds a pointer to it.
            if (armed_) {
                CancelIo(dir_);
                DWORD bytes = 0;
                GetOverlappedResult(dir_, &ov_, &bytes, TRUE);
                armed_ = false;
            }
            CloseHandle(dir_);
            dir_ = nullptr;
        }
        if (ov_.hEvent) {
            CloseHandle(ov_.hEvent);
            ov_.hEvent = nullptr;
        }
    }

private:
    // A failed arm leaves the event reset rather than signalled, so the wait
    // falls back to its timeout instead of spinning on a handle nothing will
    // ever complete. The usual reason is that the directory was deleted, by an
    // uninstaller for example, and then it must not be held open either.
    void arm()
    {
        ResetEvent(ov_.hEvent);
        armed_ = ReadDirectoryChangesW(dir_, buffer_, kNotifyBytes, FALSE, kWatchFlags, nullptr,
                                       &ov_, nullptr) != FALSE;
        if (!armed_) {
            CloseHandle(dir_);
            dir_ = nullptr;
        }
    }

    HANDLE     dir_   = nullptr;
    bool       armed_ = false;
    OVERLAPPED ov_{};
    DWORD      buffer_[kNotifyBytes / sizeof(DWORD)]{};
};

} // namespace

BoardWatch::BoardWatch(Options options, Callback callback)
    : options_(std::move(options)), callback_(std::move(callback)), messages_(cf::claudeHome())
{
    // Manual reset: a signal raised while the worker is between waits has to
    // still be there when it comes back.
    cancel_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

BoardWatch::~BoardWatch()
{
    shutdown();
    if (cancel_)
        CloseHandle(static_cast<HANDLE>(cancel_));
}

void BoardWatch::start()
{
    shutdown();
    if (cancel_)
        ResetEvent(static_cast<HANDLE>(cancel_));
    worker_ = std::thread(&BoardWatch::run, this);
}

void BoardWatch::shutdown()
{
    if (cancel_)
        SetEvent(static_cast<HANDLE>(cancel_));
    if (worker_.joinable())
        worker_.join();
}

void BoardWatch::run()
{
    // The hook creates this on its first write, which on a machine where the
    // hooks were declined is never. CreateFileW cannot open a directory that is
    // not there, and a watch that failed to open is a canvas that only ever
    // updates on the poll.
    if (!options_.eventLog.empty()) {
        std::error_code ec;
        fs::create_directories(options_.eventLog.parent_path(), ec);
    }

    const fs::path dirs[kWatches] = {sessionRegistryDir(), options_.eventLog.parent_path(),
                                     options_.secondLog.parent_path()};

    DirWatch  watch[kWatches];
    HANDLE    handles[1 + kWatches] = {};
    DirWatch* source[1 + kWatches]  = {};
    DWORD     count                 = 0;
    handles[count++]                = static_cast<HANDLE>(cancel_);
    for (DWORD i = 0; i < kWatches; ++i) {
        if (dirs[i].empty() || !watch[i].open(dirs[i]) || !watch[i].valid())
            continue;
        source[count]  = &watch[i];
        handles[count] = watch[i].event();
        ++count;
    }

    const auto consume = [&](DWORD slot) {
        if (DirWatch* w = source[slot])
            w->rearm();
    };

    // Only calls made from here on are new. The log's history is not news.
    loggedUpToMs_ = unixNowMs();
    loggedAtMark_.clear();

    rebuild();

    bool stop = false;
    while (!stop) {
        const DWORD fired = WaitForMultipleObjects(count, handles, FALSE,
                                                   messagePending_ ? kMessagePollMs : kPollMs);
        if (fired == WAIT_TIMEOUT) {
            rebuild();
            continue;
        }
        // WAIT_OBJECT_0 is zero, so the return value is the index of the handle
        // that fired. Anything at or past `count` is WAIT_FAILED, which there
        // is no recovering from here.
        if (fired == kCancelSlot || fired >= count)
            break;

        consume(fired);

        for (;;) {
            const DWORD again = WaitForMultipleObjects(count, handles, FALSE, kSettleMs);
            if (again == WAIT_TIMEOUT)
                break;
            if (again == kCancelSlot || again >= count) {
                stop = true;
                break;
            }
            consume(again);
        }

        if (stop)
            break;
        rebuild();

        // A floor under the rebuild rate. The hook log is appended to on every
        // tool call of every session, so with a dozen agents busy the settle
        // above almost never runs out and the board was rebuilt several times a
        // second, each one re-reading every transcript that had moved. Waiting
        // on the cancel handle alone keeps shutdown immediate; whatever fires
        // in the meantime is still pending on its handle when the loop returns.
        if (WaitForSingleObject(handles[kCancelSlot], kMinRebuildGapMs) == WAIT_OBJECT_0)
            break;
    }
}

void BoardWatch::rebuild()
{
    // Every read and the fold run here rather than on the caller's thread. They
    // open and parse files, which is the whole reason this thread exists.
    Update u;
    u.registry = readRegistry(sessionRegistryDir());
    u.events   = options_.readLog ? options_.readLog(unixNowMs()) : readEvents(options_.eventLog);

    // Live sessions only. A session directory outlives its session by design,
    // so reading every one of them would be reading the whole history of the
    // machine to describe work that finished weeks ago.
    // Background jobs are read first because they name sessions the registry
    // does not, and those sessions have subagents, shells and task lists of
    // their own that would otherwise go unread.
    const std::vector<BackgroundJob> jobs = readJobs();

    std::vector<SessionFiles> files;
    files.reserve(u.registry.size() + jobs.size());

    // One clock for the whole rebuild: a monitor is judged against its own
    // deadline, and two sessions read a moment apart would be a view that
    // disagrees with itself about what time it is.
    const std::int64_t now = unixNowMs();
    u.nowMs                = now;

    const auto readSession = [&](const std::string& sessionId, const fs::path& cwd) {
        SessionFiles f = sessions_.read(sessionId, cwd);
        f.tasks        = tasks_.read(sessionId, cwd, now);
        f.todos        = readTodos(sessionId);
        files.push_back(std::move(f));
    };

    for (const RegistryEntry& e : u.registry) {
        if (!e.sessionId.empty())
            readSession(e.sessionId, e.cwd);
    }
    for (const BackgroundJob& job : jobs) {
        if (job.live && !job.sessionId.empty())
            readSession(job.sessionId, job.cwd);
    }

    u.board = buildBoard(u.registry, u.events, files, jobs, readPlans(kPlanWindowMs), now);

    // Only sessions the canvas draws: a finished one's transcript is history.
    for (AgentCard& card : u.board) {
        if (card.column == AgentColumn::Done)
            continue;
        const ContextUsage usage = usage_.read(card.sessionId, card.cwd);
        card.contextTokens       = usage.tokens;
        card.contextLimit        = usage.limit;
        card.transcriptMs        = usage.writeMs;
    }

    MessageLook sent = messages_.look(u.events, u.registry, u.board, now);
    messagePending_  = sent.pending;
    u.messages       = std::move(sent.messages);
    u.calls          = takeNewCalls(u.events, loggedUpToMs_, loggedAtMark_);

    if (callback_)
        callback_(std::move(u));
}

} // namespace cx::gui
