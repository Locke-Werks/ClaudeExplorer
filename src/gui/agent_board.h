#pragma once

#include "claude_state.h"
#include "fs.h"

#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// Every Claude Code session on this machine, and what it is doing.
//
// Three sources, and the split between them is the whole design:
//
//   ~/.claude/sessions/<pid>.json   Claude Code's own live registry, one file
//                                   per running process. Owns the COLUMN: it is
//                                   the only thing that knows a session is
//                                   alive, and the only thing still true after
//                                   a session is killed without warning.
//
//   %LOCALAPPDATA%\ClaudeExplorer\agents\events.jsonl
//                                   What cxhook appends. Owns the CARD FACE:
//                                   the prompt, the tool call in flight, the
//                                   question being asked. Hooks cannot report a
//                                   session that died, so they never decide
//                                   whether one is alive.
//
//   ~/.claude/projects/<slug>/<sessionId>/
//                                   Claude Code's per-session files. Owns
//                                   IDENTITY for the work inside a session: a
//                                   subagent's type and description, and which
//                                   workflow run and phase it belongs to.
//                                   Nothing here says whether a session or a
//                                   loose subagent is still running, with one
//                                   exception: a workflow run's own journal
//                                   records each of its agents starting and
//                                   returning, so inside a run it does decide
//                                   state, and is the only source that can
//                                   without hooks installed.
//
// Two crossings. An unanswered question moves a card to NeedsYou whatever the
// registry says, because a session waiting on a permission prompt still reports
// itself busy. And a session whose turn is over while something it started still
// runs is Awaiting, although the registry goes on calling it busy for as long as
// a subagent runs: see columnOf in agent_board.cpp.
//
// None of the three is documented, and the registry carries the CLI version that
// wrote it. Treat every field as optional and every unknown value as information
// rather than an error, the way the hook treats one.
namespace cx::gui {

enum class AgentColumn {
    NeedsYou,   // asked a question, or wants permission
    Working,    // a turn in flight
    Awaiting,   // turn over, waiting on something that is not the user
    Idle,       // alive, turn handed back
    Done,       // the process is gone
};

// ---------------------------------------------------------------- the sources

// One ~/.claude/sessions/<pid>.json, as far as it can be trusted.
//
// Field names are Claude Code's, not ours. Observed on 2.1.270: pid, sessionId,
// cwd, startedAt, procStart, version, peerProtocol, peerFeatures, kind,
// entrypoint, pidDomain, messagingSocketPath, name, nameSource, nameSince,
// status, updatedAt, statusUpdatedAt, bridgeSessionId.
struct RegistryEntry {
    unsigned long pid = 0;
    std::string   sessionId;
    fs::path      cwd;
    std::string   name;          // "claudeexplorer-08", derived by Claude Code
    std::string   status;        // "busy" seen; treat anything else as not busy
    std::string   waitingFor;    // optional; any non-empty value means NeedsYou
    std::string   kind;          // "interactive"
    std::string   entrypoint;    // "cli"
    std::string   version;       // the CLI that wrote this record
    std::int64_t  startedAtMs       = 0;
    std::int64_t  updatedAtMs       = 0;
    std::int64_t  statusUpdatedAtMs = 0;

    // How other sessions reach this one: by its name, which it has had since
    // nameSince, or by its inbox, a pipe that belongs to this one process.
    std::int64_t  nameSinceMs = 0;
    std::string   inbox;         // messagingSocketPath, "\\\\.\\pipe\\LOCAL\\cc-msg-..."

    // Observed on 2.1.270: "busy" while a turn is in flight, and "waiting" when
    // the session wants something, carrying waitingFor "input needed". Both
    // were read off live sessions rather than found in the CLI, so the set is
    // not known to be closed and neither test is an else for the other.
    //
    // Observed on 2.1.358: "busy" also after the turn for as long as a subagent
    // runs, and "shell" after the turn while a command or a monitor does.
    bool busy() const { return status == "busy"; }
    bool waiting() const { return status == "waiting"; }
    bool shell() const { return status == "shell"; }
};

// One line of events.jsonl, as written by cxhook. The shape is fixed in
// src/hook/hook.h and the two must agree.
struct AgentEvent {
    std::int64_t tsMs = 0;
    std::string  event;     // hook_event_name: SessionStart, PreToolUse, ...
    std::string  sessionId;
    fs::path     cwd;
    std::string  tool;      // PreToolUse only
    std::string  detail;    // see hook.h for what this carries per event
    std::string  text;      // PreToolUse only: the uncut call (hook.h)

