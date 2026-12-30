// Wetware: puts the parts together. The main thread owns one hidden window, the
// tray and the pausing; reading, layouts, drawing and the windows behind the
// icons each have a thread of their own.
#include "app/render_loop.h"
#include "draw/look.h"
#include "feed/feed.h"
#include "host/desktop.h"
#include "pause/pause.h"
#include "render/renderer.h"
#include "shell/shell.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <cstdio>
#include <cstdlib>
#include <cwchar>

#include <windows.h>
#include <objbase.h>
#include <psapi.h>

using namespace cx::wet;

namespace {

constexpr const wchar_t* kClass = L"LockeWerks.Wetware";
constexpr const wchar_t* kMutex = L"Local\\LockeWerks.Wetware";

constexpr UINT     kDesktopChanged = WM_APP + 0x100;   // the shell uses the low ones
constexpr UINT_PTR kLookTimer      = 0x4C4B;
constexpr UINT     kBusyMs         = 5000;   // when a message is in flight at the change
constexpr UINT_PTR kMeasureTimer   = 0x4D53;
constexpr UINT     kMeasureMs      = 5000;

std::wstring programFolder()
{
    std::wstring path(512, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (n < path.size()) {
            path.resize(n);
            break;
        }
        path.resize(path.size() * 2);
    }
    return path.substr(0, path.rfind(L'\\') + 1);
}

// The receiver beside this program, as `wethook install`.
bool installHooks()
{
    const std::wstring  exe     = programFolder() + L"wethook.exe";
    std::wstring        command = L"\"" + exe + L"\" install";
    STARTUPINFOW        start{.cb = sizeof(start)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &start, &process))
        return false;
    DWORD code = 1;
    if (WaitForSingleObject(process.hProcess, 15000) == WAIT_OBJECT_0)
        GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return code == 0;
}

// Windows slows down programs without a window in front, and lets their timers
// come late. This one is always behind all others, but seen.
void keepPace()
{
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version     = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
    // In a second call, because Windows 10 does not know it and refuses the whole.
    state.ControlMask |= PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
}

class App {
public:
    bool start(HINSTANCE instance);
    int  run();

    // `Wetware.exe --measure <file>`: a line of numbers every few seconds. No
    // text of any session.
    void measureInto(const wchar_t* file);

private:
    void measure();
    static LRESULT CALLBACK proc(HWND window, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);

    void settingsChanged(const Settings& s);
    void monitorsChanged();
    void update();       // who can see what, to everybody who has to know
    void armLookTimer(const Settings& s);
    void nextLook();

    HWND window_         = nullptr;
    UINT taskbarCreated_ = 0;

    // In the order in which they start. They end the other way round, which
    // takes the picture away before the thread that owns its window ends.
    std::unique_ptr<Desktop>    desktop_;
    std::unique_ptr<RenderLoop> loop_;
    std::unique_ptr<Feed>       feed_;
    std::unique_ptr<PauseWatch> pause_;
    std::unique_ptr<Shell>      shell_;

    // `changed` of the desktop can come before loop_ is there and while it goes.
    std::atomic<RenderLoop*> drawing_{nullptr};

    std::vector<Monitor>      monitors_;   // in the order the pause watch has them
    std::vector<std::wstring> shown_;
    bool                      showing_ = false;
    bool                      changeLooks_   = false;
    int                       changeMinutes_ = 0;

    std::wstring  measureFile_;
    std::uint64_t measuredFrames_ = 0;
    ULONGLONG     measuredAt_     = 0;
    std::size_t   visible_        = 0;   // monitors somebody can see
};

void App::measureInto(const wchar_t* file)
{
    measureFile_ = file;
    measuredAt_  = GetTickCount64();
    SetTimer(window_, kMeasureTimer, kMeasureMs, nullptr);
}

