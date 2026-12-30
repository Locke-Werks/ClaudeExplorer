// Solid matter on the software rasterizer, the check that no solid stands before text,
// and the ways that messages take around it.
#include "check.h"

#include "draw/kit.h"
#include "render/fonts.h"
#include "render/renderer.h"
#include "scene/text_maker.h"

#include <windows.h>

#include <d3d11.h>
#include <d3d11sdklayers.h>
#include <wrl/client.h>

#include <cmath>

using Microsoft::WRL::ComPtr;
using namespace cx::wet;

namespace {

ComPtr<ID3D11InfoQueue> gMessages;

Renderer& renderer()
{
    static const std::unique_ptr<Renderer> r = [] {
        const std::shared_ptr<Fonts> fonts = Fonts::load();
        auto made = Renderer::create(fonts, nullptr, Renderer::Kind::Software, true);
        if (made)
            made->device()->QueryInterface(IID_PPV_ARGS(&gMessages));
        else
            made = Renderer::create(fonts, nullptr, Renderer::Kind::Software);
        if (!made) {
            std::printf("no device\n");
            std::exit(1);
        }
        return made;
    }();
    return *r;
}

void checkQuiet()
{
    CHECK(!renderer().lost());
    if (!gMessages)
        return;
    for (UINT64 i = 0; i < gMessages->GetNumStoredMessages(); ++i) {
        SIZE_T size = 0;
        gMessages->GetMessage(i, nullptr, &size);
        std::vector<char> bytes(size);
        auto*             m = reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
        if (SUCCEEDED(gMessages->GetMessage(i, m, &size)) && m->Severity != D3D11_MESSAGE_SEVERITY_INFO &&
            m->Severity != D3D11_MESSAGE_SEVERITY_MESSAGE)
            cx::check::fail(__FILE__, __LINE__, std::string("debug layer: ") + m->pDescription);
    }
    gMessages->ClearStoredMessages();
}

constexpr int kW = 400, kH = 300;

struct Shot {
    std::vector<std::uint8_t> px;

