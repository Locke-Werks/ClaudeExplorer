// The canvas's transient effects: the ripple off a session that just started
// waiting, the dot a message sends from one session to another, and the brief
// notice a key toggle leaves on screen. Kept out of node_explorer_panel.cpp
// because none is part of drawing the graph, and they share one short-lived
// timer that must not exist while nothing plays.

#include "node_explorer_panel.h"

#include "theme_qt.h"

#include <QPainter>
#include <QPainterPath>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace cx::gui {
namespace {

using namespace cx::theme;

// Long enough to be caught in peripheral vision, short enough to be over
// before it reads as an animation someone has to wait for.
constexpr qint64 kRippleMs = 900;

// How far past the disc the ring travels, in screen pixels. Fixed rather than
// scaled with the camera so a zoomed-out canvas still gets a visible pulse.
constexpr qreal kRippleReach = 44.0;

constexpr qint64 kFlashHoldMs = 1200;
constexpr qint64 kFlashFadeMs = 500;

// A message: the path fades in as the dot sets off, the dot takes a second, and
// the receiver answers with one small ring while the path fades out again.
constexpr qint64 kFlightMs      = 1050;
constexpr qint64 kArrivalMs     = 450;
constexpr qint64 kPathFadeInMs  = 180;
constexpr qreal  kDotRadius     = 4.0;    // screen pixels, whatever the zoom
constexpr qreal  kPathAlpha     = 0.5;
constexpr qreal  kArrivalReach  = 14.0;
constexpr qreal  kFlightRimGap  = 3.0;

// The path bows to the right of whoever sends. The two directions between one
// pair therefore have a path each, and neither runs along the straight edge of
// two sessions in one tree.
constexpr qreal kPathBow    = 0.14;   // of its length
constexpr qreal kPathBowMax = 38.0;

// Messages between the same two in the same direction follow each other at this
// distance rather than on top of one another, and a burst shows its first dozen:
// more could not be told apart and would only keep the canvas awake.
constexpr qint64      kFlightGapMs = 260;
constexpr std::size_t kMaxFlights  = 12;

// Ticks only while something plays, and sixty a second is what a ring growing
// across forty pixels needs to look continuous.
constexpr int kFxTimerMs = 16;

qreal easeOutCubic(qreal t)
{
    const qreal u = 1.0 - t;
    return 1.0 - u * u * u;
}

qreal easeInOut(qreal t) { return t * t * (3.0 - 2.0 * t); }

// From rim to rim. Empty when the two discs leave no room for one.
QPainterPath flightPath(const QPointF& a, qreal ra, const QPointF& b, qreal rb)
{
    const QPointF d   = b - a;
    const qreal   len = std::hypot(d.x(), d.y());
    if (len < ra + rb + 2 * kFlightRimGap + 6.0)
        return {};
    const QPointF along = d / len;
    const QPointF right(-along.y(), along.x());   // y grows downwards
    const qreal   bow = std::min(len * kPathBow, kPathBowMax);
    const QPointF mid = (a + b) * 0.5 + right * (2.0 * bow);

    // Trimmed toward the control point, which is the way the curve leaves.
    const auto rim = [&](const QPointF& centre, qreal r) {
        const QPointF to = mid - centre;
        return centre + to * ((r + kFlightRimGap) / std::hypot(to.x(), to.y()));
    };
    QPainterPath path(rim(a, ra));
    path.quadTo(mid, rim(b, rb));
    return path;
}

// A session's node is "S" + separator + id. Matched on the tail so this file
// does not need to know the separator node_graph.cpp keeps private.
bool isSessionNode(const Node& n, const std::string& sessionId)
{
    return n.kind == NodeKind::Session && n.key.size() > sessionId.size()
        && n.key.compare(n.key.size() - sessionId.size(), sessionId.size(), sessionId) == 0;
}

} // namespace

void NodeExplorerPanel::startFx()
{
    if (!fxTick_) {
        fxTick_ = new QTimer(this);
        fxTick_->setInterval(kFxTimerMs);
        fxTick_->setTimerType(Qt::PreciseTimer);
        connect(fxTick_, &QTimer::timeout, this, &NodeExplorerPanel::onFxTick);
        fxClock_.start();
    }
    if (!fxTick_->isActive())
        fxTick_->start();
    update();
}

void NodeExplorerPanel::ripple(const std::string& sessionId)
{
    // Nobody is looking at a hidden canvas, and a ripple queued now would play
    // stale on the next show.
    if (!isVisible())
        return;
    startFx();
    ripples_.push_back({sessionId, fxClock_.elapsed()});
}

void NodeExplorerPanel::showMessages(const std::vector<AgentMessage>& messages)
{
    if (!isVisible())
        return;
    for (const AgentMessage& m : messages) {
        if (flights_.size() >= kMaxFlights)
            break;
        if (m.from == m.to || !graph_.session(m.from) || !graph_.session(m.to))
            continue;
        startFx();
        qint64 born = fxClock_.elapsed();
        for (const Flight& f : flights_)
            if (f.from == m.from && f.to == m.to)
                born = std::max(born, f.bornMs + kFlightGapMs);
        flights_.push_back({m.from, m.to, born});
    }
}

void NodeExplorerPanel::flash(const QString& text)
{
    startFx();
    flashText_   = text;
    flashBornMs_ = fxClock_.elapsed();
}

