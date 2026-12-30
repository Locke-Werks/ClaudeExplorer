#include "feed/scene_keeper.h"

#include "feed/clean_text.h"
#include "scene/text_maker.h"
#include "strutil.h"
#include "transcript_text.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <type_traits>
#include <utility>

namespace cx::wet {
namespace {

// A record this young can be what caused a change that was just noticed. The
// watch reads at least every five seconds.
constexpr std::int64_t kCauseMs = 5000;

// How long SendMessage may wait for its result, as MessageFinder::kCallMs.
constexpr std::int64_t kSendMs = 600'000;

// For how long a SessionEnd line explains why a session is missing.
constexpr std::int64_t kEndedMs = 60'000;

// Past this the indent takes more width than it tells, as in Claude Explorer.
constexpr int kMostDepth = 3;

Text words(const std::string& s)
{
    return TextMaker::make(cleanText(s));
}

// What tells a past message from one that is sent now, in every look.
Text pastWords(std::int64_t atMs, const Text& said)
{
    const std::time_t at = static_cast<std::time_t>(atMs / 1000);
    std::tm           local{};
    if (localtime_s(&local, &at) != 0)
        return said;
    char head[32];
    std::snprintf(head, sizeof head, "earlier %02d:%02d", local.tm_hour, local.tm_min);
    return TextMaker::make(said.empty() ? std::string(head) : std::string(head) + "  " + said.str());
}

std::string cardId(const gui::AgentCard& c)
{
    return c.sessionId.empty() ? "pid:" + std::to_string(c.pid) : c.sessionId;
}

std::string leafOf(const fs::path& p)
{
    const fs::path leaf = p.filename().empty() ? p.parent_path().filename() : p.filename();
    return narrow(leaf.wstring());
}

State stateFor(gui::AgentColumn c)
{
    switch (c) {
    case gui::AgentColumn::NeedsYou: return State::NeedsYou;
    case gui::AgentColumn::Working:  return State::Working;
    case gui::AgentColumn::Awaiting: return State::Awaiting;
    case gui::AgentColumn::Idle:
    case gui::AgentColumn::Done:     break;
    }
    return State::Idle;
}

bool resting(State s)
{
    return s == State::Idle || s == State::Awaiting;
}

Tone toneOf(gui::OutputLine::Tone t)
{
    switch (t) {
    case gui::OutputLine::Tone::Command: return Tone::Command;
    case gui::OutputLine::Tone::Quiet:   return Tone::Quiet;
    case gui::OutputLine::Tone::Plain:   break;
    }
    return Tone::Plain;
}

bool sameLine(const Row& a, const Row& b)
{
    return a.tone == b.tone && a.text == b.text;
}

// Whether the subagent is on screen. One that only its file speaks for counts
// while it writes: the files stay for ever, and without hooks nothing would say
// that it ended.
//
// The hooks do not always say it either: one that is cut off logs no stop. A
// single command may take ten minutes and is silent meanwhile, so a running one
// gets longer than that.
bool atWork(const gui::SubAgent& a, std::int64_t nowMs)
{
    constexpr std::int64_t kRunningQuietMs = 15 * 60 * 1000;

    const std::int64_t quiet = nowMs - a.lastActivityMs;
    if (a.state == gui::AgentState::Running)
        return quiet <= kRunningQuietMs;
    return a.state == gui::AgentState::Spawned && quiet <= gui::kAgentQuietMs;
}

// The list in the order in which it can be worked off: an item comes right after
// the one that blocks it, one step in. The same walk as in node_graph.cpp: only
// the earliest blocker counts, and only one that is further up, so that there
// can be no circle.
std::vector<Todo> ordered(const std::vector<gui::TodoItem>& items)
{
    std::unordered_map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < items.size(); ++i)
        index.emplace(items[i].id, i);

    std::vector<std::vector<std::size_t>> behind(items.size());
    std::vector<std::size_t>              roots;
    for (std::size_t i = 0; i < items.size(); ++i) {
        std::size_t blocker = i;
        for (const std::string& id : items[i].blockedBy) {
            if (const auto at = index.find(id); at != index.end())
                blocker = std::min(blocker, at->second);
        }
        (blocker == i ? roots : behind[blocker]).push_back(i);
    }

    std::vector<Todo>                        out;
    std::vector<std::pair<std::size_t, int>> stack;
    for (auto it = roots.rbegin(); it != roots.rend(); ++it)
        stack.emplace_back(*it, 0);
    while (!stack.empty()) {
        const auto [i, depth] = stack.back();
        stack.pop_back();
        const gui::TodoItem& item = items[i];

        Todo todo;
        todo.text  = words(item.active() && !item.activeForm.empty() ? item.activeForm : item.subject);
        todo.state = item.done() ? TodoState::Done : item.active() ? TodoState::Active : TodoState::Open;
        todo.depth = std::min(depth, kMostDepth);
        out.push_back(std::move(todo));

        for (auto it = behind[i].rbegin(); it != behind[i].rend(); ++it)
            stack.emplace_back(*it, depth + 1);
    }
    return out;
}

// The hook writes down what it was given, and older ones no tool_use_id.
std::string callId(const gui::AgentEvent& e)
{
    return !e.toolUseId.empty() ? e.toolUseId
                                : e.sessionId + "/" + std::to_string(e.tsMs) + "/" + e.tool + "/" + e.detail;
}

bool saysWork(NodeKind k)
{
    return k == NodeKind::Background || k == NodeKind::Monitor;
}

bool ended(Outcome o)
{
    return o == Outcome::Done || o == Outcome::Failed;
}

// Events that have their sign from the board or from the transcript. Two logs of
// different age can hold more of them than wethook registers.
bool isToldElsewhere(std::string_view event)
{
    static constexpr std::string_view kEvents[] = {
        "PostToolUse", "PostToolUseFailure", "PostToolBatch", "PermissionDenied", "StopFailure",
        "SubagentStart", "SubagentStop", "TaskCreated", "TaskCompleted", "PostCompact", "PreModelSwitch",
        "PostModelSwitch", "UserPromptExpansion", "PreSkillShellCommand", "InstructionsLoaded", "CwdChanged",
        "FileChanged", "SessionEnd", "MessageDisplay", "Setup", "ElicitationResult", "DirectoryAdded",
        "WorktreeCreate", "WorktreeRemove",
    };
    return std::find(std::begin(kEvents), std::end(kEvents), event) != std::end(kEvents);
}

// Whether two versions of a prompt are the same one. Either may be cut, with a mark
// at the cut or, when it is long, without.
bool sameWords(std::string_view a, std::string_view b)
{
    constexpr std::size_t kLong = 24;

    const auto stem = [](std::string_view s, bool& cut) {
        for (const std::string_view mark : {std::string_view("..."), std::string_view("\xE2\x80\xA6")}) {
            if (s.ends_with(mark)) {
                s.remove_suffix(mark.size());
                cut = true;
            }
        }
        while (!s.empty() && s.back() == ' ')
            s.remove_suffix(1);
        return s;
    };
    bool cutA = false, cutB = false;
    a = stem(a, cutA);
    b = stem(b, cutB);
    if (a.empty() || b.empty())
        return false;
    if (a.size() > b.size()) {
        std::swap(a, b);
        std::swap(cutA, cutB);
    }
    return b.starts_with(a) && (a.size() == b.size() || cutA || a.size() >= kLong);
}

template <class Entries, class Same>
auto* findIn(Entries& entries, Same&& same)
{
    const auto at = std::find_if(entries.begin(), entries.end(), same);
    return at == entries.end() ? nullptr : &*at;
}

} // namespace

// -------------------------------------------------------------------- helpers

SceneKeeper::SessionEntry* SceneKeeper::session(const std::string& id)
{
    return findIn(sessions_, [&](const SessionEntry& e) { return e.id == id; });
}

bool SceneKeeper::here(const std::string& id) const
{
    const auto* e = findIn(sessions_, [&](const SessionEntry& s) { return s.id == id; });
    return e && e->s.life.goneMs == 0;
}

