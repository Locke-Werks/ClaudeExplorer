#include "app/frame_clock.h"

#include <algorithm>
#include <cmath>

namespace cx::wet {

int refreshesPerFrame(double hertz, bool half)
{
    // A little more, because 59.94 and 119.88 count as 60 and 120.
    return std::max(1, static_cast<int>(hertz / (half ? 30 : 60) + .1));
}

FrameClock::Time FrameClock::next(double now, double step)
{
    if (!started_) {
        started_ = true;
        behind_  = false;
        at_      = now;
        return {at_, 0};
    }

    const double before = at_;
    double       steps  = 1;
    const double late   = (now - at_) / step - 1;
    if (late > .5) {
        // The frame in reserve covers one late wake-up, and the next one comes
        // early. Two in a row, or a longer gap, were seen: go on where the time
        // really is, in whole steps.
        if (late > 1.5 || behind_)
            steps += std::round(late);
        behind_ = true;
    } else {
        behind_ = false;
    }
    at_ += steps * step;

    // The two clocks never agree exactly. One percent of speed is not visible.
    at_ += std::clamp((now - at_) * .02, -.01 * step, .01 * step);
    return {at_, at_ - before};
}

std::int64_t WallClock::ms(double at, double now, double wall)
{
    // Small differences are the jitter of reading two clocks one after the other.
    const double offset = wall - now;
    if (!known_ || std::fabs(offset - offset_) > .05)
        offset_ = offset;
    else
        offset_ += (offset - offset_) * .01;
    known_ = true;
    return std::llround((at + offset_) * 1000);
}

} // namespace cx::wet
