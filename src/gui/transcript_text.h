#pragma once

#include "claude_state.h"
#include "fs.h"
#include "json.h"

#include <cstddef>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// The words in a transcript: what a terminal would show of it, what a message
// said, what a call returned. No Qt.
namespace cx::gui {

// The transcript of a session itself, in Claude Code's own folder. Empty when
// the id or the cwd is. `cwd` is where the session was started, which is what
// the registry has, and not where it went since. A subagent has a file of its
// own: see senderTranscript in message_finder.h.
fs::path sessionTranscript(const std::string& sessionId, const fs::path& cwd);

// The first line of a user turn that says something, trimmed. Tags that Claude Code
// itself puts around a turn, and what is in it for Claude only, are left out. Empty
// when nothing else is there. `text` may have been cut or joined to one line.
std::string promptLine(std::string_view text);

// The last `lines` rows a transcript would show in a terminal, oldest first,
// each cut to kTermChars: what was said, the tools called, and the first line of
// each result. Lines without words are left out, and a line that repeats the one before
// it is there once. A file that has not changed is not read again by the same thread.
std::vector<OutputLine> transcriptTail(const fs::path& transcript, std::size_t lines);

// Every tool_use and tool_result block of the calls `ids`, in the order of the
// file, with the record it is in. `transcript` is whole lines of one, as
// cf::readShared returns them.
void eachCallBlock(std::string_view transcript, const std::set<std::string>& ids,
                   const std::function<void(const json::Value& record, const json::Value& block)>& visit);

// What the SendMessage calls among `toolUseIds` said, in full, by tool_use_id.
// AgentMessage::id is such an id. A call that is not in `transcript`, or whose
// message is not text, has no entry.
std::map<std::string, std::string> messageWords(std::string_view             transcript,
                                                const std::set<std::string>& toolUseIds);

// The last `lines` lines that the calls `toolUseIds` returned, oldest first,
// each cut to kTermChars, by tool_use_id. A call without a result yet has no
// entry; one that returned nothing, or no text, has an empty one.
std::map<std::string, std::vector<OutputLine>> toolResults(std::string_view             transcript,
                                                           const std::set<std::string>& toolUseIds,
                                                           std::size_t                  lines);

} // namespace cx::gui
