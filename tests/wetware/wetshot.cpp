// Draws one look into a PNG, without a window. For the work on looks.
//
//     wetshot --look cortex --made-up 9 --out shot.png
//     wetshot --look cortex --live --out shot.png
//     wetshot --look cortex --scene file.json --t 1.5 --frames 30 --step 0.1 --out f.png
//
// --live shows the sessions of this machine, and with several --frames follows them
// for as long as those take. --scene may hold recorded ones: such pictures contain what those sessions say and do not belong in the
// repository.
//
// Software rendering, unless --gpu is given. --bench N then draws N frames and
// prints the time on the card. --flicker measures a series and writes no pictures.
// --contrast says how well the text of the last picture stands out from what is behind it.
// --burst puts many big events into one second of a made-up scene. --message 0,2 lets
// the first session of any scene send the third a message at 2 s, and --arrival 1 lets
// the second one open at 0.5 s. --past makes the message one that was missed.
//
// Other made-up scenes: --kinds has one node of each kind, --kind 4 or --kind 4-9 only
// those, large. --event 3 has one event of that kind, which begins at --t 0. The numbers are
// those of NodeKind and EventKind. --quiet has two sessions that wait since long, --wait
// one that turned to NeedsYou half a second before --t 0.
// --crop 400,300,600,400 writes only that part of the picture.
#include "contrast.h"
#include "scenes.h"

#include "feed/feed.h"
#include "render/renderer.h"
#include "stage/stage.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <numeric>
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
    bool         live = false, gpu = false, check = false, light = false, contrast = false, flicker = false, burst = false, past = false, dim = false;
    double       liveSeconds = 3;
    int          arrival = -1, from = -1, to = -1;
    bool         kinds = false, quiet = false, wait = false;
    int          kindFrom = -1, kindTo = -1, event = -1;
    int          cropX = 0, cropY = 0, cropW = 0, cropH = 0;   // cropW 0 for all of it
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
        else if (a == L"--contrast") o.contrast = true;
        else if (a == L"--flicker") o.flicker = true;
        else if (a == L"--burst") o.burst = true;
        else if (a == L"--past") o.past = true;
        else if (a == L"--dim") o.dim = true;
        else if (a == L"--arrival") o.arrival = _wtoi(next().c_str());
        else if (a == L"--message") {
            if (swscanf_s(next().c_str(), L"%d,%d", &o.from, &o.to) != 2)
                return false;
        }
        else if (a == L"--kinds") o.kinds = true;
        else if (a == L"--quiet") o.quiet = true;
        else if (a == L"--wait") o.wait = true;
        else if (a == L"--kind") {
            const int got = swscanf_s(next().c_str(), L"%d-%d", &o.kindFrom, &o.kindTo);
            if (got == 1)
                o.kindTo = o.kindFrom;
            if (got < 1 || o.kindFrom < 0 || o.kindTo < o.kindFrom || o.kindTo >= kNodeKinds) {
                std::fprintf(stderr, "node kinds are 0 to %d\n", kNodeKinds - 1);
                return false;
            }
        }
        else if (a == L"--event") {
            if (swscanf_s(next().c_str(), L"%d", &o.event) != 1 || o.event < 0 || o.event >= kEventKinds) {
                std::fprintf(stderr, "event kinds are 0 to %d\n", kEventKinds - 1);
                return false;
            }
        }
        else if (a == L"--crop") {
            if (swscanf_s(next().c_str(), L"%d,%d,%d,%d", &o.cropX, &o.cropY, &o.cropW, &o.cropH) != 4)
                return false;
        }
        else if (a == L"--bench") o.bench = _wtoi(next().c_str());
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
    if (o.cropW && (o.cropX < 0 || o.cropY < 0 || o.cropW < 1 || o.cropH < 1 || o.cropX + o.cropW > o.W ||
                    o.cropY + o.cropH > o.H)) {
        std::fprintf(stderr, "the crop is not inside of the picture\n");
        return false;
    }
    return o.live || o.madeUp >= 0 || !o.scene.empty() || o.kinds || o.quiet || o.wait || o.kindFrom >= 0 ||
           o.event >= 0;
}

Scene madeFor(const Options& o)
{
    if (o.kinds)
        return check::kinds(0, kNodeKinds, 3);
    if (o.kindFrom >= 0)
        return check::kinds(o.kindFrom, o.kindTo + 1, 1);
    if (o.event >= 0) {
        const auto kind = static_cast<EventKind>(o.event);
        Scene      s    = check::kinds(0, kNodeKinds, 2);
        return check::withEvent(check::readyFor(std::move(s), kind, 0), kind, check::kSceneNow, 0);
    }
    if (o.quiet)
        return check::quiet();
    if (o.wait)
        return check::withEvent(check::madeUp(o.madeUp >= 2 ? o.madeUp : 5), EventKind::SessionWaits,
                                check::kSceneNow - 500, 0);
    Scene s = check::madeUp(o.madeUp);
    return o.burst ? check::burst(std::move(s)) : s;
}