void App::measure()
{
    const ULONGLONG     now    = GetTickCount64();
    const std::uint64_t frames = loop_->frames();
    const double        fps    = (frames - measuredFrames_) * 1000. / std::max(now - measuredAt_, 1ull);
    measuredFrames_            = frames;
    measuredAt_                = now;

    PROCESS_MEMORY_COUNTERS memory{};
    GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory));
    FILE* out = nullptr;
    if (_wfopen_s(&out, measureFile_.c_str(), L"a") != 0)
        return;
    // Each is median/p95/worst in ms. `wait` is the card waiting for a free back
    // buffer, which is not part of `gpu`.
    const FrameStats::Summary all = loop_->takeStats();
    std::fprintf(out, "visible %zu  fps %.1f", visible_, fps);
    for (const auto& [name, kind] : {std::pair{"gap", FrameStats::Gap}, {"gpu", FrameStats::Gpu},
                                     {"wait", FrameStats::Wait}, {"cpu", FrameStats::Cpu},
                                     {"map", FrameStats::Map}}) {
        const Spread& s = all.of[kind];
        std::fprintf(out, "  %s %.2f/%.2f/%.2f", name, s.median, s.p95, s.worst);
    }
    std::fprintf(out, "  level %d  priority %d  memory %.0f MB\n", static_cast<int>(loop_->level()),
                 gpuPriority(), memory.WorkingSetSize / 1048576.);
    std::fclose(out);
}

bool App::start(HINSTANCE instance)
{
    WNDCLASSEXW c{.cbSize = sizeof(c)};
    c.lpfnWndProc   = &App::proc;
    c.hInstance     = instance;
    c.hIcon         = LoadIconW(instance, MAKEINTRESOURCEW(1));
    c.lpszClassName = kClass;
    if (!RegisterClassExW(&c))
        return false;

    // Never shown. A real top-level window, because one for messages only gets
    // no broadcasts.
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"Wetware", WS_POPUP, 0, 0, 0, 0, nullptr,
                              nullptr, instance, this);
    if (!window_)
        return false;

    auto fonts = Fonts::load();
    if (!fonts)
        return false;

    std::vector<LookName> names;
    for (const Look* l : looks())
        names.push_back({l->id, l->title});

    const Settings first = loadSettings(settingsFile());
    const Look*    look  = findLook(first.look);

    desktop_ = Desktop::start({.changed = [this] {
        if (RenderLoop* l = drawing_.load())
            l->surfacesChanged();
        PostMessageW(window_, kDesktopChanged, 0, 0);
    }});
    if (!desktop_)
        return false;

    loop_ = std::make_unique<RenderLoop>(
        RenderLoop::Sources{.surfaces = [this] { return desktop_->surfaces(); }, .looks = looks()},
        std::move(fonts),
        look ? *look : *looks().front());
    drawing_ = loop_.get();

    feed_ = Feed::start([this](ScenePtr s) { loop_->setScene(std::move(s)); });
    if (!feed_)
        return false;

    // Without it the picture would go on behind a game. Better none.
    pause_ = PauseWatch::start(window_, [this](const PauseWatch::State&) { update(); });
    if (!pause_)
        return false;

    Shell::Events events;
    events.changed      = [this](const Settings& s) { settingsChanged(s); };
    events.quit         = [] { PostQuitMessage(0); };
    events.hooksMissing = [this] { return feed_->hooks() == Feed::Hooks::None; };
    events.installHooks = &installHooks;
    events.monitors     = [this] {
        std::vector<MonitorName> out;
        for (const Monitor& m : desktop_->monitors())
            out.push_back({m.id, m.name});
        return out;
    };
    shell_ = Shell::start(window_, std::move(names), settingsFile(), std::move(events));
    if (!shell_)
        return false;

    settingsChanged(shell_->settings());
    monitorsChanged();
    return true;
}

int App::run()
{
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    shell_.reset();
    pause_.reset();
    feed_.reset();
    drawing_ = nullptr;
    desktop_->hideNow();
    loop_.reset();
    desktop_.reset();
    DestroyWindow(window_);
    return static_cast<int>(msg.wParam);
}

void App::settingsChanged(const Settings& s)
{
    // Private things may be on the screen, so hiding comes before all else.
    if (s.hidden && showing_) {
        desktop_->hideNow();
        showing_ = false;
    }
    if (const Look* l = findLook(s.look))
        loop_->setLook(*l);
    loop_->setOnly30(s.only30);
    loop_->setDim(s.dimQuiet);
    if (s.changeLooks != changeLooks_ || s.changeMinutes != changeMinutes_)
        armLookTimer(s);
    update();
}