// The time of the record that caused something noticed now, if it can have.
std::int64_t SceneKeeper::recent(std::int64_t recordMs) const
{
    return recordMs >= std::max(quietMs_, now_ - kCauseMs) && recordMs <= now_ ? recordMs : now_;
}

void SceneKeeper::leave(Life& life) const
{
    if (life.goneMs == 0)
        life.goneMs = seen_ ? now_ : now_ - kExitMs;
}

void SceneKeeper::tell(EventKind kind, std::int64_t atMs, const std::string& sessionId, Key subject,
                       const std::string& agent, const std::string& to)
{
    if (!seen_ || atMs < quietMs_)
        return;
    EventEntry e;
    e.e       = {kind, atMs, -1, -1, -1, subject, now_ + (kind == EventKind::MessageLands ? kFlyMs : 0)};
    e.session = sessionId;
    e.agent   = agent;
    e.to      = to;
    events_.push_back(std::move(e));
}

// A line keeps the time it came while others push it up. The old lines reappear
// at the top without the first few; where both could be told apart in more than
// one way, as with equal lines, the fewest are taken to be new.
std::vector<Row> SceneKeeper::rowsFrom(const std::vector<gui::OutputLine>& lines,
                                       const std::vector<Row>& old, std::int64_t atMs) const
{
    std::vector<Row> rows;
    rows.reserve(lines.size());
    for (const gui::OutputLine& l : lines)
        rows.push_back({words(l.text), toneOf(l.tone), atMs});

    std::size_t from = 0, length = 0;
    for (std::size_t skip = 0; skip < old.size(); ++skip) {
        std::size_t n = 0;
        while (n < rows.size() && skip + n < old.size() && sameLine(rows[n], old[skip + n]))
            ++n;
        // Best is a start from which all the rest is still there. The last line
        // of a shell can have been drawn over, so less will do.
        const bool rest = n > 0 && skip + n == old.size();
        if (n > length || (rest && n == length)) {
            from   = skip;
            length = n;
        }
        if (rest)
            break;
    }
    for (std::size_t i = 0; i < length; ++i)
        rows[i].atMs = old[from + i].atMs;
    return rows;
}

// --------------------------------------------------------------------- update

Scene SceneKeeper::update(const Reading& r)
{
    now_        = r.nowMs;
    seen_       = started_ && wasWatched_ && r.watched;
    wasWatched_ = r.watched;
    if (!started_)
        firstMs_ = now_;
    if (!seen_) {
        // Whatever happened up to here, nobody saw it.
        quietMs_ = now_;
        events_.clear();
        charging_.clear();
    }

    takeLog(r);
    takeSessions(r);
    takeCalls(r);
    takeNodes(r);
    takeResults(r);
    takeMessages(r);
    dropOld();
    dropOldNodes();
    findNextChange();
    started_ = true;
    return build(r);
}

void SceneKeeper::takeLog(const Reading& r)
{
    for (const gui::AgentEvent& e : r.log) {
        if (e.event == "SessionEnd") {
            ended_[e.sessionId] = e.tsMs;
        } else if (e.event == "PostToolUse" && !e.task.empty()) {
            opened_[e.sessionId + "/" + e.task] = {e.tool, e.tsMs};
        } else if (e.event == "PreCompact" || (e.event == "SessionStart" && e.detail == "compact")) {
            std::int64_t& last = compacted_[e.sessionId];
            if (e.tsMs <= last)
                continue;
            last = e.tsMs;
            // Two lines for one compaction, where the hook writes both.
            if (e.event == "PreCompact")
                compacting_.insert(e.sessionId);
            else if (compacting_.erase(e.sessionId) > 0)
                continue;
            tell(EventKind::SessionCompacts, e.tsMs, e.sessionId, keyOf("session:" + e.sessionId));
        } else if (e.event == "SessionStart") {
            ended_.erase(e.sessionId);
        }
    }
}

State SceneKeeper::stateOf(SessionEntry& e, const gui::AgentCard& card, bool fresh)
{
    // Work that has just ended is about to wake the session. Until it had the
    // time to, the old notice that it is idle says nothing: see AttentionWatch.
    if (card.column == gui::AgentColumn::NeedsYou && card.idleNotice && !fresh
        && e.s.state == State::Awaiting) {
        if (e.wakingMs == 0)
            e.wakingMs = now_;
        if (now_ - e.wakingMs < gui::kWakeMs)
            return State::Awaiting;
    }
    e.wakingMs = 0;

    const State state = stateFor(card.column);
    const bool  flips = (state == State::Working && e.s.state == State::Awaiting)
                       || (state == State::Awaiting && e.s.state == State::Working);
    if (!flips || fresh || !seen_) {
        e.flipMs = 0;
        return state;
    }
    if (e.flipMs == 0)
        e.flipMs = now_;
    if (now_ - e.flipMs < kFlipMs)
        return e.s.state;
    e.flipMs = 0;
    return state;
}

void SceneKeeper::takeSessions(const Reading& r)
{
    std::vector<const gui::AgentCard*> cards;
    for (const gui::AgentCard& c : r.board) {
        if (c.column != gui::AgentColumn::Done)
            cards.push_back(&c);
    }
    // The board is in the order of urgency, which changes all the time.
    std::stable_sort(cards.begin(), cards.end(), [](const auto* a, const auto* b) {
        return a->startedAtMs != b->startedAtMs ? a->startedAtMs < b->startedAtMs
                                                : a->sessionId < b->sessionId;
    });

    std::set<std::string> present;
    for (const gui::AgentCard* card : cards) {
        const std::string id = cardId(*card);
        if (!present.insert(id).second)
            continue;

        SessionEntry* e     = session(id);
        const bool    fresh = !e || e->s.life.goneMs != 0;
        if (!e) {
            sessions_.emplace_back();
            e        = &sessions_.back();
            e->id    = id;
            e->s.key = keyOf("session:" + id);
        }
        e->missingMs = 0;
        Session& s   = e->s;

        const State state = stateOf(*e, *card, fresh);
        if (fresh) {
            arrive(s.life);
            s.before  = state;
            s.stateMs = 0;
            tell(EventKind::SessionAppears, recent(card->startedAtMs), id, s.key);
        } else if (state != s.state) {
            const std::int64_t at = recent(card->lastActivityMs);
            if (state == State::NeedsYou)
                tell(EventKind::SessionWaits, at, id, s.key);
            else if (state == State::Working)
                tell(EventKind::SessionWakes, at, id, s.key);
            else if (!resting(s.state))
                tell(EventKind::SessionRests, at, id, s.key);
            s.before  = s.state;
            s.stateMs = seen_ ? at : 0;
        }

        s.name       = words(card->name);
        s.folder     = words(leafOf(card->cwd));
        s.activity   = words(shortToolLine(card->activity));
        s.prompt     = words(gui::promptLine(card->prompt));
        s.attention  = state == State::NeedsYou ? words(card->attention) : Text();
        if (state != State::Awaiting)
            s.awaits = {};
        else if (!card->awaits.empty())
            s.awaits = words(card->awaits);
        s.state         = state;
        s.background    = card->kind == gui::CardKind::Background;
        s.contextTokens = card->contextTokens;
        s.context       = card->contextLimit > 0
                              ? std::clamp(static_cast<float>(card->contextTokens)
                                               / static_cast<float>(card->contextLimit), 0.f, 1.f)
                              : -1.f;
        s.lastMs        = card->lastActivityMs;
        if (const auto rows = r.rows.find(id); rows != r.rows.end())
            s.rows = rowsFrom(rows->second, s.rows, seenNow());

        takeAgents(*card);
        takeTasks(*card);
        takeTodos(*card);
    }

    for (SessionEntry& e : sessions_) {
        if (e.s.life.goneMs != 0 || present.contains(e.id))
            continue;
        if (e.missingMs == 0)
            e.missingMs = now_;
        const auto ended = ended_.find(e.id);
        const bool told  = ended != ended_.end() && now_ - ended->second < kEndedMs;
        if (seen_ && !told && now_ - e.missingMs < kMissingMs)
            continue;
        leave(e.s.life);
        leaveWith(e.id);
        tell(EventKind::SessionEnds, recent(told ? ended->second : 0), e.id, e.s.key);
    }
}

