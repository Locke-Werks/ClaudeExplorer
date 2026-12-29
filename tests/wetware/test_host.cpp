#include "check.h"
#include "host/desktop.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cwchar>
#include <memory>
#include <mutex>
#include <thread>

#include <d3d11.h>
#include <wrl/client.h>

// The host against a stand-in for Explorer, in a process of its own as the real
// one is, on a desktop that is never shown.
//
// Threads start on the desktop their process was started on, so the test program
// first starts itself again on the private one. Every window made or looked for
// from then on, also by the host, is there and not in front of the user.

using cx::wet::Desktop;
using cx::wet::Monitor;
using cx::wet::Surface;
using Microsoft::WRL::ComPtr;

namespace {

using namespace std::chrono_literals;

constexpr wchar_t kDesktopPrefix[] = L"WetwareTestHost";
constexpr wchar_t kShellArgument[] = L"--stand-in";

// What a test tells the stand-in to do.
constexpr UINT kRebuild = WM_APP + 1;   // Progman goes, and comes back after wParam ms
constexpr UINT kHang    = WM_APP + 2;   // handles nothing for wParam ms
constexpr UINT kIntrude = WM_APP + 3;   // a visible window right under the icons
constexpr UINT kSplit   = 0x052C;       // as Explorer knows it

const RECT kAll{-1920, -300, 5120, 1800};

// ---- the stand-in ----

HWND make(const wchar_t* cls, WNDPROC proc, DWORD ex, DWORD style, HWND parent)
{
    WNDCLASSW wc{};
    wc.lpfnWndProc   = proc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = cls;
    RegisterClassW(&wc);
    const int x = parent ? 0 : kAll.left, y = parent ? 0 : kAll.top;
    return CreateWindowExW(ex, cls, L"", style, x, y, kAll.right - kAll.left,
                           kAll.bottom - kAll.top, parent, nullptr, wc.hInstance, nullptr);
}

void addWallpaper(HWND progman)
{
    const HWND w = make(L"WorkerW", DefWindowProcW, 0, WS_CHILD | WS_VISIBLE, progman);
    SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

LRESULT CALLBACK progmanProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == kSplit) {
        SetPropW(h, L"asked",
                 reinterpret_cast<HANDLE>(reinterpret_cast<INT_PTR>(GetPropW(h, L"asked")) + 1));
        if (!FindWindowExW(h, nullptr, L"WorkerW", nullptr))
            addWallpaper(h);
        return 0;
    }
    if (msg == kIntrude) {
        const HWND icons = FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr);
        const HWND w     = make(L"Intruder", DefWindowProcW, 0, WS_CHILD | WS_VISIBLE, h);
        SetWindowPos(w, icons, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void buildDesktop(bool layered)
{
    const HWND progman = make(L"Progman", progmanProc, WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW,
                              WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN, nullptr);
    // Explorer's is layered. A child can only be that in a program whose manifest
    // names Windows 8 or later, which a test has not, and nothing here needs it.
    const HWND icons = make(L"SHELLDLL_DefView", DefWindowProcW, 0,
                            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, progman);
    if (layered)
        addWallpaper(progman);
    SetFocus(icons);
    SetPropW(progman, L"built", reinterpret_cast<HANDLE>(1));
}

int standIn(bool layered)
{
    buildDesktop(layered);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == kRebuild) {
            DestroyWindow(m.hwnd);
            Sleep(static_cast<DWORD>(m.wParam));
            buildDesktop(layered);
        } else if (m.message == kHang) {
            Sleep(static_cast<DWORD>(m.wParam));
        } else {
            DispatchMessageW(&m);
        }
    }
    return 0;
}

// ---- moving to the private desktop ----

std::wstring desktopName()
{
    wchar_t name[128] = L"";
    DWORD   needed    = 0;
    GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name, sizeof(name),
                              &needed);
    return name;
}

HANDLE startSelf(std::wstring command, const std::wstring& desktop)
{
    std::wstring where = desktop;
    STARTUPINFOW si{};
    si.cb         = sizeof(si);
    si.lpDesktop  = where.data();
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &si, &pi))
        return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

