#pragma once

#include "draw/math.h"
#include "draw/solids.h"
#include "scene/scene.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// What a look draws on: a list of instanced quads, and nothing of the device.
//
// The origin is the middle of the picture, x goes right, y down and z away from
// the viewer. At z = 0 one unit is one pixel times the canvas scale. The quads have
// no depth among themselves: what is drawn later lies on top, and `occ` hides what is
// below. Only `solids`, for a look that has any, hide them by depth.
// Colors are linear light, additive unless they have alpha. Above 1 they bloom.
namespace cx::wet {

// One quad as the shader reads it. The meaning of the fields by type is in
// render/shaders/common.hlsli.
struct Inst {
    V3    o;
    float type;
    V3    u;
    float p0;
    V3    v;
    float p1;
    float uv[4];
    Col   col;
    float prm[4];
};
static_assert(sizeof(Inst) == 96);

enum class Shape {
    Glyph = 0, Rect = 1, Arc = 2, Glow = 3, Line = 4,
    PinnedGlyph = 5,   // ignores the camera
    Quad = 6,
};

// Those after Body come from the system, are loaded when a look first asks for one, and
// have a substitute where they are not installed. See kFamilies in render/fonts.cpp.
enum class Font {
    Mono = 0, Head = 1, Body = 2,
    DinLight, Din, DinBold,       // Bahnschrift 300, 400, 600
    Gill, GillSemi, GillBold,     // Gill Sans MT 400, 600, 700
    Palatino, PalatinoBold,       // Palatino Linotype 400, 700
    Slab, SlabBold,               // Rockwell 400, 700
    SansSemi,                     // Segoe UI 600
};
inline constexpr int kFonts = 14;

// A glyph in the atlas. The box is in em, relative to the pen on the baseline.
struct GlyphBox {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
};

// How wide letters are, in em. Safe on any thread.
class Metrics {
public:
    virtual ~Metrics() = default;
    virtual float advance(Font f, char32_t c) const = 0;
};

// The atlas, on the render thread only. `px` is the height of an em on screen;
// the source rasterizes the glyph at about that size if it has not yet. False
// for a glyph with no ink, and when there is no room before the next frame.
class Glyphs : public Metrics {
public:
    virtual bool find(Font f, char32_t c, float px, GlyphBox& out) = 0;
};

// Light in the haze. Belongs to a real session.
struct Light {
    V3    p;
    float r = 0;
    Col   c;
    float level = 1;   // how far `c` is dimmed already
};

// A front that runs outward from a place and pushes what it passes: shapes at
// each corner, letters as a whole, particles, haze, and a slight refraction of
// the finished picture. A function of place and age only:
//   d = |q - p|
//   a = power * exp(-age * decay) * exp(-((d - speed * age) / width)^2)
//   q += (q - p) / d * a
// Pinned text stays where it is, and claims are those of the rest position.
struct Shock {
    V3    p;
    float age   = 0;       // seconds since the event, below 0 is ignored
    float power = 8;       // units at the front
    float speed = 900;     // units per second
    float width = 120;     // of the front, in units
    float decay = 1.5f;    // per second
    bool  call  = false;   // from a tool call: at most Canvas::kMostCallShocks of them
};

// An area that holds text, for the collision check.
struct Claim {
    V3 c[4];
};

// Text as it was drawn, kept only when Canvas::record is on.
struct DrawnText {
    std::string s;
    float       px = 0;   // size on screen before perspective
    bool        busy = false;   // belongs to a working session: see Canvas::busy
    float       level = 1;      // Canvas::level
};

struct Style {
    float pitch = 0, yaw = 0;   // the camera
    float ox = 0, oy = 0;       // where the origin lands, in pixels
    float dist   = 2600;        // to the picture plane, in pixels
    float fogLen = 1400;
    float focus  = 0;           // z that is sharp and free of fog, in pixels
    float blur   = 0.0016f;     // per unit away from it, for text
    Col   haze0, haze1;
    float bloom = 0.6f;
    float aberration = 0.002f;
    float vignette   = 0.75f;
    float scan       = 0;
    bool  fullBackground = false;   // draw the background shader at full size
    // For a look's own background shader, as `user` in the constants. Only
    // values that come from the scene or the clock.
    static constexpr int kUser = 512;
    float                user[kUser] = {};
    // Marches the haze or the background at half the picture's size instead of a
    // quarter. Four times the work.
    bool fineHaze = false;

    // Where the camera stands, in pixels, away from its rest at (0, 0, -dist).
    // Near things then move more than far ones. `roll` in radians.
    float camX = 0, camY = 0, camZ = 0, roll = 0;