void SceneKeeper::leaveWith(const std::string& id)
{
    for (AgentEntry& e : agents_) {
        if (e.session == id) {
            e.a.running = false;
            leave(e.a.life);
        }
    }
    for (WorkEntry& e : work_) {
        if (e.session == id)
            leave(e.w.life);
    }
    for (TasksEntry& e : tasks_) {
        if (e.session == id)
            leave(e.t.life);
    }
    std::erase_if(charging_, [&](const auto& c) { return c.second.session == id; });
}

void SceneKeeper::takeAgents(const gui::AgentCard& card)
{
    const std::string id = cardId(card);

    std::vector<const gui::SubAgent*> agents;
    for (const gui::SubAgent& a : card.agents)
        agents.push_back(&a);
    std::stable_sort(agents.begin(), agents.end(), [](const auto* a, const auto* b) {
        return a->startedAtMs != b->startedAtMs ? a->startedAtMs < b->startedAtMs : a->id < b->id;
    });

    std::set<std::string> present;
    for (const gui::SubAgent* agent : agents) {
        AgentEntry* e = findIn(agents_, [&](const AgentEntry& x) { return x.session == id && x.id == agent->id; });
        const bool  on = atWork(*agent, now_);
        if (!on) {
            if (e && e->a.life.goneMs == 0 && agent->state == gui::AgentState::Finished) {
                e->a.failed = agent->failed;
                if (!agent->recent.empty())
                    e->a.rows = rowsFrom(agent->recent, e->a.rows, seenNow());
                tell(EventKind::AgentFinishes, recent(agent->lastActivityMs), id, e->a.key, agent->id);
            }
            continue;
        }
        present.insert(agent->id);

        const bool fresh = !e || e->a.life.goneMs != 0;
        if (!e) {
            agents_.emplace_back();
            e          = &agents_.back();
            e->session = id;
            e->id      = agent->id;
            e->a.key   = keyOf("agent:" + id + "/" + agent->id);
        }
        if (fresh) {
            arrive(e->a.life);
            const std::int64_t at = agent->startedAtMs > 0 ? std::min(agent->startedAtMs, now_) : now_;
            tell(EventKind::AgentBorn, at, id, e->a.key, agent->id);
        }
        e->parent    = agent->parentAgentId;
        e->a.type    = words(gui::agentLabel(*agent));
        e->a.task    = words(agent->description);
        e->a.running = true;
        e->a.failed  = agent->failed;
        if (!agent->recent.empty())
            e->a.rows = rowsFrom(agent->recent, e->a.rows, seenNow());
    }

    for (AgentEntry& e : agents_) {
        if (e.session == id && e.a.life.goneMs == 0 && !present.contains(e.id)) {
            e.a.running = false;
            leave(e.a.life);
        }
    }
}

void SceneKeeper::takeTasks(const gui::AgentCard& card)
{
    const std::string id = cardId(card);

    std::map<std::string, const gui::BackgroundTask*> known;
    for (const gui::BackgroundTask& t : card.tasks) {
        if (t.kind == gui::TaskKind::Unknown)
            continue;
        known.emplace(t.id, &t);
        if (!t.live(now_))
            continue;

        const bool monitor = t.kind == gui::TaskKind::Monitor;
        WorkEntry* e = findIn(work_, [&](const WorkEntry& x) {
            return x.w.kind != WorkKind::Tool && x.session == id && x.id == t.id;
        });
        const bool fresh = !e || e->w.life.goneMs != 0;
        if (!e) {
            work_.emplace_back();
            e          = &work_.back();
            e->session = id;
            e->id      = t.id;
            e->w.key   = keyOf("task:" + id + "/" + t.id);
            e->w.kind  = monitor ? WorkKind::Monitor : WorkKind::Shell;
        }
        if (fresh)
            arrive(e->w.life);
        e->endedMs      = 0;
        const auto call = opened_.find(id + "/" + t.id);
        const bool have = call != opened_.end();
        e->w.tool       = words(have ? shortTool(call->second.tool) : gui::taskKindLabel(t.kind));
        e->w.startedMs  = have ? call->second.atMs : 0;
        e->w.label      = words(t.label);
        e->w.rows       = rowsFrom(t.lines, e->w.rows, seenNow());
        e->agent        = t.agentId;
        e->endsMs       = monitor ? t.expiresAtMs : 0;
    }

    for (WorkEntry& e : work_) {
        if (e.session != id || e.w.kind == WorkKind::Tool || e.w.life.goneMs != 0)
            continue;
        const auto at = known.find(e.id);
        if (at != known.end() && at->second->live(now_))
            continue;
        if (at != known.end())
            e.w.rows = rowsFrom(at->second->lines, e.w.rows, seenNow());
        e.endedMs = now_;
        if (e.w.kind == WorkKind::Shell) {
            e.endedMs = recent(at != known.end() ? at->second->lastOutputMs : 0);
            tell(EventKind::ResultArrives, e.endedMs, id, e.w.key, e.agent);
        }
        leave(e.w.life);
    }
}

void SceneKeeper::takeTodos(const gui::AgentCard& card)
{
    const std::string id = cardId(card);
    TasksEntry*       e  = findIn(tasks_, [&](const TasksEntry& x) { return x.session == id; });
    // A list stays when all of it is done, as in Claude Explorer. Claude Code
    // takes the files away when it is over.
    if (card.todos.empty()) {
        if (e)
            leave(e->t.life);
        return;
    }
    const bool fresh = !e || e->t.life.goneMs != 0;
    if (!e) {
        tasks_.emplace_back();
        e          = &tasks_.back();
        e->session = id;
        e->t.key   = keyOf("tasks:" + id);
    }
    if (fresh)
        arrive(e->t.life);
    e->t.items = ordered(card.todos);
    e->t.done  = static_cast<int>(std::count_if(e->t.items.begin(), e->t.items.end(), [](const Todo& t) {
        return t.state == TodoState::Done;
    }));
}

void SceneKeeper::takeCalls(const Reading& r)
{
    for (const gui::AgentEvent& e : r.log) {
        if (e.event != "PreToolUse" || e.tsMs <= now_ - kHourMs)
            continue;
        const std::string id = callId(e);
        if (!knownCalls_.insert(id).second)
            continue;

        CallEntry c;
        c.id      = id;
        c.session = e.sessionId;
        c.agent   = e.agentId;
        c.label   = words(e.detail);
        c.c.atMs  = e.tsMs;
        c.c.who   = words(leafOf(e.cwd));
        c.c.tool  = words(shortTool(e.tool));
        c.c.text  = words(e.text.empty() ? e.detail : e.text);
        if (seen_ && e.tsMs >= quietMs_)
            c.c.seenMs = now_;
        if (e.tool == "SendMessage" && !e.toolUseId.empty() && seen_ && e.tsMs >= quietMs_)
            charging_[id] = {e.sessionId, e.agentId, e.tsMs, false};

        const auto at = std::upper_bound(calls_.begin(), calls_.end(), c.c.atMs,
                                         [](std::int64_t ms, const CallEntry& x) { return ms < x.c.atMs; });
        calls_.insert(at, std::move(c));
    }

    std::unordered_map<std::string, const Text*> names;
    for (const SessionEntry& e : sessions_) {
        if (e.s.life.goneMs == 0)
            names.emplace(e.id, &e.s.name);
    }
    for (CallEntry& c : calls_) {
        if (const auto at = names.find(c.session); at != names.end() && c.c.who != *at->second)
            c.c.who = *at->second;
    }

    // The youngest calls get a box, once their session is there.
    const auto young = std::upper_bound(calls_.begin(), calls_.end(), now_ - kToolMs,
                                        [](std::int64_t ms, const CallEntry& x) { return ms < x.c.atMs; });
    for (auto c = young; c != calls_.end(); ++c) {
        if (c->told || !names.contains(c->session))
            continue;
        c->told       = true;
        const Key key = keyOf("call:" + c->id);
        tell(EventKind::CallStarts, c->c.atMs, c->session, key, c->agent);

        std::size_t count  = 0;
        WorkEntry*  oldest = nullptr;
        for (WorkEntry& w : work_) {
            if (w.session != c->session || w.w.kind != WorkKind::Tool || w.w.life.goneMs != 0)
                continue;
            ++count;
            if (!oldest || w.w.startedMs < oldest->w.startedMs)
                oldest = &w;
        }
        if (count >= kToolBoxes)
            leave(oldest->w.life);

        WorkEntry e;
        e.session     = c->session;
        e.id          = c->id;
        e.agent       = c->agent;
        e.w.key       = key;
        e.w.kind      = WorkKind::Tool;
        e.w.tool      = c->c.tool;
        e.w.label     = c->label;
        e.w.startedMs = c->c.atMs;
        arrive(e.w.life);
        work_.push_back(std::move(e));
    }

    for (WorkEntry& e : work_) {
        if (e.w.kind == WorkKind::Tool && now_ - e.w.startedMs >= kToolMs)
            leave(e.w.life);
    }
}

