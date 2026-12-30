#include "render/atlas.h"

#include <algorithm>
#include <array>
#include <cmath>

using Microsoft::WRL::ComPtr;

namespace cx::wet {
namespace {

// Heights of the em in pixels that are rasterized. Text is between 13 and 24 most
// of the time, and a size that is one pixel off cannot be told from the right one.
constexpr std::array<int, 31> kSizes = {6,  7,  8,  9,  10, 11, 12, 13, 14,  15,  16,
                                        17, 18, 19, 20, 21, 22, 23, 24, 28,  32,  38,
                                        45, 54, 64, 76, 90, 108, 128, 152, 180};

constexpr int kGrid = 1 << (Atlas::kMips - 1);
constexpr int kRim  = 4;   // empty pixels around the ink
constexpr int kEdge = 2;   // how many of them belong to the quad

// When the atlas is too small for one frame, starting over each time would cost more
// than the missing letters.
constexpr int kFramesBetweenRestarts = 120;

std::size_t sizeFor(float px)
{
    if (!(px > kSizes.front()))
        return 0;
    // A little too large looks sharper than a little too small.
    const float want = px - 0.2f;
    const auto  it   = std::find_if(kSizes.begin(), kSizes.end(),
                                    [&](int s) { return static_cast<float>(s) >= want; });
    return it == kSizes.end() ? kSizes.size() - 1 : static_cast<std::size_t>(it - kSizes.begin());
}

int upToGrid(int v) { return (v + kGrid - 1) / kGrid * kGrid; }

} // namespace

bool Atlas::init(ID3D11Device* device, ID3D11DeviceContext* context, std::shared_ptr<FontSet> fonts)
{
    context_ = context;
    fonts_   = std::move(fonts);
    quick_.assign(kFonts * kSizes.size() * kQuick, kUnknown);

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = desc.Height = kSize;
    desc.MipLevels           = kMips;
    desc.ArraySize           = 1;
    desc.Format              = DXGI_FORMAT_R8_UNORM;
    desc.SampleDesc.Count    = 1;
    desc.Usage               = D3D11_USAGE_DEFAULT;
    desc.BindFlags           = D3D11_BIND_SHADER_RESOURCE;

    const std::vector<std::uint8_t> black(static_cast<std::size_t>(kSize) * kSize);
    D3D11_SUBRESOURCE_DATA          data[kMips]{};
    for (int m = 0; m < kMips; ++m) {
        data[m].pSysMem     = black.data();
        data[m].SysMemPitch = static_cast<UINT>(kSize >> m);
    }
    return SUCCEEDED(device->CreateTexture2D(&desc, data, &texture_)) &&
           SUCCEEDED(device->CreateShaderResourceView(texture_.Get(), nullptr, &view_));
}

void Atlas::beginFrame()
{
    ++framesSinceStart_;
    if (!full_ || framesSinceStart_ < kFramesBetweenRestarts)
        return;
    std::fill(quick_.begin(), quick_.end(), static_cast<std::uint32_t>(kUnknown));
    others_.clear();
    boxes_.clear();
    shelves_.clear();
    top_              = 0;
    full_             = false;
    framesSinceStart_ = 0;
    ++restarts_;
}

std::uint32_t& Atlas::slot(Font f, char32_t c, std::size_t size)
{
    const std::size_t group = static_cast<std::size_t>(f) * kSizes.size() + size;
    if (c < kQuick)
        return quick_[group * kQuick + c];
    return others_[static_cast<std::uint64_t>(group) << 32 | c];
}

bool Atlas::find(Font f, char32_t c, float px, GlyphBox& out)
{
    const std::size_t size = sizeFor(px);
    std::uint32_t&    s    = slot(f, c, size);
    if (s == kUnknown)
        s = add(f, c, size);
    if (s >= kFirstBox) {
        out = boxes_[s - kFirstBox];
        return true;
    }
    if (s == kEmpty)
        return false;

    // No room: any other size is better than a hole in a word.
    for (std::size_t d = 1; d < kSizes.size(); ++d) {
        for (const std::size_t next : {size + d, size - d}) {
            if (next >= kSizes.size())
                continue;
            if (const std::uint32_t other = slot(f, c, next); other >= kFirstBox) {
                out = boxes_[other - kFirstBox];
                return true;
            }
        }
    }
    return false;
}

std::uint32_t Atlas::add(Font f, char32_t c, std::size_t size)
{
    const GlyphSource& from = fonts_->source(f, c);
    const float        em   = static_cast<float>(kSizes[size]);
    if (!from.face)
        return kEmpty;
    if (full_)
        return kUnknown;
    if (!fonts_->rasterize(from, em, ink_))
        return kEmpty;

    const int w = upToGrid(ink_.width + 2 * kRim);
    const int h = upToGrid(ink_.height + 2 * kRim);
    int       x = 0, y = 0;
    if (!place(w, h, x, y)) {
        full_ = true;
        return kUnknown;
    }

    cell_.assign(static_cast<std::size_t>(w) * h, 0);
    for (int row = 0; row < ink_.height; ++row)
        std::copy_n(ink_.pixels.data() + static_cast<std::size_t>(row) * ink_.width, ink_.width,
                    cell_.data() + static_cast<std::size_t>(row + kRim) * w + kRim);
    upload(x, y, w, h);

    GlyphBox b;
    b.x0 = static_cast<float>(ink_.left - kEdge) / em + from.shift;
    b.y0 = static_cast<float>(ink_.top - kEdge) / em;
    b.x1 = static_cast<float>(ink_.left + ink_.width + kEdge) / em + from.shift;
    b.y1 = static_cast<float>(ink_.top + ink_.height + kEdge) / em;
    b.u0 = static_cast<float>(x + kRim - kEdge) / kSize;
    b.v0 = static_cast<float>(y + kRim - kEdge) / kSize;
    b.u1 = static_cast<float>(x + kRim + ink_.width + kEdge) / kSize;
    b.v1 = static_cast<float>(y + kRim + ink_.height + kEdge) / kSize;
    boxes_.push_back(b);
    return static_cast<std::uint32_t>(boxes_.size() - 1) + kFirstBox;
}

// Shelves of equal height, filled from the left.
bool Atlas::place(int w, int h, int& x, int& y)
{
    for (Shelf& s : shelves_) {
        if (s.height == h && s.used + w <= kSize) {
            x = s.used;
            y = s.y;
            s.used += w;
            return true;
        }
    }
    if (w > kSize || top_ + h > height_)
        return false;
    shelves_.push_back({top_, h, w});
    x = 0;
    y = top_;
    top_ += h;
    return true;
}

// cell_ with all its smaller versions, each the average of four pixels.
void Atlas::upload(int x, int y, int w, int h)
{
    for (int m = 0;; ++m) {
        const D3D11_BOX box{static_cast<UINT>(x >> m),       static_cast<UINT>(y >> m),       0,
                            static_cast<UINT>((x + w) >> m), static_cast<UINT>((y + h) >> m), 1};
        const int       stride = w >> m;
        context_->UpdateSubresource(texture_.Get(), static_cast<UINT>(m), &box, cell_.data(),
                                    static_cast<UINT>(stride), 0);
        if (m == kMips - 1)
            return;

        // In place: what is written lies before what is still to be read.
        const int half = stride / 2;
        for (int r = 0; r < (h >> m) / 2; ++r) {
            const std::uint8_t* a = cell_.data() + static_cast<std::size_t>(2 * r) * stride;
            const std::uint8_t* b = a + stride;
            for (int i = 0; i < half; ++i)
                cell_[static_cast<std::size_t>(r) * half + i] = static_cast<std::uint8_t>(
                    (a[2 * i] + a[2 * i + 1] + b[2 * i] + b[2 * i + 1] + 2) / 4);
        }
    }
}

} // namespace cx::wet
