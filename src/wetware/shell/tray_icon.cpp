#include "shell/tray_icon.h"

#include "shell/gdiplus_all.h"

#include <cstdint>
#include <vector>

#include <shellscalingapi.h>

namespace cx::wet {
namespace {

constexpr int kSizes[] = {16, 24, 32, 48, 64, 128, 256};

using Pixels = std::vector<std::uint32_t>;   // BGRA, not premultiplied

class ScreenDc {
public:
    ScreenDc() : dc_(GetDC(nullptr)) {}
    ~ScreenDc()
    {
        if (dc_)
            ReleaseDC(nullptr, dc_);
    }
    ScreenDc(const ScreenDc&)            = delete;
    ScreenDc& operator=(const ScreenDc&) = delete;
    HDC get() const { return dc_; }

private:
    HDC dc_;
};

BITMAPINFO topDown(int size)
{
    BITMAPINFO info{};
    info.bmiHeader.biSize        = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth       = size;
    info.bmiHeader.biHeight      = -size;
    info.bmiHeader.biPlanes      = 1;
    info.bmiHeader.biBitCount    = 32;
    info.bmiHeader.biCompression = BI_RGB;
    return info;
}

// Empty when the icon is not a square of 32 bit color.
Pixels pixelsOf(HICON icon, int* size)
{
    ICONINFO info{};
    if (!GetIconInfo(icon, &info))
        return {};
    Pixels pixels;
    BITMAP bitmap{};
    if (info.hbmColor && GetObjectW(info.hbmColor, sizeof(bitmap), &bitmap) &&
        bitmap.bmWidth == bitmap.bmHeight && bitmap.bmBitsPixel == 32) {
        *size = bitmap.bmWidth;
        pixels.resize(static_cast<size_t>(*size) * static_cast<size_t>(*size));
        BITMAPINFO     wanted = topDown(*size);
        const ScreenDc dc;
        if (GetDIBits(dc.get(), info.hbmColor, 0, static_cast<UINT>(*size), pixels.data(), &wanted,
                      DIB_RGB_COLORS) == 0)
            pixels.clear();
    }
    if (info.hbmColor)
        DeleteObject(info.hbmColor);
    if (info.hbmMask)
        DeleteObject(info.hbmMask);
    return pixels;
}

IconHandle iconFrom(const Pixels& pixels, int size)
{
    BITMAPINFO info  = topDown(size);
    void*      bits  = nullptr;
    HBITMAP    color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!color)
        return nullptr;
    std::copy(pixels.begin(), pixels.end(), static_cast<std::uint32_t*>(bits));

    // With an alpha channel the mask is not looked at, but it has to be there.
    const size_t            stride = static_cast<size_t>((size + 15) / 16 * 2);
    const std::vector<BYTE> none(stride * static_cast<size_t>(size), 0);
    HBITMAP                 mask = CreateBitmap(size, size, 1, 1, none.data());

    ICONINFO icon{};
    icon.fIcon    = TRUE;
    icon.hbmColor = color;
    icon.hbmMask  = mask;
    IconHandle made(mask ? CreateIconIndirect(&icon) : nullptr);
    DeleteObject(color);
    if (mask)
        DeleteObject(mask);
    return made;
}

Pixels scaled(Pixels from, int fromSize, int size)
{
    Gdiplus::Bitmap source(fromSize, fromSize, fromSize * 4, PixelFormat32bppARGB,
                           reinterpret_cast<BYTE*>(from.data()));
    Pixels          to(static_cast<size_t>(size) * static_cast<size_t>(size));
    Gdiplus::Bitmap target(size, size, size * 4, PixelFormat32bppARGB,
                           reinterpret_cast<BYTE*>(to.data()));
    Gdiplus::Graphics g(&target);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);

    // Without this the edges mix with the empty space around the picture.
    Gdiplus::ImageAttributes edges;
    edges.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
    if (g.DrawImage(&source, Gdiplus::Rect(0, 0, size, size), 0, 0, fromSize, fromSize,
                    Gdiplus::UnitPixel, &edges) != Gdiplus::Ok)
        return {};
    g.Flush(Gdiplus::FlushIntentionSync);
    return to;
}

} // namespace

IconHandle programIcon(int size)
{
    const HINSTANCE program = GetModuleHandleW(nullptr);
    int             from    = kSizes[ARRAYSIZE(kSizes) - 1];
    for (const int s : kSizes) {
        if (s >= size) {
            from = s;
            break;
        }
    }
    IconHandle icon(static_cast<HICON>(
        LoadImageW(program, MAKEINTRESOURCEW(1), IMAGE_ICON, from, from, LR_DEFAULTCOLOR)));
    if (!icon || from == size)
        return icon;

    int    actual = 0;
    Pixels pixels = pixelsOf(icon.get(), &actual);
    if (pixels.empty())
        return icon;
    pixels = scaled(std::move(pixels), actual, size);
    if (pixels.empty())
        return icon;
    IconHandle fitting = iconFrom(pixels, size);
    return fitting ? std::move(fitting) : std::move(icon);
}

IconHandle dimmedIcon(HICON icon, int size)
{
    int    actual = 0;
    Pixels pixels = pixelsOf(icon, &actual);
    if (pixels.empty())
        return nullptr;
    if (actual != size) {
        pixels = scaled(std::move(pixels), actual, size);
        if (pixels.empty())
            return nullptr;
    }
    for (std::uint32_t& p : pixels) {
        const std::uint32_t b = p & 0xFF, g = (p >> 8) & 0xFF, r = (p >> 16) & 0xFF;
        // Pulled towards the middle, so that it shows on a dark and on a light
        // taskbar.
        const std::uint32_t gray  = (((r * 54 + g * 183 + b * 19) >> 8) + 128) / 2;
        const std::uint32_t alpha = (p >> 24) * 45 / 100;
        p                         = alpha << 24 | gray << 16 | gray << 8 | gray;
    }
    return iconFrom(pixels, size);
}

int trayIconSize()
{
    UINT           x = 96, y = 96;
    const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (FAILED(GetDpiForMonitor(primary, MDT_EFFECTIVE_DPI, &x, &y)))
        x = GetDpiForSystem();
    return GetSystemMetricsForDpi(SM_CXSMICON, x);
}

} // namespace cx::wet
