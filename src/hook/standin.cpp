// Stands in for Wetware.exe in the tests of its hook program and of the staging
// script. Never shipped.
//
//   standin                      a hidden window, until it is asked to end
//   standin --deaf               the same, but it does not answer
//   standin --close <folder>     <folder> holds a copy of this as Wetware.exe and
//                                wethook.exe: starts both on a desktop of their own,
//                                which is never shown, and returns 0 when the first
//                                is gone after `wethook close`
//   standin --close-deaf <folder>   the same with one that does not answer
#include <windows.h>
#include <shellapi.h>

#include <string>
#include <string_view>

namespace {

constexpr const wchar_t* kDesktop = L"wetware-hook-test";

bool g_deaf = false;

LRESULT CALLBACK procedure(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    if (g_deaf && (msg == WM_QUERYENDSESSION || msg == WM_ENDSESSION || msg == WM_CLOSE)) {
        Sleep(INFINITE);
    }
    if (msg == WM_ENDSESSION && wp)
        DestroyWindow(window);
    if (msg == WM_DESTROY)
        PostQuitMessage(0);
    return DefWindowProcW(window, msg, wp, lp);
}

int stand()
{
    WNDCLASSW wc{};
    wc.lpfnWndProc   = procedure;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"WetwareStandIn";
    RegisterClassW(&wc);
    // Never shown, as the window of the real app that owns the tray icon.
    if (!CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr,
                         nullptr, wc.hInstance, nullptr)) {
        return 1;
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        DispatchMessageW(&msg);
    return 0;
}

HANDLE start(std::wstring command)
{
    std::wstring desktop = kDesktop;
    STARTUPINFOW si{};
    si.cb         = sizeof(si);
    si.lpDesktop  = desktop.data();
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &si, &pi)) {
        return nullptr;
    }
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

DWORD exitCode(HANDLE process, DWORD waitMs)
{
    DWORD code = ERROR_TIMEOUT;
    if (process && WaitForSingleObject(process, waitMs) == WAIT_OBJECT_0)
        GetExitCodeProcess(process, &code);
    return code;
}

int closeTest(const std::wstring& folder, bool deaf)
{
    const HANDLE app = start(L"\"" + folder + L"\\Wetware.exe\"" + (deaf ? L" --deaf" : L""));
    if (!app)
        return 10;
    // Idle means that its window is there.
    if (WaitForInputIdle(app, 10000) != 0 || WaitForSingleObject(app, 0) != WAIT_TIMEOUT) {
        TerminateProcess(app, 99);
        return 11;
    }

    const HANDLE hook = start(L"\"" + folder + L"\\wethook.exe\" close");
    const DWORD  said = exitCode(hook, 60000);
    const DWORD  code = exitCode(app, 0);

    int result = 0;
    if (said != 0)
        result = 12;
    else if (code == ERROR_TIMEOUT)
        result = 13;
    else if (!deaf && code != 0)
        result = 14;   // killed, although it answers

    if (code == ERROR_TIMEOUT)
        TerminateProcess(app, 99);
    return result;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    int     argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv)
        return 1;

    const std::wstring_view verb = argc > 1 ? argv[1] : L"";
    g_deaf                       = verb == L"--deaf";
    if (argc < 3)
        return stand();

    const HDESK desktop = CreateDesktopW(kDesktop, nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop)
        return 2;
    if (verb == L"--close")
        return closeTest(argv[2], false);
    if (verb == L"--close-deaf")
        return closeTest(argv[2], true);
    return 3;
}
