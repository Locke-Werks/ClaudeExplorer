#pragma once

#include "draw/kit.h"
#include "draw/look.h"

#include <cstdint>
#include <span>
#include <vector>

// Symbiont in parts. look_symbiont.cpp draws and needs all of these; layout.cpp finds
// places, forms.cpp makes the bodies of nodes, organs.cpp those of sessions, subagents and
// stalks. What each sign means is in docs/superpowers/specs/2026-12-30-wetware-symbiont.md.
//
// Look units: x right, y down, z away from the viewer. Organs and nodes stand around the
// plane z = 0, the tissue lies behind it.
namespace cx::wet::symbiont {

// ------------------------------------------------------------------- places

// What Place::v holds. All places are offsets from Place::x and y in look units, text is
// left aligned, and y of a text is its baseline.

// A session: x, y is the middle of its organ, hw and hh half the size of its chamber.
enum SessionSlot { kOrganR, kMantleR, kChamberX, kChamberY, kNameX, kNameY, kNameSize, kNameW };
// Subagent (PanelKind::Agent) and task list (PanelKind::Tasks): x, y is the middle of its body.
enum BudSlot { kBudR, kBudTextX, kBudTextY, kBudTextW, kBudLines };
// A node of Layout::nodes: x, y is the middle of its form.
enum NodeSlot { kNodeR, kNodeTextX, kNodeTextY, kNodeTextW, kTitled, kLetGo };
// kTitled is 1 when it shows its title. kLetGo is the age of the node in seconds at which
// it began to sink into the mantle, 0 while it has its place. Such a one stays in
// Layout::nodes for kSinkS and claims nothing.
inline constexpr float kSinkS = 1.1f;

inline constexpr float kTitleSize = 14.5f;   // look units, 13 pixels at the smallest scale
inline constexpr float kStateSize = 15.f;
inline constexpr float kStateLine = 20.f;    // from the name's baseline to the state's, and to the next
inline constexpr PanelSize kSize{.terminalW = 60, .agentW = 230, .workW = 60, .tasksW = 230,
                                 .text = kTitleSize, .line = 19, .head = 34,
                                 .terminalRows = 0, .idleRows = 0, .agentRows = 0, .workRows = 0, .taskRows = 0};

// The camera. Sway is what the layout keeps free at the edges.
inline constexpr float kDist = 2600;
inline constexpr float kYaw = .022f, kPitch = .014f, kShiftX = 14, kShiftY = 9;

bool layout(LayoutTask& task, Layout& out);

// Where the spore of a node is, from the middle of the organ: `age` in seconds. Between
// 1.12 * R and M, out with the age, evenly by area.
V3 sporeAt(Key key, float age, float R, float M);
// Its radius in look units for a session with that many nodes.
float sporeSize(std::size_t nodes, float R, float M);

// -------------------------------------------------------------------- forms

// Kinds of matter, Mat::kind, for surface.hlsl.
enum class Skin { Node = 1, Organ = 2, Bud = 3, Stalk = 4 };

// The bodies have a radius of about 1 around the origin, look at the viewer (-z) and have
// their root at +y. uv.x of a vertex is how much the place glows, 0 to 1 (lens, seam, tip),
// uv.y runs from 0 at the root to 1 at the end.
// Far is for spores, up to about 250 triangles. Small is Near with about half of them, for
// what is less than kSmallNode pixels in radius.
enum class Detail { Far, Small, Near };
inline constexpr float kSmallNode = 32;
MeshPtr nodeForm(Solids& s, NodeKind kind, Detail detail);
Col     nodeHue(NodeKind kind);                          // linear light, brightest channel 1

// What a node looks like now. surface() and bend() get p.
struct NodeLook {
    float glow   = 0;   // 0 to 1 and a little above at its peak
    float scar   = 0;   // 1 for a failed one
    float open   = 1;   // 0 still a bud, 1 open
    float seed   = 0;   // 0 to 1
};
Mat nodeMat(NodeKind kind, const NodeLook& l);

struct OrganLook {
    float beat   = 0;   // how far it is contracted, about -.3 to 1
    float work   = 0;   // of working light
    float red    = 0;   // how far red has come from the core
    float calm   = 0;   // waiting on background work
    float glow   = 0;   // of a call or a message, 0 to 1
    float seed   = 0;
    float shrivel = 0;  // 0 to 1, when it ends
    float time   = 0;   // seconds, wrapped
};
// Draws the organ of a session: solids only. `R` is its radius.
void organ(Solids& s, V3 at, float R, const matter::Axes& a, const OrganLook& l);
// A subagent, or the body of a task list with `beads` in it of which `done` are lit.
void bud(Solids& s, V3 at, float r, const matter::Axes& a, const OrganLook& l);
void pod(Solids& s, V3 at, float r, const matter::Axes& a, int beads, int done, const OrganLook& l);

// A stalk along a curve: one mesh for all, bent on the card. `grown` from 0 to 1 is how far
// it reaches, `bead` where a swelling with light is on it, below 0 for none, `flow` how much
// light creeps along it.
struct StalkLook {
    Col   hue;
    float r0 = 5, r1 = 2;   // radius at the start and at the end
    float grown = 1, bead = -1, flow = 0, light = 0;
};
void stalk(Solids& s, const Curve& k, const StalkLook& l);

// ------------------------------------------------------------------- tissue
// The numbers in Solids::data for bake.hlsl and bg.hlsl. The first of them is always at 0:
// look_symbiont.cpp pushes them before anything else.
//
//   data[0]   number of organs, number of buds, first organ, first bud
//   data[1]   half width and half height of the picture in units, seconds (wrapped at 1024), 0
//   data[2]   height of the stream in units, quiet level, first cord, number of cords
//   an organ, kOrganStride each:
//     +0      chamber: middle x, y, half width, half height
//     +1      organ x, y, R, radius of the mantle
//     +2      its light (rgb, already dimmed), its level of dimming
//     +3      red, calm, work, presence (0 to 1; below 1 the wall closes over it)
//     +4      seconds since the last call, its power, seed 0 to 1, how full its context is (-1 unknown)
//     +5      squeeze of a compaction 0 to 1, seconds since a message struck, its power, light of one that leaves
//   a bud, kBudStride each:
//     +0      x, y, r, presence
//     +1      its light (rgb), 0
inline constexpr int kOrganStride = 6, kBudStride = 2;

// What the shaders draw behind all of it. Sets bakes, studio and the style.
void tissue(Frame& f, Solids& s, std::span<const Vec4> organs, std::span<const Vec4> buds);

} // namespace cx::wet::symbiont
