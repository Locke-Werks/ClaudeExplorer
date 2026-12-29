#include "board_watcher.h"

#include <utility>

namespace cx::gui {
namespace {

BoardWatch::Options viewerOptions()
{
    BoardWatch::Options options;
    options.eventLog = eventLogPath();
    return options;
}

} // namespace

BoardWatcher::BoardWatcher(QObject* parent)
    : QObject(parent),
      watch_(viewerOptions(), [this](BoardWatch::Update&& update) { post(std::move(update)); })
{
}

BoardWatcher::~BoardWatcher()
{
    shutdown();
}

void BoardWatcher::start()
{
    watch_.start();
}

void BoardWatcher::shutdown()
{
    watch_.shutdown();
}

// On the worker. Emitted from inside the posted lambdas, so the signals run on
// the GUI thread as direct calls and no list crosses as a queued argument.
void BoardWatcher::post(BoardWatch::Update&& update)
{
    QMetaObject::invokeMethod(
        this, [this, board = std::move(update.board)] { emit boardReady(board); },
        Qt::QueuedConnection);

    if (!update.messages.empty()) {
        QMetaObject::invokeMethod(
            this, [this, messages = std::move(update.messages)] { emit messagesSent(messages); },
            Qt::QueuedConnection);
    }

    if (!update.calls.empty()) {
        QMetaObject::invokeMethod(
            this, [this, calls = std::move(update.calls)] { emit toolCallsLogged(calls); },
            Qt::QueuedConnection);
    }
}

} // namespace cx::gui
