#pragma once

#include "claude_state.h"
#include "fs.h"

#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

// What the transcripts say about single calls: what a tool returned, and to whom
// a message went and what it said.
//
// A transcript grows to tens of megabytes and is written while it is read, so a
// call is looked for only behind the place where the file ended before the call
// was made, and each byte is read once for it.
namespace cx::wet {

struct CallRecord {
    std::string  to;      // SendMessage only: the receiver as the sender wrote it
    std::string  words;   // SendMessage only

    bool         hasResult = false;
    bool         failed    = false;   // SendMessage: no session's inbox took it
    std::int64_t resultMs  = 0;       // 0 when the record does not say
    std::vector<gui::OutputLine> rows;
};

class TranscriptScan {
public:
    // Notes how long the file is now. Called for every transcript that a call
    // may appear in, as often as anything is read.
    void observe(const fs::path& file, std::int64_t nowMs);

    // Asks for a call. Asking again does nothing.
    void want(const fs::path& file, const std::string& toolUseId, bool isMessage, std::int64_t calledMs);

    // Reads what was added. True when a record changed.
    bool poll(std::int64_t nowMs);

    // Whether a result is still awaited that was asked for after `sinceMs`.
    bool waiting(std::int64_t sinceMs) const;

    // Null when it is not known, or was forgotten.
    const CallRecord* find(const std::string& toolUseId) const;

    static constexpr std::size_t  kRows      = 8;
    static constexpr std::int64_t kToolMs    = 15'000;    // nobody shows a result after that
    static constexpr std::int64_t kMessageMs = 600'000;   // as MessageFinder::kCallMs

private:
    struct Wanted {
        fs::path     file;
        bool         isMessage = false;
        std::int64_t calledMs  = 0;
        std::int64_t readTo    = -1;   // -1 before the first look
        CallRecord   record;
    };
    struct Seen {
        std::int64_t atMs = 0;
        std::int64_t size = 0;
    };

    std::int64_t startFor(const Wanted& w, std::int64_t size) const;
    bool         readOn(const fs::path& file, const std::set<std::string>& ids, std::int64_t from,
                        std::int64_t size);

    std::map<std::string, Wanted>    wanted_;   // by tool_use_id
    std::map<fs::path, std::deque<Seen>> seen_;
};

} // namespace cx::wet
