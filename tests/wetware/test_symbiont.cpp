#include "check.h"
#include "scenes.h"

#include "draw/core.h"
#include "looks/symbiont/parts.h"
#include "scene/text_maker.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <map>
#include <set>
#include <string>

// Symbiont shows everything that happens. Asked for every NodeKind and every EventKind
// there is, so that a new one fails here until it has a sign of its own.
using namespace cx;
using namespace cx::wet;
using check::kSceneNow;

namespace {

constexpr std::int64_t kHour = 3'600'000;

struct Size {
    float W, H;
};
constexpr std::array<Size, 2> kSizes{{{1920, 1080}, {2940, 1848}}};

std::string at(int n, Size z) { return std::to_string(n) + " sessions at " + std::to_string(static_cast<int>(z.W)); }
std::string nodeKind(int k) { return "NodeKind " + std::to_string(k); }
std::string eventKind(int k) { return "EventKind " + std::to_string(k); }

const Look& look()
{
    static const Look* const it = findLook("symbiont");
    return *it;
}

// Of what a form is, not of who made it: the same body under two numbers is one form.
std::uint64_t formOf(const Mesh& m)
{
    static std::map<std::uint64_t, std::uint64_t> known;
    const auto [it, isNew] = known.try_emplace(m.id, 0);
    if (isNew) {
        Hash h;
        for (const SolidVertex& v : m.form.vertices)
            h.add(v.p.x, .001f).add(v.p.y, .001f).add(v.p.z, .001f);
        for (const std::uint32_t i : m.form.indices)
            h.add(std::uint64_t{i});
        it->second = h.value;
    }
    return it->second;
}

struct Shot {
    Canvas g;
    Style  style;

    void draw(const Scene& s, const Layout& l, std::int64_t now, double t = 10)
    {
        style    = {};
        g.record = true;
        g.begin(glyphs, l.scale, style.dist);
        Frame f{look(), g, s, l, now, t, l.W / l.scale, l.H / l.scale, style};
        dimQuiet(f, 0);
        look().draw(f);
    }
    bool says(const std::string& s) const
    {
        return std::any_of(g.drawn.begin(), g.drawn.end(), [&](const DrawnText& d) { return d.s == s; });
    }

    check::PlainGlyphs glyphs;
};

// What is on its way out had its place before it left, as on the stage.
Layout placed(Scene s, Size z, const Layout* previous = nullptr)
{
    for (Session& q : s.sessions) q.life.goneMs = 0;
    for (Agent& a : s.agents) a.life.goneMs = 0;
    for (Work& w : s.work) w.life.goneMs = 0;
    for (TaskList& t : s.tasks) t.life.goneMs = 0;
    const check::PlainGlyphs glyphs;
    return findLayout(look(), s, glyphs, z.W, z.H, 1, previous);
}

// What a picture consists of, kept to be compared with another one.
struct Seen {
    std::map<std::uint64_t, std::vector<Solid>> meshes;   // by form
    std::vector<std::vector<Solid>>             solids;
    std::vector<Vec4>                           data;
    std::vector<Inst>                           inst;
    std::vector<Canvas::Burst>                  bursts;
    std::vector<Shock>                          shocks;

    explicit Seen(const Canvas& g)
        : data(g.solids.data), inst(g.inst), bursts(g.bursts), shocks(g.shocks)
    {
        for (const auto* groups : {&g.solids.groups, &g.solids.glassGroups})
            for (const Solids::Group& q : *groups) {
                auto& to = meshes[formOf(*q.mesh)];
                to.insert(to.end(), q.solids.begin(), q.solids.end());
            }
        for (const auto* lists : {&g.solids.opaque, &g.solids.glass})
            for (const std::vector<Solid>& l : *lists)
                solids.push_back(l);
        solids.push_back(g.solids.form.mats);
        solids.push_back(g.solids.glassForm.mats);
    }