    double mean(float x0, float y0, float x1, float y1, int channel = 1) const
    {
        double s = 0;
        int    n = 0;
        for (int y = static_cast<int>(y0) + kH / 2; y < static_cast<int>(y1) + kH / 2; ++y)
            for (int x = static_cast<int>(x0) + kW / 2; x < static_cast<int>(x1) + kW / 2; ++x, ++n)
                s += px[(static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4 +
                        static_cast<std::size_t>(channel)];
        return s / std::max(n, 1);
    }
};

Shot shoot(const Canvas& g)
{
    Style s;
    s.bloom = s.aberration = s.vignette = 0;
    Shot out;
    CHECK(renderer().renderToPixels({g, s, {}, 0, kW, kH, 0, 0}, out.px));
    out.px.resize(static_cast<std::size_t>(kW) * kH * 4);
    return out;
}

void begin(Canvas& g)
{
    g.begin(renderer().beginGlyphs(), 1, 2600);
    g.solids.use();
    g.solids.studio.shadowSize = 1024;
    g.solids.studio.centre     = {};
    g.solids.studio.radius     = 400;
    g.solids.studio.ao         = 0;
}

Mat matte(float v)
{
    Mat m;
    m.color = {v, v, v, 1};
    m.rough = .9f;
    return m;
}

const Text kWord = TextMaker::make("Hamburg");

void word(Canvas& g, V3 at) { g.text(Font::Head, 24, at, kX, kY, {1, 1, 1}, kWord); }

} // namespace

TEST(shapesAreLitAndLandWhereTheyShould)
{
    Canvas g;
    begin(g);
    g.solids.box({-100, 0, 0}, {}, 40, 30, 10, 2, matte(.6f));
    g.solids.ball({0, 0, 0}, 30, matte(.6f), true);
    g.solids.mesh(g.solids.keep(1, 1,
                                [](Form& f) {
                                    f.sheet(4, 4, [](float u, float v) { return V3{u * 2 - 1, v * 2 - 1, 0}; });
                                }),
                  {100, 0, 0}, {}, {30, 30, 1}, matte(.6f));
    const Shot s = shoot(g);
    CHECK(s.mean(-130, -20, -70, 20) > 40);
    CHECK(s.mean(-10, -10, 10, 10) > 20);
    CHECK(s.mean(80, -20, 120, 20) > 20);
    CHECK(s.mean(-55, -100, -40, -60) < 3);
    checkQuiet();
}

TEST(solidsThrowShadows)
{
    const auto floor = [](float shadow) {
        Canvas g;
        begin(g);
        g.solids.studio.shadow = shadow;
        g.solids.studio.sun    = {-.5f, 0, -.8f};
        g.solids.box({0, 0, 60}, {}, 180, 120, 5, 1, matte(.6f));
        g.solids.box({-60, 0, 0}, {}, 20, 60, 5, 1, matte(.6f));
        return shoot(g);
    };
    const Shot with = floor(1), without = floor(0);
    // The light comes from the left, so the shadow of the plate lies right of it.
    CHECK(with.mean(-30, -20, -15, 20) < without.mean(-30, -20, -15, 20) * .85);
    CHECK(std::fabs(with.mean(100, -20, 150, 20) - without.mean(100, -20, 150, 20)) < 4);
    checkQuiet();
}

TEST(solidsHideTextBehindThemOnly)
{
    const auto shot = [](float z, bool above) {
        Canvas g;
        begin(g);
        g.solids.box({0, 0, 0}, {}, 90, 30, 10, 1, matte(.02f));
        word(g, {-50, 8, z});
        if (above)
            g.overlay(0);
        return shoot(g).mean(-50, -12, 50, 12);
    };
    const double before = shot(-20, false), behind = shot(60, false), above = shot(60, true);
    CHECK_NOTE(before > behind + 10, std::to_string(before) + " " + std::to_string(behind));
    CHECK_NOTE(above > behind + 10, std::to_string(above));
    checkQuiet();
}

TEST(glassIsSeenThrough)
{
    Canvas g;
    begin(g);
    word(g, {-50, 8, 60});
    g.solids.glassAt = g.inst.size();
    Mat m;
    m.color = {.9f, .9f, .9f, 0};
    m.rough = .05f;
    g.solids.glassBox({0, 0, 0}, {}, 90, 30, 10, 4, m);
    CHECK(shoot(g).mean(-50, -12, 50, 12) > 10);
    checkQuiet();
}

TEST(aLookWithoutSolidsAfterOneWithIsAsBefore)
{
    Canvas flat;
    flat.begin(renderer().beginGlyphs(), 1, 2600);
    word(flat, {-50, 8, 0});
    const Shot a = shoot(flat);
    Canvas     g;
    begin(g);
    g.solids.box({}, {}, 100, 100, 10, 1, matte(.5f));
    shoot(g);
    CHECK(shoot(flat).px == a.px);
    checkQuiet();
}

TEST(aSolidBeforeTextIsFound)
{
    const auto problems = [](auto put) {
        Canvas g;
        begin(g);
        g.claim({}, kX, kY, 60, 10);
        put(g);
        return checkClaims(g, Style{}, 1920, 1080, 1).problems.size();
    };
    const auto sheet = [](float z) {
        return [z](Canvas& g) {
            g.solids.sheet(3, 3, matte(.5f), [z](float u, float v) { return V3{u * 80 - 40, v * 80 - 40, z}; });
        };
    };
    const std::size_t none = problems([](Canvas&) {});
    CHECK(problems([](Canvas& g) { g.solids.box({0, 0, 20}, {}, 90, 40, 10, 1, matte(.5f)); }) == none);
    CHECK(problems([](Canvas& g) { g.solids.box({0, 0, -30}, {}, 20, 40, 10, 1, matte(.5f)); }) > none);
    CHECK(problems([](Canvas& g) { g.solids.ball({30, 0, -60}, 20, matte(.5f)); }) > none);
    CHECK(problems([](Canvas& g) { g.solids.ball({200, 0, -60}, 20, matte(.5f)); }) == none);
    CHECK(problems(sheet(-20)) > none);
    CHECK(problems(sheet(20)) == none);
    // Seen through a ring there is text.
    CHECK(problems([](Canvas& g) {
              g.solids.torus({0, 0, -20}, {kX, V3{0, 0, 1}, kY}, 150, 6, matte(.5f));
          }) == none);
    CHECK(problems([](Canvas& g) { g.solids.glassBox({0, 0, -30}, {}, 90, 40, 5, 1, matte(.9f)); }) == none);
}

TEST(waysGoAroundText)
{
    std::vector<Block> all;
    for (int i = 0; i < 24; ++i)
        all.push_back({static_cast<float>(i % 6) * 300 - 750, static_cast<float>(i / 6) * 200 - 300, 110, 60});
    const auto touches = [&](const Way& w, std::size_t a, std::size_t b) {
        for (int k = 0; k <= 400; ++k) {
            const V3 p = w.at(static_cast<float>(k) / 400);
            for (std::size_t i = 0; i < all.size(); ++i)
                if (i != a && i != b && std::fabs(p.x - all[i].x) < all[i].hw + 5 &&
                    std::fabs(p.y - all[i].y) < all[i].hh + 5)
                    return true;
        }
        return false;
    };
    for (std::size_t a = 0; a < all.size(); ++a)
        for (std::size_t b = 0; b < all.size(); ++b) {
            if (a == b)
                continue;
            std::vector<Block> others;
            for (std::size_t i = 0; i < all.size(); ++i)
                if (i != a && i != b)
                    others.push_back(all[i]);
            const V3  from{all[a].x, all[a].y, 0}, to{all[b].x, all[b].y, 50};
            const Way w = wayAround(others, from, to, 12, 24);
            CHECK(len(w.at(0) - from) < 1 && len(w.at(1) - to) < 1);
            CHECK_NOTE(!touches(w, a, b), std::to_string(a) + " to " + std::to_string(b));
        }
    // Where nothing is free there is a way all the same.
    const Block wall{0, 0, 400, 1e5f};
    CHECK(wayAround({&wall, 1}, {-500, 0, 0}, {500, 0, 0}, 10, 20).length >= 999);
}