    // A subagent keeps its parent's session_id, so without these two an event
    // from inside one is indistinguishable from the parent's own. Empty means
    // the session itself acted. Verified on CLI 2.1.276: every event fired
    // inside a subagent carries both, including its tool calls.
    std::string agentId;
    std::string agentType;

    // PreToolUse and PostToolUse. On the parent's own Agent call this is what
    // the spawned subagent's meta file carries as toolUseId, which is what ties
    // a running subagent back to the description it was given. On a PostToolUse
    // it is the other half of the background task join below.
    std::string toolUseId;

    // PostToolUse only, and the only reason that event is registered at all:
    // the id of the background shell or monitor the call opened, which is also
    // the name of the file it writes its output into. The line carries nothing
    // else, so `toolUseId` is followed back to the PreToolUse that holds the
    // command. See src/hook/hook.h.
    std::string task;

    // PreToolUse on a Monitor only: how long that watch stays armed, in
    // milliseconds, off its own tool_input. The one thing on the machine that
    // says when a monitor stops, since it holds nothing open and rewrites
    // nothing when it ends. A ScheduleWakeup has its
    // delay here. Zero everywhere else.
    std::int64_t ttlMs = 0;
};

// What is known about one subagent.
//
// Deliberately not a bool. A meta file proves a subagent started and says
// nothing about whether it ended, so "we saw it start" and "it is running right
// now" are different claims. Two things make the second one: a hook, for any
// subagent, and a workflow run's journal, for the agents inside that run.
//
// The values are in order of how much is known, and a subagent only ever moves
// forward through them. Two sources reporting one agent therefore agree without
// either having to win: whichever knows more decides.
enum class AgentState {
    Spawned,    // a meta file exists; nothing has spoken for it since
    Running,    // SubagentStart, or the run's journal started it
    Finished,   // SubagentStop, a journal result, or its workflow run ended
};

struct SubAgent {
    std::string id;            // agent_id, which is also its meta filename
    std::string type;          // "Explore", "code-reviewer", "workflow-subagent"
    std::string description;   // what it was asked to do
    std::string workflowRun;   // wf_<id>, empty outside a workflow
    std::string phase;         // the run's phase it belongs to, empty otherwise
    std::string activity;      // its own tool line, from hooks

    // The subagent that spawned this one, empty when the session did. Claude
    // Code writes every agent of a session into one flat subagents directory
    // whatever its depth, so this field is the only record of the tree.
    std::string parentAgentId;
    int         spawnDepth = 1;

    // The tail of its own transcript, for the terminal pane: what it said, the
    // tools it called, and the first line of each result. Read per refresh and
    // only for agents not yet finished; never cached with the meta.
    std::vector<OutputLine> recent;

    AgentState   state          = AgentState::Spawned;
    std::int64_t startedAtMs    = 0;
    std::int64_t lastActivityMs = 0;

    // Its run's journal recorded it failing rather than returning. Finished
    // either way: the run has stopped waiting on it.
    bool failed = false;
};

// What to call one on screen: its script's own label inside a run, its type
// outside one, and the best of what is left when neither is there. Here rather
// than in a panel because two views that name the same agent differently are
// two views of two different things.
std::string agentLabel(const SubAgent& a);

// One tool call, as the hook log recorded it starting.
//
// Nothing says when a tool call ENDS. PostToolUse is registered for one field
// and drops everything else (see src/hook/hook.h), and adding a second line per
// call to learn it would double the busiest event on the machine to show
// something that is over. So a call has a start and no end, and what is drawn
// from it lingers for a fixed while and then goes: see kToolLingerMs.
//
// That is a display choice standing in for a fact nobody records, and it is the
// honest one. The alternative, drawing only the single most recent call, is
// what a single-slot display does, and on a session making three calls a second it
// showed a box that changed faster than it could be read.
struct ToolCall {
    std::string id;        // tool_use_id, which keys the node so it is stable
    std::string tool;      // "Read", "mcp__mastercontrolprogram__screen_capture"
    std::string detail;    // claude::toolSummary of the arguments
    std::string agentId;   // the subagent that called it, empty for the session

