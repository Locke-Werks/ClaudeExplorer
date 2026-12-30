#include "check.h"
#include "scenes.h"

#include "draw/core.h"
#include "scene/text_maker.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

// What every look has to keep, checked for every one that is in the menu: text
// never touches text, nothing is said that is not in the scene, and it can be
// read. The camera is checked over a few minutes of its drift.
using namespace cx;
using namespace cx::wet;

namespace {

constexpr float kW = 2940, kH = 1848;

struct Size {
    float W, H, ui;
};

// All of them, or the one in WETWARE_TEST_LOOK: ctest runs each look on its own,
// because all together take longer than a slow machine has time for.
std::vector<const Look*> lookedAt()
{
    const auto  all = looks();
    char        id[64]{};
    std::size_t length = 0;
    if (getenv_s(&length, id, "WETWARE_TEST_LOOK") != 0) {
        CHECK_NOTE(false, "WETWARE_TEST_LOOK is too long");
        return {};
    }
    if (length == 0)
        return {all.begin(), all.end()};
    const Look* one = findLook(id);
    CHECK_NOTE(one, std::string("there is no look ") + id);
    return one ? std::vector<const Look*>{one} : std::vector<const Look*>{};
}

struct Shot {
    Canvas g;
    Style  style;
};

void drawInto(Shot& s, const Look& look, const Scene& scene, const Layout& layout,
              std::int64_t now, double t, check::PlainGlyphs& glyphs, float dim = 0)
{
    s.style    = {};
    s.g.record = true;
    s.g.begin(glyphs, layout.scale, s.style.dist);
    Frame f{look, s.g, scene, layout, now, t, layout.W / layout.scale, layout.H / layout.scale,
            s.style};
    dimQuiet(f, dim);
    look.draw(f);
}

// How much light dimming leaves to what is written, on average.
double lettering(const Shot& s)
{
    double sum = 0;
    for (const DrawnText& d : s.g.drawn)
        sum += d.level;
    return sum / static_cast<double>(std::max<std::size_t>(s.g.drawn.size(), 1));
}

// A scene in which all sessions have been in one state for long.
Scene allIn(State state, int n)
{
    Scene s = check::madeUp(n);
    s.events.clear();
    s.messages.clear();
    s.calls.clear();
    s.conflicts.clear();
    for (Session& q : s.sessions) {
        q.state = q.before = state;
        q.life             = {};
    }
    for (Agent& a : s.agents)
        a.running = state == State::Working;
    return s;
}

// A look without the stream may have its text where the others have it.
CheckResult checked(const Shot& s, const Look& look, float W, float H, float ui = 1)
{
    return checkClaims(s.g, s.style, W, H, look.stream ? ui : 0);
}

std::string where(const Look& l, int n) { return std::string(l.id) + " with " + std::to_string(n); }

std::string plain(const std::string& s)
{
    std::string o;
    for (const char c : s)
        if (c != ' ')
            o += c;
    return o;
}

// Everything that may be read on screen, without its spaces: a wrapped line has
// others than its source.
std::vector<std::string> allowed(const Scene& s, std::int64_t now)
{
    std::vector<std::string> a{">", "~", "x", "-"};
    const auto add  = [&](const Text& t) { a.push_back(plain(t.str())); };
    const auto rows = [&](const std::vector<Row>& r) {
        for (const Row& q : r)
            add(q.text);
    };
    for (const Session& q : s.sessions) {
        for (const Text& t : {q.name, q.folder, q.activity, q.prompt, q.attention, q.awaits,
                              stateLine(q, now), stateLine(q, now, false), contextText(q)})
            add(t);
        rows(q.rows);
    }
    for (const Agent& q : s.agents) {
        add(q.type);
        add(q.task);
        rows(q.rows);
    }
    for (const Work& q : s.work) {
        add(q.tool);
        add(q.label);
        rows(q.rows);
    }
    for (const TaskList& q : s.tasks) {
        add(doneText(q));
        for (const Todo& t : q.items)
            add(t.text);
    }
    for (const Call& q : s.calls) {
        add(q.who);
        add(q.tool);
        add(q.text);
    }
    for (const Message& q : s.messages)
        add(q.words);
    for (const Conflict& q : s.conflicts)
        add(q.name);
    for (const Node& q : s.nodes) {
        add(q.name);
        add(q.object);
    }
    return a;
}

} // namespace

