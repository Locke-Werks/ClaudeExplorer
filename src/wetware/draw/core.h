#pragma once

#include "draw/look.h"

#include <functional>
#include <memory>

// What every look takes from the core: finding places, panels and what is in
// them, the stream at the top, messages in flight, and the words for a state.
namespace cx::wet {

// ------------------------------------------------------------------- layout

struct Box {
    float x = 0, y = 0, hw = 0, hh = 0;
    float ax = 0, ay = 0;      // where it wants to be
    float pull  = 0.02f;       // how much
    bool  fixed = false;
    float bulge = 0, lean = 0;   // how it grows towards the sides, see reach()
    int   owner = -1;          // index of the box it belongs to, which is before it
};

// Look units. `top` is what stays free at the top, over the whole width.
struct Room {
    float W = 0, H = 0, top = 0, gap = 16;
    float margin = 24;   // to the edge of the picture
};

// How far the camera and the panels of a look move at most, turns in radians and
// the rest in look units.
struct Sway {
    float yaw = 0, pitch = 0;     // the camera, to either side
    float tilt = 0;               // a panel around its upright axis
    float x = 0, y = 0, z = 0;    // the camera, to either side of where it rests
};
// Sets the size of the box of a panel of w x h at depth z so that it stays inside
// however the camera drifts. `dist` is that of the camera and `halfPicture` half
// the width of the picture, in look units.
void reach(Box& b, float w, float h, float z, float dist, float halfPicture, const Sway& s);
// What the drift moves things at the edge of the picture, for Room::margin.
float edgeSway(const Room& r, float dist, const Sway& s);

// Pushes boxes apart, softly.
void relax(std::vector<Box>& b, int rounds, const Room& r);

// A place for each in proportion to its area, so that the picture fills.
std::vector<Box> territories(const std::vector<float>& area, const Room& r);

// Puts each box that is not fixed at the free place nearest to its owner, or to
// where it is, in the given order. Returns how many found none.
int pack(std::vector<Box>& b, const Room& r);

// Stretches what is there over the picture, then settles and packs it. Returns
// how many found no place.
int spread(std::vector<Box>& b, bool few, const Room& r);

// The whole search: shrinks by 5 percent until the text would be too small, then
// folds panels in the order of the design. Keeps what `previous` has where it is
// if it can. Always returns something to draw; `complete` says if all fits.
Layout findLayout(const Look& look, const Scene& scene, const Metrics& metrics, float W, float H,
                  float ui, const Layout* previous);

// The places on the way from one layout to the other, u from 0 to 1.
Layout blend(const Layout& from, const Layout& to, float u);

// Fills the parts of a Place that come from the wanted panel.
Place placeFor(const Wanted& w);

// ------------------------------------------------------------------- drawing

// How present something is, 0 to 1: it enters and leaves instead of popping.
float presence(const Life& life, std::int64_t now);

// Milliseconds since `atMs`, or a very large number when that is 0, still to
// come, or from before anyone was looking.
std::int64_t sinceSeen(const Scene& s, std::int64_t atMs, std::int64_t now);

// "working  241k context", "waiting for you 2h 5m  233k context", the text of
// `awaits` for Awaiting. `context` leaves the last part out.
Text stateLine(const Session& s, std::int64_t now, bool context = true);
Text contextText(const Session& s);   // "241k", empty when unknown
Text doneText(const TaskList& t);     // "3/7"

// Up to `lines` lines at word boundaries, the last one cut with an ellipsis.
std::vector<Text> wrap(const Metrics& m, Font f, float size, const Text& t, float maxW, int lines);

struct PanelInk {
    Col   frame, command, prose, quiet;
    float fill = .045f, occ = .985f, radius = 5, border = 1.1f;
    float header = .10f;   // brightness of the title bar, 0 for none
    float bright = 1;
    bool  accent = false;  // a bright corner at the top left
};

// A panel of the scene that has a place. `centre`, `ux` and `uy` are the look's.
struct Drawable {
    const Place* place = nullptr;
    PanelKind    kind  = PanelKind::Terminal;
    int          index = 0;     // into the scene's list of that kind
    int          session = 0;
    int          agent   = -1;
    float        presence = 1;
    float        level    = 1;   // for AtLevel; panel() does that itself
};
// In the order of the scene. A panel without a place yet is left out.
std::vector<Drawable> drawables(const Frame& f);

// The panel with everything in it, and its claim. Text only from the scene.
void panel(Frame& f, const Drawable& d, V3 centre, V3 ux, V3 uy, const PanelInk& ink);

// The stream of calls at the top. Call it last. It ignores camera and scale. `inked` for
// colors from ink(), which fade by their cover: on a light picture.
void stream(Frame& f, Col tool, Col text, bool inked = false);

// A message on any path: at(0) is the sender, at(1) the receiver.
struct Flight {
    int          index = 0;        // into Scene::messages
    int          from = 0, to = 0;
    std::int64_t age = 0;          // ms since it began to charge, see flightTime
    std::int64_t old = 0;          // ms for its trace: a past message has cooled since its delivery
    bool         flies = false;    // false when it was delivered before anyone looked
};
inline constexpr std::int64_t kWarmMs  = 60'000;
inline constexpr std::int64_t kLinkMs  = 3'600'000;

struct FlightInk {
    Col   hot, cold;
    float width      = 3.4f;
    float clearStart = 150;   // no words closer to the sender than this
    Col   link;               // the faint trace that stays for an hour; black for none
    float front = 16;         // how far the impact pushes what is around, in units
};

// Every message with its path: trace, streak, words, ring. The words never stand
// on their head. `path` is called with the Flight.
void flights(Frame& f, const FlightInk& ink, const std::function<Curve(const Flight&)>& path);

// For a look that draws the path itself: the messages younger than an hour, oldest
// first. A past one that flies comes last, so that it never takes the place of a live
// one, and one that waits for its turn is left out.
std::vector<Flight> flightsOf(const Frame& f);
// The words riding behind the head at `head` (0 to 1) on a path of length L.
void flightWords(Frame& f, const Message& m, const std::function<V3(float)>& at, float L,
                 float head, Col c, float size, float clearStart);

// Dashed line between two sessions on the same file (orange) or in the same
// repository (`calm`), with its name. `path` as above, by session index.
void conflicts(Frame& f, Col calm, const std::function<Curve(int a, int b)>& path);

// "Dim what is quiet", from 0 for off to 1. Sets the levels of the frame, before the
// look draws. Working sessions and what happens right now keep all of their light, one
// that waits for the user as well except for its panels, and the rest keeps a fifth.
void dimQuiet(Frame& f, float dim);
// Of a subagent's panel and of what connects it: one that has finished is quiet.
float agentLevel(const Frame& f, int agent);
// Of a call `age` seconds after it was seen, wherever it is drawn.
float callLevel(const Frame& f, int session, float age);
// Of the trace of a message. What flies has all of its light.
float flightLevel(const Frame& f, const Flight& q);

inline constexpr Col kConflict{1.0f, .34f, .04f};
inline constexpr Col kRed{1.0f, .06f, .05f};   // NeedsYou, and nothing else

// ------------------------------------------------------------------- checking

struct CheckResult {
    int                      areas = 0;
    std::vector<std::string> problems;   // no text of the scene in it
};
// Compares all claimed areas on screen after the camera: no overlap, none
// outside, none in the stream, and no opaque solid in front of one. It does not see
// meshes that a look's bend() moves.
CheckResult checkClaims(const Canvas& g, const Style& s, float W, float H, float ui = 1);

} // namespace cx::wet
