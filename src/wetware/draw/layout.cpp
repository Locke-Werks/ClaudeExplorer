#include "draw/core.h"

#include <algorithm>
#include <cmath>

namespace cx::wet {
namespace {

constexpr float kSmallest = 13;    // pixels of text at 100 percent
constexpr float kShrink   = .95f;
constexpr int   kAttempts = 160;

const Place* find(const std::vector<Place>& in, Key k)
{
    for (const Place& p : in)
        if (p.key == k)
            return &p;
    return nullptr;
}

} // namespace

const Place* Layout::session(Key k) const { return find(sessions, k); }
const Place* Layout::panel(Key k) const { return find(panels, k); }
const Place* Layout::node(Key k) const
{
    const auto at = std::lower_bound(nodes.begin(), nodes.end(), k,
                                     [](const Place& p, Key key) { return p.key < key; });
    return at != nodes.end() && at->key == k ? &*at : nullptr;
}

const Place* LayoutTask::kept(const Wanted& w) const
{
    const Place* p = previous ? previous->panel(w.key) : nullptr;
    return p && std::fabs(p->w - w.w) < .5f && std::fabs(p->h - w.h) < .5f ? p : nullptr;
}

float LayoutTask::fitScale(float area, float fill, float most)
{
    const float least = kSmallest * ui / size.text * floor;
    const float room  = W * std::max(H - streamH() - 24 * ui, 1.f);
    const float k     = std::min(std::sqrt(fill * room / std::max(area, 1.f)), most * ui) * shrink;
    if (k > least)
        return k;
    atFloor = true;
    return least;
}

// --------------------------------------------------------------- the search

Place placeFor(const Wanted& w)
{
    Place p;
    p.key    = w.key;
    p.kind   = w.kind;
    p.folded = w.folded;
    p.rows   = w.rows;
    p.w      = w.w;
    p.h      = w.h;
    return p;
}

namespace {

int capped(std::size_t have, int most) { return std::min(static_cast<int>(have), most); }

std::vector<Wanted> wantedBy(const Scene& s, const PanelSize& z)
{
    std::vector<Wanted> out;
    const auto          add = [&](PanelKind kind, Key key, std::size_t index, int session, int agent,
                         float w, int rows) {
        Wanted p;
        p.key     = key;
        p.kind    = kind;
        p.index   = static_cast<int>(index);
        p.session = session;
        p.agent   = agent;
        p.rows    = rows;
        p.w       = w;
        p.h       = z.head + static_cast<float>(rows) * z.line;
        out.push_back(p);
    };

    for (std::size_t i = 0; i < s.sessions.size(); ++i) {
        const Session& q = s.sessions[i];
        if (!q.life.goneMs && !q.rows.empty())
            add(PanelKind::Terminal, q.key, i, static_cast<int>(i), -1, z.terminalW,
                capped(q.rows.size(), q.state == State::Working ? z.terminalRows : z.idleRows));
    }
    for (std::size_t i = 0; i < s.agents.size(); ++i) {
        const Agent& a = s.agents[i];
        if (!a.life.goneMs)
            add(PanelKind::Agent, a.key, i, a.session, a.parent, z.agentW,
                capped(a.rows.size(), z.agentRows));
    }
    for (std::size_t i = 0; i < s.work.size(); ++i) {
        const Work& w = s.work[i];
        if (!w.life.goneMs)
            add(PanelKind::Work, w.key, i, w.session, w.agent, z.workW,
                capped(w.rows.size(), z.workRows));
    }
    for (std::size_t i = 0; i < s.tasks.size(); ++i) {
        const TaskList& t = s.tasks[i];
        if (!t.life.goneMs && !t.items.empty())
            add(PanelKind::Tasks, t.key, i, t.session, -1, z.tasksW,
                capped(t.items.size(), z.taskRows));
    }

    // A panel belongs to a session that is still here.
    std::erase_if(out, [&](const Wanted& w) {
        return s.sessions[static_cast<std::size_t>(w.session)].life.goneMs != 0;
    });
    return out;
}

void fold(Wanted& w, const PanelSize& z)
{
    w.folded = true;
    w.rows   = 0;
    w.h      = z.head;
}

// Which panels lose their rows first when there is not enough room.
std::vector<std::size_t> foldOrder(const Scene& s, const std::vector<Wanted>& wanted)
{
    struct Rank {
        int          group;
        std::int64_t age;
        std::size_t  at;
    };
    std::vector<Rank> order;
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        const Wanted&  w = wanted[i];
        const Session& q = s.sessions[static_cast<std::size_t>(w.session)];
        if (w.rows == 0)
            continue;

        int          group = 6;
        std::int64_t at    = q.lastCallMs;
        const bool   works = q.state == State::Working;
        if (w.kind == PanelKind::Work) {
            const Work& k = s.work[static_cast<std::size_t>(w.index)];
            group         = k.kind == WorkKind::Tool ? 0 : works ? 6 : 1;
            at            = k.startedMs;
        } else if (!works && w.kind != PanelKind::Agent) {
            group = 1;
        } else if (w.kind == PanelKind::Agent) {
            group = s.agents[static_cast<std::size_t>(w.index)].running ? 5 : 2;
        } else if (w.kind == PanelKind::Tasks) {
            group = 3;
        } else {
            group = 4;
        }
        order.push_back({group, at, i});
    }
    std::stable_sort(order.begin(), order.end(), [](const Rank& a, const Rank& b) {
        return a.group != b.group ? a.group < b.group : a.age < b.age;
    });
    std::vector<std::size_t> out;
    for (const Rank& r : order)
        out.push_back(r.at);
    return out;
}

bool sameSessions(const Scene& s, const std::vector<int>& live, const Layout& l)
{
    std::size_t have = 0;
    for (const int i : live)
        have += l.session(s.sessions[static_cast<std::size_t>(i)].key) != nullptr;

    // Places of those that left do not count, and there is one for each.
    std::size_t gone = 0;
    for (const Session& q : s.sessions)
        gone += q.life.goneMs && l.session(q.key);
    return have == live.size() && l.sessions.size() == have + gone;
}

// Those that left stay where they were until their exit is over.
void addGhosts(const Scene& s, const Layout* previous, Layout& out)
{
    if (!previous)
        return;
    const float k     = previous->scale / out.scale;
    const auto  ghost = [&](Place p) {
        p.x *= k;
        p.y *= k;
        p.z *= k;
        return p;
    };
    for (const Session& q : s.sessions)
        if (const Place* p = previous->session(q.key); p && !out.session(q.key))
            out.sessions.push_back(ghost(*p));

    const auto panel = [&](Key key) {
        if (const Place* p = previous->panel(key); p && !out.panel(key))
            out.panels.push_back(ghost(*p));
    };
    for (const Session& q : s.sessions)
        if (!q.rows.empty())
            panel(q.key);
    for (const Agent& a : s.agents)
        panel(a.key);
    for (const Work& w : s.work)
        panel(w.key);
    for (const TaskList& t : s.tasks)
        panel(t.key);
}

} // namespace

