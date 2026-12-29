#pragma once

#include "agent_board.h"
#include "agent_message.h"
#include "conflict_edges.h"
#include "node_graph.h"

#include <QElapsedTimer>
#include <QPixmap>
#include <QString>
#include <QWidget>

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

class QHideEvent;
class QPaintEvent;
class QResizeEvent;
class QShowEvent;
class QTimer;

// Every live Claude Code session on this machine, as a graph that settles.
//
// A view and nothing else: no panning, no zoom, no selection, no menu. The
// camera fits whatever is on the canvas, work pops in when it starts and pops
// out when it ends, and everything else slides out of the way.
//
// It owns no source. ExplorerWindow's BoardWatcher feeds it, and it keeps no
// copy of the list it is given.
//
// The frame loop runs only while there is something to animate and stops again
// as soon as the graph has settled, which is what the timer rules are about. A
// still picture must cost nothing: this is a window people leave open on a
// second monitor for days.
namespace cx::gui {

class NodeExplorerPanel : public QWidget {
    Q_OBJECT

public:
    explicit NodeExplorerPanel(QWidget* parent = nullptr);

    // The latest board, from ExplorerWindow's BoardWatcher. Taken by reference
    // and folded straight into nodes: nothing here keeps a copy of the list.
    void setBoard(const AgentList& board);

    // Whether the key is drawn. On by default, because nobody is born knowing
    // that a broken square with a ~ in it is an armed monitor, and there is no
    // menu to go looking in.
    bool legendVisible() const { return legend_; }
    void setLegendVisible(bool on);

    // Whether shells, monitors and subagents draw a terminal pane of their
    // recent output instead of a one-line label. On by default.
    bool terminalsVisible() const { return terminals_; }
    void setTerminalsVisible(bool on);

    // Tool calls the hook just logged, oldest first, for the list in the top
    // left. Dropped rather than queued while the canvas is hidden, so showing
    // it again does not replay a backlog.
    void addToolCalls(const std::vector<LoggedCall>& calls);

    // One expanding red ring off a session's disc, for the moment it starts
    // waiting. Nothing happens if the session is not on the canvas.
    void ripple(const std::string& sessionId);

    // One green dot for each message, from the sender's disc to the receiver's,
    // once. Dropped while the canvas is hidden, like the tool calls. One whose
    // ends are not both on the canvas shows nothing.
    void showMessages(const std::vector<AgentMessage>& messages);

    // Messages on their way or waiting for their turn. Zero on a still canvas.
    std::size_t messagesInFlight() const { return flights_.size(); }

    // A line of text in the notice style that holds briefly and fades.
    void flash(const QString& text);

signals:
    // "3 sessions  2 runs  5 agents", for the window title.
    void countsChanged(QString summary);

protected:
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void onTick();
    void wake();
    void warm();
    void publishCounts();

    // Measure every node's text in pixels and hand the sizes to the graph,
    // which keeps other nodes out from under it. Runs when a board lands or a
    // pane is switched, never per frame. Returns whether a box moved enough to
    // matter.
    bool measureText();

    void drawLinks(QPainter& p) const;
    void drawNode(QPainter& p, const Node& n) const;
    void drawLabel(QPainter& p, const Node& n) const;

    // The session's task list, as a column of rows beside its node. Its own
    // function rather than a branch of drawLabel because it lays out rows, a
    // mark column and an indent, none of which a label has.
    void drawTaskBlock(QPainter& p, const Node& n) const;
    void drawNotice(QPainter& p, const QString& text) const;

    // A miniature terminal beside the node: a title bar carrying the label and
    // the node's last few lines underneath. Stands in for drawLabel on any node
    // with lines to show.
    void drawTerminal(QPainter& p, const Node& n) const;
    bool hasTerminal(const Node& n) const;

    // The overlay. Painted onto the canvas rather than put in a status bar, so
    // windowed and fullscreen are the same picture.
    void drawCounts(QPainter& p) const;
    void drawLegend(QPainter& p) const;
    void drawToolLog(QPainter& p) const;
    void onLogTick();

