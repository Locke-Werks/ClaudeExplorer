#include "app/budget.h"

#include "app/frame_stats.h"

#include <algorithm>

namespace cx::wet {

void Budget::restart()
{
    ms_.clear();
    since_ = -1;
}

bool Budget::add(double now, double ms)
{
    if (!(ms > 0))
        return false;   // not measured yet
    if (since_ < 0)
        since_ = now;
    ms_.push_back(ms);
    if (now - since_ < kWindow || ms_.size() < kFewest)
        return false;

    const double cost = spreadOf(ms_).p95;
    restart();

    if (cost > kMs && level_ != Level::Half) {
        level_ = static_cast<Level>(static_cast<int>(level_) + 1);

        // Falling back right after a try means that the try was too early.
        const bool failed = raised_ >= 0 && now - raised_ < 2 * kWindow + 1;
        wait_   = failed ? std::min(wait_ * 2, kLast) : kFirst;
        better_ = now + wait_;
        return true;
    }

    // Back only with room to spare, or it would go to and fro.
    if (level_ != Level::Full && now >= better_ && cost < .8 * kMs) {
        level_  = static_cast<Level>(static_cast<int>(level_) - 1);
        raised_ = now;
        better_ = now + wait_;
        return true;
    }
    return false;
}

} // namespace cx::wet
