#include "host/display_reader.h"

#include <algorithm>
#include <exception>

namespace cx::wet {
namespace {

using namespace std::chrono_literals;

// One change of display arrives as several messages.
constexpr auto kSettle = 250ms;
// But a display that keeps flapping must not hold off the reading for good.
constexpr auto kSettleMost = 1000ms;

// A new display has no device path for a moment. Taking its makeshift id would
// make a known monitor look like a new one.
constexpr auto kAgain      = 200ms;
constexpr int  kAgainTimes = 5;

} // namespace

DisplayReader::DisplayReader(Read read, Done done) : read_(std::move(read)), done_(std::move(done))
{
}

DisplayReader::~DisplayReader()
{
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

std::vector<Monitor> DisplayReader::first()
{
    last_ = readNow();
    return last_.monitors;
}

void DisplayReader::start()
{
    thread_ = std::thread([this] { run(); });
}

void DisplayReader::request()
{
    {
        const std::lock_guard lock(mutex_);
        request_   = true;
        requested_ = Clock::now();
    }
    wake_.notify_all();
}

void DisplayReader::compare()
{
    {
        const std::lock_guard lock(mutex_);
        compare_ = true;
    }
    wake_.notify_all();
}

Displays DisplayReader::readNow() const
{
    if (!read_)
        return readDisplays();
    Displays made;
    made.monitors = read_();
    made.targets.resize(made.monitors.size());
    return made;
}

void DisplayReader::run()
{
    std::unique_lock lock(mutex_);
    while (true) {
        wake_.wait(lock, [this] { return stop_ || request_ || compare_; });
        if (stop_)
            return;

        if (request_) {
            const auto latest = Clock::now() + kSettleMost;
            while (!stop_ && Clock::now() < std::min(requested_ + kSettle, latest))
                wake_.wait_until(lock, std::min(requested_ + kSettle, latest));
        } else {
            compare_ = false;
            lock.unlock();
            const bool stale = !read_ && watch_.changed();
            const bool same  = read_ || stillTrue(last_);
            lock.lock();
            if (stale) {
                // A change is under way, so it has to settle first.
                request_   = true;
                requested_ = Clock::now();
                continue;
            }
            if (same)
                continue;
        }

        bool read = false;
        for (int i = 0; !stop_ && i <= kAgainTimes; ++i) {
            request_ = compare_ = false;
            lock.unlock();
            try {
                last_ = readNow();
                read  = true;
            } catch (const std::exception&) {
                // Out of memory. The last reading stands.
                read = false;
            }
            lock.lock();
            if (read && last_.complete)
                break;
            wake_.wait_for(lock, kAgain, [this] { return stop_; });
        }
        if (stop_)
            return;
        if (read) {
            lock.unlock();
            done_(last_.monitors);
            lock.lock();
        }
    }
}

} // namespace cx::wet
