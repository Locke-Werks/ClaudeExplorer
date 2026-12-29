// How the canvas shows a message and a session that waits on its own work.
// Painted on the offscreen platform. All sessions here are made up.
#include "node_explorer_panel.h"

#include <QElapsedTimer>
#include <QImage>
#include <QPixmap>
#include <QPointF>
#include <QTest>

#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace cx::gui;

namespace {

const std::string kA = "a0000000-0000-4000-8000-000000000001";
const std::string kB = "b0000000-0000-4000-8000-000000000002";
const std::string kC = "c0000000-0000-4000-8000-000000000003";

constexpr QRgb kGreen = 0x00CC66;
constexpr QRgb kRed   = 0xFF0000;

AgentCard card(const std::string& id, const std::string& name, AgentColumn column = AgentColumn::Working)
{
    AgentCard c;
    c.sessionId = id;
    c.name      = name;
    c.column    = column;
    return c;
}

struct Canvas {
    NodeExplorerPanel panel;

    explicit Canvas(const AgentList& board = {card(kA, "anvil"), card(kB, "bellows")})
    {
        panel.resize(900, 620);
        panel.setLegendVisible(false);   // it has the same colours
        panel.show();
        panel.setBoard(board);
        QTest::qWait(2500);   // the discs find their places
    }

    static AgentMessage message(const std::string& from, const std::string& to) { return {"m", from, to, 0}; }

    std::vector<QPointF> pixels(QRgb colour)
    {
        const QImage         image = panel.grab().toImage().convertToFormat(QImage::Format_RGB32);
        std::vector<QPointF> out;
        for (int y = 0; y < image.height(); ++y) {
            const auto* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                if ((line[x] & 0xFFFFFF) == colour)
                    out.emplace_back(x, y);
            }
        }
        return out;
    }

    // The middle of what has exactly the green of a dot.
    std::optional<QPointF> dot()
    {
        const std::vector<QPointF> all = pixels(kGreen);
        QPointF                    sum;
        for (const QPointF& p : all)
            sum += p;
        return all.empty() ? std::nullopt : std::optional(sum / static_cast<qreal>(all.size()));
    }

    std::vector<QPointF> travel(const std::string& from, const std::string& to)
    {
        std::vector<QPointF> seen;
        panel.showMessages({message(from, to)});
        QElapsedTimer t;
        t.start();
        while (panel.messagesInFlight() && t.elapsed() < 10'000) {
            if (const auto at = dot())
                seen.push_back(*at);
            QTest::qWait(15);
        }
        return seen;
    }
};

double length(const QPointF& p) { return std::hypot(p.x(), p.y()); }

} // namespace

class TestCanvas : public QObject {
    Q_OBJECT

private slots:
    void theDotGoesFromTheSenderToTheReceiver()
    {
        Canvas c;
        QVERIFY(!c.dot());
        const auto there = c.travel(kA, kB);
        const auto back  = c.travel(kB, kA);
        QVERIFY(there.size() >= 2);
        QVERIFY(back.size() >= 2);
        const QPointF a = there.back() - there.front(), b = back.back() - back.front();
        QVERIFY(length(a) > 20);
        QVERIFY(QPointF::dotProduct(a, b) < 0);
        QVERIFY(length(there.back() - back.front()) < length(there.front() - back.front()));
        QCOMPARE(c.panel.messagesInFlight(), std::size_t(0));
        QVERIFY(!c.dot());   // and the canvas rests
    }

    void aMessageWithoutBothEndsOrOnAHiddenCanvasShowsNothing()
    {
        Canvas c;
        c.panel.showMessages({Canvas::message(kA, kC), Canvas::message(kC, kB), Canvas::message(kB, kB)});
        QCOMPARE(c.panel.messagesInFlight(), std::size_t(0));
        c.panel.hide();
        c.panel.showMessages({Canvas::message(kA, kB)});
        c.panel.show();
        QCOMPARE(c.panel.messagesInFlight(), std::size_t(0));
    }

    void aBurstIsLimitedAndEndsWithItsSession()
    {
        Canvas c;
        c.panel.showMessages(std::vector<AgentMessage>(40, Canvas::message(kA, kB)));
        QCOMPARE(c.panel.messagesInFlight(), std::size_t(12));
        c.panel.setBoard({card(kA, "anvil")});
        QTest::qWait(300);
        c.panel.grab();
        QVERIFY(QTest::qWaitFor([&] { return c.panel.messagesInFlight() == 0; }, 15'000));
    }

    void onlyASessionThatNeedsTheUserIsRed()
    {
        AgentCard waits = card(kA, "anvil", AgentColumn::Awaiting);
        waits.awaits    = "waiting on background work: 2 agents, 1 monitor";
        Canvas c({waits, card(kB, "bellows")});
        QVERIFY(c.pixels(kRed).empty());

        AgentCard asks = card(kA, "anvil", AgentColumn::NeedsYou);
        asks.attention = "Claude needs your permission to use Bash";
        c.panel.setBoard({asks, card(kB, "bellows")});
        QTest::qWait(500);
        QVERIFY(!c.pixels(kRed).empty());
    }

    // Pictures to look at, when CX_RENDER_DIR says where to put them. The
    // offscreen platform has no fonts of its own: point QT_QPA_FONTDIR at some.
    void pictures()
    {
        const QString dir = qEnvironmentVariable("CX_RENDER_DIR");
        if (dir.isEmpty())
            QSKIP("CX_RENDER_DIR is not set");

        AgentCard waits = card(kA, "anvil", AgentColumn::Awaiting);
        waits.awaits    = "waiting on background work: 2 agents, 1 monitor";
        AgentCard late  = card(kC, "crucible", AgentColumn::NeedsYou);
        late.attention  = "waiting for you, 1 background command still running";
        late.overdue    = true;
        Canvas c({waits, card(kB, "bellows"), late});
        c.panel.setLegendVisible(true);
        c.panel.showMessages({Canvas::message(kA, kB), Canvas::message(kB, kA), Canvas::message(kB, kC)});
        for (int i = 0; i < 6; ++i) {
            QTest::qWait(260);
            QVERIFY(c.panel.grab().save(QStringLiteral("%1/%2.png").arg(dir).arg(i)));
        }
    }
};

QTEST_MAIN(TestCanvas)
#include "test_canvas.moc"
