#pragma once

#include "app/budget.h"
#include "host/desktop.h"
#include "render/renderer.h"
#include "stage/stage.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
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
    };

    RenderLoop(Sources sources, std::shared_ptr<Fonts> fonts, const Look& look);
    ~RenderLoop();   // lets go of all surfaces and joins

    RenderLoop(const RenderLoop&)            = delete;
    RenderLoop& operator=(const RenderLoop&) = delete;

    // All of these from any thread, and none waits.
    void setScene(ScenePtr scene);
    void setLook(const Look& look);
    void setOnly30(bool on);
    // Monitor::id of those somebody can see now.
    void setVisible(std::vector<std::wstring> monitorIds);
    void surfacesChanged();

    // Something moves that a person follows.
    bool moving() const { return moving_.load(); }

    // Since the start, for tests and measuring.
    std::uint64_t frames() const { return frames_.load(); }
    double        gpuMs() const { return gpuMs_.load(); }   // of a recent frame
    double        cpuMs() const { return cpuMs_.load(); }
    // The longest time between two frames of one monitor since the last call.
    double        longestGapMs() { return gapMs_.exchange(0); }
    Budget::Level level() const { return shownLevel_.load(); }

private:
    struct Device {
        LUID                      adapter{};
        std::unique_ptr<Renderer> renderer;
        double                    retryAt = 0;
        double                    wait    = 1;
        double                    madeAt  = 0;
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
        double                   last    = 0;         // time of its last frame, 0 after a pause
    };

    void    run();
    bool    take();   // false at the end
    void    matchSurfaces();
    bool    prepare(View& v, double now);
    Device* deviceFor(const LUID& adapter, double now);
    void    drop(Device& d, double now);
    void    frame(View& v, double now);
    double  clock() const;

    const Sources                sources_;
    const std::shared_ptr<Fonts> fonts_;
    LayoutWorker                 worker_;

    struct Mail {
        ScenePtr                  scene;   // null when there is no new one
        const Look*               look = nullptr;
        std::vector<std::wstring> visible;
        bool                      only30 = false, surfaces = true, visibility = true, stop = false;
    };
    std::mutex mutex_;
    Mail       mail_;
    HANDLE     wake_  = nullptr;
    HANDLE     timer_ = nullptr;

    std::atomic<bool>          moving_{false};
    std::atomic<std::uint64_t> frames_{0};
    std::atomic<double>        gpuMs_{0}, cpuMs_{0}, gapMs_{0};
    std::atomic<Budget::Level> shownLevel_{Budget::Level::Full};

    // The render thread's.
    std::vector<std::unique_ptr<Device>> devices_;
    std::vector<std::unique_ptr<View>>   views_;
    std::vector<std::wstring>            visible_;
    ScenePtr                             scene_;
    const Look*                          look_   = nullptr;
    bool                                 only30_ = false;
    int                                  nextId_ = 0;
    double                               driftFrom_ = 0;   // the clock when `t` was 0
    Canvas                               canvas_;
    Budget                               budget_;

    std::thread thread_;
};

} // namespace cx::wet
