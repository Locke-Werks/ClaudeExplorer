#include "app/budget.h"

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
    if (now - since_ < kWindow)
        return false;

    const auto middle = ms_.begin() + static_cast<std::ptrdiff_t>(ms_.size() / 2);
    std::nth_element(ms_.begin(), middle, ms_.end());
    const double median = *middle;
    restart();

    // Half the frames may cost twice as much each.
    const double most = level_ == Level::Full ? kMs : 2 * kMs;
    if (median > most && level_ != Level::Reduced) {
        level_ = level_ == Level::Full ? Level::Half : Level::Reduced;

        // Falling back right after a try means that the try was too early.
        const bool failed = raised_ >= 0 && now - raised_ < 2 * kWindow + 1;
        wait_   = failed ? std::min(wait_ * 2, kLast) : kFirst;
        better_ = now + wait_;
        return true;
    }

    // Back only with room to spare, or it would go to and fro.
    if (level_ != Level::Full && now >= better_ && median < .8 * (level_ == Level::Half ? kMs : 2 * kMs)) {
        level_  = level_ == Level::Reduced ? Level::Half : Level::Full;
        raised_ = now;
        better_ = now + wait_;
        return true;
    }
    return false;
}

} // namespace cx::wet
