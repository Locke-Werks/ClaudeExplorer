#include "check.h"

#include "pause/cover.h"
#include "pause/cover_watch.h"
#include "pause/pause.h"
#include "pause/pause_sources.h"
#include "pause/system_state.h"
#include "pause/window_facts.h"

#include <windows.h>

#include <dwmapi.h>
#include <sddl.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace cx::wet;

namespace {

// ---------------------------------------------------------------- the rule

// Two monitors side by side, one left of them, and one whose task bar hides.
constexpr RECT kWorkA{0, 0, 2560, 1392};
constexpr RECT kFullA{0, 0, 2560, 1440};
constexpr RECT kWorkB{2560, 0, 4480, 1032};
constexpr RECT kWorkLeft{-1920, 0, 0, 1032};

using Set = std::function<void(WindowFacts&)>;

WindowFacts at(LONG left, LONG top, LONG right, LONG bottom)
{
    WindowFacts w;
    w.frame = {left, top, right, bottom};
    return w;
}

WindowFacts fullWith(const Set& change)
{
    WindowFacts w;
    w.frame = kFullA;
    change(w);
    return w;
}

const WindowFacts kMaximized  = at(0, 0, 2560, 1392);
const WindowFacts kFullScreen = at(0, 0, 2560, 1440);
const WindowFacts kDesktop    = fullWith([](WindowFacts& w) { w.desktop = true; });

// ------------------------------------------------------------ a made-up clock

// Runs a CoverWatch as its owner does, but on a clock that jumps to the next
// thing to do.
struct FakeTime {
    std::uint64_t              now    = 10'000;
    bool                       hidden = false;   // is there a window in front?
    std::vector<std::uint64_t> checks;
    CoverWatch                 watch{[this] { return now; },
                     [this] {
                         checks.push_back(now);
                         return hidden ? std::vector<WindowFacts>{kMaximized, kDesktop}
                                       : std::vector<WindowFacts>{kDesktop};
                     }};

    void watchOne()
    {
        watch.setMonitors({{reinterpret_cast<HMONITOR>(1), kWorkA}});
        runTo(now + 5'000);
        checks.clear();
    }

    void runTo(std::uint64_t end)
    {
        while (const auto next = watch.wakeAt()) {
            if (*next > end)
                break;
            now = std::max(now, *next);
            watch.wake();
        }
        now = end;
    }

    bool paused() const { return watch.covered().at(0); }
};

// ------------------------------------------------------------ private desktop

constexpr RECT kSmallScreen{0, 0, 800, 600};
constexpr UINT kStep = 20;

LRESULT CALLBACK listenerProc(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    auto* watch = reinterpret_cast<PauseWatch*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (watch && watch->handle(msg, wp, lp))
        return TRUE;
    return DefWindowProcW(window, msg, wp, lp);
}

void registerClass(const wchar_t* name, WNDPROC proc)
{
    WNDCLASSW c{};
    c.lpfnWndProc   = proc;
    c.hInstance     = GetModuleHandleW(nullptr);
    c.lpszClassName = name;
    RegisterClassW(&c);   // fails when an earlier test did it, which is fine
}

HWND makeWindow(const wchar_t* windowClass, const RECT& r, DWORD ex = 0)
{
    return CreateWindowExW(ex, windowClass, L"", WS_POPUP, r.left, r.top, r.right - r.left,
                           r.bottom - r.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

void moveTo(HWND window, const RECT& r)
{
    SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

void showQuietly(HWND window)
{
    ShowWindow(window, SW_SHOWNOACTIVATE);
}

void pump(DWORD ms)
{
    const ULONGLONG end = GetTickCount64() + ms;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&msg);
        const ULONGLONG now = GetTickCount64();
        if (now >= end)
            return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(end - now), QS_ALLINPUT);
    }
}

// Pumps until it is true, or for three seconds.
bool pumpUntil(const std::function<bool()>& isTrue)
{
    for (int waited = 0; waited < 3000; waited += kStep) {
        if (isTrue())
            return true;
        pump(kStep);
    }
    return isTrue();
}

// Runs `body` on a thread whose desktop nobody ever sees.
void onHiddenDesktop(const wchar_t* name, const std::function<void()>& body)
{
    std::thread([&] {
        // Labelled low, so that a process with fewer rights can start on it.
        SECURITY_ATTRIBUTES access{sizeof(access), nullptr, FALSE};
        CHECK(ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;GA;;;AU)S:(ML;;NW;;;LW)", SDDL_REVISION_1, &access.lpSecurityDescriptor,
            nullptr));
        HDESK desktop = CreateDesktopW(name, nullptr, nullptr, 0, GENERIC_ALL, &access);
        LocalFree(access.lpSecurityDescriptor);
        CHECK(desktop != nullptr);
        if (!desktop)
            return;
        if (SetThreadDesktop(desktop)) {
            registerClass(L"WetTestListener", listenerProc);
            registerClass(L"WetTestApp", DefWindowProcW);
            registerClass(L"Progman", DefWindowProcW);
            registerClass(L"Shell_TrayWnd", DefWindowProcW);
            body();
        } else {
            CHECK(!"SetThreadDesktop");
        }
        // The desktop goes with the thread, which still uses it here.
        CloseDesktop(desktop);
    }).join();
}

