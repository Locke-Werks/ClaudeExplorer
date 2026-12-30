#include "draw/core.h"
#include "draw/motion.h"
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
    std::int64_t    now    = 0;

    float sinceRow(const Row& r) const
    {
        return r.atMs == 0 ? 1e6f : static_cast<float>(now - r.atMs) / 1000;
    }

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

    // Lines that came together are typed one after the other. Those before them
    // slide up, unless there was room below.
    std::vector<float> age(static_cast<std::size_t>(n));
    float              since = 0;
    for (int i = 0; i < n; ++i) {
        const Row& r = all[static_cast<std::size_t>(first + i)];
        const bool same = i > 0 && r.atMs != 0 && r.atMs == all[static_cast<std::size_t>(first + i - 1)].atMs;
        since    = same ? std::min(since + .07f, .35f) : 0;
        age[static_cast<std::size_t>(i)] = in.sinceRow(r) - since;
    }
    const float youngest = n > 0 ? in.sinceRow(all.back()) : 1e6f;
    const float slide    = first > 0 ? 1 - out3(youngest / .16f) : 0;

    for (int i = 0; i < n; ++i) {
        const Row&  r = all[static_cast<std::size_t>(first + i)];
        const float a = age[static_cast<std::size_t>(i)];
        if (a < 0)
            continue;
        const float share = a / std::clamp(static_cast<float>(r.text.str().size()) / 260.f, .10f, .40f);
        const float newer = (.55f + .45f * (i + 1) / n) * (1 + .5f * std::exp(-a * 3.2f));
        const float y     = 43 + (i + slide) * z.line;
        const float w     = in.g.text(Font::Mono, z.text, in.at(10, y), in.ux, in.uy,
                                      inkOf(in.ink, r.tone) * (newer * in.bright), r.text, in.w - 18,
                                      share);
        if (share < 1)
            in.g.rect(in.at(std::min(15 + w, in.w - 8), y - 5), in.ux, in.uy, 4, 7, 0, 0,
                      in.ink.command * (1.2f * in.bright), 1, 0);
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
        d.level    = kind == PanelKind::Agent ? agentLevel(f, d.index) : f.panelLevel(session);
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
    const V3         tl = centre - ux * (p.w / 2) - uy * (p.h / 2);
    const bool       leaving = s.life.goneMs != 0 || d.presence < .5f;
    const AtLevel    at(g, d.level);

    // A new line kicks the frame, and only that: a whole panel that lights up with
    // each line flickers when lines come fast.
    const auto              i    = static_cast<std::size_t>(d.index);
    const std::vector<Row>* mine = d.kind == PanelKind::Terminal ? &s.rows
                                   : d.kind == PanelKind::Agent  ? &f.scene.agents[i].rows
                                   : d.kind == PanelKind::Work   ? &f.scene.work[i].rows
                                                                 : nullptr;
    const std::int64_t last = !mine || mine->empty() ? 0 : mine->back().atMs;
    const float kick = last == 0 ? 0 : hit(static_cast<float>(f.now - last) / 1000, .02f, 7);

    // It opens from a bright line across its middle and shuts again, and its text
    // comes when there is room for it.
    const float open = sat(d.presence * 1.25f), wide = out3(d.presence * 2.6f), shut = 1 - d.presence;
    const float hh = std::max(1.5f, p.h / 2 * open), hw = p.w / 2 * wide;
    const float ink_ = sat((d.presence - .55f) / .4f);
    const float br   = ink.bright * ink_;

    g.busy = s.state == State::Working && !leaving;
    if (!leaving)
        g.claim(centre, ux, uy, p.w / 2, p.h / 2);
    g.rect(centre, ux, uy, hw, hh, std::min(ink.radius, hh), ink.border + 1.6f * shut + .8f * kick,
           ink.frame * ((.55f + 1.8f * shut * shut) * ink.bright * (1 + .55f * kick)),
           ink.fill, ink.occ * sat(d.presence * 3));
    if (shut > .02f)
        g.glow(centre, hw * 1.2f, ink.frame * (.5f * shut * ink.bright), 2.5f, .12f);
    if (ink_ <= 0) {
        g.busy = false;
        return;
    }
    if (ink.header > 0)
        g.rect(tl + ux * (p.w / 2) + uy * 12.f, ux, uy, p.w / 2 - 1, 11, std::min(4.f, ink.radius),
               0, ink.frame * br, ink.header, 0);
    if (ink.accent) {
        const Col k = ink.frame * (1.4f * br);
        g.line(tl + ux * 3.f + uy * 1.f, tl + ux * 44.f + uy * 1.f, 2.4f, 2.4f, k);
        g.line(tl + ux * 1.f + uy * 3.f, tl + ux * 1.f + uy * 26.f, 2.4f, 2.4f, k);
    }

    const Inside in{g, tl, ux, uy, p.w, ink, br, f.now};
    // While the layout glides, the panel is not yet as tall as its rows need.
    const int room = std::min(p.rows, static_cast<int>(std::max(0.f, (p.h - z.head) / z.line + .01f)));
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

void stream(Frame& f, Col tool, Col text, bool inked)
{
    const auto lit = [inked](Col c, float k) { return inked ? Col{c.r * k, c.g * k, c.b * k, c.a * k} : c * k; };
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

    int   k     = 0;
    float slide = 0;
    for (std::size_t i = f.scene.calls.size(); i-- > 0 && k < kRows;) {
        const Call& c = f.scene.calls[i];
        if (c.atMs > f.now)
            continue;

        // A new line pushes the others down and is bright for a moment. A call
        // from before anyone looked is simply there.
        // The others make room first, so that two lines never share a place.
        const float age = c.seenMs == 0 ? 1e6f : static_cast<float>(f.now - c.seenMs) / 1000;
        if (k == 0)
            slide = 1 - out3(age / .12f);
        float light = std::pow(1 - k / static_cast<float>(kRows), 1.3f) * (1 + .6f * std::exp(-age * 5));
        if (k == 0)
            light *= sat((age - .05f) / .05f);
        // Ink cannot cover more than all.
        if (inked)
            light = std::min(light, 1.f);
        // The last minute of its hour.
        light *= std::clamp((3'600'000 - (f.now - c.atMs)) / 60'000.f, 0.f, 1.f);
        // The older lines are dark at the end already, so they lose less than the rest.
        const AtLevel level(g, std::max(callLevel(f, -1, age), std::sqrt(f.quiet)));

        const V3 o = at + kY * (k == 0 ? 0 : (k - slide) * kLine);
        g.text(Font::Mono, kSize, o, kX, kY, lit(text, .55f * light), c.who, kWho);
        g.text(Font::Mono, kSize, o + kX * (kWho + kSize), kX, kY, lit(tool, light), c.tool, kTool);
        const float x = kWho + kTool + 10 + kSize * 2;
        g.text(Font::Mono, kSize, o + kX * x, kX, kY, lit(text, light), c.text, maxW - x,
               age / .28f);
        ++k;
    }

    g.pin(from);
    g.setScale(scale);
}

} // namespace cx::wet
