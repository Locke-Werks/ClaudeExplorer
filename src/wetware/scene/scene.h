#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// What is on screen, as data. The feed makes a new Scene whenever something
// changed, and nothing changes one afterwards, so any thread may read it.
//
// Everything in here comes from a session's own records. A look draws a Scene
// and has no other source, and that is how "nothing is made up" is kept: see
// Text.
namespace cx::wet {

// The same thing always has the same key, for as long as it is on screen.
using Key = std::uint64_t;

Key keyOf(const std::string& id);

// Words that may be drawn. Only TextMaker makes one that is not empty, and only
// the scene builder and the core include text_maker.h. A look gets its words
// from the scene, or not at all.
class Text {
public:
    Text() = default;

    const std::string& str() const { return s_; }
    bool               empty() const { return s_.empty(); }
    bool               operator==(const Text&) const = default;

private:
    explicit Text(std::string s) : s_(std::move(s)) {}
    friend struct TextMaker;

    std::string s_;
};

enum class Tone { Plain, Command, Quiet };

// One line of a terminal.
struct Row {
    Text         text;
    Tone         tone = Tone::Plain;
    std::int64_t atMs = 0;   // when it arrived, 0 when that happened unseen
};

enum class State {
    Working,
    NeedsYou,   // the only state that is red
    Awaiting,   // its turn is over, its background work is not
    Idle,
};

// When a thing came and when it went. Both are 0 when that happened unseen.
//
// One that went stays in the scene for kExitMs, so that a look can give it an
// exit. Its text and its claim on a place end after kLeaveMs.
struct Life {
    std::int64_t bornMs = 0;
    std::int64_t goneMs = 0;
};

inline constexpr std::int64_t kEnterMs = 350;
inline constexpr std::int64_t kLeaveMs = 400;
inline constexpr std::int64_t kExitMs  = 4000;

// A message gathers light at the sender, then flies, and has arrived after kFlyMs.
inline constexpr std::int64_t kChargeMs = 600;
inline constexpr std::int64_t kFlyMs    = 2100;

struct Session {
    Key          key = 0;
    Text         name;
    Text         folder;
    Text         activity;    // the call in flight
    Text         prompt;      // the last thing asked of it
    Text         attention;   // NeedsYou: what it wants
    Text         awaits;      // Awaiting: "waiting on background work: 2 agents, 1 monitor"
    State        state      = State::Idle;
    State        before     = State::Idle;   // the state it had until stateMs
    std::int64_t stateMs    = 0;             // last change of state, 0 when unseen
    bool         background = false;
    float        context    = -1;   // share of the window in use, below 0 when unknown
    std::int64_t contextTokens = 0;
    std::int64_t lastMs        = 0;   // last activity
    std::vector<Row> rows;            // its terminal, oldest first

    // Its calls of the last hour, its subagents' included, oldest first.
    std::vector<std::int64_t> calls;
    std::int64_t              lastCallMs = 0;
    Life                      life;
};

struct Agent {
    Key              key     = 0;
    int              session = -1;   // index into Scene::sessions, always valid
    int              parent  = -1;   // index into Scene::agents, -1 when the session started it
    Text             type;
    Text             task;
    bool             running = false;
    bool             failed  = false;
    std::vector<Row> rows;
    std::int64_t     lastCallMs = 0;
    Life             life;
};

enum class WorkKind { Tool, Shell, Monitor };

struct Work {
    Key              key     = 0;
    WorkKind         kind    = WorkKind::Tool;
    int              session = -1;   // always valid
    int              agent   = -1;   // the subagent that called it
    Text             tool;           // short: "Bash", "report"
    Text             label;
    std::int64_t     startedMs = 0;
    std::vector<Row> rows;           // its result or output, empty until there is one
    Life             life;
};

enum class TodoState { Open, Active, Done };

struct Todo {
    Text      text;
    TodoState state = TodoState::Open;
    int       depth = 0;
};

struct TaskList {
    Key               key     = 0;
    int               session = -1;   // always valid
    int               done    = 0;
    std::vector<Todo> items;
    Life              life;
};

// One line of the stream at the top. Kept for an hour, oldest first.
struct Call {
    std::int64_t atMs    = 0;
    int          session = -1;   // -1 once that session is gone
    int          agent   = -1;
    Text         who;            // the session's name
    Text         tool;           // short
    Text         text;
    std::int64_t seenMs = 0;     // as for Message
};

// A confirmed delivery between two sessions that are both here. Kept an hour,
// oldest first.
struct Message {
    Key          key  = 0;
    std::int64_t atMs = 0;
    int          from = -1;   // always valid, never equal to `to`
    int          to   = -1;
    Text         words;
    std::int64_t seenMs = 0;   // when it came into the scene, 0 when unseen

    // Delivered while nobody could see it, and flown afterwards. Then `seenMs` is
    // when it starts and may lie in the future, and the words begin with the time
    // of the delivery. There are no events for it: it is not happening now.
    bool past = false;
};

struct Conflict {
    int  a = -1, b = -1;     // always valid
    bool sameFile = false;   // otherwise the same repository on different files
    Text name;               // of the file, or of the repository
};

// Something that happened, for motion. Each one stands for a record of a
// session, and `atMs` is the time of that record as far as it has one.
//
// `seenMs` is when the scene first had it, up to a few hundred milliseconds
// later. Motion counts from there: an impact peaks within 60 ms, and counted from
// the record it would be over before the first picture of it.
enum class EventKind {
    SessionAppears,
    SessionEnds,
    SessionWaits,       // turned to NeedsYou
    SessionRests,       // turned to Idle or Awaiting
    SessionWakes,       // turned to Working
    SessionCompacts,    // its context was compacted
    AgentBorn,
    AgentFinishes,      // its result goes back to its parent, or to the session
    CallStarts,
    ResultArrives,      // the result of a tool call or the end of a shell
    MessageCharges,     // SendMessage was called, not yet confirmed: no receiver
    MessageLaunches,    // the delivery is confirmed
    MessageLands,       // kFlyMs later; may lie in the future
    MessageFails,       // it was called and will not arrive

