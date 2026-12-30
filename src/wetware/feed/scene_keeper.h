#pragma once

#include "agent_board.h"
#include "agent_message.h"
#include "conflict_edges.h"
#include "feed/records.h"
#include "scene/scene.h"

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// Turns what was read into scenes that follow from each other: the same thing
// keeps its key and its place in the lists, one that is new or gone says since
// when, and what happened is told once. No files and no threads.
namespace cx::wet {

// What a tool call returned.
struct Result {
    std::vector<gui::OutputLine> rows;
    std::int64_t                 atMs = 0;   // 0 when the record does not say
};

// What is known of a SendMessage call besides its line in the log.
struct Send {
    enum class Way {
        Unknown,   // the receiver is not known yet
        Away,      // to another session that is here
        Other,     // to one of its own subagents, to its session, or to nobody
        Failed,    // was for another session, and will not arrive
    } way = Way::Unknown;
    std::int64_t atMs = 0;   // when it failed, 0 when the record does not say
    std::string  words;
};

struct Reading {
    std::int64_t nowMs   = 0;
    bool         watched = true;   // whether anyone can see the picture

    gui::AgentList board;

    // Lines of the hook log, in the order of time. The whole log the first time,
    // later what is new. The same line may come again.
    std::vector<gui::AgentEvent>  log;
    std::vector<gui::AgentMessage> messages;   // confirmed, each once

    std::vector<gui::ConflictEdge> conflicts;
    std::map<std::string, std::vector<gui::OutputLine>> rows;   // by session id
    std::map<std::string, Result>  results;                     // by tool_use_id
    std::map<std::string, Send>    sends;                       // by tool_use_id

    // What the transcripts say, all of the last hour each time. The lists belong to
    // the RecordReader and are only read during update().
    struct Records {
        std::string                session, agent;   // agent empty for the session's own
        const std::vector<Record>* list = nullptr;
    };
    std::vector<Records> records;
};

class SceneKeeper {
public:
    Scene update(const Reading& r);

    // When update() has something to do although nothing new was read: a tool box
    // runs out, or what left has been shown leaving. 0 for never.
    std::int64_t nextChange() const { return nextMs_; }

    // How long a tool box stays from the start of its call. Nothing records the
    // end of an ordinary call.
    static constexpr std::int64_t kToolMs = 12'000;
    static constexpr std::int64_t kHourMs = 3'600'000;

    // A session may be missing for that long without being taken for closed,
    // when the log does not say it is: its registry file is being rewritten.
    static constexpr std::int64_t kMissingMs = 1500;

    // A session between working and waiting on its background work can turn several
    // times a second. A turn that does not last that long is not shown.
    static constexpr std::int64_t kFlipMs = 400;

    // Messages delivered while nobody could see them fly when somebody can again:
    // the newest kPastMost, the oldest of them first and one after the other. The
    // gap lets one ring out before the next one starts.
    static constexpr std::size_t  kPastMost   = 8;
    static constexpr std::int64_t kPastWaitMs = 1000;
    static constexpr std::int64_t kPastGapMs  = 4500;

    // At most that many tool boxes for each session, the newest.
    static constexpr std::size_t kToolBoxes = 16;

    // A node or its end that is noticed later than that is old news and not
    // animated: a session that was resumed brings a whole hour with it.
    static constexpr std::int64_t kNewsMs = 15'000;

    // How long after its call returned a background shell may take to show up on
    // the board.
    static constexpr std::int64_t kTaskMs = 10'000;

    // A compaction that has not ended after that long never will.
    static constexpr std::int64_t kCompactMs = 600'000;

private:
    // Everything refers to everything by id in here. Indices are made last.
    struct SessionEntry {
        std::string  id;
        Session      s;
        std::int64_t missingMs = 0;   // since when, 0 when it is there
        std::int64_t wakingMs  = 0;   // see stateOf
        std::int64_t flipMs    = 0;
    };
    struct AgentEntry {
        std::string session, id, parent;
        Agent       a;
    };
    struct WorkEntry {
        std::string  session, id, agent;
        Work         w;
        std::int64_t endsMs   = 0;   // a monitor's deadline
        std::int64_t endedMs  = 0;   // a shell or monitor: when it did
        bool         returned = false;
    };
    struct TasksEntry {
        std::string session;
        TaskList    t;
    };
    struct CallEntry {
        std::string session, id, agent;
        Call        c;
        Text        label;
        bool        told = false;   // it had its event and its box
    };
    struct MessageEntry {
        std::string id, from, to;
        Message     m;
        bool        missed = false;   // has yet to get its turn, see planPast
    };
    struct EventEntry {
        Event       e;
        std::string session, agent, to;
    };
    struct Charge {
        std::string  session, agent;
        std::int64_t atMs = 0;
        bool         told = false;
    };
    struct TaskCall {
        std::string  tool;
        std::int64_t atMs = 0;
    };

    // A node, and what the log and the transcript have said about it so far. Most
    // things are in both, and the later one finds the entry of the earlier.
    struct NodeEntry {
        std::vector<std::string> ids;    // it is in NodeBook::byId under each of them
        std::string              agent;
        std::string              said;   // the words as they came, to know the other half by
        Node                     n;