    std::size_t bodies() const
    {
        std::size_t n = 0;
        for (const auto& [form, all] : meshes)
            n += all.size();
        for (const auto& l : solids)
            n += l.size();
        return n;
    }
};

bool apart(float a, float b, float by) { return std::fabs(a - b) > by; }
bool apart(V3 a, V3 b, float by) { return len(a - b) > by; }
bool apart(Col a, Col b) { return apart(a.r, b.r, .04f) || apart(a.g, b.g, .04f) || apart(a.b, b.b, .04f); }

bool sameStuff(const Solid& a, const Solid& b)
{
    for (std::size_t i = 0; i < 4; ++i)
        if (apart(a.p[i], b.p[i], .05f))
            return false;
    return !apart(a.color, b.color) && !apart(a.rough, b.rough, .05f) && !apart(a.metal, b.metal, .05f)
        && !apart(a.emit, b.emit, .05f) && !apart(a.soft, b.soft, .05f) && !apart(a.kind, b.kind, .5f);
}

bool same(const Solid& a, const Solid& b)
{
    const float size = .04f * std::max({a.hx, a.hy, a.hz, 1.f});
    return sameStuff(a, b) && !apart(a.o, b.o, 2) && !apart(a.hx, b.hx, size) && !apart(a.hy, b.hy, size)
        && !apart(a.hz, b.hz, size) && !apart(a.ux, b.ux, .05f) && !apart(a.uy, b.uy, .05f)
        && !apart(a.level, b.level, .05f);
}

bool same(const std::vector<Solid>& a, const std::vector<Solid>& b)
{
    return a.size() == b.size()
        && std::equal(a.begin(), a.end(), b.begin(), [](const Solid& x, const Solid& y) { return same(x, y); });
}

// Whether somebody who looks at both could tell them apart. What is a hair different, and
// a clock in the numbers of an organ whose power is nothing, does not count.
bool clearlyDiffers(const Seen& a, const Seen& b)
{
    if (a.meshes.size() != b.meshes.size() || a.solids.size() != b.solids.size() || a.data.size() != b.data.size()
        || a.inst.size() != b.inst.size() || a.bursts.size() != b.bursts.size() || a.shocks.size() != b.shocks.size())
        return true;
    for (const auto& [form, all] : a.meshes) {
        const auto other = b.meshes.find(form);
        if (other == b.meshes.end() || !same(all, other->second))
            return true;
    }
    for (std::size_t i = 0; i < a.solids.size(); ++i)
        if (!same(a.solids[i], b.solids[i]))
            return true;

    const int organs = a.data.empty() ? 0 : static_cast<int>(a.data[0].x), first = a.data.empty() ? 0 : static_cast<int>(a.data[0].z);
    for (std::size_t i = 0; i < a.data.size(); ++i) {
        const int  k     = static_cast<int>(i) - first;
        const bool organ = k >= 0 && k < organs * symbiont::kOrganStride;
        const int  row   = organ ? k % symbiont::kOrganStride : -1;
        const auto far_  = [](float x, float y, bool place) { return apart(x, y, place ? 2.f : .04f); };
        const bool place = row == 0 || row == 1;
        const Vec4 &x = a.data[i], &y = b.data[i];
        if ((row != 4 && far_(x.x, y.x, place)) || (row != 5 && far_(x.y, y.y, place)) || far_(x.z, y.z, place)
            || far_(x.w, y.w, place))
            return true;
    }
    for (std::size_t i = 0; i < a.inst.size(); ++i) {
        const Inst &x = a.inst[i], &y = b.inst[i];
        if (apart(x.o, y.o, 2) || apart(x.u, y.u, 2) || apart(x.v, y.v, 2) || apart(x.col, y.col))
            return true;
    }
    for (std::size_t i = 0; i < a.shocks.size(); ++i)
        if (apart(a.shocks[i].p, b.shocks[i].p, 2) || apart(a.shocks[i].power, b.shocks[i].power, 1))
            return true;
    for (std::size_t i = 0; i < a.bursts.size(); ++i) {
        const Emitter &x = a.bursts[i].e, &y = b.bursts[i].e;
        if (x.count != y.count || apart(x.at, y.at, 2) || apart(x.color, y.color))
            return true;
    }
    return false;
}

struct Forms {
    MeshPtr fine, coarse, small;
};

// By kind. `s` has to live as long as nobody else keeps them.
std::vector<Forms> allForms(Solids& s)
{
    std::vector<Forms> all;
    for (int k = 0; k < kNodeKinds; ++k)
        all.push_back({symbiont::nodeForm(s, static_cast<NodeKind>(k), symbiont::Detail::Near),
                       symbiont::nodeForm(s, static_cast<NodeKind>(k), symbiont::Detail::Far),
                       symbiont::nodeForm(s, static_cast<NodeKind>(k), symbiont::Detail::Small)});
    return all;
}

const std::set<std::uint64_t>& nodeForms()
{
    static const std::set<std::uint64_t> all = [] {
        Solids                  s;
        std::set<std::uint64_t> out;
        for (const Forms& f : allForms(s)) {
            out.insert(formOf(*f.fine));
            out.insert(formOf(*f.coarse));
            out.insert(formOf(*f.small));
        }
        return out;
    }();
    return all;
}

// The outline as the viewer sees it, on a grid over -1.6 to 1.6.
constexpr int kGrid = 64;
using Outline       = std::bitset<static_cast<std::size_t>(kGrid * kGrid)>;

Outline outlineOf(const Form& f)
{
    Outline    out;
    const auto cell = [](float x) { return (x + 1.6f) / 3.2f * kGrid - .5f; };
    for (std::size_t i = 0; i + 2 < f.indices.size(); i += 3) {
        std::array<float, 3> x{}, y{};
        for (std::size_t k = 0; k < 3; ++k) {
            const V3 p = f.vertices[f.indices[i + k]].p;
            x[k]       = cell(p.x);
            y[k]       = cell(p.y);
        }
        const auto  limit = [](float v) { return std::clamp(static_cast<int>(v), 0, kGrid - 1); };
        const float area  = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (std::fabs(area) < 1e-6f)
            continue;
        for (int row = limit(std::min({y[0], y[1], y[2]})); row <= limit(std::max({y[0], y[1], y[2]}) + 1); ++row)
            for (int col = limit(std::min({x[0], x[1], x[2]})); col <= limit(std::max({x[0], x[1], x[2]}) + 1); ++col) {
                const float px = static_cast<float>(col), py = static_cast<float>(row);
                const float u = ((px - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (py - y[0])) / area;
                const float v = ((x[1] - x[0]) * (py - y[0]) - (px - x[0]) * (y[1] - y[0])) / area;
                if (u >= 0 && v >= 0 && u + v <= 1)
                    out.set(static_cast<std::size_t>(row * kGrid + col));
            }
    }
    return out;
}

// 1 for the same outline.
double overlap(const Outline& a, const Outline& b)
{
    const std::size_t all = (a | b).count();
    return all ? static_cast<double>((a & b).count()) / static_cast<double>(all) : 1;
}

Outcome settled(NodeKind k) { return k <= NodeKind::Tool ? Outcome::Done : Outcome::None; }

std::size_t instances(const Seen& s, std::uint64_t form)
{
    const auto it = s.meshes.find(form);
    return it == s.meshes.end() ? 0 : it->second.size();
}

// Gives every node a name that no other one has, so that a title says whose it is.
std::string tagOf(std::size_t i) { return "q" + std::to_string(i) + "x"; }
Scene       tagged(Scene s)
{
    for (std::size_t i = 0; i < s.nodes.size(); ++i)
        s.nodes[i].name = TextMaker::make(tagOf(i));
    return s;
}

bool present(const Scene& s, const Node& n)
{
    return s.sessions[static_cast<std::size_t>(n.session)].life.goneMs == 0;
}

// The titles are drawn for just those nodes that have a place and have not let go of it,
// and a running one does not go without while an older one that is over has its title.
void checkTitles(const Scene& s, const Layout& l, const Shot& shot, const std::string& where)
{
    std::set<std::string> drawn;
    for (const DrawnText& d : shot.g.drawn)
        drawn.insert(d.s);
    std::vector<std::int64_t> oldest(s.sessions.size(), INT64_MAX);
    int                       titled = 0, wrong = 0, missing = 0, untitled = 0;
    for (std::size_t i = 0; i < s.nodes.size(); ++i) {
        const Node&  n   = s.nodes[i];
        const Place* p   = l.node(n.key);
        const bool   has = p && p->v[symbiont::kTitled] > 0 && p->v[symbiont::kLetGo] <= 0;
        const bool   is  = drawn.count(tagOf(i)) != 0;
        titled += is;
        wrong += is && !has;
        missing += has && !is && present(s, n);
        if (is && n.outcome != Outcome::Running) {
            auto& o = oldest[static_cast<std::size_t>(n.session)];
            o       = std::min(o, n.atMs);
        }
    }
    for (std::size_t i = 0; i < s.nodes.size(); ++i) {
        const Node& n = s.nodes[i];
        untitled += n.outcome == Outcome::Running && present(s, n) && !drawn.count(tagOf(i))
                 && oldest[static_cast<std::size_t>(n.session)] < n.atMs;
    }
    CHECK_NOTE(titled > 0, where + " has no titles");
    CHECK_NOTE(wrong == 0, where + ": titles of nodes that have let go: " + std::to_string(wrong));
    CHECK_NOTE(missing == 0, where + ": titles that are not drawn: " + std::to_string(missing));
    CHECK_NOTE(untitled == 0, where + ": running without a title while older ones have theirs: " + std::to_string(untitled));
}

} // namespace

TEST(everyKindOfNodeHasAFormOfItsOwn)
{
    Solids     s;
    const auto all = allForms(s);
    for (const bool fine : {true, false}) {
        std::map<std::uint64_t, int> forms;
        std::vector<Outline>         outlines;
        double                       most = 0;
        int                          one = 0, other = 0;
        for (int k = 0; k < kNodeKinds; ++k) {
            const Mesh& m = *(fine ? all[static_cast<std::size_t>(k)].fine : all[static_cast<std::size_t>(k)].coarse);
            CHECK_NOTE(!m.form.indices.empty(), nodeKind(k) + " is empty");
            CHECK_NOTE(fine || m.form.indices.size() / 3 <= 300,
                       nodeKind(k) + " has " + std::to_string(m.form.indices.size() / 3) + " triangles as a spore");
            const auto [was, isNew] = forms.try_emplace(formOf(m), k);
            CHECK_NOTE(isNew, nodeKind(k) + (fine ? "" : " as a spore") + " has the form of " + std::to_string(was->second));

            const Outline o = outlineOf(m.form);
            for (int j = 0; j < k; ++j) {
                const double same = overlap(o, outlines[static_cast<std::size_t>(j)]);
                if (same > most)
                    most = same, one = j, other = k;
                CHECK_NOTE(same < .95, nodeKind(k) + (fine ? "" : " as a spore") + " has the outline of " + std::to_string(j));
            }
            outlines.push_back(o);
        }
        std::printf("  %s: the outlines of %d and %d are most alike, %.2f\n", fine ? "fine" : "spores", one, other, most);
    }
}

TEST(everyKindOfNodeIsDrawnYoungAndOld)
{
    Shot         shot;
    Solids       own;
    const auto   forms = allForms(own);
    const Scene  empty = check::bare(1, State::Working);
    const Layout bareLayout = placed(empty, kSizes[0]);
    shot.draw(empty, bareLayout, kSceneNow);
    const Seen without(shot.g);

    for (int k = 0; k < kNodeKinds; ++k) {
        const auto kind   = static_cast<NodeKind>(k);
        const auto fine   = formOf(*forms[static_cast<std::size_t>(k)].fine);
        const auto coarse = formOf(*forms[static_cast<std::size_t>(k)].coarse);
        const auto small  = formOf(*forms[static_cast<std::size_t>(k)].small);
        const std::set<std::uint64_t> bodies{fine, small, coarse};
        for (const std::int64_t age : {std::int64_t{3'000}, std::int64_t{50 * 60'000}}) {
            const bool        young = age < 60'000;
            const std::string what  = nodeKind(k) + (young ? " young" : " old");
            const auto        seen  = [&](Outcome outcome) {
                const Scene s = check::withNode(empty, 0, kind, kSceneNow - age, outcome);
                shot.draw(s, placed(s, kSizes[0]), kSceneNow);
                if (young) {
                    CHECK_NOTE(shot.says(s.nodes[0].name.str()), what + " has no title");
                    CHECK_NOTE(s.nodes[0].object.empty() || shot.says(s.nodes[0].object.str()),
                               what + " does not say what it is about");
                }
                return Seen(shot.g);
            };
            const Seen with = seen(settled(kind));
            CHECK_NOTE(with.bodies() > without.bodies(), what + " is not drawn");
            std::size_t drawn = 0;
            for (const std::uint64_t form : bodies)
                drawn += instances(with, form);
            CHECK_NOTE(drawn == 1, what + " is drawn " + std::to_string(drawn) + " times in its form");

            const Seen done = seen(Outcome::Done), failed = seen(Outcome::Failed);
            const auto body = [&](const Seen& x) -> const Solid* {
                for (const std::uint64_t form : bodies)
                    if (const auto it = x.meshes.find(form); it != x.meshes.end() && !it->second.empty())
                        return &it->second.front();
                return nullptr;
            };
            const Solid *a = body(done), *b = body(failed);
            CHECK_NOTE(a && b && !sameStuff(*a, *b), what + " looks the same when it failed");
        }
    }
}

// The other way round, or the next test would say nothing: the same scene looks the same,
// and an event that nobody has a case for makes no difference.
TEST(whatHasNoSignIsNoticed)
{
    Shot         shot;
    const Scene  before = check::bare(2, State::Working);
    const Scene  with   = check::withEvent(before, EventKind::kKinds, kSceneNow, 0);
    const Layout l      = placed(before, kSizes[0]);
    CHECK(with.events.size() == 1);
    int differs = 0;
    for (int i = 0; i < 50; ++i) {
        shot.draw(before, l, kSceneNow + i * 100, 10 + i * .1);
        const Seen a(shot.g);
        shot.draw(with, l, kSceneNow + i * 100, 10 + i * .1);
        differs += clearlyDiffers(a, Seen(shot.g));
    }
    CHECK_NOTE(differs == 0, std::to_string(differs) + " pictures differ");
}

TEST(everyKindOfEventHasASign)
{
    constexpr double kFor = 5, kStep = .1;
    Shot             shot;
    for (int k = 0; k < kEventKinds; ++k) {
        const auto  kind   = static_cast<EventKind>(k);
        const Scene before = check::readyFor(check::bare(2, kind == EventKind::SessionWakes ? State::Idle : State::Working), kind, 0);
        const Scene with   = check::withEvent(before, kind, kSceneNow, 0);
        CHECK_NOTE(std::any_of(with.events.begin(), with.events.end(), [&](const Event& e) { return e.kind == kind; }),
                   eventKind(k) + " is not in its scene");

        // The event taken out and all else left. For those that nothing else in the scene
        // tells: a call has its node whether or not the organ moves for it.
        Scene silent = with;
        std::erase_if(silent.events, [&](const Event& e) { return e.kind == kind; });
        const bool alone = kind == EventKind::CallStarts || kind == EventKind::SessionCompacts
                        || kind == EventKind::MessageCharges || kind == EventKind::MessageLands
                        || kind == EventKind::MessageFails;

        const Layout was = placed(before, kSizes[0]), is = placed(with, kSizes[0]);
        int          differs = 0, byItself = 0;
        for (double age = 0; age <= kFor; age += kStep) {
            const std::int64_t now = kSceneNow + static_cast<std::int64_t>(age * 1000);
            shot.draw(with, is, now, 10 + age);
            const Seen a(shot.g);
            shot.draw(before, was, now, 10 + age);
            differs += clearlyDiffers(a, Seen(shot.g));
            if (alone) {
                shot.draw(silent, is, now, 10 + age);
                byItself += clearlyDiffers(a, Seen(shot.g));
            }
        }
        CHECK_NOTE(differs > 0, eventKind(k) + " has no sign");
        CHECK_NOTE(!alone || byItself > 0, eventKind(k) + " only shows what was there without it");
    }
}

TEST(aSceneWithEverythingIsDrawn)
{
    const Scene s = check::everyKind();
    for (int k = 0; k < kNodeKinds; ++k)
        CHECK_NOTE(std::any_of(s.nodes.begin(), s.nodes.end(), [&](const Node& n) { return n.kind == static_cast<NodeKind>(k); }),
                   nodeKind(k) + " is missing");
    for (int k = 0; k < kEventKinds; ++k)
        CHECK_NOTE(std::any_of(s.events.begin(), s.events.end(), [&](const Event& e) { return e.kind == static_cast<EventKind>(k); }),
                   eventKind(k) + " is missing");
    Shot shot;
    for (const Size z : kSizes) {
        const Layout l = placed(s, z);
        CHECK_NOTE(l.complete, at(6, z) + " does not fit");
        shot.draw(s, l, kSceneNow);
        for (const std::string& p : checkClaims(shot.g, shot.style, z.W, z.H, look().stream ? 1.f : 0.f).problems)
            CHECK_NOTE(false, at(6, z) + ": " + p);
    }
}

TEST(everyNodeOfTheHourIsInThePicture)
{
    Shot shot;
    for (int n = 0; n <= 14; ++n)
        for (const bool rush : {false, true})
            for (const Size z : kSizes) {
                const Scene       s     = rush ? check::burst(check::madeUp(n)) : check::madeUp(n);
                const std::string where = at(n, z) + (rush ? " in a burst" : "");
                const Layout      l     = placed(s, z);
                CHECK_NOTE(l.complete, where + " does not fit");
                shot.draw(s, l, kSceneNow);

                std::size_t here = 0, all = 0;
                for (const Node& q : s.nodes)
                    if (q.atMs <= kSceneNow && kSceneNow - q.atMs < kHour) {
                        ++all;
                        here += present(s, q);
                    }
                const Seen  seen(shot.g);
                std::size_t drawn = 0;
                for (const std::uint64_t form : nodeForms())
                    drawn += instances(seen, form);
                CHECK_NOTE(drawn >= here && drawn <= all,
                           where + ": " + std::to_string(drawn) + " drawn of " + std::to_string(here));

                for (const Session& q : s.sessions)
                    if (q.life.goneMs == 0 && q.name.str().size() <= 20)
                        CHECK_NOTE(shot.says(q.name.str()), where + " cuts \"" + q.name.str() + "\"");
            }
}

TEST(titlesFollowThePlaces)
{
    Shot shot;
    for (int n = 1; n <= 14; ++n)
        for (const Size z : kSizes) {
            // The clock goes on by a second and the first session starts a dozen calls.
            const Scene  s     = tagged(check::burst(check::madeUp(n)));
            const Layout first = placed(s, z);
            shot.draw(s, first, kSceneNow);
            checkTitles(s, first, shot, at(n, z));

            Scene next  = s;
            next.madeMs = kSceneNow + 1000;
            for (int i = 0; i < 12; ++i)
                next = check::withNode(std::move(next), 0, static_cast<NodeKind>(i % kNodeKinds),
                                       kSceneNow + 400 + i * 40, Outcome::Running);
            next                = tagged(std::move(next));
            const Layout second = placed(next, z, &first);
            CHECK_NOTE(second.complete, at(n, z) + " does not fit after a second");
            shot.draw(next, second, next.madeMs + 100, 11.1);
            checkTitles(next, second, shot, at(n, z) + " a second later");
        }
}

TEST(aNodeKeepsItsPlaceWhenAnotherComes)
{
    for (int n = 1; n <= 14; ++n)
        for (const Size z : kSizes) {
            const Scene  s      = check::madeUp(n);
            const Layout before = placed(s, z), after = placed(check::withOneMoreTool(s), z, &before);
            int          moved = 0, gone = 0, stayed = 0;
            for (const Place& p : before.nodes) {
                if (p.v[symbiont::kLetGo] > 0)
                    continue;
                const Place* q = after.node(p.key);
                if (!q || q->v[symbiont::kLetGo] > 0) {
                    ++gone;
                    continue;
                }
                ++stayed;
                moved += apart(p.x * before.scale, q->x * after.scale, .5f) || apart(p.y * before.scale, q->y * after.scale, .5f);
            }
            CHECK_NOTE(stayed > 0, at(n, z) + ": no node has a place");
            CHECK_NOTE(moved == 0, at(n, z) + ": moved " + std::to_string(moved));
            // The new one is 14 letters long at most and may need the room of two short ones.
            CHECK_NOTE(gone <= 3, at(n, z) + ": let go for one new node " + std::to_string(gone));
        }
}

TEST(drawingIsCheap)
{
    Shot                shot;
    const Scene         s = check::burst(check::madeUp(14));
    const Layout        l = placed(s, kSizes[1]);
    std::vector<double> ms;
    for (int i = 0; i < 61; ++i) {
        const auto start = std::chrono::steady_clock::now();
        shot.draw(s, l, kSceneNow + i * 16, 10 + i * .016);
        ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::sort(ms.begin(), ms.end());
    const double median = ms[ms.size() / 2];
    std::printf("  %zu nodes: %.2f ms for one picture, the slowest %.2f\n", s.nodes.size(), median, ms.back());
    // The aim is 4. A build machine is slow and shared.
    CHECK_NOTE(median < 12, std::to_string(median) + " ms");
}