// A PauseWatch with real hooks and real windows. Only the state of the session
// is made up, so that the test also runs while this machine is locked.
struct Live {
    HWND                           listener = nullptr;
    HWND                           progman  = nullptr;
    int                            checks   = 0;
    std::vector<PauseWatch::State> calls;
    std::unique_ptr<PauseWatch>    watch;

    explicit Live(SystemState system = {})
    {
        progman = makeWindow(L"Progman", kSmallScreen);
        showQuietly(progman);
        listener = makeWindow(L"WetTestListener", {});

        PauseSources sources;
        sources.clock     = [] { return static_cast<std::uint64_t>(GetTickCount64()); };
        sources.windows   = [this] {
            ++checks;
            return readWindows(0);
        };
        sources.system    = [system] { return system; };
        sources.ownEvents = true;
        watch = startPauseWatch(listener,
                                [this](const PauseWatch::State& s) { calls.push_back(s); },
                                std::move(sources));
        SetWindowLongPtrW(listener, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(watch.get()));
    }

    ~Live()
    {
        SetWindowLongPtrW(listener, GWLP_USERDATA, 0);
        watch.reset();
        DestroyWindow(listener);
        DestroyWindow(progman);
    }

    void watchSmallScreen()
    {
        watch->setMonitors({{reinterpret_cast<HMONITOR>(1), kSmallScreen}});
        pump(700);
        calls.clear();
    }

    bool paused() const { return watch->state().covered.at(0); }
    bool becomes(bool wanted)
    {
        return pumpUntil([&] { return paused() == wanted; });
    }
};

// ---------------------------------------------------------- a process with less

DWORD integrityLevel()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return 0;
    alignas(TOKEN_MANDATORY_LABEL) BYTE buffer[256];
    DWORD                               bytes = 0;
    DWORD                               level = 0;
    if (GetTokenInformation(token, TokenIntegrityLevel, buffer, sizeof(buffer), &bytes)) {
        PSID sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buffer)->Label.Sid;
        level    = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1u);
    }
    CloseHandle(token);
    return level;
}

constexpr wchar_t kChildVariable[] = L"WETWARE_TEST_PAUSE_CHILD";
constexpr wchar_t kLowerDesktop[]  = L"WetPauseLower";

// This program again, one integrity level lower, running only the test `name`.
HANDLE launchLower(const wchar_t* name)
{
    HANDLE own = nullptr, lower = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &own))
        return nullptr;
    const BOOL copied =
        DuplicateTokenEx(own, 0, nullptr, SecurityImpersonation, TokenPrimary, &lower);
    CloseHandle(own);
    if (!copied)
        return nullptr;

    HANDLE process = nullptr;
    PSID   sid     = nullptr;
    // From elevated to medium, or from medium to low.
    const wchar_t* level =
        integrityLevel() >= SECURITY_MANDATORY_HIGH_RID ? L"S-1-16-8192" : L"S-1-16-4096";
    if (ConvertStringSidToSidW(level, &sid)) {
        TOKEN_MANDATORY_LABEL label{{sid, SE_GROUP_INTEGRITY}};
        if (SetTokenInformation(lower, TokenIntegrityLevel, &label,
                                sizeof(label) + GetLengthSid(sid))) {
            wchar_t exe[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            std::wstring        line    = L"\"" + std::wstring(exe) + L"\" " + name;
            std::wstring        desktop = kLowerDesktop;
            STARTUPINFOW        startup{};
            PROCESS_INFORMATION info{};
            startup.cb         = sizeof(startup);
            startup.lpDesktop  = desktop.data();
            startup.dwFlags    = STARTF_USESTDHANDLES;
            startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
            startup.hStdError  = GetStdHandle(STD_ERROR_HANDLE);
            if (CreateProcessAsUserW(lower, exe, line.data(), nullptr, nullptr, TRUE,
                                     CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info)) {
                CloseHandle(info.hThread);
                process = info.hProcess;
            }
        }
        LocalFree(sid);
    }
    CloseHandle(lower);
    return process;
}

} // namespace

