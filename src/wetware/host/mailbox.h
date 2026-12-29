#pragma once

#include <functional>
#include <mutex>
#include <utility>
#include <vector>

#include <windows.h>
#include <wrl/wrappers/corewrappers.h>

namespace cx::wet {

using Handle = Microsoft::WRL::Wrappers::HandleT<
    Microsoft::WRL::Wrappers::HandleTraits::HANDLENullTraits>;

// Work for the thread that owns the windows. Posting never waits for it, and is
// safe after it has ended.
class Mailbox {
public:
    using Job = std::function<void()>;

    Mailbox() : event_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}

    bool   valid() const { return event_.IsValid(); }
    HANDLE event() const { return event_.Get(); }

    void post(Job job)
    {
        {
            const std::lock_guard lock(mutex_);
            if (closed_)
                return;
            jobs_.push_back(std::move(job));
        }
        SetEvent(event_.Get());
    }

    std::vector<Job> take()
    {
        const std::lock_guard lock(mutex_);
        return std::exchange(jobs_, {});
    }

    // Drops what has not been taken, and all that comes later.
    void close()
    {
        std::vector<Job> dropped;
        const std::lock_guard lock(mutex_);
        closed_ = true;
        dropped.swap(jobs_);
    }

private:
    Handle           event_;
    std::mutex       mutex_;
    std::vector<Job> jobs_;
    bool             closed_ = false;
};

} // namespace cx::wet
