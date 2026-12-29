#pragma once

#include <cstdint>

// The time a picture shows. It goes on by whole refreshes of the display and not
// by when the loop woke up, because a thread that wakes 3 ms late draws a picture
// that is still shown on time.
namespace cx::wet {

// How many refreshes one frame stays: as close above 60 (or 30) frames a second as
// the display allows. 60 and 75 Hz show every refresh, 120 and 144 every other.
int refreshesPerFrame(double hertz, bool half);

// One for each monitor. Seconds throughout.
class FrameClock {
public:
    struct Time {
        double at = 0;
        double dt = 0;   // since the last frame, 0 for the first
    };

    // The time of the frame that is drawn at `now`, `step` after the last one.
    Time next(double now, double step);

    // Not before this: the queue takes a frame in reserve, but the clock must not
    // run away on a display that is quicker than Windows says.
    double earliest(double step) const { return started_ ? at_ - kReserve * step : 0; }

    // The next frame is a first one, as after a pause.
    void restart() { started_ = behind_ = false; }

private:
    static constexpr double kReserve = .25;   // on top of the one step to the next frame

    double at_      = 0;
    bool   started_ = false;
    bool   behind_  = false;   // the last frame was late too
};

// Records carry the time of day. This one runs as evenly as the clock it is asked
// with, and follows when somebody sets the time.
class WallClock {
public:
    // The time of day in ms at `at`. `now` and `wall` are the two clocks in
    // seconds, read together.
    std::int64_t ms(double at, double now, double wall);

private:
    double offset_ = 0;
    bool   known_  = false;
};

} // namespace cx::wet