// ------------------------------------------------------------------ the rule

TEST(coverOfOneWindow)
{
    CHECK(!isCovered({}, kWorkA));
    CHECK(!isCovered({kDesktop}, kWorkA));
    CHECK(isCovered({kMaximized, kDesktop}, kWorkA));
    CHECK(!isCovered({at(100, 100, 2000, 1200)}, kWorkA));
    CHECK(!isCovered({at(0, 0, 2520, 1392)}, kWorkA));   // 40 pixels left
    CHECK(!isCovered({at(0, 0, 0, 0)}, kWorkA));
}

TEST(coverByAFullScreenGame)
{
    CHECK(isCovered({kFullScreen, kDesktop}, kWorkA));
    CHECK(!isCovered({kFullScreen, kDesktop}, kWorkB));
    // In front of the desktop's own frame and of a normal window.
    CHECK(isCovered({kFullScreen, at(100, 100, 900, 700), kDesktop}, kWorkA));
    // A game that runs smaller than the monitor leaves the picture in sight.
    CHECK(!isCovered({at(320, 180, 2240, 1260), kDesktop}, kWorkA));
}

TEST(coverOnSeveralMonitors)
{
    CHECK(!isCovered({kMaximized, kDesktop}, kWorkB));
    // A maximized window reaches 8 pixels over its monitor's edges.
    CHECK(!isCovered({at(-8, -8, 2568, 1400)}, kWorkB));
    CHECK(isCovered({at(-8, -8, 2568, 1400)}, kWorkA));
    CHECK(isCovered({at(-1920, 0, 0, 1032)}, kWorkLeft));
    CHECK(!isCovered({at(-1920, 0, 0, 1032)}, kWorkA));

    const std::vector<WindowFacts> each{kMaximized, at(2560, 0, 4480, 1032),
                                        at(-1920, 0, 0, 1032), kDesktop};
    CHECK(isCovered(each, kWorkA) && isCovered(each, kWorkB) && isCovered(each, kWorkLeft));
}

TEST(coverByOneWindowOverTwoMonitors)
{
    const std::vector<WindowFacts> all{at(0, 0, 4480, 1440)};
    CHECK(isCovered(all, kWorkA) && isCovered(all, kWorkB));
    // Across the border between them: a part of each.
    const std::vector<WindowFacts> across{at(1280, 0, 3520, 1440)};
    CHECK(!isCovered(across, kWorkA) && !isCovered(across, kWorkB));
    // With a neighbour on each side, both.
    const std::vector<WindowFacts> three{at(1280, 0, 3520, 1440), at(0, 0, 1280, 1392),
                                         at(3520, 0, 4480, 1032)};
    CHECK(isCovered(three, kWorkA) && isCovered(three, kWorkB));
}

TEST(coverWithAHiddenTaskBar)
{
    CHECK(isCovered({kFullScreen}, kFullA));
    CHECK(isCovered({at(0, 0, 2560, 1438)}, kFullA));   // the strip that brings it back
}

TEST(coverBySnappedWindows)
{
    CHECK(isCovered({at(0, 0, 1280, 1392), at(1280, 0, 2560, 1392)}, kWorkA));
    CHECK(isCovered({at(0, 0, 1700, 1392), at(1700, 0, 2560, 1392)}, kWorkA));
    CHECK(isCovered({at(0, 0, 1280, 696), at(1280, 0, 2560, 696), at(0, 696, 1280, 1392),
                     at(1280, 696, 2560, 1392)},
                    kWorkA));
    CHECK(!isCovered({at(0, 0, 1280, 696), at(1280, 0, 2560, 696), at(0, 696, 1280, 1392)},
                     kWorkA));
    CHECK(!isCovered({at(0, 0, 1280, 1392)}, kWorkA));
    // One of the pair is minimized.
    WindowFacts right = at(1280, 0, 2560, 1392);
    right.minimized   = true;
    CHECK(!isCovered({at(0, 0, 1280, 1392), right}, kWorkA));
}