bool write(const std::wstring& file, const Options& o, const std::vector<std::uint8_t>& pixels)
{
    if (!o.cropW)
        return writePng(file, o.W, o.H, pixels);
    std::vector<std::uint8_t> part;
    part.reserve(static_cast<std::size_t>(o.cropW) * static_cast<std::size_t>(o.cropH) * 4);
    for (int y = o.cropY; y < o.cropY + o.cropH; ++y) {
        const auto from = pixels.begin() + (static_cast<std::ptrdiff_t>(y) * o.W + o.cropX) * 4;
        part.insert(part.end(), from, from + static_cast<std::ptrdiff_t>(o.cropW) * 4);
    }
    return writePng(file, o.cropW, o.cropH, part);
}

class Live {
public:
    Live()
        : feed_(Feed::start([this](ScenePtr s) {
              {
                  const std::lock_guard hold(lock_);
                  last_ = std::move(s);
              }
              came_.notify_one();
          }))
    {
    }

    ScenePtr last()
    {
        std::unique_lock hold(lock_);
        if (feed_)
            came_.wait_for(hold, std::chrono::seconds(20), [&] { return last_ != nullptr; });
        return last_;
    }

private:
    std::mutex              lock_;
    std::condition_variable came_;
    ScenePtr                last_;
    std::unique_ptr<Feed>   feed_;   // last, so that it stops before the rest goes
};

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

// How much a series of pictures flickers, on a grid of 32 x 20 cells. A flash is a cell
// that gets brighter by a tenth of white after it was darker; a large one is that in 5%
// of all cells within a tenth of a second.
class Flicker {
public:
    Flicker(double step, int W, int H)
        : tenth_(std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(.1 / step)))),
          second_(std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(1 / step)))), W_(W), H_(H)
    {
        for (int i = 0; i < 256; ++i) {
            const double v                     = i / 255.0;
            linear_[static_cast<std::size_t>(i)] = v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
        }
    }

    void add(const std::vector<std::uint8_t>& bgra)
    {
        Cells c{};
        for (int j = 0; j < kRows; ++j)
            for (int i = 0; i < kColumns; ++i) {
                double sum = 0;
                int    n   = 0;
                for (int y = j * H_ / kRows; y < (j + 1) * H_ / kRows; y += 2)
                    for (int x = i * W_ / kColumns; x < (i + 1) * W_ / kColumns; x += 2, ++n) {
                        const std::uint8_t* p = &bgra[static_cast<std::size_t>(y * W_ + x) * 4];
                        sum += .0722 * linear_[p[0]] + .7152 * linear_[p[1]] + .2126 * linear_[p[2]];
                    }
                c[static_cast<std::size_t>(j * kColumns + i)] = sum / n;
            }
        all_.push_back(c);
    }

    void print() const
    {
        constexpr double         kStep = .1;
        double                   mean  = 0;
        std::vector<std::size_t> large;
        for (std::size_t f = 0; f < all_.size(); ++f) {
            const std::size_t from  = f > tenth_ ? f - tenth_ : 0;
            int               risen = 0;
            for (std::size_t c = 0; c < kCells; ++c) {
                double low = 1;
                for (std::size_t k = from; k <= f; ++k)
                    low = std::min(low, all_[k][c]);
                risen += all_[f][c] - low >= kStep;
            }
            // One rise is one flash, however many frames it takes.
            const bool now = risen * 20 >= static_cast<int>(kCells);
            if (now && !rising_)
                large.push_back(f);
            rising_ = now;
            for (std::size_t k = from; k < f; ++k)
                mean = std::max(mean, std::fabs(meanOf(all_[f]) - meanOf(all_[k])));
        }
        int often = 0;
        for (std::size_t c = 0; c < kCells; ++c) {
            double                   low = all_[0][c], high = low;
            bool                     up  = false;
            std::vector<std::size_t> at;
            for (std::size_t f = 1; f < all_.size(); ++f) {
                const double v = all_[f][c];
                if (up) {
                    high = std::max(high, v);
                    if (high - v >= kStep)
                        up = false, low = v;
                } else {
                    low = std::min(low, v);
                    if (v - low >= kStep)
                        up = true, high = v, at.push_back(f);
                }
            }
            often += most(at) > 3;
        }
        std::printf("flicker: %d large flashes in one second, %.2f%% of the picture above 3 per "
                    "second, mean moves by %.3f in 0.1 s\n",
                    most(large), 100.0 * often / kCells, mean);
    }