    kKinds   // a new one goes before this, and test_symbiont asks for its sign
};
inline constexpr int kEventKinds = static_cast<int>(EventKind::kKinds);

struct Event {
    EventKind    kind = EventKind::CallStarts;
    std::int64_t atMs = 0;
    int          session = -1;   // where it happens, the sender for a message; always valid
    int          agent   = -1;   // the subagent, when it is about one or came from one
    int          to      = -1;   // the receiver, from MessageLaunches on
    Key          subject = 0;    // the key of the session, agent, work or message
    std::int64_t seenMs  = 0;    // may lie in the future, as for MessageLands
};

// Events stay in the scene this long, so that a look can let them ring out.
inline constexpr std::int64_t kEventMs = 12'000;

// What a Node stands for. A call goes by the family of its tool, the rest by the
// record it comes from. A tool or a record that nobody has a case for is Tool or
// Other and says its own name, so nothing is left out in silence.
//
// The table of where each one comes from is in
// docs/superpowers/specs/2026-12-30-wetware-symbiont.md. A new one goes before
// kKinds; test_symbiont fails until the look has a form for it.
enum class NodeKind {
    // Calls.
    Read,         // Read, NotebookRead
    Edit,         // Edit, MultiEdit, NotebookEdit
    Write,
    Search,       // Grep, Glob, LSP, ToolSearch
    Shell,        // Bash, PowerShell in the foreground
    Background,   // the same in the background: runs on after its call returned
    Monitor,
    Web,          // WebFetch, WebSearch, a browser
    Mcp,          // a tool of an MCP server
    Skill,        // and slash commands
    Spawn,        // Agent, Task, Workflow
    Send,         // SendMessage, SendUserFile, PushNotification
    Tasks,        // TaskCreate, TaskUpdate, TodoWrite and the like
    Plan,         // EnterPlanMode, ExitPlanMode
    Question,     // AskUserQuestion
    Wakeup,       // ScheduleWakeup, CronCreate and the like
    Tool,         // any other

    // What is said.
    Prompt,       // from the user
    Queued,       // typed while it worked
    Told,         // a turn that something else began: a message, a task that ended
    Says,         // text of the assistant
    Thinks,

    // What happens to the session.
    Starts,       // started, resumed, cleared, forked
    TurnEnds,
    Notice,       // Claude Code's own notification
    Permission,   // asks whether it may
    Denied,
    Interrupt,
    Error,        // of the API: overloaded, refused, cut off
    Compaction,
    Model,        // another model or effort
    Mode,         // permission mode
    Hook,         // a hook that failed, blocked or added something
    Context,      // instructions, memory, files and reminders that were put in
    FileChange,   // a file changed outside of its own calls
    Place,        // another working directory
    Config,       // a settings file changed
    Elicit,       // an MCP server asks the user
    Other,        // a record of a kind that is not known

    kKinds
};

inline constexpr std::size_t kMostNodes = 900;
inline constexpr int         kNodeKinds = static_cast<int>(NodeKind::kKinds);

enum class Outcome {
    None,      // nothing to wait for: a record that is only a moment
    Running,
    Done,
    Failed,
    Unknown,   // a call whose end no record tells
};

// One thing that a session did or that happened to it. Every record of the last hour
// has one, so this is the whole of what is known, as Scene::calls is of calls alone.
struct Node {
    Key          key     = 0;    // of a call the same as Work::key of its tool box
    NodeKind     kind    = NodeKind::Other;
    int          session = -1;   // always valid
    int          agent   = -1;   // the subagent that did it, while it is here
    Text         name;           // short: "Bash", "prompt", "thinking"
    Text         object;         // what it is about: a file name, the first words. May be empty
    Outcome      outcome = Outcome::None;
    std::int64_t atMs    = 0;
    std::int64_t endMs   = 0;    // of its result, 0 when there is none
    // When the scene first had it and its end, as for Message: motion counts from
    // here. 0 when that happened unseen.
    std::int64_t seenMs    = 0;
    std::int64_t endSeenMs = 0;
    int          work = -1;      // into Scene::work: the shell or monitor it started, while that runs
};

struct Scene {
    std::int64_t madeMs = 0;

    // Nothing from before this moment flashes or flies: it happened before the
    // app started or while nobody could see it. Its quiet traces are drawn.
    std::int64_t quietBeforeMs = 0;

    std::vector<Session>  sessions;   // in the order they first appeared
    std::vector<Agent>    agents;
    std::vector<Work>     work;
    std::vector<TaskList> tasks;
    std::vector<Call>     calls;
    std::vector<Message>  messages;
    std::vector<Conflict> conflicts;

    // Of the last hour, oldest first. At most kMostNodes for one session, the youngest.
    std::vector<Node> nodes;

    // Of the last kEventMs, by time. None from before quietBeforeMs.
    std::vector<Event> events;
};

} // namespace cx::wet
