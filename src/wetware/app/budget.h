#pragma once

#include <vector>

// Keeps the share of the card small. When pictures cost more than they may, it
// gives up detail first and frames last, never data.
namespace cx::wet {

class Budget {
public:
    static constexpr double kMs = 2;   // for one frame, 95 of 100 stay below it

    // In the order in which things go. Each keeps what the one before gave up.
    enum class Level {
        Full,
        Lean,         // fewer samples of the haze, fewer particles
        SmallBloom,   // and a smaller bloom
        Half,         // and 30 frames a second
    };

    // The time one frame took on the card, all monitors together. `now` in
    // seconds. True when the level changed.
    bool add(double now, double ms);

    // After a pause the old measurements say nothing.
    void restart();

    Level level() const { return level_; }

private:
    static constexpr double      kWindow = 5;     // seconds of one judgement
    static constexpr std::size_t kFewest = 40;    // frames for one, so that two bad ones are not it
    static constexpr double      kFirst  = 30;    // until it tries the better level again
    static constexpr double      kLast   = 600;   // and that wait after many failed tries

    Level               level_ = Level::Full;
    std::vector<double> ms_;
    double              since_   = -1;   // start of the window
    double              better_  = 0;    // when the better level may be tried
    double              wait_    = kFirst;
    double              raised_  = -1;   // when the better level was last tried
};

} // namespace cx::wet
