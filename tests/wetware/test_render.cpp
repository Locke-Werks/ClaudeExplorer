// The renderer on the software rasterizer: what is drawn lands where it should, with
// the light it should have, and nothing breaks it.
//
// Two tests do something only when asked, with a variable in the environment:
//   WETWARE_PICTURES=<folder>   writes pictures to look at
//   WETWARE_MEASURE=1           times a full picture on the graphics card, or with
//                               =software on the software rasterizer
#include "check.h"

#include "draw/canvas.h"
#include "render/atlas.h"
#include "render/fonts.h"
#include "render/renderer.h"
#include "scene/text_maker.h"

#include <windows.h>

#include <d3d11.h>
#include <d3d11sdklayers.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>
#include <thread>

using Microsoft::WRL::ComPtr;
using namespace cx::wet;

namespace {

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kInf = std::numeric_limits<float>::infinity();

std::shared_ptr<Fonts> fonts()
{
    static const std::shared_ptr<Fonts> f = Fonts::load();
    return f;
}

ComPtr<ID3D11InfoQueue> gMessages;

// One device for all tests, with the debug layer where there is one.
Renderer& renderer()
{
    static const std::unique_ptr<Renderer> r = [] {
        auto made = Renderer::create(fonts(), nullptr, Renderer::Kind::Software, true);
        if (made)
            made->device()->QueryInterface(IID_PPV_ARGS(&gMessages));
        else
            made = Renderer::create(fonts(), nullptr, Renderer::Kind::Software);
        if (!made) {
            std::printf("no device\n");
            std::exit(1);
        }
        return made;
    }();
    return *r;
}

// Nothing the debug layer has to say. Call it at the end of a test.
void checkQuiet()
{
    if (!gMessages)
        return;
    for (UINT64 i = 0; i < gMessages->GetNumStoredMessages(); ++i) {
        SIZE_T size = 0;
        gMessages->GetMessage(i, nullptr, &size);
        std::vector<char> bytes(size);
        auto*             m = reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
        if (SUCCEEDED(gMessages->GetMessage(i, m, &size)) &&
            m->Severity != D3D11_MESSAGE_SEVERITY_INFO &&
            m->Severity != D3D11_MESSAGE_SEVERITY_MESSAGE)
            cx::check::fail(__FILE__, __LINE__, std::string("debug layer: ") + m->pDescription);
    }
    gMessages->ClearStoredMessages();
}

// Nothing but what is drawn: no haze, bloom or lens.
Style plain()
{
    Style s;
    s.bloom = s.aberration = s.vignette = 0;
    return s;
}

struct Shot {
    int                       w = 0, h = 0;
    std::vector<std::uint8_t> px;

    // From the middle, as the canvas counts.
    int at(float x, float y, int channel = 1) const
    {
        const int ix = static_cast<int>(std::floor(x + w / 2.f));
        const int iy = static_cast<int>(std::floor(y + h / 2.f));
        if (ix < 0 || iy < 0 || ix >= w || iy >= h)
            return -1;
        return px[(static_cast<std::size_t>(iy) * w + ix) * 4 + channel];
    }
    // The sum over a box, and where its middle is.
    double sum(float x0, float y0, float x1, float y1, float* cx = nullptr,
               float* cy = nullptr) const
    {
        double s = 0, sx = 0, sy = 0;
        for (float y = y0 + .5f; y < y1; ++y)
            for (float x = x0 + .5f; x < x1; ++x) {
                const double v = std::max(at(x, y), 0);
                s += v;
                sx += v * x;
                sy += v * y;
            }
        if (cx)
            *cx = static_cast<float>(sx / std::max(s, 1.0));
        if (cy)
            *cy = static_cast<float>(sy / std::max(s, 1.0));
        return s;
    }
    double all() const { return sum(-w / 2.f, -h / 2.f, w / 2.f, h / 2.f); }
};

struct Setup {
    Style  style = plain();
    double t     = 0;
    int    w = 400, h = 300;
    int    view = 0;
    float  dt   = 0;
};

Shot shoot(Renderer& r, const Canvas& g, const Setup& s = {})
{
    Shot out{s.w, s.h, {}};
    CHECK(r.renderToPixels({g, s.style, {}, s.t, s.w, s.h, s.view, s.dt}, out.px));
    CHECK(out.px.size() == static_cast<std::size_t>(s.w) * s.h * 4);
    out.px.resize(static_cast<std::size_t>(s.w) * s.h * 4);
    return out;
}
Shot shoot(const Canvas& g, const Setup& s = {}) { return shoot(renderer(), g, s); }

int biggestDifference(const Shot& a, const Shot& b)
{
    if (a.px.size() != b.px.size())
        return 255;
    int most = 0;
    for (std::size_t i = 0; i < a.px.size(); ++i)
        most = std::max(most, std::abs(int(a.px[i]) - int(b.px[i])));
    return most;
}

void begin(Canvas& g, float scale = 1) { g.begin(renderer().beginGlyphs(), scale, 2600); }

// Light on a target of floats, four numbers for each pixel.
std::vector<float> shootLinear(const Canvas& g, const Style& style, const Output& o, int w, int h)
{
    Renderer& r = renderer();
    CD3D11_TEXTURE2D_DESC desc(DXGI_FORMAT_R16G16B16A16_FLOAT, w, h, 1, 1,
                               D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11Texture2D>        target, back;
    ComPtr<ID3D11RenderTargetView> view;
    r.device()->CreateTexture2D(&desc, nullptr, &target);
    r.device()->CreateRenderTargetView(target.Get(), nullptr, &view);
    r.render({g, style, {}, 0, w, h}, o, view.Get());

    desc.BindFlags      = 0;
    desc.Usage          = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    r.device()->CreateTexture2D(&desc, nullptr, &back);
    r.context()->CopyResource(back.Get(), target.Get());

    std::vector<float>       out;
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(r.context()->Map(back.Get(), 0, D3D11_MAP_READ, 0, &m)))
        return std::vector<float>(static_cast<std::size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const auto* row = reinterpret_cast<const std::uint16_t*>(
            static_cast<const std::uint8_t*>(m.pData) + static_cast<std::size_t>(y) * m.RowPitch);
        for (int x = 0; x < w * 4; ++x) {
            const int e = row[x] >> 10 & 31, f = row[x] & 1023;
            const float v = e == 0    ? std::ldexp(static_cast<float>(f), -24)
                            : e == 31 ? (f ? kNaN : kInf)
                                      : std::ldexp(1 + f / 1024.f, e - 15);
            out.push_back(row[x] >> 15 ? -v : v);
        }
    }
    r.context()->Unmap(back.Get(), 0);
    return out;
}

// The tone curve of the pictures, as sRGB.
int curve(float x)
{
    x *= .9f;
    x = std::clamp(x * (2.51f * x + .03f) / (x * (2.43f * x + .59f) + .14f), 0.f, 1.f);
    x = x <= .0031308f ? x * 12.92f : 1.055f * std::pow(x, 1 / 2.4f) - .055f;
    return static_cast<int>(x * 255 + .5f);
}

void block(Canvas& g, V3 middle, float half, Col c)
{
    g.quad(middle - V3{half, half, 0}, {2 * half, 0, 0}, {0, 2 * half, 0}, c, 1, 1, 1, 1, 1);
}

} // namespace

