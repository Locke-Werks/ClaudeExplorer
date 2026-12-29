#include "shell/theme.h"

#include "shell/gdiplus_all.h"

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.ViewManagement.h>

namespace cx::wet {
namespace {

namespace vm = winrt::Windows::UI::ViewManagement;

// Read through UISettings, the documented way. False when it is not there.
bool systemColor(vm::UIColorType type, COLORREF* out)
{
    try {
        const auto c = vm::UISettings().GetColorValue(type);
        *out         = RGB(c.R, c.G, c.B);
        return true;
    } catch (const winrt::hresult_error&) {
        return false;
    }
}

int brightness(COLORREF c) { return 5 * GetGValue(c) + 2 * GetRValue(c) + GetBValue(c); }

bool isLight(COLORREF c) { return brightness(c) > 8 * 128; }

using SetPreferredAppMode = int(WINAPI*)(int);
using FlushMenuThemes     = void(WINAPI*)();

// No C++ objects in here, which __try does not allow.
bool callMenuTheme(SetPreferredAppMode set, FlushMenuThemes flush)
{
    constexpr int kFollowTheSystem = 1;
    __try {
        set(kFollowTheSystem);
        flush();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

Theme contrastTheme(bool dark)
{
    Theme t;
    t.dark           = dark;
    t.contrast       = true;
    t.window         = GetSysColor(COLOR_WINDOW);
    t.card           = t.window;
    t.cardEdge       = GetSysColor(COLOR_WINDOWTEXT);
    t.text           = GetSysColor(COLOR_WINDOWTEXT);
    t.problem        = t.text;
    t.control        = t.window;
    t.controlHot     = t.window;
    t.controlPressed = t.window;
    t.controlEdge    = t.text;
    t.markEdge       = t.text;
    t.accent         = GetSysColor(COLOR_HIGHLIGHT);
    t.onAccent       = GetSysColor(COLOR_HIGHLIGHTTEXT);
    return t;
}

} // namespace

bool systemIsDark()
{
    COLORREF foreground = 0;
    return systemColor(vm::UIColorType::Foreground, &foreground) && isLight(foreground);
}

bool contrastThemeOn()
{
    HIGHCONTRASTW info{};
    info.cbSize = sizeof(info);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(info), &info, 0) &&
           (info.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

Theme makeTheme(bool dark, bool contrast, bool withAccent)
{
    if (contrast)
        return contrastTheme(dark);

    Theme t;
    t.dark = dark;
    if (dark) {
        t.window         = RGB(0x20, 0x20, 0x20);
        t.card           = RGB(0x2B, 0x2B, 0x2B);
        t.cardEdge       = RGB(0x1D, 0x1D, 0x1D);
        t.text           = RGB(0xFF, 0xFF, 0xFF);
        t.problem        = RGB(0xFF, 0x99, 0xA4);
        t.control        = RGB(0x37, 0x37, 0x37);
        t.controlHot     = RGB(0x3E, 0x3E, 0x3E);
        t.controlPressed = RGB(0x32, 0x32, 0x32);
        t.controlEdge    = RGB(0x48, 0x48, 0x48);
        t.markEdge       = RGB(0x9A, 0x9A, 0x9A);
        t.accent         = RGB(0x4C, 0xC2, 0xFF);
    } else {
        t.window         = RGB(0xF3, 0xF3, 0xF3);
        t.card           = RGB(0xFB, 0xFB, 0xFB);
        t.cardEdge       = RGB(0xE5, 0xE5, 0xE5);
        t.text           = RGB(0x1B, 0x1B, 0x1B);
        t.problem        = RGB(0xC4, 0x2B, 0x1C);
        t.control        = RGB(0xFF, 0xFF, 0xFF);
        t.controlHot     = RGB(0xF6, 0xF6, 0xF6);
        t.controlPressed = RGB(0xF0, 0xF0, 0xF0);
        t.controlEdge    = RGB(0xCC, 0xCC, 0xCC);
        t.markEdge       = RGB(0x86, 0x86, 0x86);
        t.accent         = RGB(0x00, 0x67, 0xC0);
    }
    // The same shades Windows uses for its own check boxes.
    COLORREF accent = 0;
    if (withAccent &&
        systemColor(dark ? vm::UIColorType::AccentLight2 : vm::UIColorType::AccentDark1, &accent))
        t.accent = accent;
    t.onAccent = isLight(t.accent) ? RGB(0, 0, 0) : RGB(0xFF, 0xFF, 0xFF);
    return t;
}

// Windows documents dark title bars but no way to a dark popup menu. Two
// functions of uxtheme.dll without a name do it since 1903, and other programs
// have relied on them since. If they are not there, or fail, the menu stays
// light and works.
void themeMenus()
{
    static bool givenUp = false;
    if (givenUp)
        return;
    const HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!uxtheme) {
        givenUp = true;
        return;
    }
    const auto set = reinterpret_cast<SetPreferredAppMode>(
        reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(135))));
    const auto flush = reinterpret_cast<FlushMenuThemes>(
        reinterpret_cast<void*>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(136))));
    if (!set || !flush || !callMenuTheme(set, flush))
        givenUp = true;
    FreeLibrary(uxtheme);
}

Drawing::Drawing()
{
    const Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&token_, &input, nullptr) != Gdiplus::Ok)
        token_ = 0;
}

Drawing::~Drawing()
{
    if (token_)
        Gdiplus::GdiplusShutdown(token_);
}

} // namespace cx::wet