Layout findLayout(const Look& look, const Scene& scene, const Metrics& metrics, float W, float H,
                  float ui, const Layout* previous)
{
    std::vector<int> live;
    for (std::size_t i = 0; i < scene.sessions.size(); ++i)
        if (!scene.sessions[i].life.goneMs)
            live.push_back(static_cast<int>(i));

    const std::vector<Wanted> wanted = wantedBy(scene, look.size);

    float      floor   = 1;
    const auto attempt = [&](std::vector<Wanted> list, float shrink, const Layout* keep,
                             bool& atFloor, Layout& out) {
        LayoutTask task{scene, metrics};
        task.W        = W;
        task.H        = H;
        task.ui       = ui;
        task.size     = look.size;
        task.stream   = look.stream;
        task.sessions = live;
        task.wanted   = std::move(list);
        task.shrink   = shrink;
        task.floor    = floor;
        task.previous = keep;

        out        = {};
        out.W      = W;
        out.H      = H;
        out.ui     = ui;
        const bool ok = look.layout(task, out);
        std::sort(out.nodes.begin(), out.nodes.end(),
                  [](const Place& a, const Place& b) { return a.key < b.key; });
        atFloor       = task.atFloor;
        out.complete  = ok;
        return ok;
    };

    Layout out;
    bool   atFloor = false;

    // Everything stays, and only what is new looks for a place.
    if (previous && previous->complete && previous->W == W && previous->H == H &&
        previous->ui == ui && sameSessions(scene, live, *previous)) {
        // What a panel had it keeps, unless `grow` and it needs more.
        const auto list = [&](bool grow, bool foldNew, bool unfoldOne) {
            std::vector<Wanted> l = wanted;
            for (Wanted& w : l) {
                const Place* p = previous->panel(w.key);
                if (!p) {
                    if (foldNew)
                        fold(w, look.size);
                    continue;
                }
                if (p->folded && unfoldOne && w.rows > 0) {
                    unfoldOne = false;
                    continue;
                }
                if (p->folded || !grow || w.rows <= p->rows) {
                    w.folded = p->folded;
                    w.rows   = p->rows;
                    w.w      = p->w;
                    w.h      = p->h;
                }
            }
            return l;
        };
        // A look does not know the place of a session that is leaving, so nobody
        // grows into it before the exit is over.
        const bool leaves = std::any_of(
            scene.sessions.begin(), scene.sessions.end(),
            [&](const Session& q) { return q.life.goneMs && previous->session(q.key); });
        if ((leaves && attempt(list(false, false, false), 1, previous, atFloor, out)) ||
            attempt(list(true, false, true), 1, previous, atFloor, out) ||
            attempt(list(true, false, false), 1, previous, atFloor, out) ||
            attempt(list(false, false, false), 1, previous, atFloor, out) ||
            attempt(list(false, true, false), 1, previous, atFloor, out)) {
            addGhosts(scene, previous, out);
            return out;
        }
    }

    const std::vector<std::size_t> order  = foldOrder(scene, wanted);
    std::vector<Wanted>            list   = wanted;
    std::size_t                    folded = 0;
    float                          shrink = 1;
    for (int k = 0; k < kAttempts; ++k) {
        if (attempt(list, shrink, nullptr, atFloor, out))
            break;
        if (!atFloor) {
            shrink *= kShrink;
            continue;
        }
        if (folded == order.size())
            floor *= kShrink;
        const std::size_t more = std::max<std::size_t>(1, order.size() / 24);
        for (std::size_t i = 0; i < more && folded < order.size(); ++i)
            fold(list[order[folded++]], look.size);
        shrink = std::min(1.f, shrink * 1.1f);
    }
    addGhosts(scene, previous, out);
    return out;
}

