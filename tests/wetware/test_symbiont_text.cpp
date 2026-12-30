#include "check.h"
#include "contrast.h"
#include "scenes.h"

#include "render/fonts.h"
#include "render/renderer.h"
#include "scene/text_maker.h"
#include "stage/stage.h"

#include <cstring>
#include <string>

// All text of Symbiont can be read, whatever lies behind it: tissue, stalks, cords. On the
// software rasterizer, so without a graphics card.
using namespace cx;
using namespace cx::wet;

namespace {

// WCAG 2 asks for 4.5 for text of this size, and for 7 where reading must not be work.
// The measure takes the worst quarter of the worst letter and not the mean, so to hold
// them here is stricter than what they were made for. The header says which session it is
// and what it wants, so it gets the higher one. Pure red could never reach that: on black
// it stands at 5.3.
constexpr float kTitles = 4.5f, kHeaders = 7;

struct Made {
    const char* name;
    Scene       scene;
    int         W, H;
    double      t;
};

const Fonts& fonts()
{
    static const std::shared_ptr<Fonts> f = Fonts::load();
    return *f;
}

Renderer& renderer()
{
    static const std::unique_ptr<Renderer> r = [] {
        auto made = Renderer::create(Fonts::load(), nullptr, Renderer::Kind::Software);
        if (!made) {
            std::printf("no device\n");
            std::exit(1);
        }
        return made;
    }();
    return *r;
}

const Look& symbiont()
{
    for (const Look* l : looks())
        if (!std::strcmp(l->id, "symbiont"))
            return *l;
    std::printf("no symbiont\n");
    std::exit(1);
}

void checkText(const Made& m)
{
    Stage stage(fonts());
    stage.setLook(symbiont());
    stage.setSize(static_cast<float>(m.W), static_cast<float>(m.H), 1);
    stage.setScene(std::make_shared<const Scene>(m.scene));
    Canvas       g;
    Stage::Shown shown;
    const auto   now = m.scene.madeMs + static_cast<std::int64_t>(m.t * 1000);
    CHECK(stage.draw(g, renderer().beginGlyphs(), now, m.t, shown));

    const Canvas              bare = check::withoutLetters(g);
    std::vector<std::uint8_t> behind;
    CHECK(renderer().renderToPixels(
        {bare, shown.style, shown.look->background, m.t, m.W, m.H, 0, 0, shown.look->shaders}, behind));
    if (behind.size() != static_cast<std::size_t>(m.W) * static_cast<std::size_t>(m.H) * 4)
        return;

    float       headers = 21, titles = 21;
    std::size_t withHeader = 0;
    const auto  all        = check::contrastOf(g, shown.style, behind, m.W, m.H, static_cast<float>(m.H) / 1300);
    for (const check::TextContrast& c : all) {
        withHeader += c.header;
        (c.header ? headers : titles) = std::min(c.header ? headers : titles, c.worst);
        CHECK_NOTE(c.worst >= (c.header ? kHeaders : kTitles),
                   std::string(m.name) + ": " + (c.header ? "header" : "title") + " at " + std::to_string(static_cast<int>(c.x)) +
                       ", " + std::to_string(static_cast<int>(c.y)) + " stands at " + std::to_string(c.worst));
    }
    // Or a measure that finds no text would pass.
    std::size_t there = 0;
    for (const Session& s : m.scene.sessions)
        there += !s.life.goneMs;
    CHECK_NOTE(withHeader == there, std::string(m.name) + ": " + std::to_string(withHeader) + " headers");
    CHECK_NOTE(all.size() > 2 * there, std::string(m.name) + ": " + std::to_string(all.size()) + " texts");
    std::printf("  %-8s %3zu texts, the worst header %.1f, the worst title %.1f\n", m.name, all.size(), headers, titles);
}

} // namespace

// The measure itself: ink on dark, the same ink on light, and with a thin light line
// through one letter only.
TEST(theMeasureSeesWhatIsBehind)
{
    const auto worst = [](float light, bool line) {
        Canvas g;
        Style  style;
        style.vignette = style.bloom = 0;
        g.begin(renderer().beginGlyphs(), 1, style.dist);
        g.quad({-200, -100, 0}, {400, 0, 0}, {0, 200, 0}, {light, light, light}, 1, 1, 1, 1, 1);
        if (line)
            g.quad({-20, -100, 0}, {5, 0, 0}, {0, 200, 0}, {.6f, .6f, .6f}, 1, 1, 1, 1, 1);
        const std::size_t from = g.inst.size();
        g.text(Font::Body, 20, {-90, 6, 0}, {1, 0, 0}, {0, 1, 0}, Col{.6f, .6f, .6f, 1}, TextMaker::make("MMMMMMMMMM"));
        g.claim({0, 0, 0}, {1, 0, 0}, {0, 1, 0}, 195, 20);
        g.overlay(from);
        std::vector<std::uint8_t> behind;
        CHECK(renderer().renderToPixels({check::withoutLetters(g), style, {}, 0, 400, 200, 0, 0}, behind));
        const auto all = check::contrastOf(g, style, behind, 400, 200, 1);
        CHECK(all.size() == 1 && all[0].letters == 10);
        return all.empty() ? 0.f : all[0].worst;
    };
    const float dark = worst(0, false), light = worst(.6f, false), crossed = worst(0, true);
    CHECK_NOTE(dark > 10, std::to_string(dark));
    CHECK_NOTE(light < 1.2f, std::to_string(light));
    CHECK_NOTE(crossed < 2, std::to_string(crossed));
}

TEST(allTextCanBeRead)
{
    const auto now = check::kSceneNow;
    Scene      message = check::readyFor(check::kinds(0, kNodeKinds, 2), EventKind::MessageLands, 0);
    message            = check::withEvent(std::move(message), EventKind::MessageLands, now, 0);
    const Scene busy   = check::burst(check::madeUp(14));
    // The six pictures by which the look was judged.
    checkText({"quiet", check::madeUp(1), 2940, 1848, 0});
    checkText({"normal", check::madeUp(5), 2940, 1848, 0});
    checkText({"busy", busy, 2940, 1848, 0});
    checkText({"small", busy, 1920, 1080, 0});
    checkText({"message", message, 2940, 1848, .35});
    checkText({"waiting", check::withEvent(check::madeUp(5), EventKind::SessionWaits, now - 500, 0), 2940, 1848, 0});
    // And others, so that it does not hold for those alone.
    checkText({"nine", check::burst(check::madeUp(9)), 1920, 1080, 1});
    checkText({"later", check::madeUp(5), 1920, 1080, 30});
}
