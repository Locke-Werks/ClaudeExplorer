#pragma once

#include <vector>

// Keeps the share of the card small. When pictures cost more than they may, it
// gives up frames first and then detail, never data.
namespace cx::wet {

class Budget {
public:
    static constexpr double kMs = 2;   // for one frame at 60 a second

    enum class Level {
        Full,
        Half,      // 30 frames a second
        Reduced,   // and a smaller background, less bloom, fewer particles
    };

    // The time one frame took on the card, all monitors together. `now` in
    // seconds. True when the level changed.
    bool add(double now, double ms);

    // After a pause the old measurements say nothing.
    void restart();

    Level level() const { return level_; }

private:
    static constexpr double kWindow = 5;     // seconds of one judgement
    static constexpr double kFirst  = 30;    // until it tries the better level again
    static constexpr double kLast   = 600;   // and that wait after many failed tries

    Level               level_ = Level::Full;
    std::vector<double> ms_;
    double              since_   = -1;   // start of the window
    double              better_  = 0;    // when the better level may be tried
    double              wait_    = kFirst;
    double              raised_  = -1;   // when the better level was last tried
};

} // namespace cx::wet