TEST(shapesLandWhereTheyShould)
{
    Canvas g;
    begin(g);
    g.rect({-100, -60, 0}, kX, kY, 40, 20, 0, 2, {0, 1, 0}, .1f, 1);
    g.arc({100, -60, 0}, kX, kY, 30, 2, 0, kPi, {0, 1, 0});
    g.glow({-100, 60, 0}, 30, {0, 1, 0});
    g.line({60, 60, 0}, {140, 60, 0}, 6, 6, {0, 1, 0});
    block(g, {0, 0, 0}, 10, {0, .5f, 0});
    const Shot s = shoot(g);

    CHECK(s.at(-60.5f, -60) < 5 || s.at(-61.5f, -60) > 200);
    CHECK(s.at(-61, -60) > 200);                      // the border
    CHECK(s.at(-100, -60) > 40 && s.at(-100, -60) < 150);   // the inside
    CHECK(s.at(-55, -60) < 3);

    CHECK(s.at(130, -60) > 200);    // clockwise from the top: the right half
    CHECK(s.at(70, -60) < 3);
    CHECK(s.at(100, -60) < 3);

    CHECK(s.at(-100, 60) > 200);
    CHECK(s.at(-85, 60) < s.at(-95, 60));
    CHECK(s.at(-65, 60) < 3);

    CHECK(s.at(100, 60) > 200 && s.at(100, 62) > 200);
    CHECK(s.at(100, 66) < 3 && s.at(50, 60) < 3 && s.at(150, 60) < 3);

    CHECK_NOTE(std::abs(s.at(0, 0) - curve(.5f)) <= 1, std::to_string(s.at(0, 0)));
    CHECK(s.at(0, 0, 0) <= 1 && s.at(0, 0, 2) <= 1 && s.at(0, 0, 3) == 255);
    checkQuiet();
}

TEST(laterThingsHideEarlierOnes)
{
    Canvas g;
    begin(g);
    block(g, {}, 50, {1, 1, 1});
    g.rect({}, kX, kY, 20, 20, 0, 0, {0, 0, 0}, 0, 1);
    const Shot s = shoot(g);
    CHECK(s.at(0, 0) < 3);
    CHECK(s.at(40, 0) > 200);
}

TEST(dashesRunEvenlyAroundTheOutline)
{
    Canvas g;
    begin(g);
    // 4 * (60 + 40) = 400 around, so 20 periods of 20.
    g.dashedRect({}, kX, kY, 60, 40, 3, {0, 2, 0}, 0, 0, 20);
    const Shot s = shoot(g);

    const auto changes = [&](float x0, float y0, float dx, float dy, int n) {
        int  c  = 0;
        bool on = s.at(x0, y0) > 128;
        for (int i = 1; i < n; ++i) {
            const bool now = s.at(x0 + dx * i, y0 + dy * i) > 128;
            c += now != on;
            on = now;
        }
        return c;
    };
    // The top is 120 long, six periods: it starts lit at the corner.
    CHECK(s.at(-55, -39) > 128 && s.at(-45, -39) < 100);
    CHECK(changes(-58, -38.5f, 1, 0, 114) == 11);
    CHECK(changes(-58, 38.5f, 1, 0, 114) == 11);
    CHECK(changes(58.5f, -37, 0, 1, 74) == 7);

    begin(g);
    g.dashedRect({}, kX, kY, 60, 40, 3, {0, 2, 0}, 0, 0, 20, .5f);
    const Shot moved = shoot(g);
    CHECK(moved.at(-55, -39) < 100 && moved.at(-45, -39) > 128);
}

TEST(theCameraIsTheOneOfTheCollisionCheck)
{
    Setup s;
    s.style.camX = 30, s.style.camY = -20, s.style.camZ = 200, s.style.roll = .2f;
    s.style.pitch = .3f, s.style.yaw = -.25f, s.style.dist = 1000, s.style.ox = 12;
    s.style.fogLen = 1e6f;
    const V3 p{70, 40, 150};

    // Written out as in draw/check_claims.cpp.
    V3 q{p.x - 30, p.y + 20, p.z - 200};
    q             = {q.x * std::cos(-.25f) + q.z * std::sin(-.25f), q.y,
                     -q.x * std::sin(-.25f) + q.z * std::cos(-.25f)};
    q             = {q.x, q.y * std::cos(.3f) - q.z * std::sin(.3f),
                     q.y * std::sin(.3f) + q.z * std::cos(.3f)};
    q             = {q.x * std::cos(.2f) - q.y * std::sin(.2f),
                     q.x * std::sin(.2f) + q.y * std::cos(.2f), q.z};
    const float k = 1000 / (1000 + q.z);

    Canvas g;
    begin(g);
    block(g, p, 6, {0, 2, 0});
    float      x = 0, y = 0;
    const Shot shot = shoot(g, s);
    CHECK(shot.sum(-200, -150, 200, 150, &x, &y) > 1000);
    CHECK_NOTE(std::fabs(x - (q.x * k + 12)) < 1.f && std::fabs(y - q.y * k) < 1.f,
               std::to_string(x) + " " + std::to_string(y));
}