int runOnPrivateDesktop()
{
    const std::wstring name    = kDesktopPrefix + std::to_wstring(GetCurrentProcessId());
    const HDESK        desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) {
        std::printf("no private desktop, error %lu\n", GetLastError());
        return 1;
    }

    // Everything started from here ends with this process, whatever happens.
    const HANDLE                         job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job
        || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))
        || !AssignProcessToJobObject(job, GetCurrentProcess())) {
        std::printf("no job, error %lu\n", GetLastError());
        return 1;
    }

    for (const DWORD id : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE})
        SetHandleInformation(GetStdHandle(id), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

    const HANDLE process = startSelf(GetCommandLineW(), name);
    if (!process) {
        std::printf("cannot start the test again, error %lu\n", GetLastError());
        return 1;
    }
    DWORD code = 1;
    WaitForSingleObject(process, INFINITE);
    GetExitCodeProcess(process, &code);
    CloseHandle(process);
    CloseDesktop(desktop);
    return static_cast<int>(code);
}

// Before main, which belongs to check_main.cpp.
const bool gReady = [] {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool there = desktopName().starts_with(kDesktopPrefix);
    int        code  = 0;
    if (!there)
        code = runOnPrivateDesktop();
    else if (const wchar_t* arg = std::wcsstr(GetCommandLineW(), kShellArgument))
        code = standIn(arg[std::size(kShellArgument)] == L'1');
    else
        return true;
    std::fflush(stdout);
    ExitProcess(static_cast<UINT>(code));
}();

// ---- helpers ----

template <typename F>
bool soon(F&& holds, std::chrono::milliseconds most = 5000ms)
{
    const auto end = std::chrono::steady_clock::now() + most;
    while (!holds()) {
        if (std::chrono::steady_clock::now() > end)
            return false;
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

double msSince(std::chrono::steady_clock::time_point t)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

class Shell {
public:
    explicit Shell(bool layered = true)
    {
        wchar_t exe[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        process_ = startSelf(L"\"" + std::wstring(exe) + L"\" " + kShellArgument
                                 + (layered ? L" 1" : L" 0"),
                             desktopName());
        CHECK(process_ != nullptr);
        CHECK(soon([this] { return progman() != nullptr; }));
    }
    ~Shell() { end(); }

    Shell(const Shell&)            = delete;
    Shell& operator=(const Shell&) = delete;

    void end()
    {
        if (!process_)
            return;
        TerminateProcess(process_, 0);
        WaitForSingleObject(process_, 5000);
        CloseHandle(process_);
        process_ = nullptr;
        CHECK(soon([] { return FindWindowW(L"Progman", nullptr) == nullptr; }));
    }

    static HWND progman()
    {
        const HWND h = FindWindowW(L"Progman", nullptr);
        return h && GetPropW(h, L"built") ? h : nullptr;
    }
    static HWND icons() { return FindWindowExW(progman(), nullptr, L"SHELLDLL_DefView", nullptr); }
    static HWND wallpaper() { return FindWindowExW(progman(), nullptr, L"WorkerW", nullptr); }
    static int  asked()
    {
        return static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(progman(), L"asked")));
    }

private:
    HANDLE process_ = nullptr;
};

std::vector<HWND> ours()
{
    std::vector<HWND> out;
    const HWND        progman = Shell::progman();
    if (!progman)
        return out;
    for (HWND h = nullptr; (h = FindWindowExW(progman, h, L"WetwareSurface", nullptr)) != nullptr;)
        out.push_back(h);
    return out;
}

HWND windowAt(const RECT& r)
{
    for (HWND h : ours()) {
        RECT is{};
        if (GetWindowRect(h, &is) && EqualRect(&is, &r))
            return h;
    }
    return nullptr;
}

bool visibleAt(const RECT& r)
{
    const HWND h = windowAt(r);
    return h && IsWindowVisible(h);
}

// The icons, then ours, then the rest.
bool rightUnderIcons()
{
    std::size_t left = ours().size();
    HWND        h    = Shell::icons();
    while (left > 0) {
        h               = GetWindow(h, GW_HWNDNEXT);
        wchar_t cls[64] = L"";
        if (!h || !GetClassNameW(h, cls, 64) || std::wcscmp(cls, L"WetwareSurface") != 0)
            return false;
        --left;
    }
    return true;
}

Monitor monitor(const wchar_t* id, RECT bounds, bool primary = false)
{
    Monitor m;
    m.id       = id;
    m.name     = id;
    m.bounds   = bounds;
    m.workArea = bounds;
    m.primary  = primary;
    return m;
}

const Monitor kMain  = monitor(L"main", {0, 0, 640, 360}, true);
const Monitor kLeft  = monitor(L"left", {-1920, -300, -1440, 60});
const Monitor kRight = monitor(L"right", {2560, 100, 2960, 700});

// Monitors that a test can plug and unplug.
struct Displays {
    std::mutex           mutex;
    std::vector<Monitor> now;
    std::atomic<int>     reads = 0;

    void set(std::vector<Monitor> monitors)
    {
        const std::lock_guard lock(mutex);
        now = std::move(monitors);
    }
};

struct Rig {
    std::shared_ptr<Displays> displays = std::make_shared<Displays>();
    std::shared_ptr<std::atomic<int>> changes = std::make_shared<std::atomic<int>>(0);
    std::unique_ptr<Desktop> desktop;

    explicit Rig(std::vector<Monitor> monitors)
    {
        displays->set(std::move(monitors));
        Desktop::Events events;
        events.changed = [n = changes] { ++*n; };
        Desktop::Options options;
        options.readMonitors = [d = displays] {
            ++d->reads;
            const std::lock_guard lock(d->mutex);
            return d->now;
        };
        desktop = Desktop::start(std::move(events), std::move(options));
        CHECK(desktop != nullptr);
    }
};

struct Gpu {
    ComPtr<ID3D11Device>        device;
    ComPtr<ID3D11DeviceContext> context;

    Gpu()
    {
        CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                                          D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                          D3D11_SDK_VERSION, &device, nullptr, &context)));
    }

    // One frame the way the app does it. False when there was no turn to draw.
    bool draw(Surface& s, Surface::Shown& shown)
    {
        const HANDLE ready = s.ready();
        if (!ready || WaitForSingleObject(ready, 2000) != WAIT_OBJECT_0)
            return false;
        const float color[4] = {0.1f, 0.2f, 0.3f, 1};
        context->ClearRenderTargetView(s.target(), color);
        shown = s.present();
        return true;
    }

    bool drawOk(Surface& s)
    {
        Surface::Shown shown = Surface::Shown::Again;
        return draw(s, shown) && shown == Surface::Shown::Ok;
    }

    bool bindSoon(Surface& s)
    {
        return soon([&] { return s.bind(device.Get()); });
    }
};