    // Ripples and the flash, painted after everything else. Their own timer so
    // they neither wake the physics nor depend on it, and it stops the frame
    // they are all gone.
    void drawEffects(QPainter& p) const;
    void onFxTick();
    void startFx();

    // The path of each message, under the discs. Its dot is drawEffects' job.
    void drawMessagePaths(QPainter& p) const;

    struct Flight {
        std::string from, to;
        qint64      bornMs = 0;   // on fxClock_; ahead of it while it waits
    };
    struct Ripple {
        std::string sessionId;
        qint64      bornMs = 0;   // on fxClock_
    };
    // The run rings' own frames: a sweep on a running segment and the ease of
    // one filling. Kept off the physics timer for the same reason as the log,
    // and at half its rate, since nothing in a ring moves fast.
    void onRingTick();
    void kickRings();
    void drawRunCount(QPainter& p, const Node& n, const QPointF& c, qreal r) const;
    // Edges between sessions working in the same tree. Kept apart from the
    // node graph's own links because they join two clusters rather than a
    // parent and child, and they fade on their own clock: an edge can expire
    // with both sessions still running.
    bool updateConflicts(const AgentList& board);
    void onConflictTick();
    void drawConflicts(QPainter& p) const;
    void drawConflictLabels(QPainter& p) const;
    // The slow repaint for a stalled session breathing or a ghost fading.
    void onSlowTick();
    void syncSlow();

    // One line of the tool log. `y` glides toward the line's slot, which is
    // what pushes the older lines down when a new one lands on top.
    struct LogLine {
        QString tool;
        QString text;
        qint64  bornMs = 0;   // on logClock_
        qreal   y      = 0;
    };

    NodeGraph graph_;
    Camera    camera_;

    QTimer*       tick_ = nullptr;
    QTimer*       slow_ = nullptr;
    QElapsedTimer clock_;
    qreal         accumulator_ = 0;
    int           quiet_       = 0;   // consecutive settled frames

    bool seeded_     = false;   // a board has landed, however empty
    bool firstShow_  = true;
    bool warmNeeded_ = false;   // structure moved while nobody was looking
    bool legend_     = true;
    bool terminals_  = true;

    // Each pane rendered once and blitted every frame after. Eliding eight rows
    // of text per pane per frame was what the frame budget went on; the text
    // changes every few seconds and the frame loop runs at sixty.
    struct PaneCache {
        std::size_t hash  = 0;
        QPixmap     pixmap;
        std::uint64_t used = 0;
    };
    mutable std::unordered_map<std::string, PaneCache> panes_;
    mutable std::uint64_t                              paneFrame_ = 0;

    QString counts_;

    // Newest first. Its own timer rather than the graph's frame loop: a fading
    // line must not keep the physics awake, and a settled graph must not stop
    // a line mid-fade.
    std::deque<LogLine> log_;
    QTimer*             logTick_ = nullptr;
    QElapsedTimer       logClock_;
    qint64              logLastMs_ = 0;

    std::vector<Ripple> ripples_;
    std::vector<Flight> flights_;
    QString             flashText_;
    qint64              flashBornMs_ = 0;
    QTimer*             fxTick_ = nullptr;
    QElapsedTimer       fxClock_;
    QTimer*       ringTick_ = nullptr;
    QElapsedTimer ringClock_;
    qint64        ringLastMs_ = 0;
    // `fade` runs 0..1 toward 1 while the pair is current and back to 0 once
    // it is not; the entry is dropped at 0. Its own timer for the same reason
    // as the log's, and it also carries the marching dashes, so it runs for as
    // long as a collision is on screen and not a frame longer.
    struct ConflictView {
        ConflictEdge edge;
        qreal        fade = 0;
        bool         live = true;
    };
    std::unordered_map<std::string, ConflictView> conflicts_;
    QTimer*                                      conflictTick_ = nullptr;
    QElapsedTimer                                conflictClock_;
    qint64                                       conflictLastMs_ = 0;
};

} // namespace cx::gui
