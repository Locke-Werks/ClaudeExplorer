#pragma once

#include "host/monitors.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace cx::wet {

// Reads the monitors away from the thread that owns the windows, because Windows
// can take a long time to answer in the middle of a change.
class DisplayReader {
public:
    using Read = std::function<std::vector<Monitor>()>;
    using Done = std::function<void(std::vector<Monitor>)>;

    // `read` empty reads the real ones. `done` runs on the reader's thread.
    DisplayReader(Read read, Done done);
    ~DisplayReader();

    DisplayReader(const DisplayReader&)            = delete;
    DisplayReader& operator=(const DisplayReader&) = delete;

    // The first reading, on the calling thread, before start.
    std::vector<Monitor> first();
    void                 start();

    // Something changed: reads once it has been quiet for a moment.
    void request();
    // Compares only what changes without a word, and reads if it did.
    void compare();

private:
    using Clock = std::chrono::steady_clock;

    void     run();
    Displays readNow() const;

    const Read read_;
    const Done done_;
    // The reader's thread, after start.
    Displays     last_;
    DisplayWatch watch_;

    std::mutex              mutex_;
    std::condition_variable wake_;
    bool                    stop_    = false;
    bool                    request_ = false;
    bool                    compare_ = false;
    Clock::time_point       requested_;
    std::thread             thread_;
};

} // namespace cx::wet
