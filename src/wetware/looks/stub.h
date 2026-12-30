#pragma once

#include "draw/core.h"
#include "looks/looks.h"

// Stands in for a look that is not built yet: the panels of Classic under its own name.
// It goes with the last one.
namespace cx::wet {

constexpr PanelSize kStubSize{420, 330, 310, 310, 14, 18, 33, 9, 4, 5, 4, 10};

inline bool stubLayout(LayoutTask& task, Layout& out) { return kClassic.layout(task, out); }
inline void stubDraw(Frame& f) { kClassic.draw(f); }

} // namespace cx::wet