void NodeExplorerPanel::onFxTick()
{
    const qint64 now = fxClock_.elapsed();
    std::erase_if(ripples_, [now](const Ripple& r) { return now - r.bornMs >= kRippleMs; });
    std::erase_if(flights_, [now](const Flight& f) { return now - f.bornMs >= kFlightMs + kArrivalMs; });
    if (!flashText_.isEmpty() && now - flashBornMs_ >= kFlashHoldMs + kFlashFadeMs)
        flashText_.clear();

    // One last repaint to wipe the final frame, then nothing: a still canvas
    // must cost nothing.
    update();
    if (ripples_.empty() && flights_.empty() && flashText_.isEmpty())
        fxTick_->stop();
}

void NodeExplorerPanel::drawMessagePaths(QPainter& p) const
{
    if (flights_.empty())
        return;
    const qint64 now  = fxClock_.elapsed();
    const QSizeF view = QSizeF(size());

    p.save();
    p.setBrush(Qt::NoBrush);
    for (std::size_t i = 0; i < flights_.size(); ++i) {
        const Flight& f     = flights_[i];
        const auto    inkOf = [now](const Flight& one) {
            const qint64 age = now - one.bornMs;
            if (age < 0)
                return 0.0;
            const qreal in  = std::min(1.0, static_cast<qreal>(age) / kPathFadeInMs);
            const qreal out = std::clamp(static_cast<qreal>(age - kFlightMs) / kArrivalMs, 0.0, 1.0);
            return in * (1.0 - out);
        };
        // One line however many dots are on it, as strong as its strongest.
        qreal ink   = inkOf(f);
        bool  first = true;
        for (std::size_t j = 0; j < flights_.size(); ++j) {
            if (j == i || flights_[j].from != f.from || flights_[j].to != f.to)
                continue;
            first = first && j > i;
            ink   = std::max(ink, inkOf(flights_[j]));
        }
        const Node* a = graph_.session(f.from);
        const Node* b = graph_.session(f.to);
        if (!first || !a || !b)
            continue;
        QColor line = theme::c(kSuccess);
        line.setAlphaF(static_cast<float>(kPathAlpha * ink * std::min(a->alpha, b->alpha)));
        p.setPen(QPen(line, 1.0));
        p.drawPath(flightPath(camera_.toScreen(a->pos, view), a->radius * a->popScale * camera_.scale(),
                              camera_.toScreen(b->pos, view), b->radius * b->popScale * camera_.scale()));
    }
    p.restore();
}

void NodeExplorerPanel::drawEffects(QPainter& p) const
{
    if (ripples_.empty() && flights_.empty() && flashText_.isEmpty())
        return;

    const qint64 now  = fxClock_.elapsed();
    const QSizeF view = QSizeF(size());

    p.save();
    p.setBrush(Qt::NoBrush);
    for (const Ripple& r : ripples_) {
        const qreal t = std::clamp(static_cast<qreal>(now - r.bornMs) / kRippleMs, 0.0, 1.0);
        for (const Node& n : graph_.nodes()) {
            if (!isSessionNode(n, r.sessionId))
                continue;
            const QPointF c    = camera_.toScreen(n.pos, view);
            const qreal   base = n.radius * n.popScale * camera_.scale();
            // Starts just outside the outer waiting ring, so it reads as the
            // rings throwing off a wave rather than a second disc swelling.
            const qreal radius = base + 5.0 + kRippleReach * easeOutCubic(t);
            const qreal fade   = (1.0 - t) * (1.0 - t);
            QColor      ink    = theme::c(kRed);
            ink.setAlphaF(static_cast<float>(0.85 * fade));
            p.setPen(QPen(ink, 1.0 + 0.6 * (1.0 - t)));
            p.drawEllipse(c, radius, radius);
            break;
        }
    }

    for (const Flight& f : flights_) {
        const qint64 age = now - f.bornMs;
        const Node*  a   = graph_.session(f.from);
        const Node*  b   = graph_.session(f.to);
        if (age < 0 || !a || !b)
            continue;
        const QPointF to    = camera_.toScreen(b->pos, view);
        const qreal   rb    = b->radius * b->popScale * camera_.scale();
        const qreal   alpha = std::min(a->alpha, b->alpha);
        QColor        ink   = theme::c(kSuccess);
        if (age < kFlightMs) {
            const QPainterPath path = flightPath(camera_.toScreen(a->pos, view),
                                                 a->radius * a->popScale * camera_.scale(), to, rb);
            if (path.isEmpty())
                continue;
            const QPointF at = path.pointAtPercent(easeInOut(static_cast<qreal>(age) / kFlightMs));
            p.setPen(Qt::NoPen);
            ink.setAlphaF(static_cast<float>(0.25 * alpha));
            p.setBrush(ink);
            p.drawEllipse(at, kDotRadius * 1.9, kDotRadius * 1.9);
            ink.setAlphaF(static_cast<float>(alpha));
            p.setBrush(ink);
            p.drawEllipse(at, kDotRadius, kDotRadius);
        } else {
            const qreal t = std::min(1.0, static_cast<qreal>(age - kFlightMs) / kArrivalMs);
            ink.setAlphaF(static_cast<float>(0.9 * (1.0 - t) * alpha));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(ink, 2.0 - t));
            const qreal r = rb + kFlightRimGap + kArrivalReach * easeOutCubic(t);
            p.drawEllipse(to, r, r);
        }
    }
    p.restore();

    if (!flashText_.isEmpty()) {
        const qint64 age = now - flashBornMs_;
        qreal        a   = 1.0;
        if (age > kFlashHoldMs)
            a = 1.0 - std::min(1.0, static_cast<qreal>(age - kFlashHoldMs) / kFlashFadeMs);
        p.save();
        p.setOpacity(a);
        // Below centre, so it does not land on "Nothing running." and is clear
        // of whatever the camera has framed in the middle.
        p.translate(0, static_cast<qreal>(height()) * 0.32);
        drawNotice(p, flashText_);
        p.restore();
    }
}

} // namespace cx::gui