    // Depth of field for shapes: pixels of blur per unit away from `focus`, and
    // the most there is. Text uses `blur` instead.
    float dof = 0, dofMost = 24;

    // Light shafts: bright parts are smeared away from the lights of the haze.
    float shafts = 0, shaftLength = 0.5f;
    // How thick the haze is in front of the lights, and how fast it drifts.
    float density = 1, drift = 1;

    // What is left of the trails after one second, 0 for none. They grow by
    // `trailZoom` and move by (trailX, trailY) pixels in that second.
    float trail = 0, trailZoom = 0, trailX = 0, trailY = 0;

    // How much of its light the background keeps. The lights of the haze stay what
    // they are, so a bright one still lights a dark background. Set by dimQuiet().
    float ambient = 1;
};

struct Curve {
    V3 a, b, c, d;
    V3 at(float t) const
    {
        const float u = 1 - t;
        return a * (u * u * u) + b * (3 * u * u * t) + c * (3 * u * t * t) + d * (t * t * t);
    }
};

// Many small lights that move by themselves on the graphics card. Where each of
// them is follows from the clock alone, without a state from frame to frame, so
// a picture can start at any moment and always looks as if it had been running.
struct Emitter {
    // Where they start: around `at`, within the box spanned by the two vectors
    // and `depth`, or on the shell of a ball of radius `ball`. With `along` they
    // run on the curve instead, from `from` to `to` of it, `width` around it.
    V3    at, spreadX, spreadY;
    float depth = 0, ball = 0;
    bool  along = false;
    Curve curve;
    float from = 0, to = 1, width = 0;

    V3    velocity;             // units per second
    float outward = 0;          // away from `at`
    float swirl   = 0;          // turns per second around `at`, in the picture plane
    float wander  = 0;          // units of slow turbulence
    float drag    = 0;          // how fast velocity and outward run out, per second
    V3    gravity;
    V3    target;               // with `pull` above 0 they end there
    float pull = 0;

    int   count = 0;
    float life  = 1;            // seconds, each up to `vary` shorter
    float vary  = 0.4f;
    // Seconds since the burst, when all start together (within `stagger`).
    // Below 0: they start again and again, spread evenly over time.
    float age     = -1;
    float stagger = 0;

    float size = 2, sizeEnd = 1;
    float stretch = 0;          // seconds of its own path that each draws as a line
    Col   color, colorEnd;
    float twinkle = 0;
    bool  lit = false;          // takes its light from the lights of the haze, for dust
    Key   seed = 0;             // the key of the record it belongs to
};

class Canvas {
public:
    // Everything drawn until the next frame, multiplied by `scale`.
    void begin(Glyphs& glyphs, float scale, float dist);
    void setScale(float scale) { scale_ = scale; }
    float scale() const { return scale_; }
    // The distance of the camera in pixels, for one that is not at 2600. It decides at
    // which size letters are rasterized.
    void setDist(float dist) { dist_ = dist; }

    // In look units: the scale that begin() got is the one of all solids.
    Solids solids;

    std::vector<Inst>      inst;
    std::vector<Light>     lights;
    std::vector<Claim>     claims;
    std::vector<DrawnText> drawn;
    bool                   record = false;   // fills `drawn`
    bool                   busy   = false;   // what is drawn now belongs to a working session
    bool                   still  = false;   // no front moves the text drawn now: for names
    // Of the light of everything drawn now, 1 for all of it. What hides what is below
    // still hides it. See AtLevel in look.h.
    float                  level  = 1;

    // In pixels, at the level of what is drawn now.
    void light(V3 p, float r, Col c) { lights.push_back({p, r, c * level, level}); }

    // ------------------------------------------------------------- text
    float width(Font f, float size, const Text& t) const;

    // `o` is the start of the baseline. Cut with an ellipsis at `maxW`. Returns
    // the width drawn. `share` below 1 draws only that part of the letters, for
    // text that is being typed.
    float text(Font f, float size, V3 o, V3 ux, V3 uy, Col c, const Text& t, float maxW = 1e9f,
               float share = 1);

    // Along a circle, clockwise from angle `a0` (0 is the top) to at most `a1`.
    // Returns the angle where it ended.
    float ringText(Font f, float size, V3 centre, float r, float a0, float a1, Col c,
                   const Text& t);

