#pragma once

#include "agent_board.h"

#include <QObject>
#include <QString>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cx::gui {

// Turns successive boards into edges: the moment a session enters NEEDS YOU.
//
// The board says which sessions are waiting now. What the window wants to act
// on is which ones started waiting since the last board, once, so a session
// that sits on a prompt for an hour raises one alert and not one per rebuild.
// A session leaving the column and coming back is a new wait and counts again.
//
// A session that waits on its own background work is not waiting here. When that
// work ends the session is woken, and a board built just before it stirs can show
// it as waiting for input. The board itself holds that back where something says
// when the work ended; here is the rest. Such a wait counts once it has lasted for
// kWakeMs. A
// question is reported at once, whatever came before it.
//
// The first board is taken as a baseline and raises nothing. Opening the
// viewer onto three sessions that have been waiting since lunch is not news,
// and a burst of alerts at launch would teach the user to ignore them.
class AttentionWatch : public QObject {
    Q_OBJECT

public:
    struct Waiting {
        std::string sessionId;
        QString     name;
    };

    explicit AttentionWatch(QObject* parent = nullptr);

    // `nowMs` zero is the time of the call.
    void setBoard(const AgentList& board, std::int64_t nowMs = 0);


signals:
    void startedWaiting(const std::vector<cx::gui::AttentionWatch::Waiting>& sessions);

private:
    std::unordered_set<std::string> waiting_;
    std::unordered_set<std::string> awaiting_;   // on their own work, as of the last board

    // Sessions whose work has just ended, and since when they look idle.
    std::unordered_map<std::string, std::int64_t> waking_;
    bool                            seeded_ = false;
};

} // namespace cx::gui
