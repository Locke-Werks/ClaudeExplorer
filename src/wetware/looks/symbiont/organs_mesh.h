#pragma once

#include "looks/symbiont/parts.h"

#include <array>

// The bodies that organs.cpp draws, made once and kept on the card.
//
// uv.x of a vertex says which part it belongs to, as an even number that the shader takes
// off again, see kSkin and so on in organ.hlsli:
//
//   0   the body          uv.x + how open the place is to the light, uv.y how thin it is
//   2   a vessel          uv.x + how far along, uv.y its number
//   4   a tentacle        the same
//   6   a hair            the same
//   8   husk of a pod     uv.x + how far across, uv.y how far along
//   10  a pea
namespace cx::wet::symbiont {

inline constexpr int kOrganForms = 4, kBudForms = 3;

// Places on a body that the shader has to know, in units of its radius.
struct Marks {
    Vec4                dome;    // the clear bulge: middle, radius
    std::array<Vec4, 3> valve;   // middle, radius
    Vec4                ribs;    // axis across them, their distance
    Vec4                flank;   // direction of the side they are on, how high they stand
};
struct Body {
    MeshPtr mesh;
    Marks   marks;
};
Body organBody(Solids& s, int form, bool small);
Body budBody(Solids& s, int form);

// The pod is an arc around kPodY that is open to the viewer. Where on it a pea lies, from
// -1 to 1, and how wide the husk is there.
inline constexpr float kPodR = .74f, kPodY = -.18f, kPodSpan = 2.05f;
V3      podAt(float along);
float   podWidth(float along);
MeshPtr podHusk(Solids& s);
MeshPtr podPea(Solids& s);

MeshPtr stalkBody(Solids& s);

} // namespace cx::wet::symbiont