TEST(textIsDrawnAtItsPlace)
{
    const Text word = TextMaker::make("Hamburg");
    for (const Font f : {Font::Mono, Font::Head, Font::Body}) {
        Canvas g;
        begin(g);
        const float w = g.text(f, 20, {-60, 10, 0}, kX, kY, {1, 1, 1}, word);
        CHECK(w > 50 && w < 120);
        CHECK(g.inst.size() == 7);
        const Shot s = shoot(g);
        CHECK(s.sum(-60, -10, -60 + w, 16) > 20000);
        CHECK(s.all() - s.sum(-62, -10, -58 + w, 16) < 50);
        // The stem of the H: dark, bright, dark.
        int most = 0;
        for (float x = -60; x < -50; ++x)
            most = std::max(most, s.at(x, 3));
        CHECK(most > 180);
    }
    checkQuiet();
}

TEST(pinnedTextIgnoresTheCamera)
{
    const Text word = TextMaker::make("still");
    Canvas     g;
    begin(g);
    g.text(Font::Mono, 18, {-40, 0, 0}, kX, kY, {1, 1, 1}, word);
    g.pin(0);
    const Shot a = shoot(g);
    Setup      s;
    s.style.camX = 80, s.style.pitch = .4f, s.style.roll = .3f;
    CHECK(a.all() > 5000);
    CHECK(biggestDifference(a, shoot(g, s)) == 0);
}

TEST(charactersFromOtherFonts)
{
    const auto  f    = fonts();
    const float cell = f->advance(Font::Mono, U'M');
    const auto  is   = [&](char32_t c, float cells) {
        return std::fabs(f->advance(Font::Mono, c) - cells * cell) < 1e-4f;
    };
    CHECK(cell > .4f && cell < .7f);
    CHECK(is(U'i', 1) && is(U'\u2026', 1) && is(U'\u2500', 1));
    CHECK(is(U'\u4E2D', 2) && is(U'\uAC00', 2) && is(U'\U0001F600', 2));
    CHECK(is(U'\n', 0) && is(U'\u200D', 0) && is(U'\uFE0F', 0) && is(U'\u0301', 0));
    CHECK(f->advance(Font::Body, U'\u4E2D') > .8f);
    CHECK(f->advance(Font::Head, 0x7FFFFFFF) >= 0 && f->advance(Font::Head, 0xD800) >= 0);

    Canvas g;
    begin(g);
    g.text(Font::Mono, 30, {-60, 10, 0}, kX, kY, {1, 1, 1},
           TextMaker::make("\xE4\xB8\xAD\xF0\x9F\x98\x80"));
    CHECK(g.inst.size() == 2);
    const Shot s = shoot(g);
    CHECK(s.sum(-60, -30, -60 + 2 * cell * 30, 20) > 5000);
    CHECK(s.sum(-60 + 2 * cell * 30, -30, -60 + 4 * cell * 30, 20) > 5000);
}

TEST(metricsFromManyThreads)
{
    const auto               f = Fonts::load();
    std::vector<std::thread> all;
    std::vector<float>       sums(8);
    for (std::size_t i = 0; i < sums.size(); ++i)
        all.emplace_back([&, i] {
            for (char32_t c = 0x3000; c < 0x3200; ++c)
                sums[i] += f->advance(Font::Mono, c);
        });
    for (auto& t : all)
        t.join();
    for (const float s : sums)
        CHECK(s > 0 && s == sums[0]);
}

TEST(aFullAtlasStartsOver)
{
    Renderer& r = renderer();
    Atlas     a;
    CHECK(a.init(r.device(), r.context(), std::dynamic_pointer_cast<FontSet>(fonts())));
    a.setHeight(64);
    a.beginFrame();
    GlyphBox box;
    CHECK(a.find(Font::Mono, U'a', 14, box));
    const GlyphBox before = box;
    CHECK(a.find(Font::Mono, U'a', 14, box) && box.u0 == before.u0);
    CHECK(!a.find(Font::Mono, U' ', 14, box));
    int found = 0, asked = 0;
    for (float px = 13; px < 24; ++px)
        for (char32_t c = U'!'; c < 0x7F; ++c, ++asked)
            found += a.find(Font::Mono, c, px, box);
    // There was not room for all, and for some another size stood in.
    CHECK(found > asked / 2 && a.glyphs() < asked);
    // No room for this size of it, so another one stands in.
    CHECK(a.find(Font::Mono, U'!', 23, box));
    CHECK(a.restarts() == 0);
    for (int i = 0; i < 200; ++i)
        a.beginFrame();
    CHECK(a.restarts() == 1 && a.glyphs() == 0);
    CHECK(a.find(Font::Mono, U'~', 23, box));
    checkQuiet();
}

TEST(hdrIsTheSamePictureWithBrighterHighlights)
{
    Canvas g;
    begin(g);
    block(g, {-60, 0, 0}, 10, {.2f, .4f, .1f});
    block(g, {-20, 0, 0}, 10, {1, 1, 1});
    block(g, {20, 0, 0}, 10, {12, 12, 12});
    block(g, {60, 0, 0}, 10, {30, .3f, .3f});

    const int  w = 200, h = 60;
    const auto sdr  = shootLinear(g, plain(), {}, w, h);
    const auto hdr  = shootLinear(g, plain(), {true, 240, 3, 1}, w, h);
    const auto half = shootLinear(g, plain(), {false, 80, 3, .5f}, w, h);
    const auto dark = shootLinear(g, plain(), {true, 240, 3, 0}, w, h);
    const auto at   = [&](const std::vector<float>& v, int x, int c) {
        return v[(static_cast<std::size_t>(h / 2) * w + w / 2 + x) * 4 + c];
    };
    for (const int x : {-60, -20})
        for (int c = 0; c < 3; ++c)
            CHECK(std::fabs(at(hdr, x, c) / 3 - at(sdr, x, c)) < .01f);
    CHECK(at(sdr, 20, 0) > .98f && at(sdr, 20, 0) <= 1.f);
    CHECK(at(hdr, 20, 0) / 3 > 1.4f && at(hdr, 20, 0) / 3 <= 3.f);
    CHECK(at(hdr, 60, 0) / 3 > 2 && at(hdr, 60, 0) / 3 <= 3.f);
    // The same color: the other channels rise by as much.
    CHECK(std::fabs(at(hdr, 60, 1) / at(hdr, 60, 0) - at(sdr, 60, 1) / at(sdr, 60, 0)) < .01f);
    CHECK(std::fabs(at(half, -20, 0) - at(sdr, -20, 0) / 2) < .01f);
    CHECK(*std::max_element(dark.begin(), dark.end()) == 1.f);   // only alpha
    CHECK(at(dark, 20, 0) == 0);

    // And the 8 bit picture is this one, encoded.
    const Shot s = shoot(g, {.w = w, .h = h});
    CHECK(std::abs(s.at(-59.5f, .5f) - curve(.4f)) <= 1);
    checkQuiet();
}

