// The render loop against surfaces that are textures, in software and without a
// window, and the rule that keeps the picture cheap.
#include "check.h"
#include "scenes.h"

#include "app/budget.h"
#include "app/choose_look.h"
#include "app/frame_clock.h"
#include "app/frame_stats.h"
#include "app/render_loop.h"
#include "looks/looks.h"

#include <atomic>
#include <chrono>
#include <cmath>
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

    Shown present(int refreshes) override
    {
        ++presents;
        stay = refreshes;
        std::this_thread::sleep_for(std::chrono::milliseconds(slowMs));
        if (lose.exchange(false))
            return Shown::DeviceLost;
        return Shown::Ok;
    }

    std::atomic<int>  binds{0}, unbinds{0}, presents{0}, stay{0}, slowMs{0};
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
                                .kind     = Renderer::Kind::Software,
                                .looks    = looks()},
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

TEST(aLookThatIsGoneBecomesTheDefault)
{
    const auto all = looks();
    for (const char* id : {"gone", "", "Cortex"})
        CHECK_NOTE(&lookOrDefault(all, id) == all.front(), id);
    for (const Look* l : all)
        CHECK_NOTE(&lookOrDefault(all, l->id) == l, l->id);
}

TEST(theTimedChangeStepsOnFromTheDefaultWhenALookIsGone)
{
    const auto all = looks();
    CHECK(&lookAfter(all, "gone") == all[1 % all.size()]);

    // From there through all of them, and back to the first.
    std::string id = "gone";
    for (std::size_t i = 1; i <= 2 * all.size(); ++i) {
        id = lookAfter(all, id).id;
        CHECK_NOTE(id == all[i % all.size()]->id, id);
    }
    CHECK(&lookAfter(all.first(1), "gone") == all.front());
}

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

