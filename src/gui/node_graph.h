#pragma once

#include "agent_board.h"
#include "work_marks.h"

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// The agent board as a shape rather than as four columns.
//
// Same data, folded the other way: every live session is a body, every workflow
// run and subagent under it is a smaller body tied to it by a spring, and the
// whole thing is left to settle. A card says a session has four agents; this
// says what four agents around one session looks like, which is the question
// the board cannot answer because a column has no room for it.
//
// Nothing here knows about a widget. The panel owns the frame loop and the
// painting; this owns the bodies, the forces and the camera, so the layout can
// be stepped and inspected without a window.
namespace cx::gui {

// The fixed substep the integrator is tuned for. The damping constant it uses
// is derived for exactly this dt, so a frame is stepped in whole multiples of
// it rather than by the frame time: the same birth then looks identical at 30
// and at 144 frames a second, and a hitch costs substeps rather than lurching.
inline constexpr qreal kFixedStep = 1.0 / 120.0;

enum class NodeKind {
    Session,   // one live Claude Code session, in a terminal or under the daemon
    Run,       // one Workflow tool run inside it
    Agent,     // one subagent, of a run or of the session itself

    // What a session is doing rather than what it has spawned. All four hang
    // off the session, none of them has children, and none is an agent: they
    // are drawn as boxes precisely so the eye can tell the things that think
    // from the things that are being done.
    Shell,     // a background Bash or PowerShell call, still writing
    Monitor,   // a Monitor watch, still armed
    Tool,      // the tool call in flight this instant
    Tasks,     // the session's whole task list, as one block
    Plan,      // the plan document the session wrote
};

// One line of a Tasks node's block.
//
// The list is drawn as a block rather than as a node per item, which is a
// deliberate reversal. A node per item is the shape the data has, and it read
// badly: ten items became ten boxes scattered around the session by a force
// layout that had no reason to keep them in order, and the one thing a task
// list is read for, what is being worked on and what is left, took longer to
// find than it would have in a terminal.
//
// The dependency edges survive as `depth`. An item blocked by another is
// indented under it, so the chain is still visible and costs one glyph of
// indent instead of an edge the eye has to trace.
struct TaskLine {
    QChar   mark;    // 'x' done, '>' in progress, blank otherwise
    QString text;
    int     depth  = 0;
    bool    active = false;
    bool    done   = false;
};

// A disc is an agent; a box is work. Two shapes and no more, because a legend
// nobody is shown has to be learnable by looking at it once.
//
// The box is a square rather than a chip wide enough to hold its command, and
// that is a deliberate trade. A box sized to its text is 110 world units across
// against a session's 26, which inverts the hierarchy the layout is built on:
// the repulsion is scaled by the product of two radii, so the widest thing on
// the canvas would also be the thing pushing hardest, and a session with four
// shells would be flung apart by its own shells. The square keeps the physics
// the sizes were tuned for and the text goes beside it, where it has the whole
// margin to be read in instead of a fixed 110 units.
enum class NodeShape { Disc, Box };

// A node is born, lives, and is retired when its work ends. Dying is a real
// state rather than a deletion because the node goes on being simulated while
// it shrinks: it retracts toward its parent and stops pushing on its
// neighbours, so the survivors flow into the space it vacates instead of
// snapping into a hole that appeared between two frames.
enum class NodePhase { Born, Alive, Dying };

// Where a node's text sits relative to it. The panel measures the text and the
// graph places the box, so the physics can keep other nodes out from under it
// without knowing anything about fonts.
enum class TextPlace {
    None,
    Under,   // centred below the node: a session's or a run's name
    Side,    // beside it on the labelRight side, centred on it vertically
};

struct Node {
    NodeKind    kind = NodeKind::Agent;
    std::string key;
    std::string parentKey;    // empty on a session
    int         parentSlot = -1;

    // World units, which are logical pixels at camera scale 1. The only three
    // fields the simulation writes.
    QPointF pos;
    QPointF vel;
    QPointF force;

    qreal radius       = 0;   // chases radiusTarget, so a run grows smoothly
    qreal radiusTarget = 0;
    qreal mass         = 1;

    // How much room this node needs, as against how big it is drawn. Zero means
    // the two are the same, which is every node but one.
    //
    // A task block is nine rows of text beside a node the size of a full stop.
    // The simulation cannot see text, so without this the layout packs a
    // neighbour into the space the block is about to be written over, which is
    // exactly what it did: a session's list was drawn straight through the plan
    // label of the session above it. Repulsion and the camera's fit read this;
    // the rim, the glyph and the link trimming read `radius`, so the box stays
    // the size it looks.
    qreal spaceRadius = 0;

    // What the forces and the fit should use.
    qreal footprint() const { return spaceRadius > 0 ? spaceRadius : radius; }

    // What this node hands its children as a spring rest length. A session
    // holds three, because its runs sit further out than its own loose agents,
    // and the boxes saying what it is doing sit further out again: they are
    // wider than they look, since each carries two lines of text off its side.
    qreal restRun          = 0;
    qreal restRunTarget    = 0;
    qreal restAgent        = 0;
    qreal restAgentTarget  = 0;
    qreal restWork         = 0;
    qreal restWorkTarget   = 0;

