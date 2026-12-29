#pragma once

#include "pause/cover.h"

#include <vector>

namespace cx::wet {

// The visible top-level windows of this thread's desktop, from the top down to
// the one that holds the desktop icons. Reads no titles. The calling thread has
// to be aware of the DPI of each monitor, or frames and work areas do not match.
//
// `ownProcess` is the process whose windows are marked as own, 0 for none.
std::vector<WindowFacts> readWindows(DWORD ownProcess);

// The facts of one window. For a window that is gone: unreadable.
WindowFacts readWindow(HWND window, DWORD ownProcess);

} // namespace cx::wet
