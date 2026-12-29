#include "draw/core.h"
#include "scene/text_maker.h"

#include <algorithm>
#include <cmath>

namespace cx::wet {
namespace {

// Small signs in front of a row. The only words here that are not from a session.
const Text& sign(char c)
{
    static const Text shell = TextMaker::make(">"), monitor = TextMaker::make("~"),
                      done = TextMaker::make("x"), open = TextMaker::make("-");
    return c == '>' ? shell : c == '~' ? monitor : c == 'x' ? done : open;
}

// Pen for the inside of one panel.
struct Inside {
    Canvas&         g;
    V3              tl, ux, uy;
    float           w = 0;
    const PanelInk& ink;
    float           bright = 1;

    V3 at(float x, float y) const { return tl + ux * x + uy * y; }

    float text(Font f, float size, float x, float y, Col c, const Text& t, float maxW) const
    {
        return g.text(f, size, at(x, y), ux, uy, c * bright, t, maxW);
    }
};

Col inkOf(const PanelInk& k, Tone t)
{
    return t == Tone::Command ? k.command : t == Tone::Quiet ? k.quiet : k.prose;
}

void title(const Inside& in, const Text& strong, const Text& rest)
{
    float x = 10;
    if (!strong.empty())
        x += in.text(Font::Head, 14.5f, x, 17, in.ink.frame * 1.3f, strong, in.w * .5f) + 10;
    in.text(Font::Mono, 13, x, 17, in.ink.prose, rest, in.w - x - 8);
}

void rows(const Inside& in, const std::vector<Row>& all, int room, const PanelSize& z)
{
    const int n     = std::min(static_cast<int>(all.size()), room);
    const int first = static_cast<int>(all.size()) - n;
    for (int i = 0; i < n; ++i) {
        const Row&  r     = all[static_cast<std::size_t>(first + i)];
        const float newer = .55f + .45f * (i + 1) / n;
        in.text(Font::Mono, z.text, 10, 43 + i * z.line, inkOf(in.ink, r.tone) * newer, r.text,
                in.w - 18);
    }
}

void tasks(const Inside& in, const TaskList& t, int room, const PanelSize& z)
{
    in.text(Font::Head, 15, 10, 17, in.ink.prose * 1.6f, doneText(t), in.w - 18);

    // How far it is, as a line under the title.
    const float full = in.w - 2;
    const float share = t.items.empty() ? 0 : static_cast<float>(t.done) / t.items.size();
    in.g.line(in.at(1, 23), in.at(1 + full, 23), 1, 1, in.ink.prose * (.3f * in.bright));
    if (share > 0)
        in.g.line(in.at(1, 23), in.at(1 + full * share, 23), 2.4f, 2.4f, in.ink.prose * (1.4f * in.bright));

    // Around the first one that is open, with a few finished ones above.
    const int have  = static_cast<int>(t.items.size());
    const int first = have > room ? std::clamp(t.done - 4, 0, have - room) : 0;
    for (int i = 0; i < room && first + i < have; ++i) {
        const Todo& it = t.items[static_cast<std::size_t>(first + i)];
        const Col   c  = it.state == TodoState::Active ? in.ink.command
                         : it.state == TodoState::Done ? in.ink.quiet
                                                       : in.ink.prose;
        const char  s  = it.state == TodoState::Active ? '>' : it.state == TodoState::Done ? 'x' : '-';
        const float x  = 10 + std::min(it.depth, 6) * 14.f;
        const float y  = 40 + i * z.line;
        in.text(Font::Mono, z.text, x, y, c, sign(s), 20);
        in.text(Font::Mono, z.text, x + 17, y, c, it.text, in.w - x - 26);
    }
}

} // namespace

std::vector<Drawable> drawables(const Frame& f)
{
    std::vector<Drawable> out;
    const auto add = [&](PanelKind kind, Key key, std::size_t index, int session, int agent,
                         const Life& life) {
        const Place* p = f.layout.panel(key);
        if (!p)
            return;
        const Life& owner = f.scene.sessions[static_cast<std::size_t>(session)].life;
        Drawable    d;
        d.place    = p;
        d.kind     = kind;
        d.index    = static_cast<int>(index);
        d.session  = session;
        d.agent    = agent;
        d.presence = std::min(presence(life, f.now), presence(owner, f.now));
        out.push_back(d);
    };

    const Scene& s = f.scene;
    for (std::size_t i = 0; i < s.sessions.size(); ++i)
        if (!s.sessions[i].rows.empty())
            add(PanelKind::Terminal, s.sessions[i].key, i, static_cast<int>(i), -1,
                s.sessions[i].life);
    for (std::size_t i = 0; i < s.agents.size(); ++i)
        add(PanelKind::Agent, s.agents[i].key, i, s.agents[i].session, s.agents[i].parent,
            s.agents[i].life);
    for (std::size_t i = 0; i < s.work.size(); ++i)
        add(PanelKind::Work, s.work[i].key, i, s.work[i].session, s.work[i].agent, s.work[i].life);
    for (std::size_t i = 0; i < s.tasks.size(); ++i)
        if (!s.tasks[i].items.empty())
            add(PanelKind::Tasks, s.tasks[i].key, i, s.tasks[i].session, -1, s.tasks[i].life);
    return out;
}

void panel(Frame& f, const Drawable& d, V3 centre, V3 ux, V3 uy, const PanelInk& ink)
{
    if (d.presence <= .004f)
        return;

    const Place&     p  = *d.place;
    const PanelSize& z  = f.look.size;
    const Session&   s  = f.scene.sessions[static_cast<std::size_t>(d.session)];
    Canvas&          g  = f.g;
    const float      br = ink.bright * d.presence;

    // It opens from its title line, and its text comes with the space for it.
    const float h  = z.head + (p.h - z.head) * ease(d.presence);
    const V3    tl = centre - ux * (p.w / 2) - uy * (p.h / 2);
    const V3    c  = tl + ux * (p.w / 2) + uy * (h / 2);
    const bool  leaving = s.life.goneMs != 0 || d.presence < .5f;

    g.busy = s.state == State::Working && !leaving;
    if (!leaving)
        g.claim(centre, ux, uy, p.w / 2, p.h / 2);
    g.rect(c, ux, uy, p.w / 2, h / 2, ink.radius, ink.border, ink.frame * (.55f * br), ink.fill,
           ink.occ * d.presence);
    if (ink.header > 0)
        g.rect(tl + ux * (p.w / 2) + uy * 12.f, ux, uy, p.w / 2 - 1, 11, std::min(4.f, ink.radius),
               0, ink.frame * br, ink.header, 0);
    if (ink.accent) {
        const Col k = ink.frame * (1.4f * br);
        g.line(tl + ux * 3.f + uy * 1.f, tl + ux * 44.f + uy * 1.f, 2.4f, 2.4f, k);
        g.line(tl + ux * 1.f + uy * 3.f, tl + ux * 1.f + uy * 26.f, 2.4f, 2.4f, k);
    }

    const Inside in{g, tl, ux, uy, p.w, ink, br};
    const int    room =
        std::min(p.rows, static_cast<int>(std::max(0.f, (h - z.head) / z.line + .01f)));
    const auto i = static_cast<std::size_t>(d.index);
    switch (d.kind) {
    case PanelKind::Terminal:
        title(in, Text(), s.activity.empty() ? s.prompt : s.activity);
        rows(in, s.rows, room, z);
        break;
    case PanelKind::Agent: {
        const Agent& a = f.scene.agents[i];
        title(in, a.type, a.task);
        rows(in, a.rows, room, z);
        break;
    }
    case PanelKind::Work: {
        const Work& w = f.scene.work[i];
        title(in, w.kind == WorkKind::Tool ? w.tool : sign(w.kind == WorkKind::Monitor ? '~' : '>'),
              w.label);
        rows(in, w.rows, room, z);
        break;
    }
    case PanelKind::Tasks:
        tasks(in, f.scene.tasks[i], room, z);
        break;
    }
    g.busy = false;
}

void stream(Frame& f, Col tool, Col text)
{
    constexpr int   kRows = 9;
    constexpr float kSize = 17, kLine = 22, kWho = 260, kTool = 210;

    Canvas&     g  = f.g;
    const float ui = f.layout.ui;
    const float W = f.layout.W / ui, H = f.layout.H / ui;
    const V3    at{-W / 2 + 40, -H / 2 + 46, 0};
    const float maxW = W * .72f;

    const std::size_t from  = g.inst.size();
    const float       scale = g.scale();
    g.setScale(ui);

    int k = 0;
    for (std::size_t i = f.scene.calls.size(); i-- > 0 && k < kRows;) {
        const Call& c = f.scene.calls[i];
        if (c.atMs > f.now)
            continue;

        // A new line pushes the others down and is bright for a moment. A call
        // from before anyone looked is simply there.
        const std::int64_t age   = sinceSeen(f.scene, c.atMs, f.now);
        static thread_local float slide = 0;
        if (k == 0)
            slide = 1 - ease(age / 220.f);
        float light = std::pow(1 - k / static_cast<float>(kRows), 1.3f);
        if (k == 0)
            light *= 1.6f - .6f * ease(age / 900.f);
        // The last minute of its hour.
        light *= std::clamp((3'600'000 - (f.now - c.atMs)) / 60'000.f, 0.f, 1.f);

        const V3 o = at + kY * ((k - slide) * kLine);
        g.text(Font::Mono, kSize, o, kX, kY, text * (.55f * light), c.who, kWho);
        g.text(Font::Mono, kSize, o + kX * (kWho + kSize), kX, kY, tool * light, c.tool, kTool);
        const float x = kWho + kTool + 10 + kSize * 2;
        g.text(Font::Mono, kSize, o + kX * x, kX, kY, text * light, c.text, maxW - x);
        ++k;
    }

    g.pin(from);
    g.setScale(scale);
}

} // namespace cx::wet