    // Sessions only: how far its furthest descendant reaches, which is what
    // keeps two sessions' subtrees from sitting on top of each other.
    qreal clusterRadius = 0;

    NodePhase phase     = NodePhase::Born;
    qreal     animMs    = 0;   // negative holds a node at nothing until its turn
    qreal     popScale  = 0;
    qreal     alpha     = 0;
    qreal     influence = 0;   // its weight in every force it takes part in

    // Derived once when the board lands, not per frame: none of it changes
    // between refreshes and a switch over AgentColumn has no business in a
    // paint loop.
    QString label;
    bool    labelHidden = false;   // too many of them under one session to read
    QColor  fill;
    QColor  rim;
    QColor  labelColor;
    qreal   rimWidth   = 1.0;
    qreal   progress   = -1.0;   // runs only, 0..1; negative draws no arc
    bool    progressBad = false; // the run has a failed agent in it

    // Runs only: the segmented ring. The counts come from the run's journal,
    // which still knows about agents whose discs have already left the canvas.
    // The two eased values chase them on wall time.
    int   segTotal  = 0;
    int   segDone   = 0;
    int   segFailed = 0;
    qreal segSlots  = 0;
    qreal segShown  = 0;

    // Tool calls only: which family glyph the box carries.
    ToolGlyph toolGlyph = ToolGlyph::Other;
    bool    attention   = false; // the session is in NEEDS YOU
    bool    labelRight  = true;  // which side its label sits on

    NodeShape shape = NodeShape::Disc;

    // The second line, dimmer, under the label. A shell's most recent line of
    // output: what it is saying now, as against `label`, which is what it was
    // asked to do.
    QString detail;

    // The terminal pane drawn beside a shell, a monitor or a subagent: its last
    // few lines of output or transcript. Empty draws the ordinary label instead.
    std::vector<OutputLine> term;

    // A single character drawn inside a box, which is what makes four kinds of
    // box tell themselves apart at a glance without four colours.
    QChar glyph;

    // Tasks only: the block drawn beside it, already ordered and indented.
    std::vector<TaskLine> taskLines;

    // How many items the list actually holds, which is not taskLines.size()
    // once a long list has been cut down to what is worth reading.
    int taskTotal = 0;
    int taskDone  = 0;

    // A monitor is drawn with a broken rim. It is armed rather than working:
    // nothing is running between its events, and a solid box would claim
    // otherwise. So is a session that waits on its background work.
    bool dashed = false;

    // The text drawn for this node, in logical pixels, as the panel last
    // measured it. Pixels rather than world units because text does not zoom:
    // the graph divides by the camera scale when it needs the box in the world.
    TextPlace textPlace = TextPlace::None;
    QSizeF    textPx;

    int           spawnOrdinal = 0;
    std::uint64_t seen         = 0;

    // Sessions only. Marked running, and nothing on disk has moved for it in
    // kStallMs: no hook event, no shell output, no transcript write. `stall`
    // eases toward the flag so the rim dims rather than switching.
    bool    stalled  = false;
    qreal   stall    = 0.0;
    QString idleText;            // "idle 14m", drawn under the name while stalled

    // Sessions only: what it waits on instead of the user, drawn in the same
    // place. Empty in every column but Awaiting.
    QString awaitText;

    // Sessions only: how full the context window is, 0..1. Negative draws no
    // ring. `context` eases toward `contextTarget`, so a turn that adds 20k
    // tokens sweeps the arc forward instead of jumping it.
    qreal context       = -1.0;
    qreal contextTarget = -1.0;

    // A session whose process has gone, kept as a fading outline for
    // kGhostMs before it is removed. Timed on the wall clock rather than on
    // animMs, so the fade carries on correctly while the frame loop sleeps.
    bool         ghost        = false;
    std::int64_t ghostSinceMs = 0;
};

// How long a running session may go without any sign of life before it is
// drawn as stalled. Long enough that a slow tool call is not one.
inline constexpr std::int64_t kStallMs = 10 * 60 * 1000;

// How long a finished session lingers as an outline, and how long its move
// from a live body into that outline takes.
inline constexpr std::int64_t kGhostMs      = 3 * 60 * 1000;
inline constexpr std::int64_t kGhostEnterMs = 900;

// 0 while a ghost is still the live body it was, 1 once it is all outline.
qreal ghostMix(const Node& n, std::int64_t nowMs);

// The outline's own strength, 1 when it is new, falling to 0 at kGhostMs.
qreal ghostFade(const Node& n, std::int64_t nowMs);

// The view, which nobody drives. It fits whatever the graph is doing, with a
// margin, and glides rather than snapping.
class Camera {
public:
    // `content` is the box the graph currently occupies. Grows the held fit
    // immediately and shrinks it only after the smaller box has held, because a
    // graph settling inward shrinks its own bounds by a few units a frame and a
    // camera that chased that would pump in and out for the whole settle.
    void retarget(const QRectF& content, qreal elapsedMs);

