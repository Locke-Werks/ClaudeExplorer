#pragma once

#include "render/renderer.h"

#include <windows.h>

#include <dwrite_3.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace cx::wet {

// Where a character comes from. `face` null means that nothing is drawn.
struct GlyphSource {
    IDWriteFontFace* face    = nullptr;   // kept alive by FontSet
    std::uint16_t    glyph   = 0;
    float            advance = 0;   // em
    float            scale   = 1;   // of the em, for a face that is not the font's own
    float            shift   = 0;   // em, moves the ink to the right
};

// Coverage of one glyph. `left` and `top` are its place relative to the pen.
struct GlyphInk {
    int                       left = 0, top = 0, width = 0, height = 0;
    std::vector<std::uint8_t> pixels;
};

// What stands behind Fonts.
class FontSet final : public Fonts {
public:
    ~FontSet() override;

    bool  init();
    float advance(Font f, char32_t c) const override { return source(f, c).advance; }

    // Stays where it is for as long as the fonts live.
    const GlyphSource& source(Font f, char32_t c) const;

    // False when there is no ink. `px` is the em in pixels.
    bool rasterize(const GlyphSource& s, float px, GlyphInk& out) const;

private:
    static constexpr char32_t kQuick = 0x180;   // looked up without a lock

    using Face = Microsoft::WRL::ComPtr<IDWriteFontFace>;

    void             load(std::size_t font) const;
    Face             systemFace(const wchar_t* family, int weight = 400) const;
    Face             bundledFace(const unsigned char* data, std::size_t size) const;
    GlyphSource      find(Font f, char32_t c) const;
    bool             fallback(Font f, char32_t c, GlyphSource& out) const;
    IDWriteFontFace* keep(const Face& face) const;

    Microsoft::WRL::ComPtr<IDWriteFactory5>              factory_;
    Microsoft::WRL::ComPtr<IDWriteInMemoryFontFileLoader> loader_;
    Microsoft::WRL::ComPtr<IDWriteFontFallback>          fallback_;
    float                                                cell_ = 0.6f;   // of Mono, em

    // Those of the system are filled once, by whoever asks for one first.
    mutable std::array<Face, kFonts>                            faces_;
    mutable std::array<std::array<GlyphSource, kQuick>, kFonts> quick_{};
    mutable std::array<std::once_flag, kFonts>                  loaded_;

    mutable std::shared_mutex                             mutex_;
    mutable std::unordered_map<std::uint32_t, GlyphSource> found_;
    mutable std::vector<Face>                              others_;
};

} // namespace cx::wet