TEST(reducedLooksAlmostTheSame)
{
    Canvas g;
    begin(g);
    g.lights.push_back({{0, 0, 0}, 150, {.3f, .3f, .3f}});
    block(g, {-60, 0, 0}, 20, {4, 4, 4});
    Emitter e;
    e.at = {80, 0, 0}, e.spreadX = {30, 0, 0}, e.spreadY = {0, 30, 0};
    e.count = 200, e.life = 5, e.age = 1, e.size = e.sizeEnd = 3;
    e.color = e.colorEnd = {1, 1, 1};
    g.emit(e);

    Setup s;
    s.style.haze0 = {.02f, .02f, .02f};
    s.style.bloom = .6f;
    const Shot a  = shoot(g, s);
    for (const Detail detail : {Detail::Lean, Detail::SmallBloom}) {
        renderer().setDetail(detail);
        const Shot   b    = shoot(g, s);
        const double left = b.sum(-200, -150, 20, 150) / a.sum(-200, -150, 20, 150);
        CHECK_NOTE(left > .9 && left < 1.1, std::to_string(left));
        // The haze has a part in both.
        const double dots = b.sum(45, -40, 120, 40) / a.sum(45, -40, 120, 40);
        CHECK_NOTE(dots < .95, std::to_string(dots));
    }
    renderer().setDetail(Detail::Full);
    CHECK(biggestDifference(a, shoot(g, s)) == 0);
    checkQuiet();
}

TEST(warmingUpLeavesNothingBehind)
{
    Canvas g;
    begin(g);
    block(g, {}, 20, {4, 4, 4});
    g.trail(0);
    Setup s;
    s.style.trail   = .9f;
    const Shot   a  = shoot(g, s);
    const Picture p{g, s.style, {}, 0, 400, 300, 0, .1f};
    renderer().warmUp({&p, 1}, {});
    PassTimes times;
    CHECK(!renderer().nextTimes(times));
    CHECK(!renderer().lost());

    // The trails of it are gone, though this picture would take them over.
    Canvas empty;
    begin(empty);
    s.dt = .1f;
    const Shot b = shoot(empty, s);
    CHECK(b.sum(-30, -30, 30, 30) <= shoot(empty, {}).sum(-30, -30, 30, 30) + 1);
    CHECK(a.sum(-30, -30, 30, 30) > b.sum(-30, -30, 30, 30));
    checkQuiet();
}

TEST(eachPictureIsTimedOnce)
{
    Canvas g;
    begin(g);
    block(g, {}, 20, {1, 1, 1});
    PassTimes p;
    while (renderer().nextTimes(p)) {
    }
    for (int i = 0; i < 5; ++i)
        shoot(g);
    int count = 0;
    while (renderer().nextTimes(p))
        ++count;
    CHECK_NOTE(count >= 1 && count <= 11, std::to_string(count));   // six may be from before
}

TEST(sizesTakeTurns)
{
    Canvas g;
    begin(g);
    block(g, {}, 20, {3, 1, 2});
    Setup large, little;
    large.style.bloom = little.style.bloom = .6f;
    little.w = 150, little.h = 90;
    little.view   = 1;
    const Shot a = shoot(g, large), b = shoot(g, little);
    for (int i = 0; i < 5; ++i) {
        CHECK(biggestDifference(a, shoot(g, large)) == 0);
        CHECK(biggestDifference(b, shoot(g, little)) == 0);
    }
    checkQuiet();
}

TEST(brokenInputBreaksNothing)
{
    Canvas none;
    begin(none);
    CHECK(shoot(none).all() == 0);
    shoot(none, {.w = 1, .h = 1});
    shoot(none, {.w = 3000, .h = 1});

    Canvas g;
    begin(g);
    g.rect({kNaN, 0, 0}, kX, kY, 40, 20, 4, 2, {1, 1, 1}, 1, 1);
    g.line({0, 0, kInf}, {10, kNaN, 0}, 2, 2, {1, 1, 1});
    g.glow({0, 0, 0}, 40, {kNaN, kInf, 1});
    g.arc({0, 0, -1e30f}, kX, kY, 1e30f, 1, 0, 1, {1, 1, 1});
    g.line({}, {}, 0, 0, {1, 1, 1});
    g.lights.push_back({{kNaN, 0, 0}, 0, {kInf, 0, 0}});
    g.lights.push_back({{0, 0, 0}, 0, {0, 0, 0}});
    g.trails = g.inst;
    Emitter e;
    e.count = 50, e.at = {kNaN, 0, 0}, e.color = {1, 1, 1};
    g.bursts.push_back({e, 99});
    e.at = {}, e.life = kNaN;
    g.bursts.push_back({e, 0});
    e.life = 1, e.velocity = {kInf, 0, 0}, e.count = -4;
    g.bursts.push_back({e, 0});
    Shock q;
    q.power = kNaN;
    g.shocks.push_back(q);
    q       = {};
    q.width = 0;
    g.shocks.push_back(q);
    block(g, {-100, 0, 0}, 10, {0, .5f, 0});

    Setup s;
    s.style.bloom  = .6f;
    s.style.trail  = .5f;
    s.style.shafts = 1;
    s.style.dof    = .01f;
    s.dt           = .1f;
    s.t            = kNaN;
    shoot(g, s);
    const Shot shot = shoot(g, s);
    CHECK(shot.at(-100, 0) > 100);
    CHECK(shot.at(150, 100) < 30);

    s.style.pitch = kNaN, s.style.dist = 0, s.style.fogLen = 0, s.style.trailZoom = -5;
    shoot(g, s);

    // And the next picture shows nothing of it.
    CHECK(shoot(none).all() == 0);
    CHECK(!renderer().lost());
    Shot dead;
    CHECK(!renderer().renderToPixels({none, s.style, {}, 0, 0, 10}, dead.px));
    CHECK(!renderer().renderToPixels({none, s.style, {}, 0, 100000, 10}, dead.px));

    // A background that is no shader gives the haze.
    const std::vector<std::uint8_t> junk(100, 7);
    CHECK(renderer().renderToPixels({none, s.style, junk, 0, 50, 50}, dead.px));
    if (gMessages)
        gMessages->ClearStoredMessages();   // it says what it thinks of the junk
}