TEST(textNeverTouchesText)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        for (int n = 0; n <= 14; ++n) {
            for (const Size z : {Size{kW, kH, 1}, Size{1920, 1080, 1}, Size{3840, 2160, 1.5f}}) {
                const Scene  s = check::madeUp(n);
                const Layout l = findLayout(*look, s, glyphs, z.W, z.H, z.ui, nullptr);
                CHECK_NOTE(l.complete,
                           where(*look, n) + " does not fit at " + std::to_string(int(z.W)));
                if (!l.complete)
                    continue;
                for (const double t : {0.0, 21.0, 67.0, 140.0}) {
                    Shot shot;
                    drawInto(shot, *look, s, l, check::kSceneNow, t, glyphs);
                    const CheckResult r = checked(shot, *look, z.W, z.H, z.ui);
                    CHECK_NOTE(n == 0 || r.areas > 0, where(*look, n) + " claims nothing");
                    for (const std::string& p : r.problems)
                        CHECK_NOTE(false, where(*look, n) + " at " + std::to_string(int(z.W)) +
                                              ", t " + std::to_string(int(t)) + ": " + p);
                }
            }
        }
    }
}

TEST(allWordsComeFromTheScene)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        for (const int n : {0, 1, 3, 9, 14}) {
            const Scene  s  = check::madeUp(n);
            const auto   ok = allowed(s, check::kSceneNow);
            const Layout l  = findLayout(*look, s, glyphs, kW, kH, 1, nullptr);
            Shot         shot;
            drawInto(shot, *look, s, l, check::kSceneNow, 0, glyphs);
            for (const DrawnText& d : shot.g.drawn) {
                const std::string p = plain(d.s);
                CHECK_NOTE(p.empty() || std::any_of(ok.begin(), ok.end(),
                                                    [&](const std::string& a) {
                                                        return a.find(p) != std::string::npos;
                                                    }),
                           where(*look, n) + " says \"" + d.s + "\"");
            }
        }
    }
}

TEST(workingSessionsCanBeRead)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        for (const int n : {1, 5, 9, 14}) {
            const Scene  s = check::madeUp(n);
            const Layout l = findLayout(*look, s, glyphs, kW, kH, 1, nullptr);
            Shot         shot;
            drawInto(shot, *look, s, l, check::kSceneNow, 0, glyphs);
            float least = 1000;
            for (const DrawnText& d : shot.g.drawn)
                if (d.busy)
                    least = std::min(least, d.px);
            CHECK_NOTE(least > 11.6f, where(*look, n) + " has text of " + std::to_string(least));
        }
    }
}

TEST(everySessionAndPanelHasAPlace)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        for (const int n : {1, 9, 14}) {
            const Scene  s = check::madeUp(n);
            const Layout l = findLayout(*look, s, glyphs, kW, kH, 1, nullptr);
            for (const Session& q : s.sessions)
                CHECK_NOTE(q.life.goneMs || l.session(q.key), where(*look, n) + ": session lost");
            for (const Agent& q : s.agents)
                CHECK_NOTE(q.life.goneMs ||
                               s.sessions[static_cast<std::size_t>(q.session)].life.goneMs ||
                               l.panel(q.key),
                           where(*look, n) + ": subagent lost");
        }
    }
}

TEST(aNewPanelMovesNothing)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        for (const int n : {1, 3, 6}) {
            const Scene  s = check::madeUp(n);
            const Layout a = findLayout(*look, s, glyphs, kW, kH, 1, nullptr);
            const Scene  m = check::withOneMoreTool(s);
            const Layout b = findLayout(*look, m, glyphs, kW, kH, 1, &a);
            CHECK_NOTE(b.complete, where(*look, n));
            CHECK_NOTE(b.scale == a.scale, where(*look, n) + " changed its scale");
            for (const Place& p : a.sessions) {
                const Place* q = b.session(p.key);
                CHECK_NOTE(q && std::fabs(q->x - p.x) < .5f && std::fabs(q->y - p.y) < .5f,
                           where(*look, n) + " moved a session");
            }
            for (const Place& p : a.panels) {
                const Place* q = b.panel(p.key);
                CHECK_NOTE(q && std::fabs(q->x - p.x) < .5f && std::fabs(q->y - p.y) < .5f,
                           where(*look, n) + " moved a panel");
            }
            Shot shot;
            drawInto(shot, *look, m, b, check::kSceneNow, 0, glyphs);
            for (const std::string& p : checked(shot, *look, kW, kH).problems)
                CHECK_NOTE(false, where(*look, n) + " after a new panel: " + p);
        }
    }
}