TEST(coverWithGaps)
{
    const auto pairWithGap = [](LONG gap) {
        return std::vector<WindowFacts>{at(0, 0, 1272, 1392), at(1272 + gap, 0, 2560, 1392)};
    };
    CHECK(isCovered(pairWithGap(2), kWorkA));
    CHECK(isCovered(pairWithGap(8), kWorkA));
    CHECK(!isCovered(pairWithGap(9), kWorkA));
    CHECK(!isCovered(pairWithGap(16), kWorkA));

    const auto stackWithGap = [](LONG gap) {
        return std::vector<WindowFacts>{at(0, 0, 2560, 700), at(0, 700 + gap, 2560, 1392)};
    };
    CHECK(isCovered(stackWithGap(8), kWorkA));
    CHECK(!isCovered(stackWithGap(9), kWorkA));
}

TEST(coverCountsAGapThatIsCutIntoSlices)
{
    // 16 pixels high, and the third window hides a part of its upper half. Cut
    // along that window, every slice is only 8 pixels high.
    const std::vector<WindowFacts> windows{at(0, 0, 2560, 700), at(0, 716, 2560, 1392),
                                           at(1000, 690, 1600, 708)};
    CHECK(!isCovered(windows, kWorkA));
}

TEST(coverCountsManyThinGaps)
{
    // No gap is wider than a seam, but together they are 2 percent.
    std::vector<WindowFacts> columns;
    for (LONG x = 0; x < 2560; x += 256)
        columns.push_back(at(x + 6, 0, x + 256, 1392));
    CHECK(!isCovered(columns, kWorkA));
}

TEST(windowsThatDoNotCover)
{
    const Set reasons[] = {
        [](WindowFacts& w) { w.minimized = true; },
        [](WindowFacts& w) { w.cloaked = true; },   // on another virtual desktop
        [](WindowFacts& w) { w.visible = false; },
        [](WindowFacts& w) { w.clickThrough = true; },
        [](WindowFacts& w) { w.translucent = true; },
        [](WindowFacts& w) { w.toolWindow = true; },
        [](WindowFacts& w) { w.shaped = true; },
        [](WindowFacts& w) { w.own = true; },
        [](WindowFacts& w) { w.shell = true; },
        [](WindowFacts& w) { w.unreadable = true; },   // elevated, and Windows will not say
    };
    int index = 0;
    for (const Set& reason : reasons) {
        const std::string note = "reason " + std::to_string(index++);
        const WindowFacts w    = fullWith(reason);
        CHECK_NOTE(!countsAsCover(w), note);
        CHECK_NOTE(!isCovered({w, kDesktop}, kWorkA), note);
        // It does not get in the way of one behind it that does.
        CHECK_NOTE(isCovered({w, kMaximized, kDesktop}, kWorkA), note);
    }
    CHECK(countsAsCover(kMaximized));
}

TEST(showDesktopLiftsTheDesktop)
{
    CHECK(!isCovered({kDesktop, kMaximized}, kWorkA));
    CHECK(!isCovered({at(100, 100, 900, 700), kDesktop, kMaximized}, kWorkA));
}

TEST(aWorkAreaWithoutSizeIsNeverCovered)
{
    CHECK(!isCovered({kMaximized}, RECT{}));
    CHECK(!isCovered({kMaximized}, RECT{0, 0, 2560, 4}));
}

TEST(shellClasses)
{
    for (const wchar_t* name :
         {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"XamlExplorerHostIslandWindow",
          L"Windows.UI.Core.CoreWindow", L"TopLevelWindowForOverflowXamlIsland",
          L"ControlCenterWindow"})
        CHECK(isShellClass(name));
    // Store apps, File Explorer and part of a name.
    for (const wchar_t* name : {L"ApplicationFrameWindow", L"CabinetWClass", L"Shell_Tray", L""})
        CHECK(!isShellClass(name));
}

// -------------------------------------------------------------- the bundling