std::shared_ptr<Surface> surfaceOf(Desktop& d, const std::wstring& id)
{
    for (const auto& s : d.surfaces()) {
        if (s->monitor().id == id)
            return s;
    }
    return nullptr;
}

std::shared_ptr<Surface> waitFor(Desktop& d, const std::wstring& id)
{
    std::shared_ptr<Surface> s;
    CHECK(soon([&] { return (s = surfaceOf(d, id)) != nullptr; }));
    return s;
}

SIZE targetSize(Surface& s)
{
    ComPtr<ID3D11Resource>  resource;
    ComPtr<ID3D11Texture2D> texture;
    if (!s.target())
        return {};
    s.target()->GetResource(&resource);
    if (FAILED(resource.As(&texture)))
        return {};
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    CHECK(desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT);
    return {static_cast<LONG>(desc.Width), static_cast<LONG>(desc.Height)};
}

} // namespace

// ---- the tests ----

TEST(runsOnThePrivateDesktop)
{
    CHECK(gReady);
    CHECK(desktopName().starts_with(kDesktopPrefix));
    // The host finds Progman by itself in these tests, so its threads must not
    // see the user's.
    HWND found = nullptr;
    std::thread([&] { found = FindWindowW(L"Progman", nullptr); }).join();
    CHECK(found == nullptr);
}

TEST(attachesUnderTheIconsAndShowsNothingBeforeTheFirstFrame)
{
    Shell shell;
    Rig   rig({kMain});
    Gpu   gpu;

    CHECK(rig.desktop->surfaces().empty());
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(gpu.bindSoon(*s));

    const std::vector<HWND> windows = ours();
    CHECK(windows.size() == 1);
    CHECK(windowAt(kMain.bounds) != nullptr);
    CHECK(rightUnderIcons());
    CHECK(Shell::asked() == 0);
    CHECK(targetSize(*s).cx == 640 && targetSize(*s).cy == 360);

    // Bound and drawn into, but not presented.
    const float color[4] = {1, 1, 1, 1};
    gpu.context->ClearRenderTargetView(s->target(), color);
    std::this_thread::sleep_for(300ms);
    CHECK(!visibleAt(kMain.bounds));

    CHECK(gpu.drawOk(*s));
    CHECK(soon([] { return visibleAt(kMain.bounds); }));
    CHECK(rightUnderIcons());
}

