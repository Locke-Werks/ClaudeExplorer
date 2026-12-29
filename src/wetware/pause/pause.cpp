#include "pause/pause.h"

#include "pause/cover_watch.h"
#include "pause/pause_sources.h"
#include "pause/system_state.h"
#include "pause/window_facts.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

#include <wtsapi32.h>

namespace cx::wet {
namespace {

class Watch;

// A hook's callback gets no context. It runs on the thread that set the hook, so
// the watch of that thread is the one it means.
thread_local Watch* tWatch = nullptr;

struct EventRange {
    DWORD first;
    DWORD last;
};

// Location is among them because a window that is maximized or moved by the
// keyboard or by its own program sends nothing else.
constexpr std::array kEvents{
    EventRange{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
    EventRange{EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND},
    EventRange{EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
    EventRange{EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH},
    EventRange{EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE},
    EventRange{EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE},
    EventRange{EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED},
};

// Most object events are about the pointer, carets, controls and child windows.
bool concernsCover(DWORD event, HWND window, LONG object, LONG child)
{
    if (event < EVENT_OBJECT_CREATE)
        return true;
    if (object != OBJID_WINDOW || child != CHILDID_SELF || !window)
        return false;
    // A window that is gone cannot be asked what it was.
    if (event == EVENT_OBJECT_DESTROY && !IsWindow(window))
        return true;
    if (event == EVENT_OBJECT_LOCATIONCHANGE && !IsWindowVisible(window))
        return false;
    return GetAncestor(window, GA_ROOT) == window;
}

class Watch final : public PauseWatch {
public:
    Watch(HWND window, std::function<void(const State&)> changed, PauseSources sources)
        : window_(window), changed_(std::move(changed)), clock_(sources.clock),
          cover_(std::move(sources.clock), std::move(sources.windows))
    {
        tWatch = this;

        // Register first and read then, so that no change falls in between.
        sessionEvents_ = WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION) != FALSE;
        displayEvents_ = RegisterPowerSettingNotification(window_, &GUID_SESSION_DISPLAY_STATUS,
                                                          DEVICE_NOTIFY_WINDOW_HANDLE);
        system_        = sources.system();
        // Without the messages nothing would ever say that it is over.
        if (!sessionEvents_) {
            system_.locked    = false;
            system_.connected = true;
        }
        if (!displayEvents_)
            system_.displayOn = true;

        const DWORD flags = sources.ownEvents ? WINEVENT_OUTOFCONTEXT
                                              : WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
        for (size_t i = 0; i < kEvents.size(); ++i) {
            hooks_[i] = SetWinEventHook(kEvents[i].first, kEvents[i].last, nullptr, onEvent, 0, 0,
                                        flags);
            // The same here: with one of them missing, a pause might not end.
            hooked_ = hooked_ && hooks_[i];
        }

        cover_.setActive(hooked_ && system_.visible());
        state_ = current();
    }

    ~Watch() override
    {
        for (HWINEVENTHOOK hook : hooks_)
            if (hook)
                UnhookWinEvent(hook);
        if (armedAt_)
            KillTimer(window_, kTimer);
        if (displayEvents_)
            UnregisterPowerSettingNotification(displayEvents_);
        if (sessionEvents_)
            WTSUnRegisterSessionNotification(window_);
        tWatch = nullptr;
    }

    Watch(const Watch&)            = delete;
    Watch& operator=(const Watch&) = delete;

    void setMonitors(std::vector<WatchedMonitor> monitors) override
    {
        cover_.setMonitors(monitors);
        arm();
        publish();
    }

    const State& state() const override { return state_; }

    bool handle(UINT msg, WPARAM wp, LPARAM lp) override
    {
        if (msg == WM_TIMER) {
            if (wp != kTimer)
                return false;
            // A window timer repeats until it is killed.
            KillTimer(window_, kTimer);
            armedAt_.reset();
            cover_.wake();
            arm();
            publish();
            return true;
        }
        if (!system_.take(msg, wp, lp))
            return false;
        cover_.setActive(hooked_ && system_.visible());
        arm();
        publish();
        return true;
    }

private:
    static void CALLBACK onEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child,
                                 DWORD, DWORD)
    {
        if (tWatch && concernsCover(event, window, object, child)) {
            tWatch->cover_.windowEvent();
            tWatch->arm();
        }
    }

    // One timer for the next thing to do, none when there is nothing. An event
    // that only moves that time back leaves the timer alone: it then fires early
    // once, instead of being set again for each of a hundred events.
    void arm()
    {
        const std::optional<std::uint64_t> at = cover_.wakeAt();
        if (!at) {
            if (armedAt_)
                KillTimer(window_, kTimer);
            armedAt_.reset();
            return;
        }
        if (armedAt_ && *armedAt_ <= *at)
            return;
        const std::uint64_t now  = clock_();
        const UINT          wait = *at > now ? static_cast<UINT>(*at - now) : 0;
        if (SetTimer(window_, kTimer, std::max<UINT>(wait, USER_TIMER_MINIMUM), nullptr))
            armedAt_ = at;
    }

    State current() const { return {system_.visible(), cover_.covered()}; }

    void publish()
    {
        State next = current();
        if (next == state_)
            return;
        state_ = next;
        // The copy, because the callback may call setMonitors.
        if (changed_)
            changed_(next);
    }

    HWND                                       window_;
    std::function<void(const State&)>          changed_;
    CoverWatch::Clock                          clock_;
    CoverWatch                                 cover_;
    SystemState                                system_;
    State                                      state_;
    std::array<HWINEVENTHOOK, kEvents.size()>  hooks_{};
    bool                                       hooked_        = true;
    bool                                       sessionEvents_ = false;
    HPOWERNOTIFY                               displayEvents_ = nullptr;
    std::optional<std::uint64_t>               armedAt_;
};

} // namespace

std::unique_ptr<PauseWatch> startPauseWatch(HWND                                          window,
                                            std::function<void(const PauseWatch::State&)> changed,
                                            PauseSources                                  sources)
{
    if (tWatch || GetWindowThreadProcessId(window, nullptr) != GetCurrentThreadId())
        return nullptr;
    return std::make_unique<Watch>(window, std::move(changed), std::move(sources));
}

std::unique_ptr<PauseWatch> PauseWatch::start(HWND window, std::function<void(const State&)> changed)
{
    PauseSources real;
    real.clock   = [] { return static_cast<std::uint64_t>(GetTickCount64()); };
    real.windows = [] { return readWindows(GetCurrentProcessId()); };
    real.system  = [] {
        SystemState state;
        readSession(state);
        readDisplay(state);
        return state;
    };
    return startPauseWatch(window, std::move(changed), std::move(real));
}

} // namespace cx::wet
