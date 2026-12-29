// Draws one look into a PNG, without a window. For the work on looks.
//
//     wetshot --look cortex --made-up 9 --out shot.png
//     wetshot --look cortex --live --out shot.png
//     wetshot --look cortex --scene file.json --t 1.5 --frames 30 --step 0.1 --out f.png
//
// --live shows the sessions of this machine and --scene may hold recorded ones:
// such pictures contain what those sessions say and do not belong in the
// repository.
//
// Software rendering, unless --gpu is given. --bench N then draws N frames and
// prints the time on the card.
#include "scenes.h"

#include "feed/feed.h"
#include "render/renderer.h"
#include "stage/stage.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

#include <d3d11.h>
#include <DirectXPackedVector.h>
#include <objbase.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
using namespace cx;
using namespace cx::wet;

namespace {

struct Options {
    std::string  look = "cortex", scene;
    std::wstring out = L"wetshot.png";
    int          madeUp = -1, W = 2940, H = 1848, frames = 1, bench = 0;
    float        ui = 1;
    double       t = 0, step = 1.0 / 60;
    bool         live = false, gpu = false, check = false, light = false;
    double       liveSeconds = 3;
};

bool parse(int argc, wchar_t** argv, Options& o)
{
    const auto narrow = [](const std::wstring& w) {
        std::string s(w.size() * 3, '\0');
        s.resize(static_cast<std::size_t>(
            WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(),
                                static_cast<int>(s.size()), nullptr, nullptr)));
        return s;
    };
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        const auto         next = [&]() -> std::wstring { return i + 1 < argc ? argv[++i] : L""; };
        if (a == L"--look") o.look = narrow(next());
        else if (a == L"--scene") o.scene = narrow(next());
        else if (a == L"--out") o.out = next();
        else if (a == L"--made-up") o.madeUp = _wtoi(next().c_str());
        else if (a == L"--live") o.live = true;
        else if (a == L"--seconds") o.liveSeconds = _wtof(next().c_str());
        else if (a == L"--gpu") o.gpu = true;
        else if (a == L"--check") o.check = true;
        else if (a == L"--light") o.light = true;
        else if (a == L"--bench")o.bench = _wtoi(next().c_str());
        else if (a == L"--frames") o.frames = _wtoi(next().c_str());
        else if (a == L"--step") o.step = _wtof(next().c_str());
        else if (a == L"--t") o.t = _wtof(next().c_str());
        else if (a == L"--ui") o.ui = static_cast<float>(_wtof(next().c_str()));
        else if (a == L"--size") {
            if (swscanf_s(next().c_str(), L"%dx%d", &o.W, &o.H) != 2)
                return false;
        } else {
            std::fprintf(stderr, "unknown argument\n");
            return false;
        }
    }
    return o.live || o.madeUp >= 0 || !o.scene.empty();
}

// The scene after the feed has run for a while, so that messages and events of
// that time are in it.
ScenePtr live(double seconds)
{
    std::mutex              lock;
    std::condition_variable came;
    ScenePtr                last;
    const auto              feed = Feed::start([&](ScenePtr s) {
        {
            const std::lock_guard hold(lock);
            last = std::move(s);
        }
        came.notify_one();
    });
    if (!feed)
        return nullptr;
    std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
    std::unique_lock hold(lock);
    came.wait_for(hold, std::chrono::seconds(20), [&] { return last != nullptr; });
    return last;
}

// The picture as an HDR display gets it, measured against its SDR white.
bool printLight(Renderer& r, const Picture& p)
{
    Output o;
    o.hdr      = true;
    o.sdrWhite = 240;
    o.peak     = 1.6f;   // as the app does

    CD3D11_TEXTURE2D_DESC desc(DXGI_FORMAT_R16G16B16A16_FLOAT, static_cast<UINT>(p.width),
                               static_cast<UINT>(p.height), 1, 1, D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11Texture2D>        target, copy;
    ComPtr<ID3D11RenderTargetView> view;
    if (FAILED(r.device()->CreateTexture2D(&desc, nullptr, &target)) ||
        FAILED(r.device()->CreateRenderTargetView(target.Get(), nullptr, &view)))
        return false;
    desc.BindFlags      = 0;
    desc.Usage          = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(r.device()->CreateTexture2D(&desc, nullptr, &copy)))
        return false;
    r.render(p, o, view.Get());
    r.context()->CopyResource(copy.Get(), target.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(r.context()->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m)))
        return false;

    const float white = o.sdrWhite / 80;
    float       most  = 0;
    std::size_t near_ = 0, over = 0;
    for (int y = 0; y < p.height; ++y) {
        const auto* row = reinterpret_cast<const std::uint16_t*>(
            static_cast<const std::uint8_t*>(m.pData) + static_cast<std::size_t>(y) * m.RowPitch);
        for (int x = 0; x < p.width; ++x, row += 4) {
            using DirectX::PackedVector::XMConvertHalfToFloat;
            const float light = std::max({XMConvertHalfToFloat(row[0]), XMConvertHalfToFloat(row[1]),
                                          XMConvertHalfToFloat(row[2])}) / white;
            most = std::max(most, light);
            near_ += light > .8f;
            over += light > 1.05f;
        }
    }
    r.context()->Unmap(copy.Get(), 0);
    const double all = static_cast<double>(p.width) * p.height / 100;
    std::printf("light: brightest %.2f of white, %.3f%% above 0.8, %.3f%% above 1.05\n", most,
                static_cast<double>(near_) / all, static_cast<double>(over) / all);
    return true;
}