TEST(particlesFollowTheirRules)
{
    Emitter e;
    e.at = {-50, 0, 0};
    e.count = 300, e.life = 4, e.vary = 0, e.age = 1;
    e.velocity = {60, 0, 0};
    e.ball     = 10;
    e.size = e.sizeEnd = 4;
    e.color = e.colorEnd = {.1f, .1f, .1f};
    e.seed               = 77;

    const auto shot = [](const Emitter& q, double t = 0) {
        Canvas g;
        begin(g);
        g.emit(q);
        Setup s;
        s.t = t;
        return shoot(g, s);
    };
    float      x = 0, y = 0;
    const Shot a = shot(e);
    CHECK(a.sum(-200, -150, 200, 150, &x, &y) > 3000);
    CHECK_NOTE(std::fabs(x - 10) < 3 && std::fabs(y) < 3, std::to_string(x));
    CHECK(biggestDifference(a, shot(e, 5)) == 0);   // its age counts, not the clock
    e.seed = 78;
    CHECK(biggestDifference(a, shot(e)) > 20);

    e.age = 2;
    shot(e).sum(-200, -150, 200, 150, &x, &y);
    CHECK_NOTE(std::fabs(x - 70) < 3, std::to_string(x));
    e.age = 4.5f;
    CHECK(shot(e).all() == 0);

    // Half a turn around the middle of the emitter.
    Emitter turn = e;
    turn.velocity = {}, turn.ball = 0, turn.age = 1, turn.swirl = .5f, turn.at = {};
    turn.spreadX = {}, turn.outward = 0;
    turn.gravity = {80, 0, 0};
    shot(turn).sum(-200, -150, 200, 150, &x, &y);
    CHECK_NOTE(std::fabs(x + 40) < 2, std::to_string(x));

    // They end at the target.
    Emitter to = e;
    to.age = 3.4f, to.pull = 1, to.target = {100, 50, 0}, to.wander = 20;
    const float u = 3.4f / 4;
    shot(to).sum(-200, -150, 200, 150, &x, &y);
    CHECK_NOTE(std::fabs(x - (154 + (100 - 154) * u * u)) < 12, std::to_string(x));

    // On a curve, spread evenly while it goes on.
    Emitter on;
    on.along = true, on.curve = {{-100, 0, 0}, {-33, 0, 0}, {33, 0, 0}, {100, 0, 0}};
    on.count = 400, on.life = 3, on.vary = 0, on.size = on.sizeEnd = 4;
    on.color = on.colorEnd = {.2f, .2f, .2f};
    const Shot   c  = shot(on, 12.3);
    const double l  = c.sum(-80, -10, 0, 10), rr = c.sum(0, -10, 80, 10);
    CHECK_NOTE(l > 3000 && std::fabs(l / rr - 1) < .15, std::to_string(l / rr));
    CHECK(c.sum(-200, 20, 200, 150) == 0);
    checkQuiet();
}

TEST(particlesDoNotJumpWhenTheClockStartsOver)
{
    Emitter e;
    e.spreadX = {100, 0, 0}, e.spreadY = {0, 80, 0}, e.velocity = {20, 5, 0};
    e.count = 200, e.life = 7, e.size = e.sizeEnd = 6, e.wander = 10;
    e.color = e.colorEnd = {1, 1, 1};
    Canvas g;
    begin(g);
    g.emit(e);
    const auto at = [&](double t) {
        Setup s;
        s.t = t;
        return shoot(g, s);
    };
    CHECK(biggestDifference(at(1023.999), at(1024.001)) < 12);
    CHECK(biggestDifference(at(1024 * 5000 + 3.5), at(3.5)) == 0);
}

TEST(particlesKeepTheirPlaceInTheOrder)
{
    Emitter e;
    e.spreadX = {60, 0, 0}, e.spreadY = {0, 60, 0};
    e.count = 2000, e.life = 5, e.age = 1, e.size = e.sizeEnd = 6;
    e.color = e.colorEnd = {1, 1, 1};
    Canvas g;
    begin(g);
    g.emit(e);
    g.rect({-30, 0, 0}, kX, kY, 20, 20, 0, 0, {}, 0, 1);
    const Shot under = shoot(g);
    CHECK(under.sum(-45, -15, -15, 15) < 100);
    CHECK(under.sum(15, -15, 45, 15) > 50000);

    begin(g);
    g.rect({-30, 0, 0}, kX, kY, 20, 20, 0, 0, {}, 0, 1);
    g.emit(e);
    CHECK(shoot(g).sum(-45, -15, -15, 15) > 50000);
}

TEST(litDustNeedsALight)
{
    Emitter e;
    e.spreadX = {150, 0, 0}, e.spreadY = {0, 100, 0};
    e.count = 4000, e.life = 5, e.age = 1, e.size = e.sizeEnd = 4;
    e.color = e.colorEnd = {1, 1, 1};
    e.lit                = true;
    Canvas g;
    begin(g);
    g.emit(e);
    CHECK(shoot(g).all() == 0);

    g.lights.push_back({{-100, 0, 0}, 60, {1, 1, 1}});
    Setup s;
    s.style.density   = 0;   // only the dust
    const Shot   shot = shoot(g, s);
    const double near_ = shot.sum(-130, -30, -70, 30), away = shot.sum(70, -30, 130, 30);
    CHECK_NOTE(near_ > 20000 && near_ > away * 4, std::to_string(near_ / std::max(away, 1.0)));
    checkQuiet();
}

TEST(hazeIsBlackWhereThereIsNone)
{
    Canvas g;
    begin(g);
    Setup s;
    s.w = 735, s.h = 462;
    CHECK(shoot(g, s).all() == 0);

    s.style.haze0 = {.03f, .03f, .03f};
    const Shot own   = shoot(g, s);
    int        black = 0, lit = 0;
    for (std::size_t i = 1; i < own.px.size(); i += 4) {
        black += own.px[i] <= 1;
        lit += own.px[i] > 12;
    }
    const auto all = static_cast<int>(own.px.size() / 4);
    CHECK_NOTE(black > all / 50 && lit > all / 10,
               std::to_string(black * 100.0 / all) + "% black, " + std::to_string(lit * 100.0 / all));

    s.style.haze0 = {};
    g.lights.push_back({{-150, 0, 0}, 80, {.6f, .6f, .6f}});
    const Shot light = shoot(g, s);
    CHECK(light.sum(-250, -100, -50, 100) > 3 * light.sum(100, -100, 300, 100));

    // The camera moves the light in front of the haze.
    s.style.camX = 100;
    CHECK(biggestDifference(light, shoot(g, s)) > 5);
    checkQuiet();
}

