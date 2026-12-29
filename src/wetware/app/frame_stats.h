#pragma once

#include <array>
#include <cstddef>
#include <mutex>
#include <vector>

// Where the time of the last frames went. Numbers only, nothing of a session.
namespace cx::wet {

struct Spread {
    double median = 0, p95 = 0, worst = 0;
};

// Puts `v` in another order. All 0 when it is empty.
Spread spreadOf(std::vector<double>& v);

class FrameStats {
public:
    enum Kind {
        Gap,    // from the start of one frame of a monitor to the next
        Gpu,    // work on the card
        Wait,   // the card waited for a free back buffer, not part of Gpu
        Cpu,    // building a frame, without showing it
        Map,    // the part of Cpu that waited for buffers to write to
        kKinds
    };
    struct Summary {
        std::array<Spread, kKinds> of;
    };

    // The render thread. All in ms.
    void add(Kind kind, double ms);

    // Since the last call. Any thread, and it holds up the render thread for no
    // longer than it takes to swap a few pointers.
    Summary take();

private:
    // More than a minute. When nobody asks, the oldest make room.
    static constexpr std::size_t kMost = 4096;

    struct Ring {
        std::vector<double> ms;
        std::size_t         next = 0;
    };
    std::mutex               mutex_;
    std::array<Ring, kKinds> rings_;
};

} // namespace cx::wet
