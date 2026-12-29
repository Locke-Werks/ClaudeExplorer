#include "app/render_loop.h"

#include <algorithm>
#include <chrono>

#include <dxgi1_6.h>
#include <wrl/client.h>

namespace cx::wet {
namespace {

using Microsoft::WRL::ComPtr;

// A little less than one frame at the rate, because the display sets the pace
// and this only leaves out some of its frames. Fits 60, 75, 120 and 144 Hz.
constexpr double kGap60 = .013;
constexpr double kGap30 = .028;

constexpr double kMostWait = 30;   // between two tries to make a device

bool same(const LUID& a, const LUID& b)
{
    return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}

std::int64_t wallMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// Null means the default adapter, also for a virtual display whose adapter
// cannot draw.
ComPtr<IDXGIAdapter> adapterOf(const LUID& id)
{
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter>  adapter;
    if (SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))
        factory->EnumAdapterByLuid(id, IID_PPV_ARGS(&adapter));
    return adapter;
}

} // namespace

RenderLoop::RenderLoop(Sources sources, std::shared_ptr<Fonts> fonts, const Look& look)
    : sources_(std::move(sources)), fonts_(std::move(fonts)), worker_(fonts_), look_(&look)
{
    wake_  = CreateEventW(nullptr, FALSE, TRUE, nullptr);
    timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                    TIMER_ALL_ACCESS);
    if (!timer_)
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    thread_ = std::thread([this] { run(); });
}

RenderLoop::~RenderLoop()
{
    {
        const std::lock_guard hold(mutex_);
        mail_.stop = true;
    }
    SetEvent(wake_);
    thread_.join();
    CloseHandle(timer_);
    CloseHandle(wake_);
}

void RenderLoop::setScene(ScenePtr scene)
{
    {
        const std::lock_guard hold(mutex_);
        mail_.scene = std::move(scene);
    }
    SetEvent(wake_);
}

void RenderLoop::setLook(const Look& look)
{
    {
        const std::lock_guard hold(mutex_);
        mail_.look = &look;
    }
    SetEvent(wake_);
}

void RenderLoop::setOnly30(bool on)
{
    {
        const std::lock_guard hold(mutex_);
        mail_.only30 = on;
    }
    SetEvent(wake_);
}

void RenderLoop::setVisible(std::vector<std::wstring> monitorIds)
{
    {
        const std::lock_guard hold(mutex_);
        mail_.visible    = std::move(monitorIds);
        mail_.visibility = true;
    }
    SetEvent(wake_);
}

void RenderLoop::surfacesChanged()
{
    {
        const std::lock_guard hold(mutex_);
        mail_.surfaces = true;
    }
    SetEvent(wake_);
}

double RenderLoop::clock() const
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool RenderLoop::take()
{
    Mail m;
    {
        const std::lock_guard hold(mutex_);
        m.stop       = mail_.stop;
        m.scene      = std::move(mail_.scene);
        m.look       = std::exchange(mail_.look, nullptr);
        m.only30     = mail_.only30;
        m.surfaces   = std::exchange(mail_.surfaces, false);
        m.visibility = std::exchange(mail_.visibility, false);
        if (m.visibility)
            m.visible = mail_.visible;
        mail_.scene = nullptr;
    }
    if (m.stop)
        return false;

    only30_ = m.only30;
    if (m.scene) {
        scene_ = std::move(m.scene);
        for (const auto& v : views_)
            v->stage->setScene(scene_);
    }
    if (m.look) {
        look_ = m.look;
        for (const auto& v : views_)
            v->stage->setLook(*look_);
    }
    if (m.visibility)
        visible_ = std::move(m.visible);
    if (m.surfaces || m.visibility)
        matchSurfaces();
    return true;
}