    std::int64_t tsMs = 0;
};

// One file a session or one of its subagents wrote, off a PreToolUse on Edit,
// Write, MultiEdit or NotebookEdit. Kept separately from `tools` because that
// list is capped at the last sixteen calls of any kind, and a session that
// edited a file and then read forty others has not stopped being a hazard to
// whoever else is editing it.
struct FileWrite {
    // Lowercased, forward slashes, no trailing separator: the comparison key.
    // NTFS is case-insensitive and Claude Code hands over whichever spelling
    // the model typed, so two sessions on one file can disagree on both.
    std::string  key;
    std::string  name;   // the basename as written, for a label
    std::int64_t tsMs = 0;
};

// One Workflow tool run, folded from the three files it writes.
struct WorkflowRun {
    std::string runId;    // wf_a3f3cbaa-9df
    std::string name;     // the script's own meta.name
    std::string phase;    // the phase its most recent agent was spawned into
    std::string status;   // "running" until the summary lands, then its own

    // Agents the run has started, and how many of those have stopped. Progress
    // is counted the way Claude Code counts it, done out of started: neither
    // this nor Claude Code knows how many a script will spawn before it has.
    int spawned = 0;
    int done    = 0;
    int failed  = 0;   // of `done`, the ones that failed rather than returned

    std::int64_t startedAtMs = 0;

    bool finished() const { return status != "running"; }
};

// Read every registry file in `sessionsDir`, skipping any whose process is
// gone. The registry keeps files for processes that have exited, so a pid that
// no longer exists is a stale file rather than a live session, and a pid alone
// is not proof: Windows reuses them, so the record's start time is checked too.
std::vector<RegistryEntry> readRegistry(const fs::path& sessionsDir);

// Parse events.jsonl. Malformed lines are skipped rather than failing the read:
// a half-written line from a session that was killed mid-append must not cost
// the reader every event behind it.
std::vector<AgentEvent> readEvents(const fs::path& eventLog, std::int64_t sinceMs = 0);

// One tool call as the hook logged it, for the canvas's tool log.
struct LoggedCall {
    std::int64_t tsMs = 0;
    std::string  tool;
    std::string  text;   // the uncut call, or the 120-char detail an older cxhook wrote
    std::string  id;     // tool_use_id, empty when the line has none
    std::string  sessionId;
    std::string  agentId;   // the subagent that called it, empty for the session
};

// The call a PreToolUse line stands for.
LoggedCall loggedCall(const AgentEvent& e);

// The PreToolUse lines in `events` later than `sinceMs`, oldest first.
std::vector<LoggedCall> callsSince(const std::vector<AgentEvent>& events, std::int64_t sinceMs);

// The PreToolUse lines in `events` (time-ordered, as the log is) past a
// high-water mark, oldest first. `markMs` and `atMark` are the reader's cursor:
// the newest timestamp already taken and the calls taken at exactly that
// millisecond, so a line landing beside one already taken is still new and the
// taken one is not taken again. Both are advanced.
std::vector<LoggedCall> takeNewCalls(const std::vector<AgentEvent>& events, std::int64_t& markMs,
                                     std::set<std::string>& atMark);

// Everything read per session: its own directory, plus the two state
// directories keyed by session id that live elsewhere.
//
// One struct rather than three parallel vectors, because the only thing tying
// them together is the session id and three lists that have to stay in the same
// order is a bug waiting for the first session that has tasks but no subagents.
struct SessionFiles {
    std::string               sessionId;
    std::vector<SubAgent>     agents;
    std::vector<WorkflowRun>  workflows;

