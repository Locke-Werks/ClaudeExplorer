#pragma once

#include "agent_board.h"
#include "feed/feed.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

// Which hook log counts. Wetware and Claude Explorer each have a hook and a log
// of their own, and with both installed every call is in both.
namespace cx::wet {

// The lines of `own`, and before its first one those of `other`. A call that
// both have there, because the two hooks ran at the same moment, is taken from
// `own`. The result is in the order of time.
std::vector<gui::AgentEvent> joinLogs(const std::vector<gui::AgentEvent>& other,
                                      const std::vector<gui::AgentEvent>& own);

// Reads a log and its back-file. After the first time only what was added is
// read, since the two can hold 8 MB and change twice a second.
class LogReader {
public:
    explicit LogReader(fs::path file) : file_(std::move(file)) {}

    // What gui::readEvents returns, in the order of time, and without the uncut
    // text of calls that are older than an hour, which nobody asks for.
    const std::vector<gui::AgentEvent>& read(std::int64_t nowMs);

    // Changes whenever the last read() found something else than the one before.
    std::uint64_t version() const { return version_; }

private:
    void readAll(std::int64_t nowMs);
    void add(std::string_view lines, std::int64_t nowMs);

    const fs::path               file_;
    std::vector<gui::AgentEvent> events_;
    std::uint64_t                id_      = 0;   // of the file behind the name
    std::int64_t                 readTo_  = 0;
    std::uint64_t                version_ = 0;
};

// Which products have an entry in Claude Code's settings.json. Only read, and
// only again when the file has changed.
class HookEntries {
public:
    explicit HookEntries(fs::path settings) : file_(std::move(settings)) {}

    struct Found {
        bool wetware        = false;
        bool claudeExplorer = false;
    };
    Found read();

private:
    const fs::path file_;
    std::int64_t   size_    = -1;
    std::int64_t   written_ = -1;
    Found          found_;
};

// The one log that everything else reads.
class HookLogs {
public:
    // `other` may be empty.
    HookLogs(fs::path own, fs::path other, fs::path settings);

    std::vector<gui::AgentEvent> read(std::int64_t nowMs);
    Feed::Hooks                  hooks() const { return hooks_; }

    // Takes back what read() returned, for the next one. Two hours of work are
    // a hundred thousand strings, and most of the cost of handing them out is
    // the memory for them. Any thread.
    void giveBack(std::vector<gui::AgentEvent>&& used);

private:
    std::vector<gui::AgentEvent> copyOf(const std::vector<gui::AgentEvent>& log);

    std::mutex                   mutex_;
    std::vector<gui::AgentEvent> used_;

    std::vector<gui::AgentEvent> joined_;
    std::uint64_t                joinedOwn_   = 0;   // the versions it was made of
    std::uint64_t                joinedOther_ = 0;

    LogReader   own_;
    LogReader   other_;
    const bool  oneFile_;   // both apps write to the same log, as in tests
    HookEntries entries_;
    Feed::Hooks hooks_ = Feed::Hooks::None;
};

// Bytes [from, to) of a file that others may be writing, fewer when it is
// shorter.
std::string readPart(const fs::path& file, std::int64_t from, std::int64_t to);

} // namespace cx::wet
