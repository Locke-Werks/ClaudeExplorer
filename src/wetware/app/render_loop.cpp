#include "app/render_loop.h"

#include <algorithm>
#include <chrono>

#include <avrt.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

namespace cx::wet {
namespace {

using Microsoft::WRL::ComPtr;

constexpr double kMostWait = 30;   // between two tries to make a device

bool same(const LUID& a, const LUID& b)
{
    return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}

double timeOfDay()
{
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

Detail detailOf(Budget::Level level)
{
    switch (level) {
    case Budget::Level::Full: return Detail::Full;
    case Budget::Level::Lean: return Detail::Lean;
    default: return Detail::SmallBloom;
    }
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

void RenderLoop::setDim(bool on)
{
    {
        const std::lock_guard hold(mutex_);
        mail_.dim = on;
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
        m.dim        = mail_.dim;
        m.surfaces   = std::exchange(mail_.surfaces, false);
        m.visibility = std::exchange(mail_.visibility, false);
        if (m.visibility)
            m.visible = mail_.visible;
        mail_.scene = nullptr;
    }
    if (m.stop)
        return false;

    only30_ = m.only30;
    dim_    = m.dim;
    for (const auto& v : views_)
        v->stage->setDim(dim_);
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
            v->stage->setDim(dim_);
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
            v.restart();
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
            d->warm   = false;
            d->renderer->setDetail(detailOf(budget_.level()));
        } else {
            drop(*d, now);
        }
    }
    return d;
}

// One picture for each background, with everything that has a shader or a buffer
// of its own. Its content does not matter: nobody sees it.
void RenderLoop::warmUp(Renderer& r, const Monitor& m)
{
    const int w = static_cast<int>(m.bounds.right - m.bounds.left);
    const int h = static_cast<int>(m.bounds.bottom - m.bounds.top);

    Style style;
    style.trail  = .5f;
    style.shafts = 1;
    style.ambient = .5f;

    Glyphs& glyphs = r.beginGlyphs();
    Canvas  g;
    g.begin(glyphs, 1, style.dist);
    g.glow({}, 200, {1, 1, 1});
    g.line({-200, 0, 0}, {200, 0, 0}, 2, 2, {1, 1, 1});
    g.trail(0);
    Emitter e;
    e.spreadX = kX * 200;
    e.count   = 100;
    e.color = e.colorEnd = {1, 1, 1};
    g.emit(e);
    Shock shock;
    shock.age = .1f;
    g.shock(shock);
    g.lights.push_back({{}, 200, {1, 1, 1}});

    // The same with one solid of each kind, for the looks that have shaders for them.
    Canvas s;
    s.begin(glyphs, 1, style.dist);
    s.solids.use();
    s.solids.box({}, {}, 100, 100, 20, 2, {});
    s.solids.cylinder({}, {}, 50, 50, 2, {});
    s.solids.glassBox({}, {}, 100, 100, 20, 2, {});
    Form form;
    form.sheet(2, 2, [](float u, float v) { return V3{u, v, 0}; });
    s.solids.mesh(makeMesh(std::move(form)), {}, {}, {100, 100, 100}, {}, true);
    s.solids.bakes.fill({64, 64, 1, false});
    s.solids.studio.shadowSize = 1024;
    s.glow({}, 200, {1, 1, 1});
    s.line({-200, 0, 0}, {200, 0, 0}, 2, 2, {1, 1, 1});
    s.emit(e);
    s.lights = g.lights;

    // Those that nobody sees yet are drawn small: a shader is made for the format of a
    // target, not for its size, and four samples of a whole monitor are 200 MB.
    std::vector<Picture> pictures;
    const auto           add = [&](const Look& look) {
        const LookShaders& own   = look.shaders;
        const bool         solid = !own.solid.empty() || !own.glass.empty() || !own.bake.empty();
        const bool         whole = !solid || &look == look_;
        pictures.push_back({solid ? s : g, style, look.background, 1, whole ? w : std::min(w, 256),
                            whole ? h : std::min(h, 160), -1, 0, own});
    };
    add(*look_);
    for (const Look* look : sources_.looks)
        if (look != look_)
            add(*look);

    Output out;
    out.hdr      = m.hdr;
    out.sdrWhite = m.sdrWhite;
    r.warmUp(pictures, out);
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
        v->restart();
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

    const Monitor& monitor = v.surface->monitor();
    const LUID     adapter = monitor.adapter;
    if (v.device && v.surface->ready() && same(v.device->adapter, adapter))
        return true;
    if (now < v.retryAt)
        return false;

    Device* d = deviceFor(adapter, now);
    if (!d->renderer) {
        v.retryAt = d->retryAt;
        return false;
    }
    // Before the window has its first picture.
    if (!d->warm) {
        d->warm = true;
        warmUp(*d->renderer, monitor);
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

    const int              stay = refreshes(v);
    const FrameClock::Time time = v.clock.next(now, step(v));
    const std::int64_t     wall = wall_.ms(time.at, now, timeOfDay());
    const double           t    = time.at - driftFrom_;
    Stage::Shown           shown;
    if (!v.stage->draw(canvas_, r.beginGlyphs(), wall, t, shown)) {
        v.restart();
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
                    static_cast<float>(time.dt),
                    shown.look->shaders};
    r.render(p, out, v.surface->target());
    v.may = false;

    stats_.add(FrameStats::Cpu, (clock() - now) * 1000);
    stats_.add(FrameStats::Map, r.mapMs());
    if (v.last > 0)
        stats_.add(FrameStats::Gap, (now - v.last) * 1000);
    v.last = now;

    // The display holds a frame for four refreshes at most. Beyond that the clock
    // of the view alone keeps the rate.
    switch (v.surface->present(stay <= Surface::kMostRefreshes ? stay : 1)) {
    case Surface::Shown::Ok:
        ++frames_;
        break;
    case Surface::Shown::Again:
        v.restart();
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

    bool      other = false;
    PassTimes times;
    while (r.nextTimes(times)) {
        stats_.add(FrameStats::Gpu, times.total);
        stats_.add(FrameStats::Wait, times.wait);
        other |= budget_.add(now, times.total * count);
    }
    if (other)
        for (const auto& d : devices_)
            if (d->renderer)
                d->renderer->setDetail(detailOf(budget_.level()));
    shownLevel_ = budget_.level();
}

int RenderLoop::refreshes(const View& v) const
{
    return refreshesPerFrame(v.surface->monitor().refresh,
                             only30_ || budget_.level() == Budget::Level::Half);
}

void RenderLoop::run()
{
    SetThreadDescription(GetCurrentThread(), L"Wetware render");
    // So that a busy processor does not make frames late. Works without it too.
    DWORD        task    = 0;
    const HANDLE inFront = AvSetMmThreadCharacteristicsW(L"Games", &task);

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
            const bool ready = prepare(v, now);
            now              = clock();   // a new device takes a while
            const double at  = std::max(v.nextAt, v.clock.earliest(step(v)));
            if (!ready) {
                due = std::min(due, std::max(v.retryAt, now + .01));
            } else if (!v.may) {
                if (handles.size() < MAXIMUM_WAIT_OBJECTS) {
                    handles.push_back(v.surface->ready());
                    waiting.push_back(&v);
                }
            } else if (now < at) {
                due = std::min(due, at);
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
        if (got >= WAIT_OBJECT_0 + 2 && got < WAIT_OBJECT_0 + handles.size()) {
            // Only the first that is ready is reported. When drawing it takes a whole
            // frame it is always the first again, so the others are asked too.
            const std::size_t first = got - WAIT_OBJECT_0 - 2;
            waiting[first]->may     = true;
            for (std::size_t i = first + 1; i < waiting.size(); ++i)
                waiting[i]->may = WaitForSingleObject(handles[i + 2], 0) == WAIT_OBJECT_0;
        } else if (got == WAIT_FAILED)
            Sleep(100);
    }

    for (const auto& v : views_)
        v->surface->unbind();
    views_.clear();
    devices_.clear();
    if (inFront)
        AvRevertMmThreadCharacteristics(inFront);
}

} // namespace cx::wet
