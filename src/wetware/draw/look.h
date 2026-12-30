#pragma once

#include "draw/canvas.h"
#include "scene/scene.h"

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string_view>
#include <vector>

// What a look is: a function that finds places, a function that draws, and at
// most one background shader. It gets no files, windows, device or wall clock.
namespace cx::wet {

enum class PanelKind { Terminal, Agent, Work, Tasks };

// The size of panels in a look's own units, before the scale.
struct PanelSize {
    float terminalW = 460, agentW = 370, workW = 330, tasksW = 340;
    float text = 14.5f, line = 19;
    float head = 34;   // height without rows; also the height of a folded panel
    int   terminalRows = 9, idleRows = 5, agentRows = 6, workRows = 5, taskRows = 12;
};

// A session or a panel, where it is.
//
// `x`, `y`, `hw` and `hh` are on the picture plane at rest, in look units, with
// the perspective of `z` already in them: that is the space in which nothing may
// overlap. `w` and `h` are the panel's own size. `v` is the look's own.
struct Place {
    Key       key = 0;
    PanelKind kind = PanelKind::Terminal;   // panels only
    bool      folded = false;               // only its title line
    int       rows   = 0;                   // room for that many
    float     x = 0, y = 0, hw = 0, hh = 0, z = 0;
    float     w = 0, h = 0;
    std::array<float, 8> v{};
};

struct Layout {
    float              scale = 1;   // look units to pixels
    float              W = 0, H = 0;   // of the picture in pixels
    float              ui = 1;         // the scaling of the monitor, 1.5 is 150 percent
    std::vector<Place> sessions;
    std::vector<Place> panels;
    std::vector<Place> nodes;       // of Scene::nodes, the look's own choice, by key
    std::vector<float> extra;       // the look's own, not blended
    bool               complete = false;

    const Place* session(Key k) const;
    const Place* panel(Key k) const;
    const Place* node(Key k) const;
};

// A panel that wants a place, made by the core from the scene, the look's
// PanelSize and what had to be folded.
struct Wanted {
    Key       key     = 0;
    PanelKind kind    = PanelKind::Terminal;
    int       index   = 0;    // into the scene's list of that kind
    int       session = 0;
    int       agent   = -1;   // for work: the subagent it hangs on, else -1
    int       rows    = 0;
    bool      folded  = false;
    float     w = 0, h = 0;
};

// One attempt at a layout. The core makes it and calls the look, with a smaller
// shrink or more folded panels, until everything fits.
struct LayoutTask {
    const Scene&        scene;
    const Metrics&      metrics;
    float               W = 0, H = 0;   // pixels
    float               ui = 1;         // scaling of the monitor
    PanelSize           size;
    std::vector<int>    sessions;       // the ones that want a place, without those that left
    std::vector<Wanted> wanted;
    float               shrink = 1;

    // Not null when sessions and picture are the same as last time. Then
    // whatever is in it keeps its place, and only new panels look for one. Set
    // out.scale to previous->scale in that case. Return false when they do not
    // fit, and the core asks for a full layout.
    const Layout* previous = nullptr;

    // The place a panel had, when it still fits there. Null for a new panel and
    // for one that changed its size.
    const Place* kept(const Wanted& w) const;

    // sqrt(fill * free area / area), at most `most`, times shrink, and never so
    // small that text falls below 13 pixels at 100 percent. Sets `atFloor` when
    // it would. `most` is for 100 percent too.
    float fitScale(float area, float fill, float most);
    bool  atFloor = false;
    // Below 1 when everything is folded already and it still does not fit. Small
    // text is better than text on top of text.
    float floor = 1;

    // The height of the stream at the top, in pixels. It covers the left 75
    // percent of the picture. No text may be there.
    static constexpr float kStreamH = 236;   // at 100 percent
    bool                   stream = true;   // Look::stream
    float                  streamH() const { return stream ? kStreamH * ui : 0; }
};

struct Look;

// Everything a look may use to draw one frame.
struct Frame {
    const Look&   look;
    Canvas&       g;
    const Scene&  scene;
    const Layout& layout;   // blended while it glides
    std::int64_t  now = 0;  // ms, for records
    double        t   = 0;  // s, runs evenly, for drift
    float         W = 0, H = 0;   // of the picture in look units: pixels / layout.scale
    Style&        style;

    // For "dim what is quiet", from dimQuiet(). Everything is drawn at `quiet` until a
    // look says with AtLevel that it belongs to a session or a message. Without
    // dimming all levels are 1.
    struct Level {
        float body = 1, panels = 1;
    };
    float              quiet = 1;
    std::vector<Level> levels = {};   // by session, empty when nothing is dimmed

    float level(int session) const { return of(session).body; }
    float panelLevel(int session) const { return of(session).panels; }
    // For the light of a session in a look's own background shader, whose picture is
    // dimmed as a whole: a factor that brings it to `level`.
    float inBackground(float level) const { return level / quiet; }

private:
    Level of(int i) const
    {
        const auto k = static_cast<std::size_t>(i);
        return levels.empty() ? Level{} : i >= 0 && k < levels.size() ? levels[k] : Level{quiet, quiet};
    }
};

// Everything that is drawn while it lives has this level.
class AtLevel {
public:
    AtLevel(Canvas& g, float level) : g_(g), before_(g.level) { g.level = g.solids.level = level; }
    ~AtLevel() { g_.level = g_.solids.level = before_; }
    AtLevel(const AtLevel&)            = delete;
    AtLevel& operator=(const AtLevel&) = delete;

private:
    Canvas& g_;
    float   before_;
};

struct Look {
    const char*    id;       // "cortex": settings, tests
    const wchar_t* title;    // "Cortex": the tray menu
    PanelSize      size;
    // Puts every session and every wanted panel into `out`, and out.scale.
    // False when something found no place.
    bool (*layout)(LayoutTask& task, Layout& out);
    void (*draw)(Frame& f);
    // Compiled pixel shader for the background, empty for the haze.
    std::span<const std::uint8_t> background;
    // For a look with solids, see draw/kit.h.
    LookShaders shaders = {};
    // Whether it draws the stream of calls at the top. One that shows every call where it
    // happened does not need it, and has the room for itself.
    bool stream = true;
};

// All of them, in the order of the menu. The first one is the default.
std::span<const Look* const> looks();
const Look*                  findLook(std::string_view id);

} // namespace cx::wet
