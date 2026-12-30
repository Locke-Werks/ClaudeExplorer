#pragma once

#include "draw/core.h"
#include "draw/motion.h"

#include <cmath>
#include <span>
#include <vector>

// What the looks made of solid matter share: ink that is dark on light, small words,
// terminals without a panel, ways around text.
//
// Such a look has a folder looks/<id> with its shaders, see looks/CMakeLists.txt, and
//
//     const Look kDatum{"datum", L"Datum", kSize, layout, draw, {}, {.solid = kSolid_datum, .glass = kGlass_datum}};
//
// Its draw() starts with `Solids& s = solids(f);`. Everything is in look units there. The
// numbers of the camera in Style are in pixels: camera() sets them from units.
namespace cx::wet {

using matter::Axes;
using matter::cross;
using matter::dot;
using matter::kZ;

// The solids of this picture, and says that there may be some. Without this call letters
// know nothing of depth, and the shaders of the look get no numbers.
Solids& solids(Frame& f);

// The camera, all lengths in look units. Without a call the distance is 2600 pixels at
// every scale of the layout, and then perspective changes with the number of sessions.
void camera(Frame& f, float dist, V3 at = {}, float yaw = 0, float pitch = 0, float roll = 0);

// ------------------------------------------------------------------- colors
// Light adds up and covers nothing: that is what looks on black use. Ink covers what is
// below by its alpha, so it can be dark on light. Dimming (AtLevel) takes light from both
// and leaves the cover as it is: on paper that gets dark, dark ink stays dark. Where that
// can no longer be read, take another ink.

inline Col ink(float r, float g, float b, float cover = 1) { return {r * cover, g * cover, b * cover, cover}; }
// Fades ink as a whole.
inline Col fade(Col c, float k) { return {c.r * k, c.g * k, c.b * k, c.a * k}; }
// 0xRRGGBB as in a design program, to linear light.
inline Col hex(unsigned v, float cover = 1)
{
    const auto f = [](unsigned b) {
        const float x = static_cast<float>(b) / 255;
        return x <= .04045f ? x / 12.92f : std::pow((x + .055f) / 1.055f, 2.4f);
    };
    return ink(f(v >> 16 & 255), f(v >> 8 & 255), f(v & 255), cover);
}

// ------------------------------------------------------------------- words
// Only what follows from the scene: counts, ages, times, shares, and a few fixed names
// for such numbers.

Text countText(std::int64_t n);        // "24"
Text moreText(int n);                  // "+3", for what found no room
Text agoText(std::int64_t ms);         // "38s", "12m", "3h 0m"
Text percentText(float share);         // "24%"
Text clockText(std::int64_t atMs);     // "14:03:22", local time
Text stateWord(const Session& s);      // "working", "waiting for you", "waiting on background work", "idle"
Text joined(const Text& a, const char* between, const Text& b);   // without `between` when one is empty

enum class Label {
    CallsLastHour,      // "calls, last hour"
    CallsAllSessions,   // "calls, all sessions"
    Context,            // "context"
    AgentRuns,          // "agent runs"
    AgentsRun,          // "agents run"
    InBackground,       // "in background"
    HourAgo,            // "60 min ago"
    Now,                // "now"
    Sessions,           // "sessions"
    Session,            // "session"
    Wait,               // "wait"
    Waits,              // "waits"
    AlsoChangedBy,      // "also changed by"
    kLabels
};
const Text& label(Label l);

// ------------------------------------------------------------------- drawing

struct Inks {
    Col command, prose, quiet;
};
// The end of a terminal: its last `n` rows, the baseline of the first at `o`, typed in as
// they come. Returns how many there are.
int terminal(Frame& f, const std::vector<Row>& rows, V3 o, V3 ux, V3 uy, float w, float size, float line, int n,
             const Inks& k);

// ------------------------------------------------------------------- places

// Where a point of the scene is in the picture: pixels from its middle, and in z the
// pixels that one unit has there.
V3 onScreen(const Frame& f, V3 p);
// Right, down and away of the camera in the scene: x and y for text that faces it.
Axes facing(const Style& s);

// ------------------------------------------------------------------- scene

// The messages that fly now, or have landed less than `after` seconds ago. A past one
// comes last: its words begin with its time, see Message::past.
struct Flying {
    const Message* m = nullptr;
    Flight         q;
    FlightTime     time;
};
std::vector<Flying> flying(const Frame& f, float after = 2.4f);

// How strong the newest call of a session still is: 1 at its peak, over in about
// `seconds`. `all` is beats(f.scene, f.now), to be made once per picture.
float callHit(const std::vector<Beat>& all, int session, float seconds = .5f);
// Seconds since the session began to wait for the user. Large when it does not.
float sinceWait(const Frame& f, int session);

// With those that have just left. See presence().
std::vector<int> agentsOf(const Scene& s, int session);   // into Scene::agents
std::vector<int> workOf(const Scene& s, int session);     // into Scene::work
const TaskList*  tasksOf(const Scene& s, int session);    // null when there are none
// Calls in each of the last `n` parts of the hour, 0 is the newest.
std::vector<int> perSlice(const Frame& f, const Session& s, int n);

inline float lerp(float a, float b, float u) { return a + (b - a) * u; }
inline float smooth(float a, float b, float x) { return ease((x - a) / (b - a)); }
// Even motion to and fro, for cameras: it has no jolt anywhere.
inline float wave(double t, float period, float phase = 0)
{
    return static_cast<float>(std::sin(t * kTau / period + phase));
}

// ------------------------------------------------------------- ways around text

// A way with round corners. at(0) is the start, at(1) the end, at an even pace.
struct Way {
    std::vector<V3>    points;
    std::vector<float> run;   // length up to each
    float              length = 0;

    V3 at(float u) const;
    V3 along(float u) const;   // direction there
};

// Something to go around, in the plane of x and y.
struct Block {
    float x = 0, y = 0, hw = 0, hh = 0;
};

// The shortest way in the plane from one point to the other that keeps `clear` units from
// all blocks and turns as little as it can, with corners of radius `round`. Runs along
// x and y only. Where nothing is free it crosses as little as possible. z goes evenly
// from the one to the other. A block that the start or the end lies in counts as well:
// leave it out, or start at its edge.
//
// It follows from its arguments alone, so it is the same in every frame while nothing
// moves. It takes about 0.1 ms with 30 blocks, so keep it for messages that fly.
Way wayAround(std::span<const Block> blocks, V3 from, V3 to, float clear, float round);

// The blocks of all areas claimed so far, seen from the front, as if they lay in the
// plane z = 0.
std::vector<Block> claimed(const Frame& f);

} // namespace cx::wet
