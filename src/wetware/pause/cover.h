#pragma once

#include <string_view>
#include <vector>

#include <windows.h>

// The rule for "covered": can anything of the desktop be seen on a monitor?
// Plain functions on plain facts, no Windows calls.
//
// When in doubt a window does not count as cover. Drawing for nobody costs a
// little power, a frozen picture in plain sight is a fault.
namespace cx::wet {

struct WindowFacts {
    RECT frame{};                // what is visible of it, physical pixels
    bool visible      = true;
    bool minimized    = false;
    bool cloaked      = false;   // on another virtual desktop, or a suspended app
    bool own          = false;   // of this program, such as the settings window
    bool desktop      = false;   // holds the desktop icons
    bool shell        = false;   // task bar, Start, task switcher, notifications
    bool clickThrough = false;   // WS_EX_TRANSPARENT
    bool toolWindow   = false;   // WS_EX_TOOLWINDOW
    bool translucent  = false;   // layered and not known to be opaque
    bool shaped       = false;   // has a window region
    bool unreadable   = false;   // Windows would not say
};

// Whether a window hides what is behind its frame.
bool countsAsCover(const WindowFacts& w);

// Shell windows by class. They come and go over everything and are partly
// see-through, whatever their styles say.
bool isShellClass(std::wstring_view windowClass);

// The widest strip that is a seam or a border and not a view.
constexpr LONG kSeamPx = 8;

// `windows` from the top down, as EnumWindows gives them. What comes after the
// desktop is behind the picture; Show Desktop lifts the desktop above the rest.
bool isCovered(const std::vector<WindowFacts>& windows, const RECT& workArea);

} // namespace cx::wet