Layout blend(const Layout& from, const Layout& to, float u)
{
    if (u >= 1 || from.W != to.W || from.H != to.H)
        return to;

    const float scale = from.scale + (to.scale - from.scale) * u;
    const float ka = from.scale / scale, kb = to.scale / scale;
    const auto  m = [u](float a, float b) { return a + (b - a) * u; };

    const auto on = [&](const std::vector<Place>& b, const auto& before) {
        std::vector<Place> r = b;
        for (Place& p : r) {
            const Place* o = before(p.key);
            if (!o) {
                p.x *= kb;
                p.y *= kb;
                p.z *= kb;
                continue;
            }
            p.x  = m(o->x * ka, p.x * kb);
            p.y  = m(o->y * ka, p.y * kb);
            p.z  = m(o->z * ka, p.z * kb);
            p.hw = m(o->hw, p.hw);
            p.hh = m(o->hh, p.hh);
            p.w  = m(o->w, p.w);
            p.h  = m(o->h, p.h);
            for (std::size_t i = 0; i < p.v.size(); ++i)
                p.v[i] = m(o->v[i], p.v[i]);
        }
        return r;
    };

    Layout r   = to;
    r.scale    = scale;
    r.sessions = on(to.sessions, [&](Key key) { return from.session(key); });
    r.panels   = on(to.panels, [&](Key key) { return from.panel(key); });
    r.nodes    = on(to.nodes, [&](Key key) { return from.node(key); });
    return r;
}

} // namespace cx::wet