void SceneKeeper::takeResults(const Reading& r)
{
    for (WorkEntry& e : work_) {
        if (e.w.kind != WorkKind::Tool || e.returned || e.w.life.goneMs != 0)
            continue;
        const auto at = r.results.find(e.id);
        if (at == r.results.end())
            continue;
        e.returned               = true;
        const std::int64_t atMs = at->second.atMs > 0 ? std::min(at->second.atMs, now_) : now_;
        e.w.rows = rowsFrom(at->second.rows, {}, seen_ && atMs >= quietMs_ ? now_ : 0);
        // Its record may have come first.
        NodeEntry* const node = nodeOf(e.session, e.id);
        if (node && std::exchange(node->told, true))
            continue;
        tell(EventKind::ResultArrives, atMs, e.session, e.w.key, e.agent);
    }
}

// ---------------------------------------------------------------------- nodes

std::int64_t SceneKeeper::seenFor(std::int64_t atMs) const
{
    return seen_ && atMs >= quietMs_ && now_ - atMs <= kNewsMs ? now_ : 0;
}

SceneKeeper::NodeEntry* SceneKeeper::nodeOf(const std::string& sessionId, const std::string& toolUseId) const
{
    const auto book = books_.find(sessionId);
    if (book == books_.end())
        return nullptr;
    const auto at = book->second.byId.find(toolUseId);
    return at == book->second.byId.end() ? nullptr : at->second;
}

SceneKeeper::NodeEntry& SceneKeeper::addNode(NodeBook& book, const std::string& sessionId, const std::string& id,
                                             NodeKind kind, std::int64_t atMs)
{
    auto entry    = std::make_unique<NodeEntry>();
    entry->n.key  = keyOf("node:" + sessionId + "/" + id);
    entry->n.kind = kind;
    entry->n.atMs = std::min(atMs, now_);
    entry->n.seenMs = seenFor(entry->n.atMs);
    entry->ids.push_back(id);

    NodeEntry& e  = *entry;
    book.byId[id] = &e;
    const auto at = std::upper_bound(book.nodes.begin(), book.nodes.end(), e.n.atMs,
                                     [](std::int64_t ms, const auto& x) { return ms < x->n.atMs; });
    book.nodes.insert(at, std::move(entry));
    return e;
}

// The entry that the other source has made for the same event, null when there is none
// yet. The two write it down at slightly different times.
SceneKeeper::NodeEntry* SceneKeeper::otherHalf(const NodeBook& book, const Half& half) const
{
    constexpr std::int64_t kNear     = 60'000;
    constexpr std::int64_t kTurnMs   = 30'000;   // Stop hooks can take their time
    constexpr std::int64_t kQueueMs  = 10'000;
    constexpr std::int64_t kCallMs   = 5000;
    constexpr std::int64_t kToldMs   = 3000;
    constexpr std::int64_t kAtOnceMs = 1500;     // nobody types two prompts in that
    constexpr std::int64_t kLast     = 1'000'000'000;

    // How far apart they are, below 0 when they are not the same.
    const auto apart = [&](const NodeEntry& e) -> std::int64_t {
        const std::int64_t d   = half.fromLog ? e.n.atMs - half.atMs : half.atMs - e.n.atMs;
        const std::int64_t far = std::abs(d);
        if (half.call || e.call) {
            const bool same = half.call && e.call && (half.loose || e.loose) && half.name == e.n.name.str();
            return same && far <= kCallMs ? far : -1;
        }

        const NodeKind log    = half.fromLog ? half.kind : e.n.kind;
        const NodeKind record = half.fromLog ? e.n.kind : half.kind;
        if (log == NodeKind::TurnEnds)
            return record == log && far <= kTurnMs ? far : -1;
        if (log == NodeKind::Compaction) {
            // The transcript has only the end of it.
            if (record != log)
                return -1;
            if (!half.fromLog && e.n.endMs != 0)
                return std::min(far, std::abs(half.atMs - e.n.endMs)) <= kNear ? far : -1;
            return d >= -kCallMs && d <= kCompactMs ? far : -1;
        }
        if (log != NodeKind::Prompt && log != NodeKind::Told)
            return -1;

        const std::string& typed = half.fromLog ? half.said : e.said;
        const std::string& told  = half.fromLog ? e.said : half.said;
        const bool         same  = sameWords(typed, told);
        switch (record) {
        case NodeKind::Prompt:
            return same && far <= kNear ? far : far <= kAtOnceMs ? kLast + far : -1;
        case NodeKind::Told:
            return same && far <= kNear ? far : log == NodeKind::Told && far <= kToldMs ? kLast + far : -1;
        case NodeKind::Queued:
            return same && far <= kQueueMs ? far : -1;
        case NodeKind::Skill: {
            // A slash command.
            if (!typed.starts_with('/'))
                return -1;
            const std::string_view name    = std::string_view(typed).substr(1, typed.find(' ') - 1);
            const std::string      command = half.fromLog ? e.n.name.str() + " " + told : half.name + " " + told;
            return !name.empty() && command.find(name) != std::string::npos && far <= kQueueMs ? far : -1;
        }
        default:
            return -1;
        }
    };

    const std::int64_t reach = half.kind == NodeKind::Compaction ? kCompactMs + kNear : kNear;
    const auto         from  = std::lower_bound(book.nodes.begin(), book.nodes.end(), half.atMs - reach,
                                                [](const auto& x, std::int64_t ms) { return x->n.atMs < ms; });
    NodeEntry*   best = nullptr;
    std::int64_t least = 0;
    for (auto at = from; at != book.nodes.end() && (*at)->n.atMs <= half.atMs + reach; ++at) {
        NodeEntry& e = **at;
        if ((half.fromLog ? e.fromLog : e.fromRecord) || e.agent != half.agent)
            continue;
        const std::int64_t d = apart(e);
        if (d >= 0 && (!best || d < least)) {
            best  = &e;
            least = d;
        }
    }
    return best;
}

void SceneKeeper::setOutcome(NodeEntry& e, Outcome outcome, std::int64_t endMs) const
{
    Node& n = e.n;
    if (!ended(outcome)) {
        n.endMs = n.endSeenMs = 0;
    } else if (n.endMs == 0) {
        n.endMs     = std::min(endMs, now_);
        n.endSeenMs = seenFor(n.endMs);
    }
    n.outcome = outcome;
}

void SceneKeeper::takeNodes(const Reading& r)
{
    for (const gui::AgentEvent& e : r.log)
        takeLine(e);
    for (const Reading::Records& from : r.records) {
        if (!from.list || from.list->empty() || !session(from.session))
            continue;
        NodeBook& book = books_[from.session];
        for (const Record& record : *from.list)
            takeRecord(book, from, record);
    }
    takeOldTasks();
    for (const SessionEntry& e : sessions_) {
        if (const auto book = books_.find(e.id); book != books_.end())
            settle(book->second, e);
    }
}