    // Letter by letter along any path: `put` gets the pen's distance from the
    // start in units and says where the letter goes, or false to skip it.
    struct Pen {
        V3    o, ux, uy;
        float light = 1;
    };
    template <class F> void pathText(Font f, float size, Col c, const Text& t, F put)
    {
        float at = 0;
        note(t.str(), size);
        forEach(t.str(), [&](char32_t ch) {
            const float adv = glyphs_->advance(f, ch) * size;
            Pen         p;
            if (put(at, adv, p))
                glyph(f, ch, size, p.o, p.ux, p.uy, c * p.light);
            at += adv;
        });
    }

    // ------------------------------------------------------------- shapes
    // A box with rounded corners around `c`. `fill` is how bright the inside
    // is, `occ` how much of what lies below it hides.
    void rect(V3 c, V3 ux, V3 uy, float hw, float hh, float radius, float border, Col col,
              float fill, float occ);
    // The same with a dashed border: `dash` is the length of dash and gap.
    void dashedRect(V3 c, V3 ux, V3 uy, float hw, float hh, float border, Col col, float fill,
                    float occ, float dash, float phase = 0);
    // Clockwise from the top. `w` is half the width. `dashes` above 0 splits a
    // full turn, `duty` of each lit.
    void arc(V3 c, V3 ux, V3 uy, float r, float w, float a0, float a1, Col col, float dashes = 0,
             float duty = 0.5f);
    void glow(V3 c, float r, Col col, float power = 2.5f, float squash = 1);
    // A parallelogram from corner `o`. Light at o, o+u, o+v and o+u+v.
    void quad(V3 o, V3 u, V3 v, Col col, float a00, float a10, float a01, float a11, float occ);
    void line(V3 a, V3 b, float wa, float wb, Col col, float aa = 1, float ab = 1, float dash = 0);

    // ------------------------------------------------------- motion on the card
    // Particles, drawn between what is already there and what comes after. All
    // particles of a frame together stay below kMostParticles.
    void emit(const Emitter& e);
    static constexpr int kMostParticles = 60'000;

    // As the shader reads it, scaled. One draw each, before instance `before`.
    struct Burst {
        Emitter     e;
        std::size_t before = 0;
    };
    std::vector<Burst> bursts;

    // One that has run out is left out. Of more than kMostShocks the strongest
    // stay.
    void shock(const Shock& s);
    static constexpr int kMostShocks     = 16;
    static constexpr int kMostCallShocks = 5;
    std::vector<Shock>   shocks;   // scaled

    // Everything drawn since `from` also leaves a trail: see Style::trail.
    void trail(std::size_t from);
    std::vector<Inst> trails;
    // They lie below this instance. On top of everything when trail() was not
    // called, which only shows while old ones fade.
    static constexpr std::size_t kOnTop       = static_cast<std::size_t>(-1);
    std::size_t                  trailsBefore = kOnTop;

    // Puts what was drawn since `from` in order, far things first. Things at the
    // same depth keep their order.
    void sortByDepth(std::size_t from);

    // What was drawn since `from` goes on top of everything once the look is done:
    // liftRaised() moves it there.
    void raise(std::size_t from) { raised_.push_back({from, inst.size()}); }
    void liftRaised();

    // Says that this area holds text.
    void claim(V3 c, V3 ux, V3 uy, float hw, float hh);

    // Everything drawn after `from` stops following the camera.
    void pin(std::size_t from);

    // Everything drawn after `from` lies in front of all solids, wherever it is. Call it
    // last: nothing may sort, pin or lift these quads afterwards.
    void overlay(std::size_t from);
    static constexpr float kAbove = 10;   // what that adds to Inst::type

    template <class F> static void forEach(const std::string& s, F f)
    {
        for (std::size_t i = 0; i < s.size();)
            f(decode(s, i));
    }
    static char32_t decode(const std::string& s, std::size_t& i);

    float          widthOf(Font f, float size, const std::string& s) const;
    const Metrics& metrics() const { return *glyphs_; }

private:
    void  glyph(Font f, char32_t ch, float size, V3 o, V3 ux, V3 uy, Col c);
    void  note(const std::string& s, float size);
    void  push(Inst i);

    std::vector<std::pair<std::size_t, std::size_t>> raised_;

    Glyphs* glyphs_ = nullptr;
    float   scale_  = 1;
    float   dist_   = 2600;
};

void stroke(Canvas& g, const Curve& k, int n, float w0, float w1, Col c, float a0, float a1,
            float from = 0, float to = 1);

// Places things by a real record's own key or time. Says nothing by itself.
std::uint32_t hashOf(std::uint64_t x);
inline float  h01(std::uint64_t x) { return (hashOf(x) & 0xFFFFFF) / 16777216.f; }

inline float ease(float t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return t * t * (3 - 2 * t);
}

} // namespace cx::wet
