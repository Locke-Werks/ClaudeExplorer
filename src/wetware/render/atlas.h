#pragma once

#include "render/fonts.h"

#include <d3d11.h>

namespace cx::wet {

// Glyphs at the size they have on screen, in one texture that fills as they are
// needed. On the render thread only.
//
// Every glyph owns a cell whose sides are multiples of 8 pixels and lie on such a
// grid, with an empty rim. So its smaller versions hold nothing of its neighbours,
// and only the new cell is uploaded.
class Atlas final : public Glyphs {
public:
    static constexpr int kSize = 4096;
    static constexpr int kMips = 4;

    bool init(ID3D11Device* device, ID3D11DeviceContext* context, std::shared_ptr<FontSet> fonts);

    // Before a frame. Starts over when the last one ran out of room.
    void beginFrame();

    float advance(Font f, char32_t c) const override { return fonts_->advance(f, c); }
    bool  find(Font f, char32_t c, float px, GlyphBox& out) override;

    ID3D11ShaderResourceView* texture() const { return view_.Get(); }

    int  glyphs() const { return static_cast<int>(boxes_.size()); }
    int  restarts() const { return restarts_; }
    void setHeight(int h) { height_ = h; }   // for tests: less room

private:
    enum : std::uint32_t { kUnknown = 0, kEmpty = 1, kFirstBox = 2 };
    static constexpr std::size_t kQuick = 0x180;

    struct Shelf {
        int y = 0, height = 0, used = 0;
    };

    std::uint32_t& slot(Font f, char32_t c, std::size_t size);
    std::uint32_t  add(Font f, char32_t c, std::size_t size);
    bool           place(int w, int h, int& x, int& y);
    void           upload(int x, int y, int w, int h);

    Microsoft::WRL::ComPtr<ID3D11DeviceContext>      context_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          texture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;
    std::shared_ptr<FontSet>                         fonts_;

    std::vector<std::uint32_t>                       quick_;
    std::unordered_map<std::uint64_t, std::uint32_t> others_;
    std::vector<GlyphBox>                            boxes_;
    std::vector<Shelf>                               shelves_;
    int                                              top_    = 0;
    int                                              height_ = kSize;
    bool                                             full_   = false;
    int                                              framesSinceStart_ = 0;
    int                                              restarts_         = 0;

    GlyphInk                  ink_;    // reused
    std::vector<std::uint8_t> cell_;
};

} // namespace cx::wet
