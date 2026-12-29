#pragma once

#include "agent_board.h"
#include "agent_message.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Finds the messages sessions send each other with SendMessage. Reads only: the
// hook log, the registry and the end of the sender's transcript. No Qt.
//
// The hook log has the call, but its line is written before the call runs, so on
// its own it proves nothing. The call counts once the sender's transcript holds
// a result for it that says a session's inbox took the message:
//
//   {"success":true,"message":"...","msg_id":"<uuid>"}
//
// Observed on 2.1.358. A send to one of the session's own subagents, or from a
// subagent to its session, succeeds as well but has no msg_id. A send to a
// session on another machine has one, and the record around the result then
// carries sentToSession.
namespace cx::gui {

// What became of one call.
struct Delivery {
    enum class State {
        Unknown,     // no result yet
        No,          // failed, denied, or not for a session on this machine
        Delivered,
    } state = State::Unknown;
    std::string  to;         // the recipient as the sender wrote it
    std::int64_t atMs = 0;   // when the result came, 0 when it does not say
};

// The calls of `ids` that `transcript`, whole lines of one, says something about.
std::map<std::string, Delivery> deliveriesIn(std::string_view             transcript,
                                             const std::set<std::string>& ids);

// The transcript a call is in. A subagent has one of its own.
fs::path senderTranscript(const fs::path& claudeHome, const fs::path& cwd,
                          const std::string& sessionId, const std::string& agentId);

// The one session that `to` meant at `calledMs`: a name, a name with a reference
// in brackets, an inbox ("uds:\\.\pipe\...") or a session id. Empty when it is
// none of them or could be several.
//
// `past` is for a call from before the registry was read. Then a session may
// have closed since, so what only the registry of that time could settle, a
// reference or a name of unknown age, settles nothing.
std::string recipientOf(const std::string& to, std::int64_t calledMs,
                        const std::vector<RegistryEntry>& registry, bool past);

// Whether the canvas has a disc for the session.
bool onBoard(const AgentList& board, const std::string& sessionId);

// The live half: called with every rebuild, it finds each message once. Only
// what is sent after the first look is found, and what is found late, after the
// computer slept for example, is dropped.
//
// Not thread-safe. The watcher's worker is the only caller.
class MessageFinder {
public:
    static constexpr std::int64_t kFreshMs = 20'000;    // a delivery older than this is not news
    static constexpr std::int64_t kHurryMs = 30'000;    // how long a call keeps the board in a hurry
    static constexpr std::int64_t kCallMs  = 600'000;   // then nobody is going to allow it
    static constexpr std::size_t  kMost    = 16;        // in one look, the newest

    // `claudeHome` is the folder with "projects" in it.
    explicit MessageFinder(fs::path claudeHome) : home_(std::move(claudeHome)) {}

    MessageLook look(const std::vector<AgentEvent>& events,
                     const std::vector<RegistryEntry>& registry, const AgentList& board,
                     std::int64_t nowMs);

private:
    struct Call {
        std::int64_t atMs = 0;
        bool         settled = false;
        std::string  to;
        std::int64_t readTo = 0;   // how much of the transcript has been looked at
    };

    void readOn(Call& call, const AgentEvent& e, const fs::path& cwd, Delivery& out) const;

    const fs::path              home_;
    std::optional<std::int64_t> sinceMs_;   // the first look
    std::map<std::string, Call> calls_;     // by tool_use_id
};

} // namespace cx::gui