void SceneKeeper::takeTask(NodeBook& book, NodeEntry& e, const OpenedTask& task)
{
    const std::string id = "task/" + task.id;
    e.task               = task.id;
    if (e.returnedMs == 0)
        e.returnedMs = std::min(task.atMs, now_);
    if (e.n.kind != NodeKind::Monitor)
        e.n.kind = NodeKind::Background;
    if (book.byId.emplace(id, &e).second)
        e.ids.push_back(id);
}

// The log also says when a compaction is over, by a SessionStart of its own.
void SceneKeeper::takeCompacted(NodeBook& book, const gui::AgentEvent& e, const std::string& id)
{
    constexpr std::int64_t kNear = 60'000;

    for (auto at = book.nodes.rbegin(); at != book.nodes.rend(); ++at) {
        NodeEntry& x = **at;
        if (x.n.atMs < e.tsMs - kCompactMs)
            break;
        if (x.n.kind != NodeKind::Compaction)
            continue;
        const bool open = x.n.endMs == 0 && x.n.atMs <= e.tsMs;
        if (!open && std::abs(x.n.endMs - e.tsMs) > kNear)
            continue;
        if (open)
            setOutcome(x, Outcome::Done, e.tsMs);
        book.byId[id] = &x;
        x.ids.push_back(id);
        return;
    }
    NodeEntry& x = addNode(book, e.sessionId, id, NodeKind::Compaction, e.tsMs);
    x.fromLog    = true;
    x.n.name     = TextMaker::make("compaction");
    setOutcome(x, Outcome::Done, e.tsMs);
}

void SceneKeeper::takeLine(const gui::AgentEvent& e)
{
    if (e.sessionId.empty() || e.event.empty())
        return;
    if (e.event == "PostToolUse") {
        if (e.task.empty() || e.toolUseId.empty())
            return;
        const OpenedTask task{e.task, e.tsMs};
        if (NodeEntry* const node = nodeOf(e.sessionId, e.toolUseId))
            takeTask(books_[e.sessionId], *node, task);
        else
            books_[e.sessionId].tasks[e.toolUseId] = task;
        return;
    }
    if (isToldElsewhere(e.event) || e.tsMs <= now_ - kHourMs)
        return;

    const bool        call = e.event == "PreToolUse";
    const std::string id   = call ? callId(e)
                                  : "line/" + std::to_string(e.tsMs) + "/" + e.event + "/" + e.agentId + "/" + e.tool
                                       + "/" + e.detail;
    NodeBook&         book = books_[e.sessionId];
    if (const auto known = book.byId.find(id); known != book.byId.end()) {
        // The transcript was quicker. The box of the call has this key, see takeRecord.
        known->second->fromLog = true;
        return;
    }
    const auto turns = [&] {
        std::int64_t& last = book.turns[e.agentId];
        last               = std::max(last, e.tsMs);
    };

    Half half;
    half.agent   = e.agentId;
    half.atMs    = e.tsMs;
    half.fromLog = true;
    std::string object;
    if (call) {
        half.call  = true;
        half.loose = e.toolUseId.empty();
        half.kind  = kindOfTool(e.tool);
        half.name  = nameOfTool(e.tool);
        object     = objectOfTool(e.tool, e.detail);
    } else if (e.event == "UserPromptSubmit") {
        object    = gui::promptLine(e.detail);
        half.kind = NodeKind::Prompt;
        half.name = "prompt";
        // In the tags or the words of Claude Code: nobody typed that.
        if ((e.detail.starts_with('<') && !object.starts_with('<')) || object.starts_with("<cross-session-message")
            || object.starts_with("<agent-message") || object.starts_with("<task-notification")
            || e.detail.starts_with("Another Claude session sent ")) {
            half.kind = NodeKind::Told;
            half.name = "message";
            // Cut off within its first tag, so the words come with the record.
            if (object.starts_with('<'))
                object.clear();
        }
    } else if (e.event == "SessionStart") {
        if (e.detail == "compact") {
            takeCompacted(book, e, id);
            return;
        }
        turns();
        half.kind = NodeKind::Starts;
        half.name = "started";
        object    = e.detail;
    } else if (e.event == "Stop") {
        turns();
        half.kind = NodeKind::TurnEnds;
        half.name = "turn ends";
    } else if (e.event == "Notification" || e.event == "TeammateIdle") {
        half.kind = NodeKind::Notice;
        half.name = e.event == "Notification" ? "notice" : "idle";
        object    = e.detail;
    } else if (e.event == "PermissionRequest") {
        half.kind = NodeKind::Permission;
        half.name = "permission";
        object    = e.tool.empty() ? e.detail : nameOfTool(e.tool);
    } else if (e.event == "PreCompact") {
        half.kind = NodeKind::Compaction;
        half.name = "compaction";
        object    = e.detail;
    } else if (e.event == "Elicitation") {
        half.kind = NodeKind::Elicit;
        half.name = "asks";
        object    = e.tool.empty() ? e.detail : e.tool;
    } else if (e.event == "ConfigChange") {
        half.kind = NodeKind::Config;
        half.name = "config";
        object    = e.detail.substr(e.detail.find_last_of("/\\") + 1);
    } else {
        half.name = e.event;
        object    = e.detail;
    }
    half.said = cleanText(object);

    if (NodeEntry* const other = otherHalf(book, half)) {
        other->fromLog = true;
        other->ids.push_back(id);
        book.byId[id] = other;
        return;
    }

    NodeEntry& node = addNode(book, e.sessionId, id, half.kind, e.tsMs);
    node.agent      = e.agentId;
    node.fromLog    = true;
    node.call       = call;
    node.loose      = half.loose;
    node.n.name     = words(half.name);
    node.n.object   = TextMaker::make(half.said);
    node.said       = std::move(half.said);
    if (half.kind == NodeKind::Compaction)
        node.n.outcome = Outcome::Running;
    if (!call)
        return;
    node.n.key     = keyOf("call:" + id);
    node.n.outcome = Outcome::Running;
    if (const auto task = book.tasks.find(id); task != book.tasks.end()) {
        takeTask(book, node, task->second);
        book.tasks.erase(task);
    }
}

void SceneKeeper::takeRecord(NodeBook& book, const Reading::Records& from, const Record& record)
{
    if (record.id.empty())
        return;
    // Only these: what the transcript has before such a record is over by then, while a
    // prompt in the log may have been typed into a turn that goes on.
    if (record.kind == NodeKind::Prompt || record.kind == NodeKind::TurnEnds || record.kind == NodeKind::Interrupt) {
        std::int64_t& last = book.turns[from.agent];
        last               = std::max(last, record.atMs);
    }

    NodeEntry* e = nullptr;
    if (const auto at = book.byId.find(record.id); at != book.byId.end()) {
        e = at->second;
    } else {
        if (record.atMs <= now_ - kHourMs)
            return;
        Half half;
        half.agent = from.agent;
        half.kind  = record.kind;
        half.name  = record.name;
        half.said  = record.object;
        half.atMs  = record.atMs;
        half.call  = record.kind <= NodeKind::Tool && record.outcome != Outcome::None;
        e          = otherHalf(book, half);
        if (e) {
            e->ids.push_back(record.id);
            book.byId[record.id] = e;
        } else {
            e        = &addNode(book, from.session, record.id, record.kind, record.atMs);
            e->agent = from.agent;
            e->call  = half.call;
            e->said  = record.object;
            if (e->call) {
                // A forked session has the calls of the other one in its transcript.
                const bool copied = std::any_of(books_.begin(), books_.end(), [&](const auto& other) {
                    return &other.second != &book && other.second.byId.contains(record.id);
                });
                if (!copied)
                    e->n.key = keyOf("call:" + record.id);
                e->n.outcome = Outcome::Running;
            }
        }
        if (const auto task = book.tasks.find(record.id); task != book.tasks.end()) {
            takeTask(book, *e, task->second);
            book.tasks.erase(task);
        }
    }
    e->fromRecord = true;

    // A title that is there does not change by a letter when the record comes, but for
    // what the log cannot know: how long a turn was, or what the task with a number is.
    Node&      n    = e->n;
    const bool keep = e->fromLog
                   && ((e->call && record.kind != NodeKind::Tasks) || record.kind == NodeKind::Prompt);
    const auto say  = [keep](Text& text, const std::string& now) {
        if (!now.empty() && now != text.str() && (!keep || text.empty()))
            text = words(now);
    };
    say(n.name, record.name);
    say(n.object, record.object);
    if (e->task.empty() || saysWork(record.kind))
        n.kind = record.kind;

    if (e->call) {
        if (!ended(e->result))
            e->result = record.outcome;
        if (ended(record.outcome)) {
            if (record.endMs > 0)
                e->returnedMs = std::min(record.endMs, now_);
            else if (e->returnedMs == 0)
                e->returnedMs = now_;
        }
    } else if (record.kind == NodeKind::Compaction) {
        if (record.outcome != Outcome::Running && n.endMs == 0)
            setOutcome(*e, Outcome::Done, record.endMs > 0 ? record.endMs : record.atMs);
    } else {
        n.outcome = record.outcome;
        n.endMs   = record.endMs;
    }
}