    void advance(const QSizeF& view, qreal seconds);

    // Take this box as the fit and go there now, with no hysteresis and no
    // glide. What a tab switch needs, and nothing else.
    void frame(const QRectF& content, const QSizeF& view);

    // Straight to the target, for a tab opening on work that happened while it
    // was hidden. Gliding in from where the camera was two minutes ago would
    // read as a loading animation.
    void snap(const QSizeF& view);

    bool    atRest() const { return atRest_; }
    qreal   scale() const { return scale_; }
    QPointF toScreen(const QPointF& world, const QSizeF& view) const;

private:
    qreal targetScale(const QSizeF& view) const;

    QRectF  fit_;
    QPointF centre_;
    qreal   logScale_ = 0;
    qreal   scale_    = 1;
    qreal   shrinkHeldMs_ = 0;
    bool    atRest_   = false;
};

class NodeGraph {
public:
    // Fold a board into the node set, by the stable ids already in it, so a
    // node keeps its position across a refresh that changed nothing about it.
    //
    // `animate` false applies births and deaths instantly. A pop is an event,
    // and an event that happened while the tab was hidden must not be replayed
    // when someone arrives.
    //
    // Returns whether anything worth redrawing moved. Deliberately false for a
    // changed activity line or prompt: those change on nearly every refresh,
    // nothing here draws them, and waking the simulation for them would burn a
    // core for ever on a still picture.
    bool setBoard(const AgentList& board, bool animate);

    void step(qreal dt);          // one fixed substep
    void advance(qreal seconds);  // the animations, on wall time
    // Retire whatever finished dying, and any ghost whose time is up. True
    // when something was removed.
    bool sweepDead();

    // Something on the canvas changes slowly on its own: a stalled session
    // breathing, or a ghost fading. Neither moves anything, so the panel
    // repaints for them on a slow timer instead of running the simulation.
    bool slowAnimating() const;

    // The run rings alone, for frames drawn while the physics sleeps. True while
    // any ring still has something to animate.
    bool easeRings(qreal seconds);

    // Run the layout out in one go, with every node treated as fully arrived.
    // For a tab being opened on work that happened while it was hidden: the
    // alternative is a graph that flies in from its seed positions every time,
    // which reads as a loading state rather than as a view.
    void settle(int steps);

    // Hold every node at nothing and release them in order, which is the one
    // time the whole graph pops in at once.
    void stagger(qreal perNodeMs, qreal capMs);

    // Stop dead. A settled graph keeps a residual drift that is invisible while
    // the timer is stopped and shows as a twitch on the next wake.
    void rest();

    // Every node Alive and slower than the sleep floor.
    bool settled() const;

    // The box the live nodes occupy at the size they are settling to. Null when
    // nothing is left to frame, which holds the camera where it was rather than
    // sending it somewhere on the way out.
    QRectF bounds() const;

    // Pairs of session ids pulled gently toward each other: two sessions
    // writing the same file. Returns whether the set changed, which is a
    // reason to wake the simulation.
    //
    // Weak on purpose and only ever attractive, and only past the distance the
    // cluster push already keeps them at. It nudges the two discs onto
    // neighbouring sides of the canvas so the edge between them is short and
    // readable; it must never be strong enough to drag one cluster through
    // another, which is what a link spring this strength would do.
    bool setTethers(std::vector<std::pair<std::string, std::string>> pairs);

    // A session's node by its id, or null when it is not on the canvas.
    const Node* session(const std::string& sessionId) const;

    const std::vector<Node>& nodes() const { return nodes_; }
    bool  empty() const { return nodes_.empty(); }
    int   count(NodeKind kind) const;

    // The measured text of one node, from the panel after each board. Kept on
    // the node so it follows it through every substep without a repaint.
    void setText(std::size_t slot, TextPlace place, const QSizeF& px);

    // Logical pixels per world unit, so a text box measured in pixels can be
    // placed in the world. Small changes are ignored: a camera gliding in by a
    // fraction of a percent must not count as the obstacles moving.
    void setTextScale(qreal scale);

    // The world box a node's text covers, padded. Null when it has none.
    QRectF textRect(const Node& n) const;

    // Whether some node sits well inside text it does not own. What decides
    // that a label which changed width is worth waking the simulation for.
    bool textOverlapping() const;

private:
    // Keeps nodes out from under text they do not own. See the definition.
    void avoidText();

    // The clearest direction out of a parent for a newborn, scored against
    // every text box and every body already there.
    QPointF spawnDirection(const Node& parent, qreal rest, qreal radius, qreal preferred) const;

    std::size_t touch(const std::string& key, NodeKind kind, const std::string& parentKey,
                      bool animate, bool* born);
    void        resolveParents();

    std::vector<Node>                            nodes_;
    std::unordered_map<std::string, std::size_t> index_;
    std::vector<std::pair<std::string, std::string>> tethers_;   // node keys
    std::uint64_t                                stamp_ = 0;
    int                                          sessionOrdinal_ = 0;
    qreal                                        textScale_ = 1.0;
};

} // namespace cx::gui
