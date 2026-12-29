#pragma once

#include "pause/cover.h"
#include "pause/pause.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// Decides when to look at the windows, and when a covered monitor pauses. Has
// no timer and no hook of its own: whoever owns it reports events and calls
// wake() at the time wakeAt() names. So a test can run it on a made-up clock.
namespace cx::wet {

class CoverWatch {
public:
    using Clock   = std::function<std::uint64_t()>;   // milliseconds
    using Windows = std::function<std::vector<WindowFacts>()>;

    // At most one check in this time, however many events arrive.
    static constexpr std::uint64_t kGapMs = 100;
    // One more check this long after the last event: some changes are complete
    // only after the event that announces them.
    static constexpr std::uint64_t kSettleMs = 300;
    // A monitor pauses after it was covered for this long. It resumes at once.
    static constexpr std::uint64_t kHoldMs = 500;

    CoverWatch(Clock clock, Windows windows);

    // Known monitors keep their state, new ones start as not covered.
    void setMonitors(const std::vector<WatchedMonitor>& monitors);

    // Off while nobody can see any monitor: no checks, and nothing to wake for.
    // Turning it on checks right away, so the state is right when it returns.
    void setActive(bool active);

    // Something happened to a window.
    void windowEvent();

    // When wake() has something to do. Empty when there is nothing to wait for.
    std::optional<std::uint64_t> wakeAt() const;
    void                         wake();

    // By index of the monitors, after the hold time.
    std::vector<bool> covered() const;

private:
    struct Watched {
        WatchedMonitor               monitor;
        bool                         paused = false;
        std::optional<std::uint64_t> coveredSince;
    };

    void check();

    Clock                        clock_;
    Windows                      windows_;
    std::vector<Watched>         monitors_;
    bool                         active_ = true;
    std::optional<std::uint64_t> wantedAt_;
    std::optional<std::uint64_t> settleAt_;
    std::optional<std::uint64_t> lastCheck_;
};

} // namespace cx::wet