TEST(shaftsComeFromTheLights)
{
    Canvas g;
    begin(g);
    g.lights.push_back({{0, 0, 0}, 60, {1, 1, 1}});
    block(g, {30, 0, 0}, 12, {6, 6, 6});
    Setup s;
    s.style.density = 0;
    const Shot off  = shoot(g, s);
    s.style.shafts  = 1;
    const Shot on   = shoot(g, s);
    CHECK(off.sum(50, -10, 90, 10) == 0);
    // Outwards from the light, not back towards the other side.
    CHECK(on.sum(50, -10, 80, 10) > 1000);
    CHECK(on.sum(-90, -10, -50, 10) < on.sum(50, -10, 90, 10) / 4);
    checkQuiet();
}

TEST(aDimmedBackgroundKeepsTheLightThatFallsOnIt)
{
    Setup s;
    s.w = 735, s.h = 462;
    const auto one = [&](float ambient, float level, bool own) {
        Canvas g;
        begin(g);
        g.level         = level;
        s.style.haze0   = own ? Col{.03f, .03f, .03f} : Col{};
        s.style.ambient = ambient;
        if (!own)
            g.light({-150, 0, 0}, 80, {.3f, .3f, .3f});
        return shoot(g, s);
    };
    CHECK(one(.2f, 1, true).all() < one(1, 1, true).all() / 2);
    CHECK(biggestDifference(one(.2f, 1, false), one(1, 1, false)) <= 2);
    CHECK(one(.2f, .2f, false).all() < one(1, 1, false).all() / 2);
    checkQuiet();
}

TEST(aDimmedLightMakesNoOtherShaftBrighter)
{
    Setup s;
    s.style.density = 0;
    s.style.shafts  = 1;
    const auto one  = [&](float level) {
        Canvas g;
        begin(g);
        g.level = level;
        g.light({-100, 0, 0}, 60, {1, 1, 1});
        g.level = 1;
        g.light({60, 0, 0}, 60, {.2f, .2f, .2f});
        block(g, {90, 0, 0}, 12, {6, 6, 6});
        s.style.ambient = level;
        return shoot(g, s).sum(110, -10, 150, 10);
    };
    CHECK(one(1) > 0);
    CHECK(one(.2f) <= one(1));
    checkQuiet();
}

TEST(trailsFadeByTimeAndNotByFrames)
{
    const auto run = [](int fps, bool stay) {
        Canvas g;
        Setup  s;
        s.style.trail = .3f;
        s.view        = 5;
        Shot last;
        for (int i = 0; i <= fps; ++i) {
            begin(g);
            // There in the first frame only, or in all of them.
            if (i == 0 || stay) {
                block(g, {-40, 0, 0}, 16, {0, .4f, 0});
                g.trail(0);
            }
            s.dt = i == 0 ? 0 : 1.f / static_cast<float>(fps);
            last = shoot(g, s);
        }
        return last;
    };
    const int slow = run(30, false).at(-40, 0), fast = run(60, false).at(-40, 0);
    CHECK_NOTE(std::abs(slow - curve(.4f * .3f - .007f)) <= 6, std::to_string(slow));
    CHECK_NOTE(std::abs(slow - fast) <= 2, std::to_string(fast));
    const int still = run(60, true).at(-40, 0);
    CHECK_NOTE(still <= curve(.8f) + 2, std::to_string(still));

    // A new start has no old trails, and a view does not see those of another.
    Canvas g;
    begin(g);
    block(g, {}, 16, {0, 1, 0});
    g.trail(0);
    Setup s;
    s.style.trail = .9f;
    s.view        = 6;
    shoot(g, s);
    begin(g);
    s.dt   = .02f;
    s.view = 7;
    CHECK(shoot(g, s).all() == 0);
    s.view = 6;
    CHECK(shoot(g, s).at(0, 0) > 100);
    s.dt = 0;
    CHECK(shoot(g, s).all() == 0);
    checkQuiet();
}

TEST(trailsMoveGrowAndStayBehindPanels)
{
    Canvas g;
    begin(g);
    block(g, {-60, 0, 0}, 16, {0, 2, 0});
    g.trail(0);
    g.rect({-60, 0, 0}, kX, kY, 8, 8, 0, 0, {}, 0, 1);
    Setup s;
    s.style.trail  = .8f;
    s.style.trailX = 100;
    s.view         = 8;
    shoot(g, s);

    begin(g);
    g.inst.push_back({});   // as many things before it as before the trail
    g.inst.back().type = 6;
    g.rect({-10, 0, 0}, kX, kY, 8, 8, 0, 0, {}, 0, 1);
    s.dt            = .5f;
    const Shot shot = shoot(g, s);
    CHECK(shot.at(-60, 0) < 5);
    CHECK(shot.at(-23, 0) > 80 && shot.at(3, 0) > 80);
    CHECK_NOTE(shot.at(-10, 0) < 5, std::to_string(shot.at(-10, 0)));   // the panel in front
    checkQuiet();
}

