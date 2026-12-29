#pragma once

#include <functional>
#include <memory>
#include <vector>

#include <windows.h>

// Says when nobody can see the picture: covered by windows, locked, asleep, or
// the display is off. Works on events, never on a timer that looks again.
namespace cx::wet {

struct WatchedMonitor {
    HMONITOR handle = nullptr;
    RECT     workArea{};
};

class PauseWatch {
public:
    struct State {
        bool              systemVisible = true;   // unlocked, awake, display on
        std::vector<bool> covered;                // by index of the watched monitors
        bool operator==(const State&) const = default;
    };

    // The id of its WM_TIMER on `window`. It runs only while a check is due.
    static constexpr UINT_PTR kTimer = 0x5057;

    // Lives on the thread of `window`, a hidden top-level window whose thread
    // handles messages. `changed` is called on that thread. It may be called
    // from within setMonitors, but never from start: read state() after it.
    //
    // One per thread. Null when there is one already, or when `window` belongs
    // to another thread. Destroy it before the window.
    static std::unique_ptr<PauseWatch> start(HWND window, std::function<void(const State&)> changed);
    virtual ~PauseWatch() = default;

    // Those with a known handle keep their state, new ones start as not covered.
    virtual void         setMonitors(std::vector<WatchedMonitor> monitors) = 0;
    virtual const State& state() const = 0;

    // From the window's procedure, for WM_WTSSESSION_CHANGE, WM_POWERBROADCAST
    // and WM_TIMER. True when it was one of its own.
    virtual bool handle(UINT msg, WPARAM wp, LPARAM lp) = 0;
};

} // namespace cx::wet
