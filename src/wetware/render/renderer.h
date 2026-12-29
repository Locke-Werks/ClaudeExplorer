#pragma once

#include "draw/canvas.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct IDXGIAdapter;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;

// Draws a Canvas with Direct3D 11. One per graphics adapter, on the render
// thread only.
//
// Haze or the look's background at a quarter of the size, instances and particles
// in their order, trails, light shafts, seven steps of bloom, one pass for tone
// mapping. Linear FP16 up to the output. The budget is 2 ms at 2940x1848.
namespace cx::wet {

// Font files and metrics, shared by all renderers. Safe on any thread.
class Fonts : public Metrics {
public:
    // Cascadia Mono, or else Consolas, from the system, and Chakra Petch, which is
    // built into the program. Null when that fails.
    static std::shared_ptr<Fonts> load();
};

struct Output {
    bool  hdr         = false;   // the display is in HDR mode
    float sdrWhite    = 80;      // nits of SDR white, scRGB 1.0 is 80
    float peak        = 3;       // how far highlights go above white in HDR
    float fade        = 1;       // the whole picture, 0 is black
};

struct Picture {
    const Canvas&                 canvas;
    const Style&                  style;
    std::span<const std::uint8_t> background;   // Look::background
    double                        t = 0;
    int                           width = 0, height = 0;

    // Trails live on from frame to frame. `view` says whose they are, one for
    // each monitor. `dt` is the time since that view's last frame in seconds;
    // 0 or less starts without old trails.
    int   view = 0;
    float dt   = 0;
};

// Where the time of one picture goes on the card, in ms.
struct PassTimes {
    double total = 0, background = 0, trails = 0, shapes = 0, bloom = 0, shafts = 0, final = 0;
};

class Renderer {
public:
    enum class Kind { Hardware, Software };

    virtual ~Renderer() = default;

    // `adapter` null is the default one. Null when the device cannot be made.
    // `debug` turns on the debug layer of Direct3D and fails where that is not
    // installed.
    static std::unique_ptr<Renderer> create(std::shared_ptr<Fonts> fonts, IDXGIAdapter* adapter,
                                            Kind kind, bool debug = false);

    virtual ID3D11Device*        device()  = 0;
    virtual ID3D11DeviceContext* context() = 0;

    // The atlas for this frame. Call it once before the canvas is filled: it may
    // start over with an empty atlas when the old one is full.
    virtual Glyphs& beginGlyphs() = 0;

    // Into a target of the picture's size. FP16 targets get scRGB, others sRGB.
    // Leaves no target or texture bound.
    virtual void render(const Picture& p, const Output& o, ID3D11RenderTargetView* target) = 0;

    // Offscreen, as sRGB BGRA8. For tests and pictures. False when it failed.
    virtual bool renderToPixels(const Picture& p, std::vector<std::uint8_t>& bgra) = 0;

    // GPU time of one recent picture in ms, 0 while unknown. Never waits.
    virtual double    gpuMs() const     = 0;
    virtual PassTimes passTimes() const = 0;

    // Halves the background and bloom sizes and leaves out every other particle.
    virtual void setReduced(bool reduced) = 0;

    // The device is gone, or it could not make what a picture needs. Throw the
    // renderer away and make a new one.
    virtual bool lost() const = 0;

    // Bytes on the card, for the budget. 0 when unknown.
    virtual std::uint64_t videoMemory() const = 0;
};

// PNG through WIC. For tools and tests.
bool writePng(const std::wstring& file, int width, int height,
              const std::vector<std::uint8_t>& bgra);

} // namespace cx::wet
