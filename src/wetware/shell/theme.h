#pragma once

#include <windows.h>

namespace cx::wet {

// The colors of the settings window: those of Windows 11's own settings, or the
// system colors when a contrast theme is on.
struct Theme {
    bool     dark     = false;
    bool     contrast = false;
    COLORREF window{};
    COLORREF card{};
    COLORREF cardEdge{};
    COLORREF text{};
    COLORREF problem{};
    COLORREF control{};
    COLORREF controlHot{};
    COLORREF controlPressed{};
    COLORREF controlEdge{};
    COLORREF markEdge{};   // around a check box or radio button that is off
    COLORREF accent{};
    COLORREF onAccent{};
};

bool systemIsDark();
bool contrastThemeOn();

// `withAccent`: the user's accent color. Off, it is the one Windows comes with,
// which keeps test pictures the same on every machine.
Theme makeTheme(bool dark, bool contrast, bool withAccent);

// Lets the popup menus of this program follow the dark mode of the system.
// Call it at the start and when the mode changes.
void themeMenus();

// GDI+, for as long as this lives.
class Drawing {
public:
    Drawing();
    ~Drawing();
    Drawing(const Drawing&)            = delete;
    Drawing& operator=(const Drawing&) = delete;

private:
    ULONG_PTR token_ = 0;
};

} // namespace cx::wet
