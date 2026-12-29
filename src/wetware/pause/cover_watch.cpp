#include "pause/cover_watch.h"

#include <algorithm>
#include <utility>

namespace cx::wet {

CoverWatch::CoverWatch(Clock clock, Windows windows)
    : clock_(std::move(clock)), windows_(std::move(windows))
{
}

void CoverWatch::setMonitors(const std::vector<WatchedMonitor>& monitors)
{
    std::vector<Watched> next;
    next.reserve(monitors.size());
    for (const WatchedMonitor& m : monitors) {
        const auto known =
            std::find_if(monitors_.begin(), monitors_.end(),
                         [&](const Watched& w) { return w.monitor.handle == m.handle; });
        Watched w = known != monitors_.end() ? *known : Watched{};
        w.monitor = m;
        next.push_back(std::move(w));
    }
    monitors_ = std::move(next);

    wantedAt_.reset();
    settleAt_.reset();
    windowEvent();
}

void CoverWatch::setActive(bool active)
{
    if (active == active_)
        return;
    active_ = active;

    wantedAt_.reset();
    settleAt_.reset();
    // The time while nobody looked does not count towards the hold.
    for (Watched& w : monitors_)
        w.coveredSince.reset();

    if (active_ && !monitors_.empty()) {
        settleAt_ = clock_() + kSettleMs;
        check();
    }
}

void CoverWatch::windowEvent()
{
    if (!active_ || monitors_.empty())
        return;
    const std::uint64_t now = clock_();
    if (!wantedAt_)
        wantedAt_ = now;
    settleAt_ = now + kSettleMs;
}

std::optional<std::uint64_t> CoverWatch::wakeAt() const
{
    if (!active_)
        return std::nullopt;

    std::optional<std::uint64_t> at;
    const auto                   consider = [&at](std::optional<std::uint64_t> t) {
        if (t && (!at || *t < *at))
            at = t;
    };
    consider(wantedAt_);
    consider(settleAt_);
    for (const Watched& w : monitors_)
        if (!w.paused && w.coveredSince)
            consider(*w.coveredSince + kHoldMs);

    if (at && lastCheck_)
        at = std::max(*at, *lastCheck_ + kGapMs);
    return at;
}

void CoverWatch::wake()
{
    const std::optional<std::uint64_t> at = wakeAt();
    if (at && clock_() >= *at)
        check();
}

void CoverWatch::check()
{
    const std::uint64_t now = clock_();
    lastCheck_              = now;
    wantedAt_.reset();
    if (settleAt_ && now >= *settleAt_)
        settleAt_.reset();

    const std::vector<WindowFacts> windows = windows_();
    for (Watched& w : monitors_) {
        if (!isCovered(windows, w.monitor.workArea)) {
            w.paused = false;
            w.coveredSince.reset();
            continue;
        }
        if (!w.coveredSince)
            w.coveredSince = now;
        if (now - *w.coveredSince >= kHoldMs)
            w.paused = true;
    }
}

std::vector<bool> CoverWatch::covered() const
{
    std::vector<bool> all;
    all.reserve(monitors_.size());
    for (const Watched& w : monitors_)
        all.push_back(w.paused);
    return all;
}

} // namespace cx::wet