// A shell can run for longer than an hour, and then its call is no longer read.
void SceneKeeper::takeOldTasks()
{
    for (const WorkEntry& w : work_) {
        if (w.w.kind == WorkKind::Tool || w.w.life.goneMs != 0)
            continue;
        const auto call = opened_.find(w.session + "/" + w.id);
        if (call == opened_.end() || call->second.atMs > now_ - kHourMs)
            continue;
        const std::string id   = "task/" + w.id;
        NodeBook&         book = books_[w.session];
        if (book.byId.contains(id))
            continue;
        NodeEntry& e = addNode(book, w.session, id, w.w.kind == WorkKind::Monitor ? NodeKind::Monitor : NodeKind::Background,
                               call->second.atMs);
        e.agent      = w.agent;
        e.fromLog    = true;
        e.call       = true;
        e.told       = true;
        e.task       = w.id;
        e.returnedMs = call->second.atMs;
        e.n.name     = w.w.tool;
        e.n.object   = words(objectOfTool(call->second.tool, w.w.label.str()));
    }
}

// What became of the calls, by all that is known now.
void SceneKeeper::settle(NodeBook& book, const SessionEntry& s)
{
    const bool here  = s.s.life.goneMs == 0;
    const bool works = here && (s.s.state == State::Working || s.s.state == State::NeedsYou || s.flipMs != 0);

    const auto turnedAfter = [&](const NodeEntry& e) {
        const auto at = book.turns.find(e.agent);
        return at != book.turns.end() && at->second >= e.n.atMs;
    };
    const auto runs = [&](const NodeEntry& e) {
        if (turnedAfter(e))
            return false;
        if (e.agent.empty())
            return works;
        const auto* a = findIn(agents_, [&](const AgentEntry& x) { return x.session == s.id && x.id == e.agent; });
        return a && a->a.running && a->a.life.goneMs == 0;
    };

    for (const auto& entry : book.nodes) {
        NodeEntry& e = *entry;
        if (e.n.kind == NodeKind::Compaction) {
            if (e.n.outcome == Outcome::Running && (!here || turnedAfter(e) || now_ - e.n.atMs >= kCompactMs))
                setOutcome(e, Outcome::Unknown, 0);
            continue;
        }
        if (!e.call)
            continue;

        if (ended(e.result) && !e.told) {
            e.told = true;
            if (seenFor(e.returnedMs) != 0)
                tell(EventKind::ResultArrives, e.returnedMs, s.id, e.n.key, e.agent);
        }

        if (e.result == Outcome::Failed) {
            setOutcome(e, Outcome::Failed, e.returnedMs);
            continue;
        }
        if (saysWork(e.n.kind) && e.returnedMs != 0) {
            const WorkEntry* w = e.task.empty() ? nullptr : findIn(work_, [&](const WorkEntry& x) {
                return x.w.kind != WorkKind::Tool && x.session == s.id && x.id == e.task;
            });
            if (w && w->w.life.goneMs == 0) {
                e.worked = true;
                setOutcome(e, Outcome::Running, 0);
            } else if (e.worked) {
                setOutcome(e, Outcome::Done, w && w->endedMs != 0 ? w->endedMs : now_);
            } else if (here && now_ - e.returnedMs < kTaskMs) {
                setOutcome(e, Outcome::Running, 0);
            } else {
                setOutcome(e, Outcome::Done, e.returnedMs);
            }
            continue;
        }
        if (e.result == Outcome::Done)
            setOutcome(e, Outcome::Done, e.returnedMs);
        else
            setOutcome(e, e.result != Outcome::Unknown && runs(e) ? Outcome::Running : Outcome::Unknown, 0);
    }
}

// Whether the scene has it: for its hour, and a shell for as long as it runs.
bool SceneKeeper::shown(const NodeEntry& e) const
{
    if (e.n.atMs > now_ - kHourMs)
        return true;
    if (!e.worked)
        return false;
    return e.n.outcome == Outcome::Running || (e.n.endSeenMs != 0 && now_ - e.n.endSeenMs < kExitMs);
}

void SceneKeeper::dropOldNodes()
{
    // An entry outlives its hour out of sight, or the half that comes late, or is
    // dated a moment later, would be taken for something new.
    const std::int64_t limit = now_ - kHourMs - 2 * kCompactMs;
    for (auto book = books_.begin(); book != books_.end();) {
        NodeBook& b = book->second;
        if (!b.nodes.empty() && b.nodes.front()->n.atMs <= limit) {
            std::erase_if(b.nodes, [&](const auto& e) {
                if (e->n.atMs > limit || shown(*e))
                    return false;
                for (const std::string& id : e->ids)
                    b.byId.erase(id);
                return true;
            });
        }
        std::erase_if(b.tasks, [&](const auto& t) { return t.second.atMs <= limit; });
        book = b.nodes.empty() && b.tasks.empty() ? books_.erase(book) : std::next(book);
    }
}

void SceneKeeper::takeMessages(const Reading& r)
{
    const auto known = [&r](const std::string& id) {
        const auto at = r.sends.find(id);
        return at == r.sends.end() ? Send{} : at->second;
    };

    for (auto it = charging_.begin(); it != charging_.end();) {
        const std::string& id   = it->first;
        Charge&            c    = it->second;
        const Send         send = known(id);
        const Key          key  = keyOf("message:" + id);

        if (send.way == Send::Way::Other || now_ - c.atMs > kSendMs) {
            // Not a message between two sessions after all.
            if (send.way == Send::Way::Other)
                std::erase_if(events_, [key](const EventEntry& e) {
                    return e.e.kind == EventKind::MessageCharges && e.e.subject == key;
                });
            it = charging_.erase(it);
            continue;
        }
        if (!c.told) {
            c.told = true;
            tell(EventKind::MessageCharges, c.atMs, c.session, key, c.agent);
        }
        if (send.way == Send::Way::Failed) {
            tell(EventKind::MessageFails, send.atMs > 0 ? std::min(send.atMs, now_) : now_, c.session, key, c.agent);
            it = charging_.erase(it);
            continue;
        }
        ++it;
    }

    for (const gui::AgentMessage& m : r.messages) {
        if (m.from == m.to || findIn(messages_, [&](const MessageEntry& x) { return x.id == m.id; }))
            continue;
        MessageEntry e;
        e.id     = m.id;
        e.from   = m.from;
        e.to     = m.to;
        e.m.key  = keyOf("message:" + m.id);
        e.m.atMs = std::min(m.atMs, now_);
        if (here(m.from) && here(m.to) && e.m.atMs >= quietMs_) {
            e.m.seenMs = seenNow();
            const auto        charge = charging_.find(m.id);
            const std::string agent  = charge == charging_.end() ? std::string() : charge->second.agent;
            tell(EventKind::MessageLaunches, e.m.atMs, m.from, e.m.key, agent, m.to);
            tell(EventKind::MessageLands, e.m.atMs + kFlyMs, m.from, e.m.key, agent, m.to);
        }
        charging_.erase(m.id);
        e.missed = started_ && (!seen_ || e.m.atMs < quietMs_) && e.m.atMs >= firstMs_;

        const auto at = std::upper_bound(messages_.begin(), messages_.end(), e.m.atMs,
                                         [](std::int64_t ms, const MessageEntry& x) { return ms < x.m.atMs; });
        messages_.insert(at, std::move(e));
    }
    for (MessageEntry& e : messages_) {
        if (e.m.words.empty())
            e.m.words = words(known(e.id).words);
    }
    planPast(r.watched);
}