std::wstring numbered(const std::wstring& file, int i)
{
    wchar_t n[16];
    swprintf_s(n, L"-%04d", i);
    const std::size_t dot = file.rfind(L'.');
    return dot == std::wstring::npos ? file + n : file.substr(0, dot) + n + file.substr(dot);
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    Options o;
    if (!parse(argc, argv, o)) {
        std::fprintf(stderr, "wetshot --look <id> (--made-up <n> | --scene <file> | --live) "
                             "[--size WxH] [--ui 1.5] [--t s] [--frames n --step s] [--gpu "
                             "[--bench n]] [--check] [--light] --out <png>\n");
        return 2;
    }
    const Look* look = findLook(o.look);
    if (!look) {
        std::fprintf(stderr, "no such look\n");
        return 2;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        return 1;

    ScenePtr scene;
    if (o.live) {
        scene = live(o.liveSeconds);
    } else if (!o.scene.empty()) {
        Scene       s;
        std::string error;
        if (check::loadScene(o.scene, s, error))
            scene = std::make_shared<const Scene>(std::move(s));
        else
            std::fprintf(stderr, "%s\n", error.c_str());
    } else {
        scene = std::make_shared<const Scene>(check::madeUp(o.madeUp));
    }
    if (!scene) {
        std::fprintf(stderr, "no scene\n");
        return 1;
    }
    std::printf("%zu sessions, %zu subagents, %zu tools, %zu task lists, %zu calls, %zu messages, "
                "%zu events\n",
                scene->sessions.size(), scene->agents.size(), scene->work.size(),
                scene->tasks.size(), scene->calls.size(), scene->messages.size(),
                scene->events.size());

    const auto fonts = Fonts::load();
    if (!fonts)
        return 1;
    const auto renderer = Renderer::create(
        fonts, nullptr, o.gpu ? Renderer::Kind::Hardware : Renderer::Kind::Software);
    if (!renderer) {
        std::fprintf(stderr, "no device\n");
        return 1;
    }

    Stage stage(*fonts);
    stage.setLook(*look);
    stage.setSize(static_cast<float>(o.W), static_cast<float>(o.H), o.ui);
    stage.setScene(scene);

    Canvas                    g;
    Stage::Shown              shown;
    std::vector<std::uint8_t> pixels;
    std::vector<double>       gpu, cpu;
    const int                 n = std::max(o.bench, o.frames);
    for (int i = 0; i < n; ++i) {
        const double       t     = o.t + i * o.step;
        const std::int64_t now   = scene->madeMs + static_cast<std::int64_t>(t * 1000);
        const auto         start = std::chrono::steady_clock::now();
        if (!stage.draw(g, renderer->beginGlyphs(), now, t, shown)) {
            std::fprintf(stderr, "nothing drawn\n");
            return 1;
        }
        cpu.push_back(std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - start)
                          .count());
        const Picture p{g, shown.style, shown.look->background, t, o.W, o.H, 0,
                        i ? static_cast<float>(o.step) : 0.f};
        if (!renderer->renderToPixels(p, pixels)) {
            std::fprintf(stderr, "rendering failed\n");
            return 1;
        }
        if (o.light && i == n - 1 && !printLight(*renderer, p))
            return 1;
        if (renderer->gpuMs() > 0)
            gpu.push_back(renderer->gpuMs());
        if (!o.bench &&
            !writePng(o.frames > 1 ? numbered(o.out, i) : o.out, o.W, o.H, pixels)) {
            std::fprintf(stderr, "cannot write the picture\n");
            return 1;
        }
    }
    const auto median = [](std::vector<double> v) {
        std::sort(v.begin(), v.end());
        return v.empty() ? 0 : v[v.size() / 2];
    };
    std::printf("%zu shapes, %zu bursts, %.2f ms to draw", g.inst.size(), g.bursts.size(),
                median(cpu));
    if (o.bench)
        std::printf(", %.3f ms on the card, %.0f MB", median(gpu),
                    renderer->videoMemory() / 1048576.0);
    std::printf("\n");

    if (o.check) {
        const CheckResult r = checkClaims(g, shown.style, static_cast<float>(o.W),
                                          static_cast<float>(o.H), o.ui);
        std::printf("%d areas, %zu problems\n", r.areas, r.problems.size());
        for (const std::string& p : r.problems)
            std::printf("  %s\n", p.c_str());
        return r.problems.empty() ? 0 : 1;
    }
    return 0;
}
