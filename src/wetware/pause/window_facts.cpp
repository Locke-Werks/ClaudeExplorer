#include "pause/window_facts.h"

#include <iterator>
#include <string_view>

#include <dwmapi.h>

namespace cx::wet {
namespace {

BOOL CALLBACK collect(HWND window, LPARAM param)
{
    if (IsWindowVisible(window) && !IsIconic(window))
        reinterpret_cast<std::vector<HWND>*>(param)->push_back(window);
    return TRUE;
}

// Progman, or the WorkerW that took the icons over from it.
bool holdsIcons(HWND window, std::wstring_view windowClass)
{
    return windowClass == L"Progman" ||
           (windowClass == L"WorkerW" &&
            FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr) != nullptr);
}

// Layered windows can be see-through in three ways: one alpha for all, a color
// key, or an alpha for each pixel. For the last one there are no attributes.
bool knownOpaque(HWND window)
{
    COLORREF key   = 0;
    BYTE     alpha = 0;
    DWORD    flags = 0;
    return GetLayeredWindowAttributes(window, &key, &alpha, &flags) && flags == LWA_ALPHA &&
           alpha == 255;
}

} // namespace

WindowFacts readWindow(HWND window, DWORD ownProcess)
{
    WindowFacts facts;
    facts.visible   = IsWindowVisible(window) != FALSE;
    facts.minimized = IsIconic(window) != FALSE;

    wchar_t   name[64] = {};
    const int length   = GetClassNameW(window, name, static_cast<int>(std::size(name)));
    DWORD     process  = 0;
    if (length <= 0 || GetWindowThreadProcessId(window, &process) == 0) {
        facts.unreadable = true;
        return facts;
    }
    const std::wstring_view windowClass(name, static_cast<size_t>(length));

    facts.desktop = holdsIcons(window, windowClass);
    facts.shell   = isShellClass(windowClass);
    facts.own     = ownProcess != 0 && process == ownProcess;
    if (facts.desktop || facts.shell || facts.own)
        return facts;

    // Zero is a valid style, so only the last error tells a refusal from it.
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (style == 0 && GetLastError() != ERROR_SUCCESS) {
        facts.unreadable = true;
        return facts;
    }
    facts.clickThrough = (style & WS_EX_TRANSPARENT) != 0;
    facts.toolWindow   = (style & WS_EX_TOOLWINDOW) != 0;
    facts.translucent  = (style & WS_EX_LAYERED) != 0 && !knownOpaque(window);
    if (!countsAsCover(facts))
        return facts;

    // Every answer but ERROR means that there is a region.
    RECT box{};
    facts.shaped = GetWindowRgnBox(window, &box) != ERROR;

    // The frame without the invisible borders and the shadow, which
    // GetWindowRect would include.
    DWORD cloaked = 0;
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) ||
        FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &facts.frame,
                                     sizeof(facts.frame))))
        facts.unreadable = true;
    facts.cloaked = cloaked != 0;
    return facts;
}

std::vector<WindowFacts> readWindows(DWORD ownProcess)
{
    std::vector<HWND> handles;
    handles.reserve(256);
    // A failure here leaves windows out, which errs on the side of drawing.
    EnumWindows(collect, reinterpret_cast<LPARAM>(&handles));

    std::vector<WindowFacts> facts;
    facts.reserve(handles.size());
    for (HWND window : handles) {
        facts.push_back(readWindow(window, ownProcess));
        if (facts.back().desktop)
            break;
    }
    return facts;
}

} // namespace cx::wet
