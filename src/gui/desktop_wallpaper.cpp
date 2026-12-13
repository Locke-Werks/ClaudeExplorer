#include "desktop_wallpaper.h"

#include <QWidget>
#include <QWindow>

#include <windows.h>

namespace cx::gui::wallpaper {
namespace {

// Undocumented, and the only way in: asks Progman to split the wallpaper into
// its own WorkerW so something can sit between it and the icons. Every live
// wallpaper tool depends on the same message.
constexpr UINT kSpawnWorkerW = 0x052C;

BOOL CALLBACK findLegacyWorkerW(HWND top, LPARAM out)
{
    // Before Windows 11 24H2 the icons live in a top-level WorkerW, and the
    // layer to draw on is the next WorkerW after it.
    if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) {
        *reinterpret_cast<HWND*>(out) = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
        return FALSE;
    }
    return TRUE;
}

HWND desktopLayer(bool* modern)
{
    *modern = false;
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman)
        return nullptr;

    DWORD_PTR ignored = 0;
    SendMessageTimeoutW(progman, kSpawnWorkerW, 0xD, 0x1, SMTO_NORMAL, 1000, &ignored);

    // 24H2 and later keep the icons and the wallpaper WorkerW both as children
    // of Progman. Anything parented to that WorkerW is never composited, so
    // the window goes into Progman itself, slotted under the icon view.
    if (FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr)) {
        *modern = true;
        return progman;
    }

    HWND legacy = nullptr;
    EnumWindows(findLegacyWorkerW, reinterpret_cast<LPARAM>(&legacy));
    return legacy;
}

} // namespace

unsigned taskbarCreatedMessage()
{
    static const UINT msg = RegisterWindowMessageW(L"TaskbarCreated");
    return msg;
}

bool attach(QWidget* w)
{
    bool modern = false;
    HWND layer = desktopLayer(&modern);
    if (!layer)
        return false;

    // The primary monitor's rect, shifted into the layer's client coordinates
    // since the layer spans the whole virtual screen.
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    POINT topLeft{mi.rcMonitor.left, mi.rcMonitor.top};
    ScreenToClient(layer, &topLeft);
    const int width  = mi.rcMonitor.right - mi.rcMonitor.left;
    const int height = mi.rcMonitor.bottom - mi.rcMonitor.top;

    HWND parent = layer;
    if (modern) {
        // Progman has no redirection bitmap, so a child of it is composited
        // only when it is layered, as the icon view is. Qt's own window cannot
        // be: its class is CS_OWNDC, and Windows silently drops WS_EX_LAYERED
        // on a child of such a class. A plain host window carries the style
        // and Qt draws inside it.
        static const ATOM cls = [] {
            WNDCLASSW wc{};
            wc.lpfnWndProc   = DefWindowProcW;
            wc.hInstance     = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"CxWallpaperHost";
            return RegisterClassW(&wc);
        }();
        (void)cls;
        static HWND host = nullptr;
        if (!IsWindow(host) || GetParent(host) != layer) {
            host = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE, L"CxWallpaperHost", L"",
                                   WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, topLeft.x, topLeft.y,
                                   width, height, layer, nullptr, GetModuleHandleW(nullptr),
                                   nullptr);
            if (!host)
                return false;
            SetLayeredWindowAttributes(host, 0, 255, LWA_ALPHA);
        }
        SetWindowPos(host, FindWindowExW(layer, nullptr, L"SHELLDLL_DefView", nullptr),
                     topLeft.x, topLeft.y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        parent = host;
        topLeft = POINT{0, 0};
    }

    // Qt does the reparenting itself, so it knows the window is a child and
    // flushes its frames there rather than to a top-level that no longer is.
    w->windowHandle()->setParent(QWindow::fromWinId(reinterpret_cast<WId>(parent)));
    w->show();

    SetWindowPos(reinterpret_cast<HWND>(w->winId()), HWND_TOP, topLeft.x, topLeft.y, width,
                 height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    return true;
}

} // namespace cx::gui::wallpaper