        bool         call       = false;
        bool         loose      = false;   // a call whose line in the log has no tool_use_id
        bool         fromLog    = false;
        bool         fromRecord = false;
        Outcome      result     = Outcome::None;   // by the transcript
        std::int64_t returnedMs = 0;               // when the call returned, 0 before that
        bool         told       = false;           // its ResultArrives
        std::string  task;                         // the background shell or monitor it opened
        bool         worked = false;               // that was on the board
    };
    struct OpenedTask {
        std::string  id;
        std::int64_t atMs = 0;
    };
    // The nodes of one session, its subagents' included.
    struct NodeBook {
        std::vector<std::unique_ptr<NodeEntry>>       nodes;   // by time
        std::unordered_map<std::string, NodeEntry*>   byId;
        std::unordered_map<std::string, OpenedTask>   tasks;   // of calls that are not here yet, by tool_use_id
        std::unordered_map<std::string, std::int64_t> turns;   // the last end or start of one, by agent
    };
    // The half of an event that is looking for the other one.
    struct Half {
        std::string  agent;
        NodeKind     kind = NodeKind::Other;
        std::string  name, said;
        std::int64_t atMs    = 0;
        bool         call    = false;
        bool         loose   = false;
        bool         fromLog = false;
    };

    void takeNodes(const Reading& r);
    void takeLine(const gui::AgentEvent& e);
    void takeTask(NodeBook& book, NodeEntry& e, const OpenedTask& task);
    void takeCompacted(NodeBook& book, const gui::AgentEvent& e, const std::string& id);
    void takeRecord(NodeBook& book, const Reading::Records& from, const Record& record);
    void takeOldTasks();
    void settle(NodeBook& book, const SessionEntry& session);
    void dropOldNodes();

    NodeEntry&   addNode(NodeBook& book, const std::string& session, const std::string& id, NodeKind kind,
                         std::int64_t atMs);
    NodeEntry*   otherHalf(const NodeBook& book, const Half& half) const;
    NodeEntry*   nodeOf(const std::string& session, const std::string& toolUseId) const;
    void         setOutcome(NodeEntry& e, Outcome outcome, std::int64_t endMs) const;
    bool         shown(const NodeEntry& e) const;
    std::int64_t seenFor(std::int64_t atMs) const;
    // Where the sessions, the subagents and the running shells are in the scene. The
    // last two by session and id.
    using Index = std::unordered_map<std::string, int>;
    void buildNodes(Scene& out, const Index& sessions, const Index& agents, const Index& shells) const;

    void takeLog(const Reading& r);
    void takeSessions(const Reading& r);
    void takeAgents(const gui::AgentCard& card);
    void takeTasks(const gui::AgentCard& card);
    void takeTodos(const gui::AgentCard& card);
    void takeCalls(const Reading& r);
    void takeResults(const Reading& r);
    void takeMessages(const Reading& r);
    void planPast(bool watched);
    void leaveWith(const std::string& session);
    void dropOld();
    void findNextChange();
    Scene build(const Reading& r) const;

    SessionEntry* session(const std::string& id);
    bool          here(const std::string& id) const;   // and not leaving
    State         stateOf(SessionEntry& e, const gui::AgentCard& card, bool fresh);
    std::vector<Row> rowsFrom(const std::vector<gui::OutputLine>& lines, const std::vector<Row>& old,
                              std::int64_t atMs) const;

    std::int64_t recent(std::int64_t recordMs) const;
    std::int64_t seenNow() const { return seen_ ? now_ : 0; }
    void         arrive(Life& life) const { life = {seenNow(), 0}; }
    void         leave(Life& life) const;
    void         tell(EventKind kind, std::int64_t atMs, const std::string& session, Key subject,
                      const std::string& agent = {}, const std::string& to = {});

    std::vector<SessionEntry> sessions_;
    std::vector<AgentEntry>   agents_;
    std::vector<WorkEntry>    work_;
    std::vector<TasksEntry>   tasks_;
    std::vector<CallEntry>    calls_;
    std::vector<MessageEntry> messages_;
    std::vector<EventEntry>   events_;
    std::map<std::string, NodeBook> books_;   // by session, also of those that are not here

    std::set<std::string>                         knownCalls_;
    std::unordered_map<std::string, std::int64_t> ended_;       // SessionEnd, by session
    std::map<std::string, std::int64_t>           compacted_;   // the last one told, by session
    std::set<std::string>                         compacting_;  // PreCompact seen, its SessionStart not
    std::map<std::string, TaskCall>               opened_;      // by session and task id
    std::map<std::string, Charge>                 charging_;    // SendMessage without an end, by id

    std::int64_t now_        = 0;
    std::int64_t quietMs_    = 0;
    std::int64_t firstMs_    = 0;   // of the first scene; nothing from before it is flown
    std::int64_t nextMs_     = 0;
    bool         started_    = false;
    bool         wasWatched_ = false;
    bool         seen_       = false;   // somebody saw the scene before this one, too
};

// The same number for two scenes that differ in nothing but when they were made.
std::uint64_t fingerprint(const Scene& s);

} // namespace cx::wet