TEST(asksForTheLayerWhenItIsMissing)
{
    Shell shell(false);
    CHECK(Shell::wallpaper() == nullptr);
    Rig rig({kMain});
    Gpu gpu;
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(gpu.bindSoon(*s));
    CHECK(gpu.drawOk(*s));
    CHECK(soon([] { return visibleAt(kMain.bounds); }));
    CHECK(Shell::asked() == 1);
    CHECK(Shell::wallpaper() != nullptr);
    CHECK(rightUnderIcons());
}

TEST(takesNoInput)
{
    Shell shell;
    Rig   rig({kMain});
    Gpu   gpu;

    GUITHREADINFO before{};
    before.cbSize      = sizeof(before);
    const DWORD thread = GetWindowThreadProcessId(Shell::progman(), nullptr);
    CHECK(GetGUIThreadInfo(thread, &before));
    const HWND foreground = GetForegroundWindow();

    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(gpu.bindSoon(*s));
    CHECK(gpu.drawOk(*s));
    CHECK(soon([] { return visibleAt(kMain.bounds); }));

    GUITHREADINFO after{};
    after.cbSize = sizeof(after);
    CHECK(GetGUIThreadInfo(thread, &after));
    CHECK(after.hwndFocus == before.hwndFocus && after.hwndActive == before.hwndActive);
    CHECK(GetForegroundWindow() == foreground);

    const HWND w = windowAt(kMain.bounds);
    CHECK(!IsWindowEnabled(w));
    CHECK(SendMessageW(w, WM_NCHITTEST, 0, MAKELPARAM(100, 100)) == HTTRANSPARENT);
    CHECK(WindowFromPoint({100, 100}) == Shell::icons());

    // Also with the icons switched off.
    ShowWindow(Shell::icons(), SW_HIDE);
    CHECK(WindowFromPoint({100, 100}) != w);
}

TEST(severalMonitorsAlsoLeftOfThePrimary)
{
    Shell shell;
    Rig   rig({kMain, kLeft, kRight});
    Gpu   gpu;
    rig.desktop->show({L"right", L"main", L"left"});
    CHECK(soon([&] { return rig.desktop->surfaces().size() == 3; }));
    CHECK(rig.desktop->surfaces().front()->monitor().id == L"main");
    for (const auto& s : rig.desktop->surfaces()) {
        CHECK(gpu.bindSoon(*s));
        CHECK(gpu.drawOk(*s));
    }
    for (const Monitor& m : {kMain, kLeft, kRight})
        CHECK(soon([&] { return visibleAt(m.bounds); }));
    CHECK(rightUnderIcons());

    // One off, the others keep their state.
    const auto main = surfaceOf(*rig.desktop, L"main");
    const auto left = surfaceOf(*rig.desktop, L"left");
    rig.desktop->show({L"main", L"right"});
    CHECK(soon([&] { return rig.desktop->surfaces().size() == 2; }));
    CHECK(windowAt(kLeft.bounds) == nullptr);
    CHECK(surfaceOf(*rig.desktop, L"main") == main);
    CHECK(main->ready() != nullptr && gpu.drawOk(*main));
    CHECK(left->ready() == nullptr);
    CHECK(left->present() == Surface::Shown::Again);
    CHECK(!left->bind(gpu.device.Get()));
    left->unbind();
}

TEST(resizeWantsANewBindAndKeepsTheWindow)
{
    Shell shell;
    Rig   rig({kMain});
    Gpu   gpu;
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(gpu.bindSoon(*s));
    CHECK(gpu.drawOk(*s));
    CHECK(soon([] { return visibleAt(kMain.bounds); }));
    const HWND     window = windowAt(kMain.bounds);
    const Monitor& before = s->monitor();

    Monitor bigger = kMain;
    bigger.bounds  = {0, 0, 800, 600};
    bigger.scale   = 1.5f;
    rig.displays->set({bigger});
    const int changes = *rig.changes;
    rig.desktop->displaysChanged();
    CHECK(soon([&] { return *rig.changes > changes; }));

    CHECK(surfaceOf(*rig.desktop, L"main") == s);
    CHECK(windowAt(bigger.bounds) == window);
    CHECK(s->monitor() == bigger);
    CHECK(before == kMain);
    CHECK(s->ready() == nullptr);
    CHECK(s->present() == Surface::Shown::Again);
    CHECK(s->bind(gpu.device.Get()));
    CHECK(targetSize(*s).cx == 800 && targetSize(*s).cy == 600);
    CHECK(IsWindowVisible(window));
    CHECK(gpu.drawOk(*s));
    CHECK(gpu.drawOk(*s));
}

