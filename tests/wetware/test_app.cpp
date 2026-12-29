// The render loop against surfaces that are textures, in software and without a
// window, and the rule that keeps the picture cheap.
#include "check.h"
#include "scenes.h"

#include "app/budget.h"
#include "app/render_loop.h"
#include "looks/looks.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

#include <d3d11.h>
#include <wrl/client.h>

using namespace cx;
using namespace cx::wet;
using Microsoft::WRL::ComPtr;

namespace {

// One monitor. The next frame may always be drawn.
class Texture final : public Surface {
public:
    explicit Texture(std::wstring id)
    {
        monitor_.id     = std::move(id);
        monitor_.bounds = {0, 0, 960, 600};
        monitor_.scale  = .5f;
        ready_          = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    }
    ~Texture() override { CloseHandle(ready_); }

    const Monitor& monitor() const override { return monitor_; }

    bool bind(ID3D11Device* device) override
    {
        ++binds;
        if (refuse)
            return false;
        view_.Reset();
        D3D11_TEXTURE2D_DESC d{};
        d.Width            = 960;
        d.Height           = 600;
        d.MipLevels        = 1;
        d.ArraySize        = 1;
        d.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        d.SampleDesc.Count = 1;
        d.BindFlags        = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> t;
        return SUCCEEDED(device->CreateTexture2D(&d, nullptr, &t)) &&
               SUCCEEDED(device->CreateRenderTargetView(t.Get(), nullptr, &view_));
    }
    void unbind() override
    {
        ++unbinds;
        view_.Reset();
    }
    HANDLE                  ready() const override { return view_ && !again ? ready_ : nullptr; }
    ID3D11RenderTargetView* target() override { return view_.Get(); }

    Shown present() override
    {
        ++presents;
        if (lose.exchange(false))
            return Shown::DeviceLost;
        return Shown::Ok;
    }

    std::atomic<int>  binds{0}, unbinds{0}, presents{0};
    std::atomic<bool> refuse{false}, lose{false}, again{false};

private:
    Monitor                        monitor_;
    HANDLE                         ready_ = nullptr;
    ComPtr<ID3D11RenderTargetView> view_;
};

bool within(double seconds, const std::function<bool()>& what)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
        if (what())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return what();
}

struct Setup {
    std::shared_ptr<Texture>              one = std::make_shared<Texture>(L"one");
    std::shared_ptr<Texture>              two = std::make_shared<Texture>(L"two");
    std::vector<std::shared_ptr<Surface>> all{one, two};
    std::unique_ptr<RenderLoop>           loop;

    Setup()
    {
        loop = std::make_unique<RenderLoop>(
            RenderLoop::Sources{.surfaces = [this] { return all; },
                                .kind     = Renderer::Kind::Software},
            Fonts::load(), *looks().front());
        loop->setScene(std::make_shared<const Scene>(check::madeUp(3)));
    }
};

// `seconds` of frames that cost `ms` each. True when the level changed.
bool feed(Budget& b, double& now, double seconds, double ms)
{
    bool changed = false;
    for (const double end = now + seconds; now < end; now += .05)
        changed |= b.add(now, ms);
    return changed;
}

} // namespace

TEST(drawsOnlyWhatSomebodyCanSee)
{
    Setup s;
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(s.one->presents == 0);

    s.loop->setVisible({L"one"});
    CHECK(within(30, [&] { return s.one->presents >= 3; }));
    CHECK(s.two->presents == 0);

    s.loop->setVisible({L"one", L"two"});
    CHECK(within(30, [&] { return s.two->presents >= 3; }));

    // One frame may be on its way when nobody looks any more.
    s.loop->setVisible({});
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const auto frames = s.loop->frames();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(s.loop->frames() == frames);

    s.loop->setVisible({L"one"});
    CHECK(within(30, [&] { return s.loop->frames() > frames + 2; }));
}

TEST(comesBackAfterALostDevice)
{
    Setup s;
    s.loop->setVisible({L"one", L"two"});
    CHECK(within(30, [&] { return s.one->presents >= 2 && s.two->presents >= 2; }));

    const int one = s.one->binds, two = s.two->binds;
    s.one->lose = true;
    CHECK(within(30, [&] { return s.one->binds > one && s.two->binds > two; }));
    const int frames = s.one->presents;
    CHECK(within(30, [&] { return s.one->presents > frames + 1; }));
}

TEST(triesAgainWhenASurfaceIsNotReady)
{
    Setup s;
    s.one->refuse = true;
    s.loop->setVisible({L"one"});
    CHECK(within(30, [&] { return s.one->binds >= 1; }));
    CHECK(s.one->presents == 0);

    // The desktop says so when it is, and that is quicker than the next try.
    s.one->refuse = false;
    s.loop->surfacesChanged();
    CHECK(within(30, [&] { return s.one->presents >= 2; }));
}

TEST(letsGoOfEverythingAtTheEnd)
{
    Setup s;
    s.loop->setVisible({L"one", L"two"});
    CHECK(within(30, [&] { return s.one->presents >= 1 && s.two->presents >= 1; }));
    s.loop.reset();
    CHECK(!s.one->target());
    CHECK(!s.two->target());
}

TEST(aCheapPictureKeepsAllItsFrames)
{
    Budget b;
    double now = 100;
    CHECK(!feed(b, now, 60, 1.9));
    CHECK(b.level() == Budget::Level::Full);

    // One slow stretch shorter than half the window does not count.
    feed(b, now, 1.5, 9);
    feed(b, now, 20, .5);
    CHECK(b.level() == Budget::Level::Full);
}

TEST(aDearPictureGivesUpFramesThenDetail)
{
    Budget b;
    double now = 0;
    feed(b, now, 6, 3);
    CHECK(b.level() == Budget::Level::Half);
    feed(b, now, 20, 3);   // twice as much for each at half the rate is fine
    CHECK(b.level() == Budget::Level::Half);
    feed(b, now, 6, 5);
    CHECK(b.level() == Budget::Level::Reduced);
    feed(b, now, 60, 50);   // nothing left to give
    CHECK(b.level() == Budget::Level::Reduced);
}

TEST(theBetterLevelIsTriedLessAndLessOften)
{
    Budget b;
    double now = 0;
    feed(b, now, 6, 3);
    CHECK(b.level() == Budget::Level::Half);

    // Cheap at half the rate, dear at the full one.
    int tries = 0;
    for (double end = now + 3600; now < end; now += .05) {
        const bool full = b.level() == Budget::Level::Full;
        if (b.add(now, full ? 3 : 1) && !full)
            ++tries;
    }
    CHECK(tries >= 3);
    CHECK(tries <= 12);
}