// It is still seen going, so nobody may take its place yet.
TEST(nobodyGrowsWhileASessionLeaves)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        for (const int n : {5, 9, 14}) {
            Scene        s = check::madeUp(n);
            const Layout a = findLayout(*look, s, glyphs, kW, kH, 1, nullptr);
            const auto   leaver =
                std::find_if(s.sessions.begin(), s.sessions.end(), [&](const Session& q) {
                    return !q.life.goneMs && !q.rows.empty() && a.session(q.key);
                });
            CHECK_NOTE(a.complete && leaver != s.sessions.end(), where(*look, n));
            if (!a.complete || leaver == s.sessions.end())
                continue;
            leaver->life.goneMs = check::kSceneNow - 50;

            const Layout b = findLayout(*look, s, glyphs, kW, kH, 1, &a);
            CHECK_NOTE(b.complete && b.session(leaver->key), where(*look, n));
            for (const Place& p : a.panels) {
                const Place* q = b.panel(p.key);
                CHECK_NOTE(q && std::fabs(q->x - p.x) < .5f && std::fabs(q->y - p.y) < .5f &&
                               q->w == p.w && q->h == p.h,
                           where(*look, n) + " changed a panel");
            }
        }
    }
}

TEST(theSameSceneGivesTheSamePicture)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        const Scene  s = check::madeUp(7);
        const Layout l = findLayout(*look, s, glyphs, kW, kH, 1, nullptr);
        Shot         a, b;
        drawInto(a, *look, s, l, check::kSceneNow + 500, 3, glyphs);
        drawInto(b, *look, s, l, check::kSceneNow + 500, 3, glyphs);
        CHECK_NOTE(a.g.inst.size() == b.g.inst.size() && !a.g.inst.empty(), look->id);
        CHECK_NOTE(std::equal(a.g.inst.begin(), a.g.inst.end(), b.g.inst.begin(),
                              [](const Inst& x, const Inst& y) {
                                  return std::equal(&x.o.x, &x.o.x + sizeof(Inst) / 4, &y.o.x);
                              }),
                   look->id);
    }
}

// Only light: everything stays in its place and says the same.
TEST(dimmingMovesNothing)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        const Scene  s = check::madeUp(9);
        const Layout l = findLayout(*look, s, glyphs, kW, kH, 1, nullptr);
        Shot         lit, dim;
        drawInto(lit, *look, s, l, check::kSceneNow, 3, glyphs);
        drawInto(dim, *look, s, l, check::kSceneNow, 3, glyphs, 1);
        CHECK_NOTE(lit.g.drawn.size() == dim.g.drawn.size(), look->id);
        CHECK_NOTE(checked(dim, *look, kW, kH).problems.empty(), look->id);
        CHECK_NOTE(lit.g.inst.size() == dim.g.inst.size(), look->id);
        if (lit.g.inst.size() != dim.g.inst.size())
            continue;
        std::size_t moved = 0, brighter = 0;
        for (std::size_t i = 0; i < lit.g.inst.size(); ++i) {
            const Inst &a = lit.g.inst[i], &b = dim.g.inst[i];
            moved += a.o.x != b.o.x || a.o.y != b.o.y || a.o.z != b.o.z || a.u.x != b.u.x || a.v.y != b.v.y;
            brighter += b.col.r > a.col.r + .001f || b.col.g > a.col.g + .001f || b.col.b > a.col.b + .001f;
        }
        CHECK_NOTE(moved == 0, std::string(look->id) + " moves " + std::to_string(moved));
        CHECK_NOTE(brighter == 0, std::string(look->id) + " has brighter " + std::to_string(brighter));
    }
}

TEST(dimmingKeepsWorkAndRedAndLowersTheRest)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        const auto left = [&](State state) {
            const Scene  s = allIn(state, 5);
            const Layout l = findLayout(*look, s, glyphs, kW, kH, 1, nullptr);
            Shot         dim;
            drawInto(dim, *look, s, l, check::kSceneNow, 3, glyphs, 1);
            CHECK_NOTE(dim.g.drawn.size() >= 5, look->id);
            return lettering(dim);
        };
        const double works = left(State::Working), waits = left(State::NeedsYou), rests = left(State::Idle),
                     awaits = left(State::Awaiting);
        std::printf("  %s keeps %.2f working, %.2f waiting, %.2f idle, %.2f awaiting\n", look->id, works, waits,
                    rests, awaits);
        CHECK_NOTE(works > .9, look->id);
        CHECK_NOTE(waits > rests + .15 && waits < works, look->id);
        CHECK_NOTE(rests < .3 && awaits < .3, look->id);
    }
}

TEST(aLayoutIsFoundInTime)
{
    check::PlainGlyphs glyphs;
    for (const Look* look : lookedAt()) {
        for (const int n : {9, 14}) {
            const Scene s     = check::madeUp(n);
            const auto  start = std::chrono::steady_clock::now();
            findLayout(*look, s, glyphs, kW, kH, 1, nullptr);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - start)
                                .count();
            std::printf("  %s, layout: %lld ms\n", where(*look, n).c_str(),
                        static_cast<long long>(ms));
            CHECK_NOTE(ms < 4000, where(*look, n) + " took " + std::to_string(ms) + " ms");
        }
    }
}