TEST(whiteLevelIsReportedWithoutANewBind)
{
    Shell shell;
    Rig   rig({kMain});
    Gpu   gpu;
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(gpu.bindSoon(*s));
    CHECK(gpu.drawOk(*s));

    Monitor hdr  = kMain;
    hdr.hdr      = true;
    hdr.sdrWhite = 240;
    rig.displays->set({hdr});
    const int changes = *rig.changes;
    rig.desktop->displaysChanged();
    CHECK(soon([&] { return *rig.changes > changes; }));
    CHECK(s->monitor().hdr && s->monitor().sdrWhite == 240);
    CHECK(s->ready() != nullptr);
    CHECK(gpu.drawOk(*s));

    // Nor does another refresh rate need one.
    hdr.refresh = 120;
    rig.displays->set({hdr});
    const int before = *rig.changes;
    rig.desktop->displaysChanged();
    CHECK(soon([&] { return *rig.changes > before; }));
    CHECK(s->monitor().refresh == 120);
    CHECK(s->ready() != nullptr);
    CHECK(gpu.drawOk(*s));
}

TEST(monitorsGoAndComeBack)
{
    Shell shell;
    Rig   rig({kMain, kLeft});
    Gpu   gpu;
    rig.desktop->show({L"main", L"left"});
    CHECK(soon([&] { return rig.desktop->surfaces().size() == 2; }));
    const auto main = surfaceOf(*rig.desktop, L"main");
    const auto left = surfaceOf(*rig.desktop, L"left");
    for (const auto& s : {main, left}) {
        CHECK(gpu.bindSoon(*s));
        CHECK(gpu.drawOk(*s));
    }

    rig.displays->set({kMain});
    rig.desktop->displaysChanged();
    CHECK(soon([&] { return rig.desktop->surfaces().size() == 1; }));
    CHECK(surfaceOf(*rig.desktop, L"main") == main);
    CHECK(gpu.drawOk(*main));
    CHECK(left->present() == Surface::Shown::Again);
    CHECK(ours().size() == 1);
    left->unbind();

    // Back, and with it one that nobody asked for.
    rig.displays->set({kMain, kLeft, kRight});
    const int changes = *rig.changes;
    rig.desktop->displaysChanged();
    CHECK(soon([&] { return *rig.changes > changes; }));
    CHECK(rig.desktop->surfaces().size() == 2);
    CHECK(rig.desktop->monitors().size() == 3);
    const auto again = waitFor(*rig.desktop, L"left");
    CHECK(gpu.bindSoon(*again));
    CHECK(gpu.drawOk(*again));
    CHECK(soon([] { return visibleAt(kLeft.bounds); }));

    // None at all, then one.
    rig.displays->set({});
    rig.desktop->displaysChanged();
    CHECK(soon([&] { return rig.desktop->surfaces().empty(); }));
    CHECK(ours().empty());
    rig.displays->set({kMain});
    rig.desktop->displaysChanged();
    CHECK(gpu.bindSoon(*waitFor(*rig.desktop, L"main")));
}

TEST(aBurstOfDisplayChangesIsReadOnce)
{
    Shell     shell;
    Rig       rig({kMain});
    const int reads = rig.displays->reads;
    for (int i = 0; i < 10; ++i) {
        rig.desktop->displaysChanged();
        std::this_thread::sleep_for(20ms);
    }
    CHECK(soon([&] { return rig.displays->reads > reads; }));
    std::this_thread::sleep_for(500ms);
    CHECK(rig.displays->reads == reads + 1);
    CHECK(*rig.changes == 0);
}

TEST(attachesAgainAfterProgmanWasMadeAgain)
{
    Shell shell;
    Rig   rig({kMain, kRight});
    Gpu   gpu;
    rig.desktop->show({L"main", L"right"});
    CHECK(soon([&] { return rig.desktop->surfaces().size() == 2; }));
    const auto surfaces = rig.desktop->surfaces();
    for (const auto& s : surfaces) {
        CHECK(gpu.bindSoon(*s));
        CHECK(gpu.drawOk(*s));
    }
    const HWND old = Shell::progman();
    PostMessageW(old, kRebuild, 700, 0);
    CHECK(soon([&] { return !IsWindow(old); }));
    CHECK(surfaces[0]->present() == Surface::Shown::Again);

    // Without a word from anybody: the end of the windows is enough.
    CHECK(soon([] { return ours().size() == 2; }));
    for (const auto& s : surfaces) {
        CHECK(!IsWindowVisible(windowAt(s->monitor().bounds)));
        CHECK(gpu.bindSoon(*s));
        CHECK(gpu.drawOk(*s));
        CHECK(soon([&] { return visibleAt(s->monitor().bounds); }));
    }
    CHECK(rightUnderIcons());
    CHECK(rig.desktop->surfaces() == surfaces);
}

