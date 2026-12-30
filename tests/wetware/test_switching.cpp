// From look to look, for as long as the app runs: what one made for itself is given back.
// On the software rasterizer all that belongs to the card is memory of this process.
#include "check.h"
#include "scenes.h"

#include "render/fonts.h"
#include "render/renderer.h"
#include "stage/stage.h"

#include <windows.h>

#include <psapi.h>

using namespace cx;
using namespace cx::wet;

namespace {

double megabytes()
{
    PROCESS_MEMORY_COUNTERS_EX m{};
    m.cb = sizeof m;
    K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m);
    return static_cast<double>(m.PrivateUsage) / 1048576;
}

} // namespace

TEST(switchingLooksLeaksNothing)
{
    const std::shared_ptr<Fonts> fonts    = Fonts::load();
    const auto                   renderer = Renderer::create(fonts, nullptr, Renderer::Kind::Software);
    CHECK(renderer);
    if (!renderer)
        return;

    const auto  busy = std::make_shared<const Scene>(check::madeUp(9));
    const auto  few  = std::make_shared<const Scene>(check::madeUp(4));
    constexpr int kW = 480, kH = 300;
    Canvas                    g;
    Stage::Shown              shown;
    std::vector<std::uint8_t> pixels;
    int                       frame = 0;

    const auto round = [&] {
        for (const Look* look : looks()) {
            Stage stage(*fonts);
            stage.setLook(*look);
            stage.setSize(kW * 4, kH * 4, 1);
            for (const auto& scene : {busy, few}) {
                stage.setScene(scene);
                const double t = ++frame * .1;
                CHECK(stage.draw(g, renderer->beginGlyphs(), scene->madeMs + frame * 100, t, shown));
                CHECK(renderer->renderToPixels(
                    {g, shown.style, shown.look->background, t, kW, kH, 0, .1f, shown.look->shaders}, pixels));
            }
        }
        // Until nothing remembers them any more. Things are kept for ten seconds of frames.
        for (int i = 0; i < 620; ++i) {
            g.begin(renderer->beginGlyphs(), 1, 2600);
            CHECK(renderer->renderToPixels({g, {}, {}, 0, 16, 16, 0, 0}, pixels));
        }
        return megabytes();
    };
    round();
    const double second = round(), third = round();
    CHECK_NOTE(third < second + 24, std::to_string(second) + " MB, then " + std::to_string(third));
    std::printf("%.0f MB, then %.0f\n", second, third);
    CHECK(!renderer->lost());
}