void App::monitorsChanged()
{
    monitors_ = desktop_->monitors();
    std::vector<WatchedMonitor> watched;
    for (const Monitor& m : monitors_)
        watched.push_back({m.handle, m.workArea});
    pause_->setMonitors(std::move(watched));
    update();
}

void App::update()
{
    if (!shell_)
        return;
    const Settings&          s     = shell_->settings();
    const PauseWatch::State& state = pause_->state();

    std::vector<std::wstring> shown, visible;
    for (std::size_t i = 0; i < monitors_.size(); ++i) {
        const std::wstring& id = monitors_[i].id;
        if (std::find(s.monitorsOff.begin(), s.monitorsOff.end(), id) != s.monitorsOff.end())
            continue;
        shown.push_back(id);
        // An index the watch does not know yet belongs to a new monitor.
        const bool covered = i < state.covered.size() && state.covered[i];
        if (!s.hidden && state.systemVisible && !covered)
            visible.push_back(id);
    }

    if (!s.hidden && (!showing_ || shown != shown_)) {
        desktop_->show(shown);
        shown_   = shown;
        showing_ = true;
    }
    desktop_->setChecking(!s.hidden && state.systemVisible && !shown.empty());

    // The feed first: what happened while nobody looked must not pass for new.
    visible_ = visible.size();
    feed_->setWatched(!visible.empty());
    loop_->setVisible(std::move(visible));
}

void App::armLookTimer(const Settings& s)
{
    changeLooks_   = s.changeLooks;
    changeMinutes_ = s.changeMinutes;
    KillTimer(window_, kLookTimer);
    if (s.changeLooks && looks().size() > 1)
        SetTimer(window_, kLookTimer, static_cast<UINT>(std::clamp(s.changeMinutes, 1, 1440)) * 60000,
                 nullptr);
}

void App::nextLook()
{
    const Settings& s = shell_->settings();
    if (loop_->moving()) {
        SetTimer(window_, kLookTimer, kBusyMs, nullptr);
        return;
    }
    const auto& all = looks();
    std::size_t at  = 0;
    while (at < all.size() && s.look != all[at]->id)
        ++at;
    armLookTimer(s);
    shell_->setLook(all[(at + 1) % all.size()]->id);
}

LRESULT App::handle(UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_ENDSESSION && wp) {
        // The installer closes the program this way, and so does the end of the
        // Windows session. After this returns the process may be gone.
        if (desktop_)
            desktop_->hideNow();
        PostQuitMessage(0);
        return 0;
    }
    if (msg == WM_CLOSE) {
        PostQuitMessage(0);
        return 0;
    }

    LRESULT result = 0;
    if (shell_ && shell_->handle(msg, wp, lp, result))
        return result;
    if (pause_ && pause_->handle(msg, wp, lp))
        return TRUE;

    if (msg == taskbarCreated_ && desktop_)
        desktop_->explorerRestarted();
    switch (msg) {
    case WM_DISPLAYCHANGE:
        if (desktop_)
            desktop_->displaysChanged();
        break;
    case WM_TIMER:
        if (wp == kLookTimer && shell_) {
            nextLook();
            return 0;
        }
        if (wp == kMeasureTimer && loop_) {
            measure();
            return 0;
        }
        break;
    case kDesktopChanged:
        if (shell_)
            monitorsChanged();
        return 0;
    }
    return DefWindowProcW(window_, msg, wp, lp);
}

LRESULT CALLBACK App::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE) {
        App* app     = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        app->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    App* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return app ? app->handle(msg, wp, lp) : DefWindowProcW(window, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int)
{
    // Kept until the process ends.
    const HANDLE only = CreateMutexW(nullptr, FALSE, kMutex);
    if (!only || GetLastError() == ERROR_ALREADY_EXISTS)
        return 0;

    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
        return 1;
    keepPace();

    int code = 1;
    {
        App app;
        if (app.start(instance)) {
            if (__argc == 3 && std::wcscmp(__wargv[1], L"--measure") == 0)
                app.measureInto(__wargv[2]);
            code = app.run();
        } else
            MessageBoxW(nullptr, L"Wetware could not start.", L"Wetware", MB_ICONERROR);
    }
    CoUninitialize();
    return code;
}
