#pragma once

#include "agent_board.h"
#include "agent_message.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// The hook log read as a timeline, and the board as it stood at any point on it.
//
// events.jsonl is append-only and every line carries a timestamp, so the board
// at time T is the live fold run over the lines written up to T. That is what
// this does: it synthesizes the registry Claude Code would have shown at T from
// the log itself, and hands the result to the same buildBoard the live watcher
// uses, so a replayed board draws with exactly the same rules.
//
// What the log cannot say is simply absent. Task lists, plans, workflow
// progress and terminal output live in files that only hold their current
// state, and a replayed board drawn with today's task list would be a board
// that never existed.
namespace cx::gui {

// How far back the playhead can go.
inline constexpr std::int64_t kReplayWindowMs = 60 * 60 * 1000;

class ReplayTimeline {
public:
    ReplayTimeline();

    // `claudeHome` is the folder with the transcripts under "projects".
    explicit ReplayTimeline(fs::path claudeHome);

    // Reads the whole log once and the registry and session files once.
    // Everything after that is in memory.
    void load(std::int64_t nowMs);

    // The same with a log and a registry somebody has already read.
    void load(std::vector<RegistryEntry> registry, std::vector<AgentEvent> events,
              std::int64_t nowMs);

    // Picks up lines appended since the last read. Cheap enough to call while
    // playing: it reads the file again but parses only what is newer.
    void refresh(std::int64_t nowMs);

    bool         empty() const { return events_.empty(); }
    std::int64_t startMs() const { return startMs_; }
    std::int64_t endMs() const { return endMs_; }

    AgentList boardAt(std::int64_t t) const;

    // The PreToolUse lines in (from, to], oldest first, for the tool log while
    // playing forward.
    std::vector<LoggedCall> callsBetween(std::int64_t from, std::int64_t to) const;

    // The messages delivered in (from, to], oldest first, while playing forward.
    //
    // Confirmed from the senders' transcripts, as live. A recipient that has
    // closed since then has no name left to find it by, and a message to it is
    // left out.
    std::vector<AgentMessage> messagesBetween(std::int64_t from, std::int64_t to) const;

    // Event counts across [from, to) in `bins` equal slices.
    std::vector<int> density(std::int64_t from, std::int64_t to, int bins) const;

private:
    void absorb(std::vector<AgentEvent> fresh);
    void learnSession(const std::string& sessionId, const fs::path& cwd);
    void learnTask(const AgentEvent& ev);
    void confirmSends();

    // A SendMessage in the window. `wanted` is the recipient as the sender wrote
    // it, `to` the session that is, once it is delivered.
    struct Send {
        std::string  id, from, agentId;
        fs::path     cwd;
        std::int64_t calledMs = 0, atMs = 0;
        std::string  wanted, to;
        std::int64_t readTo = 0;   // how much of the transcript has been searched
    };

    const fs::path home_;

    std::vector<AgentEvent> events_;   // ordered by tsMs
    std::int64_t            startMs_ = 0;
    std::int64_t            endMs_   = 0;

    // Sessions with a registry entry when replay began. Proof they were alive
    // for every instant since their first line, which the log alone cannot give
    // for a session that sat idle.
    std::unordered_map<std::string, RegistryEntry> liveNow_;

    // Who has which name, as of the last look for messages.
    std::vector<RegistryEntry> names_;

    std::vector<Send> unconfirmed_;
    std::vector<Send> delivered_;   // ordered by atMs

    // A subagent's type, description and parent, from its meta file. Identity
    // never changes, so today's copy is true of the past; state is dropped.
    std::unordered_map<std::string, std::vector<SubAgent>> identity_;
    std::unordered_set<std::string>                        learned_;
    SessionFileReader                                      reader_;

    // When each background shell stopped writing, keyed session/task. The
    // output file's last write is the only trace a shell leaves of its end.
    std::unordered_map<std::string, std::int64_t> shellEnd_;

    // The last line of a monitor whose command has ended, by the same key. The
    // time is in shellEnd_.
    std::unordered_map<std::string, std::string> monitorExit_;
};

} // namespace cx::gui