void RenderLoop::matchSurfaces()
{
    const auto now = sources_.surfaces();
    std::erase_if(views_, [&](const auto& v) {
        if (std::find(now.begin(), now.end(), v->surface) != now.end())
            return false;
        v->surface->unbind();
        return true;
    });

    const bool noneBefore =
        std::none_of(views_.begin(), views_.end(), [](const auto& v) { return v->visible; });
    for (const auto& s : now) {
        auto it = std::find_if(views_.begin(), views_.end(),
                               [&](const auto& v) { return v->surface == s; });
        if (it == views_.end()) {
            auto v     = std::make_unique<View>();
            v->surface = s;
            v->stage   = std::make_unique<Stage>(*fonts_, &worker_);
            v->id      = nextId_++;
            v->stage->setLook(*look_);
            if (scene_)
                v->stage->setScene(scene_);
            views_.push_back(std::move(v));
            it = views_.end() - 1;
        }
        View&         v = **it;
        const Monitor m = s->monitor();
        v.stage->setSize(static_cast<float>(m.bounds.right - m.bounds.left),
                         static_cast<float>(m.bounds.bottom - m.bounds.top), m.scale);
        v.retryAt = 0;

        const bool visible = std::find(visible_.begin(), visible_.end(), m.id) != visible_.end();
        if (visible && !v.visible) {
            // The present, without a replay of what happened meanwhile.
            v.stage->settle();
            v.last = v.nextAt = 0;
        }
        v.visible = visible;
    }

    const bool some =
        std::any_of(views_.begin(), views_.end(), [](const auto& v) { return v->visible; });
    if (some && noneBefore) {
        // The shaders count in single precision, which gets coarse after hours.
        // Nobody sees the drift start over now.
        driftFrom_ = clock();
        budget_.restart();
    }
    if (!some)
        moving_ = false;
}

RenderLoop::Device* RenderLoop::deviceFor(const LUID& adapter, double now)
{
    Device* d = nullptr;
    for (const auto& q : devices_)
        if (same(q->adapter, adapter))
            d = q.get();
    if (!d) {
        devices_.push_back(std::make_unique<Device>());
        d          = devices_.back().get();
        d->adapter = adapter;
    }
    if (!d->renderer && now >= d->retryAt) {
        ComPtr<IDXGIAdapter> a;
        if (sources_.kind == Renderer::Kind::Hardware)
            a = adapterOf(adapter);
        d->renderer = Renderer::create(fonts_, a.Get(), sources_.kind);
        if (d->renderer) {
            d->madeAt = now;
            d->renderer->setReduced(budget_.level() == Budget::Level::Reduced);
        } else {
            drop(*d, now);
        }
    }
    return d;
}

// Everything on it goes. The scene and the stages know nothing of devices.
void RenderLoop::drop(Device& d, double now)
{
    for (const auto& v : views_) {
        if (v->device != &d)
            continue;
        v->surface->unbind();
        v->device = nullptr;
        v->may    = false;
        v->last   = 0;
    }
    // One that worked for a while was not a failed try.
    if (d.renderer && now - d.madeAt > 60)
        d.wait = 1;
    d.renderer.reset();
    d.retryAt = now + d.wait;
    d.wait    = std::min(d.wait * 2, kMostWait);
}

// True when the view has a swap chain that works.
bool RenderLoop::prepare(View& v, double now)
{
    if (v.device && v.device->renderer->lost())
        drop(*v.device, now);

    const LUID adapter = v.surface->monitor().adapter;
    if (v.device && v.surface->ready() && same(v.device->adapter, adapter))
        return true;
    if (now < v.retryAt)
        return false;

    Device* d = deviceFor(adapter, now);
    if (!d->renderer) {
        v.retryAt = d->retryAt;
        return false;
    }
    if (v.device && v.device != d)
        v.surface->unbind();
    v.device = nullptr;
    v.may    = false;
    if (!v.surface->bind(d->renderer->device())) {
        v.retryAt = now + 1;
        return false;
    }
    v.device = d;
    return true;
}