TEST(attachesAgainAfterExplorerWasKilled)
{
    auto shell = std::make_unique<Shell>();
    Rig  rig({kMain});
    Gpu  gpu;
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(gpu.bindSoon(*s));
    CHECK(gpu.drawOk(*s));

    shell->end();
    CHECK(s->present() == Surface::Shown::Again);
    CHECK(soon([&] { return !s->bind(gpu.device.Get()); }));
    std::this_thread::sleep_for(1500ms);

    shell = std::make_unique<Shell>(false);
    const auto start = std::chrono::steady_clock::now();
    rig.desktop->explorerRestarted();
    CHECK(gpu.bindSoon(*s));
    CHECK_NOTE(msSince(start) < 1000, std::to_string(msSince(start)));
    CHECK(gpu.drawOk(*s));
    CHECK(soon([] { return visibleAt(kMain.bounds); }));
    CHECK(rightUnderIcons());
}

TEST(waitsForAnExplorerThatIsNotThereYet)
{
    Rig rig({kMain});
    Gpu gpu;
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(!s->bind(gpu.device.Get()));
    CHECK(s->present() == Surface::Shown::Again);
    std::this_thread::sleep_for(500ms);
    Shell shell;
    CHECK(gpu.bindSoon(*s));
    CHECK(gpu.drawOk(*s));
}