TEST(aSlowMonitorDoesNotStarveTheOther)
{
    Setup s;
    s.one->slowMs = 40;
    s.loop->setVisible({L"one", L"two"});
    CHECK(within(30, [&] { return s.one->presents >= 10; }));
    const int one = s.one->presents, two = s.two->presents;
    CHECK(within(30, [&] { return s.one->presents >= one + 20; }));
    CHECK_NOTE(s.two->presents >= two + 15, std::to_string(s.two->presents - two));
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

TEST(framesAreCountedAndTimed)
{
    Setup s;
    s.loop->setVisible({L"one"});
    CHECK(within(30, [&] { return s.one->presents >= 8; }));
    const FrameStats::Summary all = s.loop->takeStats();
    for (const auto kind : {FrameStats::Gap, FrameStats::Cpu}) {
        const Spread& one = all.of[kind];
        CHECK(one.median > 0 && one.median <= one.p95 && one.p95 <= one.worst);
    }
    CHECK(s.one->stay == 1);

    s.loop->setOnly30(true);
    CHECK(within(30, [&] { return s.one->stay == 2; }));
    s.loop->setOnly30(false);
    CHECK(within(30, [&] { return s.one->stay == 1; }));
}

TEST(aSurfaceThatIsAlwaysReadySetsNoPace)
{
    Setup s;
    s.loop->setScene(std::make_shared<const Scene>());   // calm
    s.loop->setVisible({L"one"});
    CHECK(within(30, [&] { return s.one->presents >= 30; }));

    const auto          start  = std::chrono::steady_clock::now();
    const std::uint64_t frames = s.loop->frames();
    s.loop->takeStats();
    std::this_thread::sleep_for(std::chrono::seconds(2));
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const double rate = (s.loop->frames() - frames) / seconds;
    // How many the processor manages differs, so only the upper end is certain.
    const FrameStats::Summary all = s.loop->takeStats();
    std::printf("  %.1f frames a second, level %d, gap %.1f, gpu %.1f, wait %.1f, cpu %.1f ms\n", rate,
                static_cast<int>(s.loop->level()), all.of[FrameStats::Gap].median,
                all.of[FrameStats::Gpu].median, all.of[FrameStats::Wait].median,
                all.of[FrameStats::Cpu].median);
    CHECK_NOTE(rate > 5 && rate < 63, std::to_string(rate));
}

TEST(aCheapPictureKeepsAllItsDetail)
{
    Budget b;
    double now = 100;
    CHECK(!feed(b, now, 60, 1.9));
    CHECK(b.level() == Budget::Level::Full);

    // 4 of 100 may cost more, 10 may not.
    for (int i = 0; i < 1000; ++i, now += .05)
        b.add(now, i % 25 == 0 ? 9 : .5);
    CHECK(b.level() == Budget::Level::Full);
    for (int i = 0; i < 210; ++i, now += .05)
        b.add(now, i % 10 == 0 ? 9 : .5);
    CHECK(b.level() != Budget::Level::Full);
}

TEST(aDearPictureGivesUpDetailThenFrames)
{
    Budget b;
    double now = 0;
    const auto dear = [&] {
        const double end = now + 11;
        while (!b.add(now, 3) && now < end)
            now += .05;
        now += .05;
        return b.level();
    };
    CHECK(dear() == Budget::Level::Lean);
    CHECK(dear() == Budget::Level::SmallBloom);
    CHECK(!feed(b, now, 20, 1.9));   // enough
    CHECK(b.level() == Budget::Level::SmallBloom);
    CHECK(dear() == Budget::Level::Half);
    CHECK(!feed(b, now, 60, 50));   // nothing left to give
    CHECK(b.level() == Budget::Level::Half);

    // And all of it back, one after the other.
    feed(b, now, 300, .5);
    CHECK(b.level() == Budget::Level::Full);
}

TEST(aPauseIsNotPartOfAJudgement)
{
    Budget b;
    double now = 0;
    feed(b, now, 4, 9);
    b.restart();
    now += 3600;
    CHECK(!feed(b, now, 20, .5));
    CHECK(b.level() == Budget::Level::Full);

    // Too few frames say nothing, however long they took to come.
    CHECK(!b.add(now, 9));
    CHECK(!b.add(now + 100, 9));
}

TEST(everyDisplayGetsAboutSixtyFrames)
{
    const struct {
        double hertz;
        int    full, half;
    } all[] = {{24, 1, 1},  {59.94, 1, 2}, {60, 1, 2},  {75, 1, 2},
               {90, 1, 3},  {119.88, 2, 4}, {120, 2, 4}, {144, 2, 4}, {240, 4, 8}};
    for (const auto& d : all) {
        CHECK_NOTE(refreshesPerFrame(d.hertz, false) == d.full, std::to_string(d.hertz));
        CHECK_NOTE(refreshesPerFrame(d.hertz, true) == d.half, std::to_string(d.hertz));
    }
}

TEST(timeGoesOnInEvenSteps)
{
    constexpr double step = 1 / 60.;
    FrameClock       c;
    CHECK(c.earliest(step) == 0);
    CHECK(c.next(100, step).dt == 0);

    // Up to 4 ms early or late.
    for (int i = 1; i < 2000; ++i) {
        const double now = 100 + i * step + .004 * std::sin(i * 2.4);
        const auto   t   = c.next(now, step);
        CHECK(std::fabs(t.dt - step) < .011 * step);
        CHECK(std::fabs(t.at - now) < .008);
    }

    // One frame late and the next one early: the reserve covers it.
    double now = 100 + 2000 * step;
    CHECK(std::fabs(c.next(now + .9 * step, step).dt - step) < .011 * step);
    now += step;
    CHECK(std::fabs(c.next(now, step).dt - step) < .011 * step);
}

TEST(timeIsRightAfterAGap)
{
    constexpr double step = 1 / 60.;
    FrameClock       c;
    c.next(10, step);
    c.next(10 + step, step);

    // A stall, and a sleep that nobody announced.
    double now = 10 + step;
    for (const double gap : {.22, 3600.}) {
        now += gap;
        const auto t = c.next(now, step);
        CHECK(std::fabs(t.at - now) < 1.1 * step);
        CHECK(std::fabs(t.dt - gap) < 1.1 * step);
    }

    // Always slower than the display should be: the time still keeps up.
    for (int i = 0; i < 300; ++i) {
        now += 1.7 * step;
        const auto t = c.next(now, step);
        CHECK(t.dt > 0);
        CHECK(std::fabs(t.at - now) < 2 * step);
    }

    // Another mode.
    for (int i = 0; i < 300; ++i) {
        now += 1 / 144. * 2;
        const auto t = c.next(now, 1 / 144. * 2);
        CHECK(t.dt > 0);
        CHECK(std::fabs(t.at - now) < 2 * step);
    }

    // A pause ends with a first frame.
    c.restart();
    CHECK(c.next(now + 5, step).dt == 0);
}

TEST(theTimeOfDayRunsEvenlyAndCanBeSet)
{
    WallClock w;
    CHECK(w.ms(10, 10, 1000) == 1'000'000);
    CHECK(w.ms(11, 11, 1001.001) == 1'001'000);   // jitter between the two clocks
    CHECK(w.ms(12, 12, 4602) == 4'602'000);
    CHECK(w.ms(13, 13, 1003) == 1'003'000);
}

TEST(statisticsOfFrames)
{
    std::vector<double> none;
    CHECK(spreadOf(none).worst == 0);

    std::vector<double> v;
    for (int i = 100; i > 0; --i)
        v.push_back(i);
    const Spread s = spreadOf(v);
    CHECK(s.median >= 50 && s.median <= 51);
    CHECK(s.p95 >= 95 && s.p95 <= 96);
    CHECK(s.worst == 100);

    // The oldest make room, and each value counts once.
    FrameStats f;
    f.add(FrameStats::Gap, 1000);
    for (int i = 0; i < 5000; ++i)
        f.add(FrameStats::Gap, 2);
    CHECK(f.take().of[FrameStats::Gap].worst == 2);
    CHECK(f.take().of[FrameStats::Gap].worst == 0);
}

TEST(theBetterLevelIsTriedLessAndLessOften)
{
    Budget b;
    double now = 0;
    feed(b, now, 5.5, 3);
    CHECK(b.level() == Budget::Level::Lean);

    // Cheap with less detail, dear with all of it.
    int tries = 0;
    for (double end = now + 3600; now < end; now += .05) {
        const bool full = b.level() == Budget::Level::Full;
        if (b.add(now, full ? 3 : 1) && !full)
            ++tries;
    }
    CHECK(tries >= 3);
    CHECK(tries <= 12);
}