void RenderLoop::frame(View& v, double now)
{
    Renderer& r = *v.device->renderer;
    if (!v.surface->target()) {
        v.may     = false;
        v.device  = nullptr;
        v.retryAt = now + .1;
        return;
    }

    const std::int64_t wall = wallMs();
    const double       t    = now - driftFrom_;
    Stage::Shown       shown;
    if (!v.stage->draw(canvas_, r.beginGlyphs(), wall, t, shown)) {
        v.nextAt = now + .03;   // the first layout is still being looked for
        return;
    }

    const Monitor& m = v.surface->monitor();
    Output         out;
    out.hdr      = m.hdr;
    out.sdrWhite = m.sdrWhite;
    out.peak     = 1.6f;   // text lies on the brightest parts and has to stay readable
    out.fade     = shown.fade;

    const Picture p{canvas_,
                    shown.style,
                    shown.look->background,
                    t,
                    static_cast<int>(m.bounds.right - m.bounds.left),
                    static_cast<int>(m.bounds.bottom - m.bounds.top),
                    v.id,
                    v.last > 0 ? static_cast<float>(now - v.last) : 0.f};
    r.render(p, out, v.surface->target());
    v.may = false;

    cpuMs_ = (clock() - now) * 1000;
    gpuMs_ = r.gpuMs();
    if (v.last > 0)
        gapMs_ = std::max(gapMs_.load(), (now - v.last) * 1000);

    const bool half = only30_ || budget_.level() != Budget::Level::Full;
    v.last          = now;
    v.nextAt        = now + (half ? kGap30 : kGap60);

    switch (v.surface->present()) {
    case Surface::Shown::Ok:
        ++frames_;
        break;
    case Surface::Shown::Again:
        v.nextAt = v.last = 0;
        break;
    case Surface::Shown::DeviceLost:
        drop(*v.device, now);
        return;
    }

    bool   moves = false;
    double count = 0;
    for (const auto& q : views_) {
        moves |= q->visible && q->stage->moving(wall);
        count += q->visible && q->device == v.device;
    }
    moving_ = moves;

    if (budget_.add(now, r.gpuMs() * count))
        for (const auto& d : devices_)
            if (d->renderer)
                d->renderer->setReduced(budget_.level() == Budget::Level::Reduced);
    shownLevel_ = budget_.level();
}

void RenderLoop::run()
{
    SetThreadDescription(GetCurrentThread(), L"Wetware render");

    std::vector<HANDLE> handles;
    std::vector<View*>  waiting;
    while (take()) {
        handles.assign({wake_, timer_});
        waiting.clear();
        bool drew = false, some = false;

        double now = clock();
        double due = now + 1;   // a lost device is not announced
        for (const auto& p : views_) {
            View& v = *p;
            if (!v.visible)
                continue;
            some = true;
            if (!prepare(v, now)) {
                due = std::min(due, std::max(v.retryAt, now + .01));
            } else if (!v.may) {
                if (handles.size() < MAXIMUM_WAIT_OBJECTS) {
                    handles.push_back(v.surface->ready());
                    waiting.push_back(&v);
                }
            } else if (now < v.nextAt) {
                due = std::min(due, v.nextAt);
            } else {
                frame(v, now);
                drew = true;
                now  = clock();
            }
        }
        if (drew)
            continue;
        if (!some) {
            WaitForSingleObject(wake_, INFINITE);
            continue;
        }

        LARGE_INTEGER in;
        in.QuadPart = -static_cast<LONGLONG>(std::max(due - now, .0001) * 1e7);
        SetWaitableTimer(timer_, &in, 0, nullptr, nullptr, FALSE);
        const DWORD got = WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(),
                                                 FALSE, 2000);
        if (got >= WAIT_OBJECT_0 + 2 && got < WAIT_OBJECT_0 + handles.size())
            waiting[got - WAIT_OBJECT_0 - 2]->may = true;
        else if (got == WAIT_FAILED)
            Sleep(100);
    }

    for (const auto& v : views_)
        v->surface->unbind();
    views_.clear();
    devices_.clear();
}

} // namespace cx::wet
