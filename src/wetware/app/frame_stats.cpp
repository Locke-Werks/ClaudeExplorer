#include "app/frame_stats.h"

#include <algorithm>
#include <utility>

namespace cx::wet {

Spread spreadOf(std::vector<double>& v)
{
    if (v.empty())
        return {};
    std::sort(v.begin(), v.end());
    // The smallest value that 95 of 100 do not exceed.
    return {v[v.size() / 2], v[(v.size() * 95 + 99) / 100 - 1], v.back()};
}

void FrameStats::add(Kind kind, double ms)
{
    const std::lock_guard hold(mutex_);
    Ring&                 r = rings_[kind];
    if (r.ms.size() < kMost) {
        r.ms.push_back(ms);
        return;
    }
    r.ms[r.next] = ms;
    r.next       = (r.next + 1) % kMost;
}

FrameStats::Summary FrameStats::take()
{
    std::array<Ring, kKinds> taken;
    {
        const std::lock_guard hold(mutex_);
        std::swap(taken, rings_);
    }
    Summary s;
    for (std::size_t i = 0; i < taken.size(); ++i)
        s.of[i] = spreadOf(taken[i].ms);
    return s;
}

} // namespace cx::wet