    // %TEMP%\claude\<slug>\<session>\tasks and ~/.claude/tasks/<session>.
    // Neither is under the session's own directory; see claude_state.h.
    std::vector<BackgroundTask> tasks;
    std::vector<TodoItem>       todos;
};

// Reads those directories, and remembers what it has already read.
//
// Both caches exist because the alternative is quadratic in a session's own
// history. A session's directory never moves, so finding it is done once; a
// meta file is written when its subagent spawns and never rewritten, so a
// subagent that ran an hour ago is parsed once and never opened again. Without
// that, every refresh would scan ~/.claude/projects once per live session and
// reopen every meta file that session ever wrote, and a machine that uses
// subagents at all accumulates hundreds of them with nothing ever cleaning
// them up.
//
// A finished workflow is cached the same way and for the same reason: its
// summary carries the whole script it ran, which is tens of kilobytes, and it
// cannot change again once it has a terminal status.
//
// A run's journal is the one file here that is read again while it is being
// written, so it is cached against its size instead: it grows by a line when an
// agent starts and by the agent's entire result when one returns, which is most
// of the 800KB the largest here reached. Re-parsing that on every refresh, for
// a run that has not moved, is the cost this avoids.
//
// Single-threaded. BoardController owns one and only its worker touches it.
class SessionFileReader {
public:
    // `root` is the folder with one folder for each project, Claude Code's own
    // when empty.
    explicit SessionFileReader(fs::path root = {}) : root_(std::move(root)) {}

    // `cwd` narrows the search for the session's directory to the one slug that
    // can hold it. Empty is allowed and costs a full scan.
    SessionFiles read(const std::string& sessionId, const fs::path& cwd);

private:
    // What one run's journal said, and the size it was when it said it.
    struct Journal {
        std::uintmax_t        bytes = 0;
        std::vector<SubAgent> agents;   // in the order the run started them
    };

    const fs::path&              directoryFor(const std::string& sessionId, const fs::path& cwd);
    const std::vector<SubAgent>& journalFor(const fs::path& runDir, const std::string& runId);

    const fs::path                               root_;
    std::unordered_map<std::string, fs::path>    dirs_;
    std::unordered_map<std::string, SubAgent>    metas_;      // by agent id
    std::unordered_map<std::string, WorkflowRun> finished_;   // by run id
    std::unordered_map<std::string, Journal>     journals_;   // by run id
};

// ------------------------------------------------------------------ the board

// What kind of session a card stands for.
//
// A background job is a real Claude Code session with a real pid, and nearly
// every field below means the same thing for one. The exception is the window:
// a daemon worker has none, and it is the pid alone that would otherwise
// suggest there is a window somewhere to raise.
enum class CardKind {
    Interactive,   // a session registry entry: someone's terminal
    Background,    // ~/.claude/jobs: running headless under the daemon
};

struct AgentCard {
    std::string sessionId;
    std::string name;        // from the registry; falls back to the cwd leaf
    fs::path    cwd;
    AgentColumn column = AgentColumn::Done;
    CardKind    kind   = CardKind::Interactive;

    std::string activity;    // "Edit src/gui/node_graph.cpp", from PreToolUse
    std::string prompt;      // the last thing asked of it, from UserPromptSubmit
    // What it is waiting for. Empty in every other column, because this is the
    // one line the card draws in red and a question somebody has already
    // answered must not go on being asked from Working.
    std::string attention;   // NeedsYou only
    // NeedsYou only because its background commands took too long. `attention`
    // names them, and the canvas shows it.
    bool overdue = false;

    // What it waits on instead: "waiting on background work: 2 agents, 1
    // monitor". Awaiting only.
    std::string awaits;

    // In NeedsYou for nothing but Claude Code's notice that a minute has passed
    // without input. A session whose background work has just ended looks like
    // this until it wakes up: see AttentionWatch.
    bool idleNotice = false;

    // What the session has running underneath it. A subagent is not a card of
    // its own: it has no process, no window and no prompt to answer, so there
    // is nothing on it FOCUS, ENGAGE or DISPATCH could act on. It belongs to
    // the session that can be acted on.
    //
    // Running first, then most recently active. Workflow runs newest first.
    std::vector<SubAgent>    agents;
    std::vector<WorkflowRun> workflows;

