#pragma once

#include "draw/core.h"

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

// Everything about one picture that is not a device: which layout is on screen,
// how it glides to the next one, and how one look gives way to another.
namespace cx::wet {

using ScenePtr = std::shared_ptr<const Scene>;

// Finds layouts on a thread of its own. A search can take a while and must hold
// up neither the feed nor a frame. One for all stages.
class LayoutWorker {
public:
    explicit LayoutWorker(std::shared_ptr<const Metrics> metrics);
    ~LayoutWorker();

    struct Job {
        const void*  owner = nullptr;   // a newer job of the same owner replaces one that waits
        const Look*  look  = nullptr;
        ScenePtr     scene;
        float        W = 0, H = 0, ui = 1;
        std::shared_ptr<const Layout> previous;
        std::function<void(std::shared_ptr<const Layout>)> done;   // on the worker
    };
    void add(Job job);
    void forget(const void* owner);   // returns once no job of it runs
    const Metrics& metrics() const { return *metrics_; }

private:
    void run();

    std::shared_ptr<const Metrics> metrics_;
    std::mutex                     lock_;
    std::condition_variable        wake_, idle_;
    std::vector<Job>               jobs_;
    const void*                    running_ = nullptr;
    bool                           stop_    = false;
    std::thread                    thread_;
};

// On the render thread only.
class Stage {
public:
    // Without a worker layouts are found at once, for tests and pictures.
    explicit Stage(const Metrics& metrics, LayoutWorker* worker = nullptr);
    ~Stage();
    Stage(const Stage&)            = delete;
    Stage& operator=(const Stage&) = delete;

    void setLook(const Look& look);
    void setScene(ScenePtr scene);
    void setSize(float W, float H, float ui);
    void setDim(bool on);   // what is quiet, see dimQuiet()

    // Before the first frame after a pause: everything is where it belongs.
    void settle();

    // Draws the frame at `now` (ms, for records) and `t` (s, for drift) into g.
    // False while there is nothing to show yet.
    struct Shown {
        const Look* look = nullptr;
        Style       style;
        float       fade = 1;
    };
    bool draw(Canvas& g, Glyphs& glyphs, std::int64_t now, double t, Shown& out);

    // Whether something moves that a person follows.
    bool moving(std::int64_t now) const;

    static constexpr std::int64_t kGlideMs  = 600;
    static constexpr std::int64_t kSwitchMs = 400;
    static constexpr std::int64_t kDimMs    = 1200;

private:
    float dimAt(std::int64_t now) const;

    struct Answer {
        std::mutex                    lock;
        std::shared_ptr<const Layout> layout;
        const Look*                   look = nullptr;
    };

    void ask();
    void take(std::int64_t now);
    void put(std::shared_ptr<const Layout> next, std::int64_t now);
    bool fits(const Layout& l) const { return l.W == W_ && l.H == H_ && l.ui == ui_; }

    const Metrics& metrics_;
    LayoutWorker*  worker_;
    float          W_ = 0, H_ = 0, ui_ = 1;

    ScenePtr    scene_;
    const Look* look_ = nullptr;      // on screen
    const Look* next_ = nullptr;      // wanted
    std::shared_ptr<const Layout> to_;
    std::shared_ptr<const Layout> from_;      // null when nothing glides
    std::shared_ptr<const Layout> waiting_;   // the first layout of next_
    std::int64_t glideMs_   = 0;
    std::int64_t outMs_     = 0;   // when the old look started to fade
    std::int64_t inMs_      = 0;   // when the new one did
    std::int64_t now_       = 0;
    bool         dim_       = false;
    float        dimFrom_   = 0;   // how dim it was when that last changed
    std::int64_t dimMs_     = 0;   // when that was, 0 when it is over
    bool         snap_      = true;
    std::shared_ptr<Answer> answer_ = std::make_shared<Answer>();
};

} // namespace cx::wet