TEST(shocksPushEverythingButPinnedText)
{
    const Text word = TextMaker::make("H");
    Shock      q;
    q.age = .1f, q.speed = 1000, q.width = 40, q.power = 16, q.decay = 0;

    Canvas g;
    float  x0 = 0, x1 = 0, y = 0;
    const auto draw = [&](bool shocked, int what) {
        begin(g);
        if (what == 0)
            block(g, {100, 0, 0}, 5, {0, 2, 0});
        else if (what == 1)
            g.line({100, -20, 0}, {100, 20, 0}, 4, 4, {0, 2, 0});
        else
            g.text(Font::Mono, 30, {90, 10, 0}, kX, kY, {0, 2, 0}, word);
        if (what == 3)
            g.pin(0);
        if (what == 4) {
            g.inst.clear();
            Emitter e;
            e.at = {100, 0, 0}, e.ball = 4, e.count = 100, e.age = 1, e.life = 4;
            e.size = e.sizeEnd = 4, e.color = e.colorEnd = {.2f, .2f, .2f};
            g.emit(e);
        }
        if (shocked)
            g.shock(q);
        return shoot(g);
    };
    for (int what = 0; what < 5; ++what) {
        const double a = draw(false, what).sum(50, -50, 200, 50, &x0, &y);
        const double b = draw(true, what).sum(50, -50, 200, 50, &x1, &y);
        CHECK(a > 1000 && b > 1000);
        const float moved = x1 - x0;
        // Pinned text only bends with the light.
        const bool right = what == 3 ? moved > 2 && moved < 7 : moved > 14 && moved < 24;
        CHECK_NOTE(right, std::to_string(what) + " moved by " + std::to_string(moved));
    }

    // Before and behind the front everything is at rest.
    begin(g);
    block(g, {-150, 0, 0}, 5, {0, 2, 0});
    block(g, {150, 100, 0}, 5, {0, 2, 0});
    const Shot rest = shoot(g);
    q.age           = .02f;
    g.shock(q);
    CHECK(biggestDifference(rest, shoot(g)) <= 2);
    checkQuiet();
}

TEST(outOfFocusIsSofterAndNotBrighter)
{
    Canvas g;
    begin(g);
    g.line({-100, 0, 500}, {100, 0, 500}, 6, 6, {0, .1f, 0});
    Setup s;
    s.style.fogLen   = 1e6f;
    const auto sharp = shootLinear(g, s.style, {}, 300, 100);
    s.style.dof      = .02f;
    const auto soft  = shootLinear(g, s.style, {}, 300, 100);
    const auto row   = [](const std::vector<float>& v, int y) {
        return v[(static_cast<std::size_t>(y) * 300 + 150) * 4 + 1];
    };
    CHECK(row(soft, 50) < row(sharp, 50) * .7f);
    CHECK(row(sharp, 58) < 1e-3f && row(soft, 58) > row(soft, 63));
    CHECK(row(soft, 50) > 0);

    // Every kind of shape, and also in focus, where nothing changes.
    begin(g);
    g.rect({-80, 0, 0}, kX, kY, 30, 20, 5, 2, {1, 1, 1}, .1f, .9f);
    g.arc({0, 0, 0}, kX, kY, 20, 2, 0, kTau, {1, 1, 1}, 12);
    g.glow({80, 0, 0}, 30, {1, 1, 1});
    const Shot a = shoot(g, s);
    s.style.dof  = 0;
    CHECK(biggestDifference(a, shoot(g, s)) <= 1);
    checkQuiet();
}

TEST(timeAndMemory)
{
    Canvas g;
    begin(g);
    block(g, {}, 50, {1, 1, 1});
    for (int i = 0; i < 12; ++i)
        shoot(g);
    const PassTimes p = renderer().passTimes();
    CHECK(renderer().gpuMs() == p.total);
    if (p.total > 0)
        CHECK(p.background + p.trails + p.shapes + p.bloom + p.shafts + p.final <=
              p.total * 1.01 + .001);
    CHECK(!renderer().lost());
}

TEST(pngIsWritten)
{
    wchar_t folder[MAX_PATH]{}, file[MAX_PATH]{};
    CHECK(GetTempPathW(MAX_PATH, folder) > 0 && GetTempFileNameW(folder, L"wet", 0, file) != 0);
    CHECK(writePng(file, 2, 2, std::vector<std::uint8_t>(16, 200)));
    WIN32_FILE_ATTRIBUTE_DATA info{};
    CHECK(GetFileAttributesExW(file, GetFileExInfoStandard, &info) && info.nFileSizeLow > 60);
    DeleteFileW(file);
    CHECK(!writePng(file, 2, 2, {}));
}

// ----------------------------------------------------------------- on request

namespace {

std::string environment(const char* name)
{
    char*       v = nullptr;
    std::size_t n = 0;
    if (_dupenv_s(&v, &n, name) != 0 || !v)
        return {};
    std::string s = v;
    std::free(v);
    return s;
}

// Everything at once: about 12000 instances and `particles` particles.
void fill(Canvas& g, Renderer& r, float W, float H, int particles, double t)
{
    g.begin(r.beginGlyphs(), 1, 2600);
    const Text  row = TextMaker::make("const auto view = makeView(device, texture);  // 0123456789");
    const Text  head = TextMaker::make("harbour-lights");
    const float cw = W / 6, ch = H / 5;
    for (int i = 0; i < 6; ++i) {
        const V3 p{(static_cast<float>(i % 3) - 1) * W * .3f, (static_cast<float>(i / 3) - .5f) * H * .5f,
                   200.f * static_cast<float>(i - 2)};
        g.lights.push_back({p, 260, Col{.004f, .030f, .027f} * (i == 2 ? 3.f : 1.f)});
        g.glow(p, 160, {.05f, .5f, .45f});
        for (int k = 0; k < 660; ++k) {
            const float a = h01(static_cast<std::uint64_t>(i * 1000 + k)) * kTau;
            const V3    d{std::cos(a), std::sin(a), h01(static_cast<std::uint64_t>(k)) - .5f};
            g.line(p + d * 50, p + d * (150 + 200 * h01(static_cast<std::uint64_t>(k + 7))), 2, .6f,
                   {.06f, .6f, .5f}, 1, .1f);
        }
    }
    const std::size_t flight = g.inst.size();
    stroke(g, {{-W * .4f, H * .3f, 0}, {-W * .1f, -H * .5f, 0}, {W * .1f, H * .5f, 0},
               {W * .4f, -H * .3f, 0}},
           40, 2, 6, {4, 2.6f, 1}, 0, 1, 0, static_cast<float>(std::fmod(t, 2.0) / 2));
    g.trail(flight);

    Emitter e;
    e.spreadX = {W * .6f, 0, 0}, e.spreadY = {0, H * .6f, 0}, e.depth = 900;
    e.count = particles / 2, e.life = 14, e.size = 3, e.sizeEnd = 3, e.wander = 60;
    e.color = e.colorEnd = {2, 2.4f, 2.2f};
    e.lit                = true;
    g.emit(e);
    e       = {};
    e.along = true, e.width = 14;
    e.curve = {{-W * .4f, H * .3f, 0}, {-W * .1f, -H * .5f, 0}, {W * .1f, H * .5f, 0},
               {W * .4f, -H * .3f, 0}};
    e.count = particles - particles / 2, e.life = 3, e.size = 2.5f, e.sizeEnd = 1, e.stretch = .03f;
    e.color = {1, .6f, .2f};
    g.emit(e);

    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 6; ++x) {
            const V3    p{(static_cast<float>(x) - 2.5f) * cw, (static_cast<float>(y) - 2) * ch, 0};
            const float hw = cw * .42f, hh = ch * .38f;
            g.rect(p, kX, kY, hw, hh, 5, 1.1f, {.1f, .7f, .6f}, .045f, .985f);
            g.text(Font::Head, 17, p + V3{-hw + 12, -hh + 22, 0}, kX, kY, {.5f, 1, .9f}, head);
            for (int l = 0; l < 6; ++l)
                g.text(Font::Mono, 13.5f, p + V3{-hw + 12, -hh + 46 + 19.f * static_cast<float>(l), 0},
                       kX, kY, {.35f, .6f, .56f}, row, 2 * hw - 24);
        }
}

