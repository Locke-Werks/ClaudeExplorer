#pragma once

#include "looks/symbiont/parts.h"

// The areas of text that layout() keeps free, for the drawing to claim. Whoever draws less
// than that may claim less, never more.
namespace cx::wet::symbiont {

// In look units on the picture plane.
struct Area {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;

    float w() const { return x1 - x0; }
    float h() const { return y1 - y0; }
    V3    middle() const { return {(x0 + x1) / 2, (y0 + y1) / 2, 0}; }
};

// Above and below a baseline, as shares of the size of the text.
inline constexpr float kRise = .92f, kDrop = .32f;
// Between the name of a node and its object.
inline constexpr float kTitleGap = 6;
// Between the lines of the title of a bud or a pod.
inline constexpr float kBudLine = 18;

// Name, state, and the line below it, whether there is one or not: a session that begins
// to work gets it without a new layout.
inline Area nameArea(const Place& p)
{
    const float x = p.x + p.v[kNameX], y = p.y + p.v[kNameY];
    return {x, y - kRise * p.v[kNameSize], x + p.v[kNameW], y + 2 * kStateLine + kDrop * kStateSize};
}

// Of a node with kTitled.
inline Area titleArea(const Place& p)
{
    const float x = p.x + p.v[kNodeTextX], y = p.y + p.v[kNodeTextY] - .3f * kTitleSize;
    return {x, y - .62f * kTitleSize, x + p.v[kNodeTextW], y + .62f * kTitleSize};
}

// Of a subagent (type, task) or a task list (count, active task). Only when kBudLines > 0.
inline Area budArea(const Place& p)
{
    const float x = p.x + p.v[kBudTextX], y = p.y + p.v[kBudTextY];
    return {x, y - kRise * kTitleSize, x + p.v[kBudTextW],
            y + (p.v[kBudLines] - 1) * kBudLine + kDrop * kTitleSize};
}

} // namespace cx::wet::symbiont
