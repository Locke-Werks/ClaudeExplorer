#pragma once

#include "app/budget.h"
#include "app/frame_clock.h"
#include "app/frame_stats.h"
#include "host/desktop.h"
#include "render/renderer.h"
#include "stage/stage.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>

// The thread that draws. It owns the devices and one stage for each monitor, and
// sleeps without a timer while nobody can see any of them.
namespace cx::wet {

class RenderLoop {
public:
    struct Sources {
        // The surfaces as they are now. On the render thread.
        std::function<std::vector<std::shared_ptr<Surface>>()> surfaces;
        // Software is for tests: the real app never draws on the processor.
        Renderer::Kind kind = Renderer::Kind::Hardware;
        // Those that may come later, to have their shaders ready.
        std::span<const Look* const> looks{};
    };

    RenderLoop(Sources sources, std::shared_ptr<Fonts> fonts, const Look& look);
    ~RenderLoop();   // lets go of all surfaces and joins

    RenderLoop(const RenderLoop&)            = delete;
    RenderLoop& operator=(const RenderLoop&) = delete;

    // All of these from any thread, and none waits.
    void setScene(ScenePtr scene);
    void setLook(const Look& look);
    void setOnly30(bool on);
    void setDim(bool on);   // what is quiet
    // Monitor::id of those somebody can see now.
    void setVisible(std::vector<std::wstring> monitorIds);
    void surfacesChanged();

    // Something moves that a person follows.
    bool moving() const { return moving_.load(); }

    // Since the start, for tests and measuring.
    std::uint64_t frames() const { return frames_.load(); }
    Budget::Level level() const { return shownLevel_.load(); }
    // Since the last call.
    FrameStats::Summary takeStats() { return stats_.take(); }

private:
    struct Device {
        LUID                      adapter{};
        std::unique_ptr<Renderer> renderer;
        double                    retryAt = 0;
        double                    wait    = 1;
        double                    madeAt  = 0;
        bool                      warm    = false;
    };
    struct View {
        std::shared_ptr<Surface> surface;
        std::unique_ptr<Stage>   stage;
        Device*                  device  = nullptr;   // null while not bound
        int                      id      = 0;
        bool                     visible = false;
        bool                     may     = false;     // the swap chain waits for a frame
        double                   nextAt  = 0;
        double                   retryAt = 0;
        double                   last    = 0;         // when it drew last, 0 after a pause
        FrameClock               clock;

        // The next frame starts afresh and may come at once.
        void restart()
        {
            nextAt = last = 0;
            clock.restart();
        }
    };

    void    run();
    bool    take();   // false at the end
    void    matchSurfaces();
    bool    prepare(View& v, double now);
    Device* deviceFor(const LUID& adapter, double now);
    void    drop(Device& d, double now);
    void    warmUp(Renderer& r, const Monitor& m);
    void    frame(View& v, double now);
    // Refreshes of the display for one frame, and as seconds.
    int     refreshes(const View& v) const;
    double  step(const View& v) const { return refreshes(v) / v.surface->monitor().refresh; }
    double  clock() const;

    const Sources                sources_;
    const std::shared_ptr<Fonts> fonts_;
    LayoutWorker                 worker_;

    struct Mail {
        ScenePtr                  scene;   // null when there is no new one
        const Look*               look = nullptr;
        std::vector<std::wstring> visible;
        bool                      only30 = false, dim = false, surfaces = true, visibility = true, stop = false;
    };
    std::mutex mutex_;
    Mail       mail_;
    HANDLE     wake_  = nullptr;
    HANDLE     timer_ = nullptr;

    std::atomic<bool>          moving_{false};
    std::atomic<std::uint64_t> frames_{0};
    std::atomic<Budget::Level> shownLevel_{Budget::Level::Full};
    FrameStats                 stats_;

    // The render thread's.
    std::vector<std::unique_ptr<Device>> devices_;
    std::vector<std::unique_ptr<View>>   views_;
    std::vector<std::wstring>            visible_;
    ScenePtr                             scene_;
    const Look*                          look_   = nullptr;
    bool                                 only30_ = false;
    bool                                 dim_    = false;
    int                                  nextId_ = 0;
    double                               driftFrom_ = 0;   // the clock when `t` was 0
    Canvas                               canvas_;
    Budget                               budget_;
    WallClock                            wall_;

    std::thread thread_;
};

} // namespace cx::wet
