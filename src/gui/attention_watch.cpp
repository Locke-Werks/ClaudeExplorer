#include "attention_watch.h"

#include <QDateTime>

#include <utility>

namespace cx::gui {

AttentionWatch::AttentionWatch(QObject* parent)
    : QObject(parent)
{
}

void AttentionWatch::setBoard(const AgentList& board, std::int64_t nowMs)
{
    if (nowMs == 0)
        nowMs = QDateTime::currentMSecsSinceEpoch();

    std::unordered_set<std::string>               now, awaiting;
    std::unordered_map<std::string, std::int64_t> waking;
    std::vector<Waiting>            fresh;

    for (const AgentCard& c : board) {
        if (c.column == AgentColumn::Awaiting)
            awaiting.insert(c.sessionId);
        if (c.column != AgentColumn::NeedsYou)
            continue;
        if (c.idleNotice) {
            const auto         held  = waking_.find(c.sessionId);
            const std::int64_t since = held != waking_.end()             ? held->second
                                       : awaiting_.contains(c.sessionId) ? nowMs
                                                                         : 0;
            if (since > 0 && nowMs - since < kWakeMs) {
                waking.emplace(c.sessionId, since);
                continue;
            }
        }
        now.insert(c.sessionId);
        if (seeded_ && !waiting_.contains(c.sessionId))
            fresh.push_back({c.sessionId, QString::fromStdString(c.name)});
    }

    // Replaced wholesale rather than merged, so a session that stopped waiting
    // drops out and its next wait is an edge again.
    waiting_  = std::move(now);
    awaiting_ = std::move(awaiting);
    waking_   = std::move(waking);
    seeded_   = true;

    if (!fresh.empty())
        emit startedWaiting(fresh);
}

} // namespace cx::gui