private:
    static constexpr int         kColumns = 32, kRows = 20;
    static constexpr std::size_t kCells = kColumns * kRows;
    using Cells                         = std::array<double, kCells>;

    static double meanOf(const Cells& c)
    {
        return std::accumulate(c.begin(), c.end(), 0.0) / static_cast<double>(kCells);
    }
    int most(const std::vector<std::size_t>& at) const
    {
        int best = 0;
        for (std::size_t i = 0; i < at.size(); ++i)
            best = std::max(best, static_cast<int>(std::count_if(at.begin(), at.end(), [&](std::size_t f) {
                                return f >= at[i] && f < at[i] + second_;
                            })));
        return best;
    }

    std::size_t             tenth_, second_;
    int                     W_, H_;
    std::array<double, 256> linear_{};
    std::vector<Cells>      all_;
    mutable bool            rising_ = false;
};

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
        std::fprintf(stderr, "wetshot --look <id> (--made-up <n> [--burst] | --kinds | --kind <n>[-<m>] | "
                             "--event <n> | --quiet | --wait | --scene <file> | --live) "
                             "[--size WxH] [--crop x,y,w,h] [--ui 1.5] [--t s] [--frames n --step s] [--gpu "
                             "[--bench n]] [--check] [--light] [--contrast] [--flicker] [--dim] --out <png>\n");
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
    std::unique_ptr<Live> live;
    if (o.live) {
        // It runs for a while first, so that messages and events of that time are in it.
        live = std::make_unique<Live>();
        std::this_thread::sleep_for(std::chrono::duration<double>(o.liveSeconds));
        scene = live->last();
    } else if (!o.scene.empty()) {
        Scene       s;
        std::string error;
        if (check::loadScene(o.scene, s, error))
            scene = std::make_shared<const Scene>(std::move(s));
        else
            std::fprintf(stderr, "%s\n", error.c_str());
    } else {
        scene = std::make_shared<const Scene>(madeFor(o));
    }
    if (!scene) {
        std::fprintf(stderr, "no scene\n");
        return 1;
    }
    std::printf("%zu sessions, %zu subagents, %zu tools, %zu task lists, %zu calls, %zu messages, "
                "%zu events, %zu nodes\n",
                scene->sessions.size(), scene->agents.size(), scene->work.size(),
                scene->tasks.size(), scene->calls.size(), scene->messages.size(),
                scene->events.size(), scene->nodes.size());

    if (o.arrival >= 0 || o.from >= 0) {
        for (std::size_t i = 0; i < scene->sessions.size(); ++i)
            std::printf("%zu: %d calls\n", i, static_cast<int>(scene->sessions[i].calls.size()));
        const int n = static_cast<int>(scene->sessions.size());
        if (std::max({o.arrival, o.from, o.to}) >= n || (o.from >= 0 && (o.to < 0 || o.to == o.from))) {
            std::fprintf(stderr, "no such session\n");
            return 1;
        }
        scene = std::make_shared<const Scene>(o.arrival >= 0 ? check::withArrival(*scene, o.arrival)
                                                 : o.past ? check::withPast(*scene, o.from, o.to)
                                                          : check::withMessage(*scene, o.from, o.to));
        live.reset();
    }

    const auto fonts = Fonts::load();
    if (!fonts)
        return 1;
    // One at a time on the graphics card, or they measure each other. It ends with us.
    if (o.gpu)
        if (const HANDLE card = CreateMutexW(nullptr, FALSE, L"Local\\wetshot-card"))
            WaitForSingleObject(card, INFINITE);
    const auto renderer = Renderer::create(
        fonts, nullptr, o.gpu ? Renderer::Kind::Hardware : Renderer::Kind::Software);
    if (!renderer) {
        std::fprintf(stderr, "no device\n");
        return 1;
    }

    Stage stage(*fonts);
    stage.setLook(*look);
    stage.setDim(o.dim);
    stage.setSize(static_cast<float>(o.W), static_cast<float>(o.H), o.ui);
    stage.setScene(scene);

    Canvas                    g;
    Stage::Shown              shown;
    std::vector<std::uint8_t> pixels;
    std::vector<double>       gpu, cpu;
    // What ends in this scene was there before, and only what had a place can leave it.
    {
        Scene before = *scene;
        for (auto& s : before.sessions) s.life.goneMs = 0;
        for (auto& a : before.agents) a.life.goneMs = 0;
        for (auto& w : before.work) w.life.goneMs = 0;
        for (auto& t : before.tasks) t.life.goneMs = 0;
        stage.setScene(std::make_shared<const Scene>(std::move(before)));
        stage.draw(g, renderer->beginGlyphs(), scene->madeMs + static_cast<std::int64_t>(o.t * 1000),
                   o.t, shown);
        stage.setScene(scene);
    }
    // Several pictures of live sessions follow them: everything between two pictures is
    // drawn as well, or nothing would have moved to where it is by then.
    if (live && o.frames > 1) {
        const auto begin = std::chrono::steady_clock::now();
        double     was   = 0;
        for (int i = 0; i < o.frames;) {
            const double t =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
            const std::int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::system_clock::now().time_since_epoch())
                                         .count();
            stage.setScene(live->last());
            if (stage.draw(g, renderer->beginGlyphs(), now, t, shown)) {
                const Picture p{g, shown.style, shown.look->background, t, o.W, o.H, 0,
                                static_cast<float>(t - was), shown.look->shaders};
                if (!renderer->renderToPixels(p, pixels) ||
                    (t >= i * o.step && !write(numbered(o.out, i++), o, pixels))) {
                    std::fprintf(stderr, "cannot make the picture\n");
                    return 1;
                }
                was = t;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        return 0;
    }

    const int                 n = std::max(o.bench, o.frames);
    Flicker                  flicker(o.step, o.W, o.H);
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
                        i ? static_cast<float>(o.step) : 0.f, shown.look->shaders};
        if (!renderer->renderToPixels(p, pixels)) {
            std::fprintf(stderr, "rendering failed\n");
            return 1;
        }
        if (o.light && i == n - 1 && !printLight(*renderer, p))
            return 1;
        if (renderer->gpuMs() > 0)
            gpu.push_back(renderer->gpuMs());
        if (o.contrast && i == n - 1) {
            const Canvas              bare = check::withoutLetters(g);
            std::vector<std::uint8_t> behind;
            if (!renderer->renderToPixels({bare, shown.style, shown.look->background, t, o.W, o.H, 0, 0, shown.look->shaders}, behind))
                return 1;
            const auto all = check::contrastOf(g, shown.style, behind, o.W, o.H, static_cast<float>(o.H) / 1300);
            for (const int header : {1, 0}) {
                std::vector<check::TextContrast> some;
                std::copy_if(all.begin(), all.end(), std::back_inserter(some), [&](const auto& c) { return c.header == (header == 1); });
                if (some.empty())
                    continue;
                std::printf("%s: %zu, worst %.2f, a tenth below %.2f, median %.2f\n", header ? "headers" : "titles",
                            some.size(), some[0].worst, some[some.size() / 10].worst, some[some.size() / 2].worst);
                for (std::size_t k = 0; k < std::min<std::size_t>(some.size(), 6); ++k)
                    std::printf("   %.2f at %.0f, %.0f%s\n", some[k].worst, some[k].x, some[k].y, some[k].red ? " red" : "");
            }
        }
        if (o.flicker)
            flicker.add(pixels);
        if (!o.bench && !o.flicker &&
            !write(o.frames > 1 ? numbered(o.out, i) : o.out, o, pixels)) {
            std::fprintf(stderr, "cannot write the picture\n");
            return 1;
        }
    }
    const auto part = [](std::vector<double> v, double of) {
        std::sort(v.begin(), v.end());
        return v.empty() ? 0 : v[static_cast<std::size_t>(static_cast<double>(v.size() - 1) * of)];
    };
    const auto median = [&](const std::vector<double>& v) { return part(v, .5); };
    std::printf("%zu shapes, %zu bursts, %.2f ms to draw", g.inst.size(), g.bursts.size(),
                median(cpu));
    if (o.bench)
        std::printf(", %.3f ms on the card, 95%% below %.3f, %.0f MB", median(gpu), part(gpu, .95),
                    renderer->videoMemory() / 1048576.0);
    std::printf("\n");
    if (o.flicker)
        flicker.print();

    if (o.check) {
        const CheckResult r = checkClaims(g, shown.style, static_cast<float>(o.W),
                                          static_cast<float>(o.H), look->stream ? o.ui : 0);
        std::printf("%d areas, %zu problems\n", r.areas, r.problems.size());
        for (const std::string& p : r.problems)
            std::printf("  %s\n", p.c_str());
        return r.problems.empty() ? 0 : 1;
    }
    return 0;
}