TEST(theCheckPutsTheOrderRight)
{
    Shell shell;
    Rig   rig({kMain, kLeft});
    Gpu   gpu;
    rig.desktop->show({L"main", L"left"});
    CHECK(soon([] { return ours().size() == 2; }));
    CHECK(soon([] { return rightUnderIcons(); }));

    // Off: nobody looks.
    SendMessageW(Shell::progman(), kIntrude, 0, 0);
    CHECK(!rightUnderIcons());
    std::this_thread::sleep_for(1500ms);
    CHECK(!rightUnderIcons());

    // On: at once, then every second.
    rig.desktop->setChecking(true);
    CHECK(soon([] { return rightUnderIcons(); }, 500ms));
    SendMessageW(Shell::progman(), kIntrude, 0, 0);
    CHECK(soon([] { return rightUnderIcons(); }, 1500ms));

    // A window that was pushed away.
    const HWND w = windowAt(kMain.bounds);
    SetWindowPos(w, nullptr, 5, 5, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(windowAt(kMain.bounds) == nullptr);
    CHECK(soon([] { return windowAt(kMain.bounds) != nullptr; }, 1500ms));

    rig.desktop->setChecking(false);
}

TEST(hideNowIsQuickAndShowBringsItBack)
{
    Shell shell;
    Rig   rig({kMain, kLeft, kRight});
    Gpu   gpu;

    double worst = 0;
    for (int i = 0; i < 20; ++i) {
        rig.desktop->show({L"main", L"left", L"right"});
        CHECK(soon([&] { return rig.desktop->surfaces().size() == 3; }));
        const auto surfaces = rig.desktop->surfaces();
        for (const auto& s : surfaces) {
            CHECK(gpu.bindSoon(*s));
            CHECK(gpu.drawOk(*s));
        }
        // Every second time in a race with the first frame.
        if (i % 2 == 0)
            CHECK(soon([] { return visibleAt(kRight.bounds); }));

        const auto start = std::chrono::steady_clock::now();
        rig.desktop->hideNow();
        worst = std::max(worst, msSince(start));
        CHECK(ours().empty());
        CHECK(rig.desktop->surfaces().empty());
        for (const auto& s : surfaces) {
            CHECK(s->present() == Surface::Shown::Again);
            s->unbind();
        }
    }
    std::printf("  hideNow, three windows, worst of 20: %.1f ms\n", worst);
    CHECK(worst < 100);   // a slow test machine; the number above is the one to read
    CHECK(Shell::wallpaper() && IsWindowVisible(Shell::wallpaper()));
}

TEST(hideNowDoesNotWaitForAHangingExplorer)
{
    Shell shell;
    Rig   rig({kMain});
    Gpu   gpu;
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(gpu.bindSoon(*s));
    CHECK(gpu.drawOk(*s));
    CHECK(soon([] { return visibleAt(kMain.bounds); }));

    PostMessageW(Shell::progman(), kHang, 2000, 0);
    std::this_thread::sleep_for(200ms);
    for (int i = 0; i < 10; ++i)
        CHECK(gpu.drawOk(*s));
    const auto start = std::chrono::steady_clock::now();
    rig.desktop->hideNow();
    const double took = msSince(start);
    std::printf("  hideNow while Explorer hangs: %.1f ms\n", took);
    CHECK(took < 500);
    CHECK(ours().empty());

    // And while new windows are being made in it.
    rig.desktop->show({L"main"});
    std::this_thread::sleep_for(100ms);
    const auto second = std::chrono::steady_clock::now();
    rig.desktop->hideNow();
    const double tookAgain = msSince(second);
    std::printf("  the same right after show: %.1f ms\n", tookAgain);
    CHECK(tookAgain < 500);
    CHECK(ours().empty());

    // That it did hang all the time.
    DWORD_PTR ignored = 0;
    CHECK(!SendMessageTimeoutW(Shell::progman(), WM_NULL, 0, 0, SMTO_BLOCK, 50, &ignored));
}

TEST(hideNowFromInsideChanged)
{
    Shell                    shell;
    std::unique_ptr<Desktop> desktop;
    std::atomic<Desktop*>    hide = nullptr;
    std::atomic<int>         hidden = 0;

    Desktop::Events events;
    events.changed = [&] {
        if (Desktop* d = hide.exchange(nullptr)) {
            d->hideNow();
            ++hidden;
        }
    };
    Desktop::Options options;
    options.monitors = {kMain};
    options.progman  = Shell::progman();
    desktop          = Desktop::start(std::move(events), std::move(options));
    hide             = desktop.get();
    desktop->show({L"main"});
    CHECK(soon([&] { return hidden == 1; }));
    CHECK(ours().empty() && desktop->surfaces().empty());
}

TEST(unbindTakesThePictureAwayAndAnotherDeviceBringsItBack)
{
    Shell shell;
    Rig   rig({kMain});
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    {
        Gpu first;
        CHECK(first.bindSoon(*s));
        CHECK(first.drawOk(*s));
        CHECK(soon([] { return visibleAt(kMain.bounds); }));
        s->unbind();
        CHECK(s->ready() == nullptr && s->target() == nullptr);
        CHECK(soon([] { return !visibleAt(kMain.bounds); }));

        first.context->ClearState();
        first.context->Flush();
        first.context.Reset();
        CHECK(first.device.Reset() == 0);   // nothing in the surface holds it
    }
    Gpu second;
    CHECK(s->bind(second.device.Get()));
    CHECK(second.drawOk(*s));
    CHECK(soon([] { return visibleAt(kMain.bounds); }));

    // Straight from one device to the next: never without a picture.
    Gpu third;
    CHECK(s->bind(third.device.Get()));
    CHECK(visibleAt(kMain.bounds));
    CHECK(third.drawOk(*s));
    CHECK(visibleAt(kMain.bounds));
}

TEST(aThousandFrames)
{
    Shell shell;
    Rig   rig({kMain});
    Gpu   gpu;
    rig.desktop->setChecking(true);
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(gpu.bindSoon(*s));
    CHECK(gpu.drawOk(*s));

    const int  changes = *rig.changes;
    const auto start   = std::chrono::steady_clock::now();
    int        ok      = 0;
    for (int i = 0; i < 1000; ++i)
        ok += gpu.drawOk(*s);
    CHECK_NOTE(ok == 1000, std::to_string(ok));
    std::printf("  %.2f ms a frame\n", msSince(start) / 1000);
    CHECK(*rig.changes == changes);
}

// A new chain each time, as after many display changes.
TEST(manyBindsLeaveNoHandlesBehind)
{
    Shell shell;
    Rig   rig({kMain});
    Gpu   gpu;
    rig.desktop->show({L"main"});
    const auto s = waitFor(*rig.desktop, L"main");
    CHECK(gpu.bindSoon(*s));
    CHECK(gpu.drawOk(*s));

    const auto handles = [] {
        DWORD n = 0;
        GetProcessHandleCount(GetCurrentProcess(), &n);
        return n;
    };
    const auto bindOften = [&](int times) {
        for (int i = 0; i < times; ++i) {
            if (i % 2)
                s->unbind();
            CHECK(s->bind(gpu.device.Get()));
            CHECK(gpu.drawOk(*s));
        }
        return handles();
    };
    // Direct3D keeps some for reuse, up to a hundred and never the same number.
    // One lost with each bind would be 300 more.
    const DWORD first = bindOften(60);
    const DWORD last  = bindOften(300);
    CHECK_NOTE(last < first + 150, std::to_string(first) + " to " + std::to_string(last));
}

// The render thread as the app has it, against everything else at once.
TEST(windowsComeAndGoWhileAnotherThreadDraws)
{
    Shell shell;
    Rig   rig({kMain, kLeft});
    rig.desktop->setChecking(true);

    std::atomic<bool> stop   = false;
    std::atomic<int>  frames = 0;
    std::thread       render([&] {
        Gpu                                   gpu;
        std::vector<std::shared_ptr<Surface>> held;
        while (!stop) {
            const auto now = rig.desktop->surfaces();
            for (const auto& s : held) {
                if (std::find(now.begin(), now.end(), s) == now.end())
                    s->unbind();
            }
            held = now;
            bool drew = false;
            for (const auto& s : held) {
                if (!s->ready() && !s->bind(gpu.device.Get()))
                    continue;
                if (gpu.drawOk(*s)) {
                    ++frames;
                    drew = true;
                }
            }
            if (!drew)
                std::this_thread::sleep_for(1ms);
        }
        for (const auto& s : held)
            s->unbind();
    });

    Monitor narrow = kLeft;
    narrow.bounds.right -= 80;
    const auto drawing = [&] {
        const int before = frames;
        return soon([&] { return frames > before + 3; });
    };
    for (int i = 0; i < 12; ++i) {
        rig.desktop->show({L"main", L"left"});
        CHECK(drawing());
        switch (i % 4) {
        case 0: rig.desktop->hideNow(); break;
        case 1: PostMessageW(Shell::progman(), kRebuild, 100, 0); break;
        case 2:
            rig.displays->set({kMain, narrow});
            rig.desktop->displaysChanged();
            break;
        default:
            rig.displays->set({kMain, kLeft});
            rig.desktop->displaysChanged();
            rig.desktop->show({L"left"});
            break;
        }
    }
    rig.desktop->show({L"main", L"left"});
    CHECK(soon([] { return visibleAt(kMain.bounds) && visibleAt(kLeft.bounds); }));
    CHECK(drawing());
    stop = true;
    render.join();
}

TEST(shutdownWhileAnotherThreadDraws)
{
    Shell shell;
    for (int i = 0; i < 10; ++i) {
        auto rig = std::make_unique<Rig>(std::vector{kMain});
        rig->desktop->show({L"main"});
        const auto s = waitFor(*rig->desktop, L"main");

        std::atomic<bool> stop   = false;
        std::atomic<int>  frames = 0, again = 0;
        std::thread       render([&] {
            Gpu gpu;
            CHECK(gpu.bindSoon(*s));
            while (!stop) {
                Surface::Shown shown{};
                if (gpu.draw(*s, shown))
                    ++(shown == Surface::Shown::Ok ? frames : again);
                else
                    ++again;
            }
            s->unbind();
        });
        CHECK(soon([&] { return frames > 5; }));

        const auto start = std::chrono::steady_clock::now();
        rig.reset();
        CHECK(msSince(start) < 1000);
        CHECK(ours().empty());
        CHECK(soon([&] { return again > 0; }));
        stop = true;
        render.join();
    }
}

// Reads the real configuration and changes nothing. No names in the output:
// they belong to the user's machine.
TEST(readsTheRealMonitors)
{
    const auto                 start = std::chrono::steady_clock::now();
    const std::vector<Monitor> now   = cx::wet::readMonitors();
    std::printf("  %zu monitors in %.1f ms\n", now.size(), msSince(start));
    for (std::size_t i = 0; i < now.size(); ++i) {
        const Monitor& m = now[i];
        std::printf("  %ldx%ld at %.1f Hz scale %.2f hdr %d white %.0f adapter %s\n",
                    m.bounds.right - m.bounds.left, m.bounds.bottom - m.bounds.top, m.refresh,
                    m.scale, m.hdr, m.sdrWhite, m.adapter.LowPart ? "found" : "not found");
        CHECK(m.refresh >= 20 && m.refresh <= 1000);
        CHECK(!m.id.empty() && !m.name.empty());
        CHECK(m.handle != nullptr);
        CHECK(m.bounds.right > m.bounds.left && m.bounds.bottom > m.bounds.top);
        CHECK(m.scale >= 1);
        CHECK(m.sdrWhite >= 80);
        CHECK(m.primary == (i == 0));
    }
    CHECK(cx::wet::readMonitors() == now);
}