Style fullStyle(double t)
{
    Style s;
    s.haze0      = {.004f, .016f, .018f};
    s.haze1      = {.012f, .004f, .014f};
    s.pitch      = .02f;
    s.yaw        = static_cast<float>(.04 * std::sin(t * .1));
    s.camX       = 30;
    s.dof        = .008f;
    s.shafts     = .6f;
    s.trail      = .2f;
    s.trailZoom  = .05f;
    return s;
}

} // namespace

TEST(pictures)
{
    const std::string folder = environment("WETWARE_PICTURES");
    if (folder.empty())
        return;
    const std::wstring to(folder.begin(), folder.end());
    Renderer&          r = renderer();
    Canvas             g;
    const auto         save = [&](const wchar_t* name, const Shot& s) {
        CHECK(writePng(to + L"/" + name + L".png", s.w, s.h, s.px));
    };

    Setup s;
    s.w = 2940, s.h = 1848;
    for (int i = 0; i < 20; ++i) {
        s.t     = 20 + i / 30.0;
        s.dt    = i == 0 ? 0 : 1 / 30.f;
        s.style = fullStyle(s.t);
        fill(g, r, 2940, 1848, 20000, s.t);
        if (i < 19) {
            // Only the trails need the frames before.
            g.bursts.clear();
        }
        const Shot shot = shoot(g, s);
        if (i == 19)
            save(L"full", shot);
    }

    begin(g);
    g.lights.push_back({{-500, 0, 300}, 420, {.01f, .08f, .07f}});
    g.lights.push_back({{600, -200, -100}, 320, {.10f, .04f, .01f}});
    s.style.shafts = s.style.trail = 0;
    save(L"haze", shoot(g, s));

    begin(g);
    float y = -120;
    for (const float px : {13.f, 13.5f, 14.f, 14.5f, 16.f, 20.f}) {
        g.text(Font::Mono, px, {-290, y, 0}, kX, kY, {.6f, .9f, .85f},
               TextMaker::make("render(picture, output) 0O1lI| {}[]"));
        g.text(Font::Body, px, {80, y, 0}, kX, kY, {.6f, .9f, .85f},
               TextMaker::make("waiting for 2 agents"));
        y += px * 1.8f;
    }
    Setup text;
    text.w = 600, text.h = 300;
    save(L"text", shoot(g, text));
}

TEST(measure)
{
    const std::string how = environment("WETWARE_MEASURE");
    if (how.empty())
        return;
    // Beside a game or a stream the numbers mean nothing, and the card is wanted.
    const auto r = Renderer::create(fonts(), nullptr,
                                    how == "software" ? Renderer::Kind::Software
                                                      : Renderer::Kind::Hardware);
    CHECK(r != nullptr);
    if (!r)
        return;
    const int             w = 2940, h = 1848;
    CD3D11_TEXTURE2D_DESC desc(DXGI_FORMAT_R16G16B16A16_FLOAT, w, h, 1, 1,
                               D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11Texture2D>        target;
    ComPtr<ID3D11RenderTargetView> view;
    CHECK(SUCCEEDED(r->device()->CreateTexture2D(&desc, nullptr, &target)) &&
          SUCCEEDED(r->device()->CreateRenderTargetView(target.Get(), nullptr, &view)));

    struct Run {
        const char* name;
        int         particles;
        bool        effects;
    };
    for (const Run& run : {Run{"no particles, trails, shafts", 0, false},
                           Run{"everything, 20000 particles", 20000, true},
                           Run{"everything, 60000 particles", 60000, true}}) {
        std::vector<PassTimes> all;
        std::size_t            instances = 0;
        double                 cpu       = 0;
        for (int i = 0; i < 40; ++i) {
            const double t = 20 + i / 60.0;
            Canvas       g;
            fill(g, *r, static_cast<float>(w), static_cast<float>(h), run.particles, t);
            Style s = fullStyle(t);
            if (!run.effects)
                s.trail = s.shafts = s.dof = 0;
            instances = g.inst.size();
            LARGE_INTEGER a{}, b{}, f{};
            QueryPerformanceFrequency(&f);
            QueryPerformanceCounter(&a);
            r->render({g, s, {}, t, w, h, 0, i == 0 ? 0 : 1 / 60.f}, {true, 240, 3, 1}, view.Get());
            QueryPerformanceCounter(&b);
            r->context()->Flush();
            cpu += static_cast<double>(b.QuadPart - a.QuadPart) * 1000 /
                   static_cast<double>(f.QuadPart);
            if (i > 10)
                all.push_back(r->passTimes());
            Sleep(8);
        }
        std::printf("  %s, %zu instances, render call %.2f ms\n", run.name, instances, cpu / 40);
        const auto median = [&](double PassTimes::*m) {
            std::vector<double> v;
            for (const PassTimes& p : all)
                v.push_back(p.*m);
            std::sort(v.begin(), v.end());
            return v[v.size() / 2];
        };
        std::printf("  gpu ms: total %.3f background %.3f trails %.3f shapes %.3f bloom %.3f "
                    "shafts %.3f final %.3f\n",
                    median(&PassTimes::total), median(&PassTimes::background),
                    median(&PassTimes::trails), median(&PassTimes::shapes),
                    median(&PassTimes::bloom), median(&PassTimes::shafts),
                    median(&PassTimes::final));
    }
    std::printf("  memory %.1f MB with a %.1f MB target\n",
                static_cast<double>(r->videoMemory()) / 1048576.0, w * h * 8 / 1048576.0);
}