    // What the session has in flight that is not an agent: its shells and
    // monitors, its task list, and the plan it wrote if it wrote one while the
    // event log could still see it. Live tasks first; todos in id order; a card
    // holds at most one plan, the most recent it can be joined to.
    std::vector<BackgroundTask> tasks;
    std::vector<TodoItem>       todos;
    std::vector<PlanDoc>        plans;

    // The last few tool calls this session and its subagents made, oldest
    // first, capped at kMaxRecentTools. Whether one is still worth drawing is
    // decided by its age against the reader's own clock, not here.
    std::vector<ToolCall> tools;

    // Every distinct file written, latest timestamp per file, capped at
    // kMaxRecentWrites. Subagents included: they share the session's id, and
    // a collision caused by a subagent is the parent's collision.
    std::vector<FileWrite> writes;

    unsigned long pid = 0;
    std::int64_t  startedAtMs    = 0;
    std::int64_t  lastActivityMs = 0;
    bool          live           = false;   // a registry entry exists

    // Filled by the board watcher from the transcript tail, after the fold:
    // buildBoard is pure over what it is handed and reads no files itself.
    std::int64_t contextTokens = 0;
    std::int64_t contextLimit  = 0;   // zero when the transcript had no usage
    std::int64_t transcriptMs  = 0;   // the transcript's last write
};

using AgentList = std::vector<AgentCard>;

// Fold the sources into one board.
//
// `files` is one entry per session whose directory was read, joined by session
// id. A session missing from it simply has no subagents to show.
//
// `jobs` is every background Claude session the daemon knows about. Unlike
// everything else here these DO make cards of their own: they are the one kind
// of live session that never writes a registry file, so if this did not conjure
// a card for them nothing else would, and a headless agent working on a repo
// would be invisible on a view whose whole job is to show what is running.
// Finished ones are dropped, the same as a finished workflow run.
//
// `plans` is every recent plan document, and none of them carries a session id.
// Each is joined to the session whose ExitPlanMode event sits closest to when
// the file was written; one that matches nothing is not shown. A plan older
// than the event log's window therefore falls away on its own.
//
// Ordering within a column is most recently active first.
//
// `nowMs` decides what still runs. Zero is the time of the call.
AgentList buildBoard(const std::vector<RegistryEntry>&  registry,
                     const std::vector<AgentEvent>&     events,
                     const std::vector<SessionFiles>&   files,
                     const std::vector<BackgroundJob>&  jobs,
                     const std::vector<PlanDoc>&        plans,
                     std::int64_t                       nowMs = 0);

// How long after the end of a turn a background command alone keeps its session
// from waiting for the user. A build and a server that was started for the user
// to look at cannot be told apart, so neither may do it for ever.
inline constexpr std::int64_t kCommandAwaitMs = 60 * 60 * 1000;

// How long a subagent may be silent and still count as running, when the
// registry does not say so itself. One that an API error ended logs no stop. The
// longest silence of a live one in nine hours of log was 203 seconds.
inline constexpr std::int64_t kAgentQuietMs = 5 * 60 * 1000;

// How long a session gets to wake up after its background work has ended, before
// the notice that it is idle counts. A woken one takes half a second.
inline constexpr std::int64_t kWakeMs = 3000;

// How many tool calls a card keeps. Bounds the list; how long each is drawn is
// a separate question, answered by whoever draws it.
inline constexpr std::size_t kMaxRecentTools = 16;

// How many written files a card keeps. Bounds memory on a session that has
// rewritten a whole tree; the conflict window is what decides relevance.
inline constexpr std::size_t kMaxRecentWrites = 64;

// ------------------------------------------------------------------ locations

// %LOCALAPPDATA%\<appFolder>\agents\events.jsonl. Empty when LocalAppData cannot
// be resolved. Must agree with src/hook/hook.cpp, which writes it. CX_HOOK_ROOT,
// for tests, takes the place of the folder whatever it is called.
fs::path eventLogPath(const std::wstring& appFolder);

// The one of Claude Explorer.
fs::path eventLogPath();

// %USERPROFILE%\.claude\sessions, see cf::claudeHome. Empty when the profile
// cannot be resolved.
fs::path sessionRegistryDir();

} // namespace cx::gui