// Gives the missed messages their turns. One that is confirmed late changes the
// turns of those that wait, so that they stay in the order of time.
void SceneKeeper::planPast(bool watched)
{
    if (!watched) {
        // One that had not landed when the picture went was not seen either.
        for (MessageEntry& e : messages_) {
            if (e.m.seenMs == 0 || now_ >= e.m.seenMs + kFlyMs)
                continue;
            e.missed   = true;
            e.m.past   = false;
            e.m.seenMs = 0;
        }
        return;
    }
    if (std::none_of(messages_.begin(), messages_.end(), [](const MessageEntry& e) { return e.missed; }))
        return;

    std::int64_t               next  = now_ + kPastWaitMs;
    std::size_t                flown = 0;   // since the return
    std::vector<MessageEntry*> waiting;
    for (MessageEntry& e : messages_) {
        if (e.m.past && e.m.seenMs >= quietMs_ && e.m.seenMs <= now_) {
            ++flown;
            next = std::max(next, e.m.seenMs + kPastGapMs);
        } else if (e.missed || (e.m.past && e.m.seenMs > now_)) {
            e.missed   = false;
            e.m.past   = false;
            e.m.seenMs = 0;
            if (here(e.from) && here(e.to))
                waiting.push_back(&e);
        }
    }

    const std::size_t room = kPastMost - std::min(flown, kPastMost);
    for (std::size_t i = waiting.size() - std::min(waiting.size(), room); i < waiting.size(); ++i) {
        Message& m = waiting[i]->m;
        if (next + kPastGapMs >= m.atMs + kHourMs)
            continue;   // its hour ends before its turn does
        m.past   = true;
        m.seenMs = next;
        next += kPastGapMs;
    }
}

void SceneKeeper::dropOld()
{
    const auto over = [this](const Life& life) {
        return life.goneMs != 0 && (!seen_ || now_ - life.goneMs >= kExitMs);
    };

    std::set<std::string> left;
    for (const SessionEntry& e : sessions_) {
        if (over(e.s.life))
            left.insert(e.id);
    }
    for (const std::string& id : left)
        books_.erase(id);
    std::erase_if(sessions_, [&](const SessionEntry& e) { return left.contains(e.id); });
    std::erase_if(agents_, [&](const AgentEntry& e) { return left.contains(e.session) || over(e.a.life); });
    std::erase_if(work_, [&](const WorkEntry& e) { return left.contains(e.session) || over(e.w.life); });
    std::erase_if(tasks_, [&](const TasksEntry& e) { return left.contains(e.session) || over(e.t.life); });

    const std::int64_t hour = now_ - kHourMs;
    while (!calls_.empty() && calls_.front().c.atMs <= hour) {
        knownCalls_.erase(calls_.front().id);
        calls_.erase(calls_.begin());
    }
    std::erase_if(messages_, [&](const MessageEntry& e) { return e.m.atMs <= hour; });
    std::erase_if(events_, [&](const EventEntry& e) { return now_ - e.e.atMs > kEventMs; });
    std::erase_if(ended_, [&](const auto& e) { return now_ - e.second > kEndedMs; });
}

void SceneKeeper::findNextChange()
{
    std::int64_t next = 0;
    const auto   at   = [&](std::int64_t ms) {
        ms = std::max(ms, now_ + 1);
        if (next == 0 || ms < next)
            next = ms;
    };

    for (const SessionEntry& e : sessions_) {
        if (e.s.life.goneMs != 0)
            at(e.s.life.goneMs + kExitMs);
        else if (e.missingMs != 0)
            at(e.missingMs + kMissingMs);
        else if (e.wakingMs != 0)
            at(e.wakingMs + gui::kWakeMs);
        else if (e.flipMs != 0)
            at(e.flipMs + kFlipMs);
    }
    for (const AgentEntry& e : agents_) {
        if (e.a.life.goneMs != 0)
            at(e.a.life.goneMs + kExitMs);
    }
    for (const WorkEntry& e : work_) {
        if (e.w.life.goneMs != 0)
            at(e.w.life.goneMs + kExitMs);
        else if (e.w.kind == WorkKind::Tool)
            at(e.w.startedMs + kToolMs);
        else if (e.endsMs != 0)
            at(e.endsMs);
    }
    for (const TasksEntry& e : tasks_) {
        if (e.t.life.goneMs != 0)
            at(e.t.life.goneMs + kExitMs);
    }
    // Nobody has to wake up for a node whose hour is over: a scene is made every few
    // seconds anyway. A shell that never came to the board has nothing else that ends it.
    for (const SessionEntry& s : sessions_) {
        const auto book = books_.find(s.id);
        if (book == books_.end() || s.s.life.goneMs != 0)
            continue;
        const auto& nodes = book->second.nodes;
        for (auto n = nodes.rbegin(); n != nodes.rend(); ++n) {
            const NodeEntry& e = **n;
            if (saysWork(e.n.kind) && !e.worked && e.returnedMs != 0 && e.n.outcome == Outcome::Running)
                at(e.returnedMs + kTaskMs);
        }
    }
    nextMs_ = next;
}

// ---------------------------------------------------------------------- build

Scene SceneKeeper::build(const Reading& r) const
{
    Scene out;
    out.madeMs        = now_;
    out.quietBeforeMs = quietMs_;

    Index      sessions, alive, agents, shells;
    const auto indexIn = [](const Index& index, const std::string& id) {
        const auto at = index.find(id);
        return at == index.end() ? -1 : at->second;
    };

    for (const SessionEntry& e : sessions_) {
        const int i = static_cast<int>(out.sessions.size());
        sessions.emplace(e.id, i);
        if (e.s.life.goneMs == 0)
            alive.emplace(e.id, i);
        out.sessions.push_back(e.s);
    }

    for (const AgentEntry& e : agents_) {
        const int at = indexIn(sessions, e.session);
        if (at < 0)
            continue;
        agents.emplace(e.session + "/" + e.id, static_cast<int>(out.agents.size()));
        out.agents.push_back(e.a);
        out.agents.back().session = at;
    }
    const auto agentAt = [&](const std::string& session, const std::string& agent) {
        return agent.empty() ? -1 : indexIn(agents, session + "/" + agent);
    };
    for (const AgentEntry& e : agents_) {
        const int self = agentAt(e.session, e.id);
        const int up   = agentAt(e.session, e.parent);
        if (self < 0 || up < 0)
            continue;
        // The files are not ours. A circle in them would hang whoever walks up.
        int above = up;
        while (above >= 0 && above != self)
            above = out.agents[static_cast<std::size_t>(above)].parent;
        if (above != self)
            out.agents[static_cast<std::size_t>(self)].parent = up;
    }

    for (const WorkEntry& e : work_) {
        const int at = indexIn(sessions, e.session);
        if (at < 0)
            continue;
        if (e.w.kind != WorkKind::Tool && e.w.life.goneMs == 0)
            shells.emplace(e.session + "/" + e.id, static_cast<int>(out.work.size()));
        out.work.push_back(e.w);
        out.work.back().session = at;
        out.work.back().agent   = agentAt(e.session, e.agent);
    }
    for (const TasksEntry& e : tasks_) {
        const int at = indexIn(sessions, e.session);
        if (at < 0)
            continue;
        out.tasks.push_back(e.t);
        out.tasks.back().session = at;
    }

    out.calls.reserve(calls_.size());
    for (const CallEntry& e : calls_) {
        out.calls.push_back(e.c);
        Call& c   = out.calls.back();
        c.session = indexIn(alive, e.session);
        if (c.session < 0)
            continue;
        Session& s   = out.sessions[static_cast<std::size_t>(c.session)];
        s.lastCallMs = e.c.atMs;
        s.calls.push_back(e.c.atMs);

        const int agent = agentAt(e.session, e.agent);
        if (agent >= 0 && out.agents[static_cast<std::size_t>(agent)].life.goneMs == 0) {
            c.agent = agent;
            out.agents[static_cast<std::size_t>(agent)].lastCallMs = e.c.atMs;
        }
    }

    for (const MessageEntry& e : messages_) {
        const int from = indexIn(alive, e.from);
        const int to   = indexIn(alive, e.to);
        if (from < 0 || to < 0)
            continue;
        out.messages.push_back(e.m);
        out.messages.back().from = from;
        out.messages.back().to   = to;
        if (e.m.past)
            out.messages.back().words = pastWords(e.m.atMs, e.m.words);
    }

    for (const gui::ConflictEdge& e : r.conflicts) {
        const int a = indexIn(alive, e.a);
        const int b = indexIn(alive, e.b);
        if (a < 0 || b < 0 || a == b)
            continue;
        const bool file = e.kind == gui::ConflictKind::Collision;
        out.conflicts.push_back({a, b, file, words(file ? e.name : e.tree)});
    }

    for (const EventEntry& e : events_) {
        const bool flies = e.e.kind == EventKind::MessageLaunches || e.e.kind == EventKind::MessageLands;
        Event      event = e.e;
        event.session    = indexIn(flies ? alive : sessions, e.session);
        event.agent      = agentAt(e.session, e.agent);
        event.to         = flies ? indexIn(alive, e.to) : -1;
        if (event.session >= 0 && (!flies || event.to >= 0))
            out.events.push_back(event);
    }
    std::stable_sort(out.events.begin(), out.events.end(),
                     [](const Event& a, const Event& b) { return a.atMs < b.atMs; });
    buildNodes(out, sessions, agents, shells);
    return out;
}

