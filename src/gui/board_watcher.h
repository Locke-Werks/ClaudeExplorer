#pragma once

#include "agent_board.h"
#include "agent_message.h"
#include "board_watch.h"

#include <QObject>

#include <vector>

// BoardWatch for the viewer: what it finds, as signals on the GUI thread.
//
// One rebuild reads a dozen directories and parses everything in them, which is
// the whole reason it is not on the GUI thread: a canvas that stuttered every
// five seconds while it stat'd a temp tree would be worse than no canvas.
namespace cx::gui {

class BoardWatcher : public QObject {
    Q_OBJECT

public:
    explicit BoardWatcher(QObject* parent = nullptr);
    ~BoardWatcher() override;

    // Starts the worker, or restarts it. Safe to call on a running watcher.
    void start();

    // Signals the worker and joins it. Called by the destructor, so nothing can
    // post after teardown has begun.
    void shutdown();

signals:
    // Emitted on the GUI thread. By reference on purpose: the list is moved
    // into the posted lambda and emitted from inside it, so it never crosses
    // the thread boundary as a copied queued argument.
    void boardReady(const cx::gui::AgentList& board);

    // Tool calls the hook logged since the last emission, oldest first. Only
    // calls made after the watcher started.
    void toolCallsLogged(const std::vector<cx::gui::LoggedCall>& calls);

    // Messages delivered since the last emission, oldest first. After the
    // boardReady of the same rebuild, so both ends are known by then.
    void messagesSent(const std::vector<cx::gui::AgentMessage>& messages);

private:
    void post(BoardWatch::Update&& update);

    BoardWatch watch_;
};

} // namespace cx::gui