TEST(quietMeansNoTimer)
{
    FakeTime t;
    CHECK(!t.watch.wakeAt());
    t.watch.windowEvent();   // without a monitor there is nothing to find out
    CHECK(!t.watch.wakeAt());

    t.watchOne();
    CHECK(!t.watch.wakeAt());
    t.hidden = true;
    t.watch.windowEvent();
    t.runTo(t.now + 5'000);
    CHECK(t.paused());
    CHECK(!t.watch.wakeAt());
}

TEST(oneEventIsTwoChecks)
{
    FakeTime t;
    t.watchOne();
    const std::uint64_t start = t.now;
    t.watch.windowEvent();
    t.runTo(start + 5'000);
    CHECK((t.checks == std::vector<std::uint64_t>{start, start + 300}));
}

TEST(aStormIsTenChecksASecond)
{
    FakeTime t;
    t.watchOne();
    const std::uint64_t start = t.now;
    for (int i = 0; i < 990; ++i) {
        t.watch.windowEvent();
        t.runTo(t.now + 1);
    }
    CHECK(t.checks.size() == 10);
    t.runTo(t.now + 5'000);
    for (size_t i = 1; i < t.checks.size(); ++i)
        CHECK(t.checks[i] - t.checks[i - 1] >= 100);
    CHECK(t.checks.back() == start + 989 + 300);
    CHECK(!t.watch.wakeAt());
}

TEST(theSettleCheckFindsWhatCameLate)
{
    FakeTime t;
    t.watchOne();
    t.hidden = true;
    t.watch.windowEvent();
    t.runTo(t.now + 2'000);
    CHECK(t.paused());

    // The event comes first, the window is gone 150 ms later.
    const std::uint64_t start = t.now;
    t.watch.windowEvent();
    t.runTo(start + 150);
    CHECK(t.paused());
    t.hidden = false;
    t.runTo(start + 299);
    CHECK(t.paused());
    t.runTo(start + 300);
    CHECK(!t.paused());
}

TEST(pauseWaitsAndResumeDoesNot)
{
    FakeTime t;
    t.watchOne();
    const std::uint64_t start = t.now;
    t.hidden                  = true;
    t.watch.windowEvent();
    t.runTo(start + 499);
    CHECK(!t.paused());
    t.runTo(start + 500);
    CHECK(t.paused());

    t.runTo(start + 10'000);
    t.hidden = false;
    t.watch.windowEvent();
    t.runTo(t.now);
    CHECK(!t.paused());
}

TEST(aShortCoverDoesNotPause)
{
    FakeTime t;
    t.watchOne();
    const std::uint64_t start = t.now;
    t.hidden                  = true;
    t.watch.windowEvent();
    t.runTo(start + 400);
    t.hidden = false;
    t.watch.windowEvent();
    t.runTo(start + 450);
    CHECK(!t.paused());
    // The hold starts over.
    t.hidden = true;
    t.watch.windowEvent();
    t.runTo(start + 950);
    CHECK(!t.paused());
    t.runTo(start + 1'100);
    CHECK(t.paused());
}

TEST(monitorsKeepTheirStateAndNewOnesStartOpen)
{
    FakeTime             t;
    const WatchedMonitor a{reinterpret_cast<HMONITOR>(1), kWorkA};
    const WatchedMonitor b{reinterpret_cast<HMONITOR>(2), kWorkB};
    t.hidden = true;
    t.watch.setMonitors({a});
    t.runTo(t.now + 1'000);
    CHECK((t.watch.covered() == std::vector<bool>{true}));

    t.watch.setMonitors({b, a});
    CHECK((t.watch.covered() == std::vector<bool>{false, true}));
    t.runTo(t.now + 1'000);
    CHECK((t.watch.covered() == std::vector<bool>{false, true}));

    t.watch.setMonitors({});
    CHECK(t.watch.covered().empty());
    CHECK(!t.watch.wakeAt());
}

TEST(nothingRunsWhileNobodyCanSeeTheSession)
{
    FakeTime t;
    t.watchOne();
    t.hidden = true;
    t.watch.windowEvent();
    t.runTo(t.now + 100);
    t.watch.setActive(false);
    CHECK(!t.watch.wakeAt());
    t.watch.windowEvent();
    CHECK(!t.watch.wakeAt());
    t.checks.clear();
    t.runTo(t.now + 60'000);
    CHECK(t.checks.empty());

    // The time in between does not count towards the 500 ms.
    const std::uint64_t back = t.now;
    t.watch.setActive(true);
    CHECK(t.checks.size() == 1);
    CHECK(!t.paused());
    t.runTo(back + 500);
    CHECK(t.paused());

    // And a window that went away meanwhile is noticed before it returns.
    t.watch.setActive(false);
    t.hidden = false;
    CHECK(t.paused());
    t.now += 60'000;
    t.watch.setActive(true);
    CHECK(!t.paused());
}

// ---------------------------------------------------------- the system's state

TEST(systemMessages)
{
    SystemState s;
    CHECK(s.visible());
    CHECK(s.take(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK, 1) && !s.visible());
    CHECK(s.take(WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK, 1) && s.visible());
    CHECK(s.take(WM_WTSSESSION_CHANGE, WTS_CONSOLE_DISCONNECT, 1) && !s.visible());
    CHECK(s.take(WM_WTSSESSION_CHANGE, WTS_REMOTE_CONNECT, 1) && s.visible());
    CHECK(!s.take(WM_WTSSESSION_CHANGE, WTS_SESSION_LOGON, 1));

    CHECK(s.take(WM_POWERBROADCAST, PBT_APMSUSPEND, 0) && !s.visible());
    CHECK(s.take(WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0) && s.visible());
    CHECK(!s.take(WM_POWERBROADCAST, PBT_APMPOWERSTATUSCHANGE, 0));
    CHECK(!s.take(WM_PAINT, 0, 0));

    alignas(POWERBROADCAST_SETTING) BYTE raw[sizeof(POWERBROADCAST_SETTING) + sizeof(DWORD)]{};
    auto*      setting = reinterpret_cast<POWERBROADCAST_SETTING*>(raw);
    const auto display = [&](DWORD value) {
        std::memcpy(setting->Data, &value, sizeof(value));
        return s.take(WM_POWERBROADCAST, PBT_POWERSETTINGCHANGE, reinterpret_cast<LPARAM>(raw));
    };
    setting->PowerSetting = GUID_SESSION_DISPLAY_STATUS;
    setting->DataLength   = sizeof(DWORD);
    CHECK(display(PowerMonitorOff) && !s.visible());
    CHECK(display(PowerMonitorDim) && s.visible());
    CHECK(display(PowerMonitorOff) && !s.visible());
    CHECK(display(PowerMonitorOn) && s.visible());
    setting->PowerSetting = GUID_ACDC_POWER_SOURCE;
    CHECK(!display(PowerMonitorOff) && s.visible());

    // Waking up in the night does not turn the display on or unlock.
    s.take(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK, 1);
    s.take(WM_POWERBROADCAST, PBT_APMSUSPEND, 0);
    s.take(WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
    CHECK(!s.visible());
}

// ------------------------------------------------ real windows, hidden desktop

TEST(eventsOfRealWindows)
{
    onHiddenDesktop(L"WetPauseEvents", [] {
        Live live;
        CHECK(live.watch != nullptr);
        if (!live.watch)
            return;
        CHECK(live.watch->state().systemVisible);
        live.watchSmallScreen();
        CHECK(!live.paused());

        HWND app = makeWindow(L"WetTestApp", kSmallScreen);
        showQuietly(app);
        CHECK(live.becomes(true));
        CHECK(live.calls.size() == 1);

        ShowWindow(app, SW_HIDE);
        CHECK(live.becomes(false));
        showQuietly(app);
        CHECK(live.becomes(true));

        moveTo(app, {0, 0, 400, 600});
        CHECK(live.becomes(false));
        HWND second = makeWindow(L"WetTestApp", {400, 0, 800, 600});
        showQuietly(second);
        CHECK(live.becomes(true));   // a pair side by side
        DestroyWindow(second);
        CHECK(live.becomes(false));
        moveTo(app, kSmallScreen);
        CHECK(live.becomes(true));

        ShowWindow(app, SW_SHOWMINNOACTIVE);
        CHECK(live.becomes(false));
        ShowWindow(app, SW_SHOWNOACTIVATE);
        CHECK(live.becomes(true));

        BOOL cloak = TRUE;
        CHECK(SUCCEEDED(DwmSetWindowAttribute(app, DWMWA_CLOAK, &cloak, sizeof(cloak))));
        CHECK(live.becomes(false));
        cloak = FALSE;
        CHECK(SUCCEEDED(DwmSetWindowAttribute(app, DWMWA_CLOAK, &cloak, sizeof(cloak))));
        CHECK(live.becomes(true));

        DestroyWindow(app);
        CHECK(live.becomes(false));

        // Each call was a change.
        for (size_t i = 1; i < live.calls.size(); ++i)
            CHECK(!(live.calls[i] == live.calls[i - 1]));
        CHECK(live.calls.size() == 12);

        // And now nothing happens, so nothing runs.
        pump(700);
        const int before = live.checks;
        pump(1000);
        CHECK(live.checks == before);
        CHECK(!KillTimer(live.listener, PauseWatch::kTimer));
    });
}

TEST(manyEventsOfARealWindow)
{
    onHiddenDesktop(L"WetPauseStorm", [] {
        Live live;
        live.watchSmallScreen();
        HWND app = makeWindow(L"WetTestApp", {0, 0, 300, 300});
        showQuietly(app);
        pump(700);

        live.checks           = 0;
        const ULONGLONG start = GetTickCount64();
        for (int i = 0; i < 200; ++i) {
            moveTo(app, {i, 0, i + 300, 300});
            pump(5);
        }
        const ULONGLONG took = GetTickCount64() - start;
        CHECK(live.checks >= 2);
        CHECK(live.checks <= static_cast<int>(took / 100) + 2);
        CHECK(live.calls.empty());
        DestroyWindow(app);
    });
}

TEST(factsOfRealWindows)
{
    onHiddenDesktop(L"WetPauseFacts", [] {
        const auto factsWith = [](DWORD ex, const std::function<void(HWND)>& change) {
            HWND app = makeWindow(L"WetTestApp", kSmallScreen, ex);
            change(app);
            showQuietly(app);
            const WindowFacts facts = readWindow(app, 0);
            DestroyWindow(app);
            return facts;
        };
        const auto nothing = [](HWND) {};

        const WindowFacts plain = factsWith(0, nothing);
        CHECK(countsAsCover(plain));
        CHECK(EqualRect(&plain.frame, &kSmallScreen));
        CHECK(factsWith(WS_EX_TOOLWINDOW, nothing).toolWindow);
        CHECK(factsWith(WS_EX_LAYERED | WS_EX_TRANSPARENT, nothing).clickThrough);
        // Layered without attributes: the alpha is in the pixels.
        CHECK(factsWith(WS_EX_LAYERED, nothing).translucent);
        CHECK(factsWith(WS_EX_LAYERED, [](HWND w) {
                  SetLayeredWindowAttributes(w, 0, 128, LWA_ALPHA);
              }).translucent);
        CHECK(factsWith(WS_EX_LAYERED, [](HWND w) {
                  SetLayeredWindowAttributes(w, RGB(1, 2, 3), 255, LWA_ALPHA | LWA_COLORKEY);
              }).translucent);
        CHECK(countsAsCover(factsWith(WS_EX_LAYERED, [](HWND w) {
            SetLayeredWindowAttributes(w, 0, 255, LWA_ALPHA);
        })));
        CHECK(factsWith(0, [](HWND w) {
                  // The window owns the region from here on.
                  SetWindowRgn(w, CreateEllipticRgn(0, 0, 800, 600), FALSE);
              }).shaped);

        HWND app = makeWindow(L"WetTestApp", kSmallScreen);
        CHECK(!readWindow(app, 0).visible);
        CHECK(readWindow(app, GetCurrentProcessId()).own);
        DestroyWindow(app);
        CHECK(readWindow(app, 0).unreadable);

        HWND bar = makeWindow(L"Shell_TrayWnd", kSmallScreen);
        CHECK(readWindow(bar, 0).shell);
        DestroyWindow(bar);
    });
}

TEST(readingStopsAtTheDesktop)
{
    onHiddenDesktop(L"WetPauseOrder", [] {
        HWND app     = makeWindow(L"WetTestApp", kSmallScreen);
        HWND progman = makeWindow(L"Progman", kSmallScreen);
        showQuietly(app);
        showQuietly(progman);

        SetWindowPos(progman, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        std::vector<WindowFacts> windows = readWindows(0);
        CHECK(!windows.empty() && windows.back().desktop);
        CHECK(isCovered(windows, kSmallScreen));

        // As Show Desktop does it.
        SetWindowPos(progman, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        windows = readWindows(0);
        CHECK(!windows.empty() && windows.back().desktop);
        CHECK(!isCovered(windows, kSmallScreen));

        DestroyWindow(app);
        DestroyWindow(progman);
    });
}

TEST(lockAndDisplayThroughTheWatch)
{
    onHiddenDesktop(L"WetPauseSystem", [] {
        // Locked at the start: read, not assumed.
        SystemState locked;
        locked.locked = true;
        Live live(locked);
        CHECK(!live.watch->state().systemVisible);
        CHECK(live.calls.empty());
        live.watch->setMonitors({{reinterpret_cast<HMONITOR>(1), kSmallScreen}});
        CHECK(live.calls.size() == 1);   // there is a monitor now
        live.calls.clear();

        const auto send = [&](WPARAM what) {
            return live.watch->handle(WM_WTSSESSION_CHANGE, what, 1);
        };
        HWND app = makeWindow(L"WetTestApp", kSmallScreen);
        showQuietly(app);
        pump(800);
        CHECK(live.checks == 0);

        CHECK(send(WTS_SESSION_UNLOCK));
        CHECK(live.calls.size() == 1 && live.watch->state().systemVisible && !live.paused());
        CHECK(live.becomes(true));

        CHECK(send(WTS_SESSION_LOCK));
        CHECK(!live.watch->state().systemVisible);
        CHECK(send(WTS_SESSION_LOCK));   // again, no change
        CHECK(live.calls.size() == 3);
        DestroyWindow(app);
        pump(500);
        CHECK(live.calls.size() == 3);

        // One call that has both, with the window already gone.
        CHECK(send(WTS_SESSION_UNLOCK));
        CHECK(live.calls.size() == 4);
        CHECK(live.calls.back().systemVisible && !live.calls.back().covered.at(0));

        CHECK(!live.watch->handle(WM_TIMER, 1, 0));
        CHECK(!live.watch->handle(WM_CLOSE, 0, 0));
    });
}

TEST(oneWatchForAThread)
{
    onHiddenDesktop(L"WetPauseOne", [] {
        {
            Live first;
            CHECK(first.watch != nullptr);
            CHECK(PauseWatch::start(first.listener, {}) == nullptr);
        }
        HWND window = makeWindow(L"WetTestListener", {});
        std::thread([&] { CHECK(PauseWatch::start(window, {}) == nullptr); }).join();
        // The real sources: registrations, session and display of this machine.
        const ULONGLONG before = GetTickCount64();
        auto            real   = PauseWatch::start(window, {});
        CHECK(real != nullptr);
        std::printf("  start took %llu ms, session visible: %d\n", GetTickCount64() - before,
                    real && real->state().systemVisible);
        real.reset();
        DestroyWindow(window);
    });
}

// Wetware runs without elevation. What does it get to know about a window of an
// elevated program? This test runs in a second process one integrity level
// lower, and the next one owns the window. Alone it does nothing.
TEST(lowerChild)
{
    wchar_t name[64] = {};
    if (GetEnvironmentVariableW(kChildVariable, name, 64) == 0)
        return;
    // Inherited: at the lower level it could not be opened by name.
    HANDLE ready = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(_wcstoui64(name, nullptr, 10)));

    registerClass(L"WetTestListener", listenerProc);
    HWND         listener = makeWindow(L"WetTestListener", {});
    PauseSources sources;
    sources.clock   = [] { return static_cast<std::uint64_t>(GetTickCount64()); };
    sources.windows = [] { return readWindows(GetCurrentProcessId()); };
    sources.system  = [] { return SystemState{}; };
    auto watch      = startPauseWatch(listener, {}, std::move(sources));
    CHECK(watch != nullptr);
    if (watch && ready) {
        SetWindowLongPtrW(listener, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(watch.get()));
        watch->setMonitors({{reinterpret_cast<HMONITOR>(1), kSmallScreen}});
        CHECK(pumpUntil([&] { return watch->state().covered.at(0); }));
        pump(500);
        SetEvent(ready);
        // Only an event can tell it from here on.
        CHECK(pumpUntil([&] { return !watch->state().covered.at(0); }));
        SetWindowLongPtrW(listener, GWLP_USERDATA, 0);
    }
    watch.reset();
    DestroyWindow(listener);
    if (ready)
        CloseHandle(ready);
}

TEST(windowsOfElevatedPrograms)
{
    if (GetEnvironmentVariableW(kChildVariable, nullptr, 0) != 0)
        return;
    onHiddenDesktop(kLowerDesktop, [] {
        HWND progman = makeWindow(L"Progman", kSmallScreen);
        HWND app     = makeWindow(L"WetTestApp", kSmallScreen);
        showQuietly(progman);
        showQuietly(app);
        SetWindowPos(progman, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        HANDLE              ready = CreateEventW(&inherit, TRUE, FALSE, nullptr);
        SetEnvironmentVariableW(
            kChildVariable, std::to_wstring(reinterpret_cast<ULONG_PTR>(ready)).c_str());
        HANDLE child = launchLower(L"lowerChild");
        SetEnvironmentVariableW(kChildVariable, nullptr);
        CHECK(child != nullptr);
        if (child) {
            const auto over = [](HANDLE h) { return WaitForSingleObject(h, 0) == WAIT_OBJECT_0; };
            for (int i = 0; i < 3 && !over(ready) && !over(child); ++i)
                pumpUntil([&] { return over(ready) || over(child); });
            CHECK(over(ready));
            moveTo(app, {0, 0, 400, 600});
            for (int i = 0; i < 3 && !over(child); ++i)
                pumpUntil([&] { return over(child); });
            DWORD code = STILL_ACTIVE;
            if (!over(child))
                TerminateProcess(child, 3);   // our own, and it hangs
            GetExitCodeProcess(child, &code);
            CHECK_NOTE(code == 0, "exit code " + std::to_string(code));
            CloseHandle(child);
        }
        if (ready)
            CloseHandle(ready);
        DestroyWindow(app);
        DestroyWindow(progman);
    });
}