void SceneKeeper::buildNodes(Scene& out, const Index& sessions, const Index& agents, const Index& shells) const
{
    struct Ref {
        const NodeEntry* e;
        std::int64_t     atMs;
        int              session, agent, work;
    };
    std::vector<Ref> refs;
    for (const auto& [id, book] : books_) {
        const auto at = sessions.find(id);
        if (at == sessions.end())
            continue;

        const std::size_t first = refs.size();
        std::string       lastAgent;
        int               agent = -1;
        for (const auto& entry : book.nodes) {
            const NodeEntry& e = *entry;
            if (!shown(e))
                continue;
            // Calls of one subagent come in rows.
            if (e.agent != lastAgent) {
                lastAgent        = e.agent;
                const auto found = lastAgent.empty() ? agents.end() : agents.find(id + "/" + lastAgent);
                agent            = found == agents.end() ? -1 : found->second;
            }
            int work = -1;
            if (e.worked && e.n.outcome == Outcome::Running) {
                if (const auto shell = shells.find(id + "/" + e.task); shell != shells.end())
                    work = shell->second;
            }
            refs.push_back({&e, e.n.atMs, at->second, agent, work});
        }

        const std::size_t count = refs.size() - first;
        if (count <= kMostNodes)
            continue;
        std::size_t over = count - kMostNodes;
        const auto  from = refs.begin() + static_cast<std::ptrdiff_t>(first);
        refs.erase(std::remove_if(from, refs.end(), [&over](const Ref& ref) {
            if (over == 0 || ref.e->n.outcome == Outcome::Running)
                return false;
            --over;
            return true;
        }), refs.end());
        // More at work than there is room for.
        if (over > 0) {
            const auto rest = refs.begin() + static_cast<std::ptrdiff_t>(first);
            refs.erase(rest, rest + static_cast<std::ptrdiff_t>(over));
        }
    }
    std::stable_sort(refs.begin(), refs.end(), [](const Ref& a, const Ref& b) { return a.atMs < b.atMs; });

    out.nodes.reserve(refs.size());
    for (const Ref& ref : refs) {
        out.nodes.push_back(ref.e->n);
        out.nodes.back().session = ref.session;
        out.nodes.back().agent   = ref.agent;
        out.nodes.back().work    = ref.work;
    }
}

// ---------------------------------------------------------------- fingerprint

namespace {

class Print {
public:
    template <class T>
        requires(std::is_arithmetic_v<T> || std::is_enum_v<T>)
    void operator()(T value)
    {
        char bytes[sizeof(T)];
        std::memcpy(bytes, &value, sizeof(T));
        add(bytes, sizeof(T));
    }
    void operator()(const Text& t)
    {
        (*this)(t.str().size());
        add(t.str().data(), t.str().size());
    }
    void operator()(const Life& l) { all(l.bornMs, l.goneMs); }
    void operator()(const Row& r) { all(r.text, r.tone, r.atMs); }
    void operator()(const Todo& t) { all(t.text, t.state, t.depth); }
    void operator()(const Session& s)
    {
        all(s.key, s.name, s.folder, s.activity, s.prompt, s.attention, s.awaits, s.state, s.before, s.stateMs,
            s.background, s.context, s.contextTokens, s.lastMs, s.rows, s.calls, s.lastCallMs, s.life);
    }
    void operator()(const Agent& a)
    {
        all(a.key, a.session, a.parent, a.type, a.task, a.running, a.failed, a.rows, a.lastCallMs, a.life);
    }
    void operator()(const Work& w)
    {
        all(w.key, w.kind, w.session, w.agent, w.tool, w.label, w.startedMs, w.rows, w.life);
    }
    void operator()(const TaskList& t) { all(t.key, t.session, t.done, t.items, t.life); }
    void operator()(const Call& c) { all(c.atMs, c.session, c.agent, c.who, c.tool, c.text, c.seenMs); }
    void operator()(const Message& m) { all(m.key, m.atMs, m.from, m.to, m.words, m.seenMs, m.past); }
    void operator()(const Conflict& c) { all(c.a, c.b, c.sameFile, c.name); }
    void operator()(const Event& e) { all(e.kind, e.atMs, e.session, e.agent, e.to, e.subject, e.seenMs); }
    // There are thousands of them, so eight bytes at a time.
    void operator()(const Node& n)
    {
        const auto two = [](int a, int b) {
            return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a)) << 32) | static_cast<std::uint32_t>(b);
        };
        mix(n.key);
        mix(two(static_cast<int>(n.kind), static_cast<int>(n.outcome)));
        mix(two(n.session, n.agent));
        mix(static_cast<std::uint64_t>(n.work));
        mix(static_cast<std::uint64_t>(n.atMs));
        mix(static_cast<std::uint64_t>(n.endMs));
        mix(static_cast<std::uint64_t>(n.seenMs));
        mix(static_cast<std::uint64_t>(n.endSeenMs));
        mix(n.name.str());
        mix(n.object.str());
    }

    template <class T>
    void operator()(const std::vector<T>& list)
    {
        (*this)(list.size());
        for (const T& item : list)
            (*this)(item);
    }

    template <class... T>
    void all(const T&... values)
    {
        ((*this)(values), ...);
    }

    std::uint64_t value() const { return h_; }

private:
    void mix(std::uint64_t value)
    {
        h_ = (h_ ^ value) * 0x9E3779B97F4A7C15ULL;
        h_ ^= h_ >> 32;
    }
    void mix(const std::string& s)
    {
        mix(s.size());
        for (std::size_t i = 0; i < s.size(); i += sizeof(std::uint64_t)) {
            std::uint64_t part = 0;
            std::memcpy(&part, s.data() + i, std::min(sizeof part, s.size() - i));
            mix(part);
        }
    }
    void add(const char* bytes, std::size_t count)
    {
        for (std::size_t i = 0; i < count; ++i) {
            h_ ^= static_cast<unsigned char>(bytes[i]);
            h_ *= 1099511628211ULL;
        }
    }

    std::uint64_t h_ = 1469598103934665603ULL;
};

} // namespace

std::uint64_t fingerprint(const Scene& s)
{
    Print print;
    print.all(s.sessions, s.agents, s.work, s.tasks, s.calls, s.messages, s.conflicts, s.nodes, s.events);
    return print.value();
}

} // namespace cx::wet
