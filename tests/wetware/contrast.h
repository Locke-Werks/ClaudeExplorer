#pragma once

#include "draw/canvas.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// How well text stands out from the finished picture behind it, as the contrast ratio of
// WCAG 2: (lighter + .05) / (darker + .05), of relative luminance.
//
// The picture is drawn once more without its letters. Below each letter lie cells a
// quarter of its line high, and the letter is laid over each of them as the renderer
// does it. The worst cell of the worst letter counts for a title, so a thin stalk that
// crosses one letter shows. The mean over a title would hide it.
namespace cx::check {

struct TextContrast {
    float worst  = 21;
    float x = 0, y = 0;   // of the worst letter, in pixels of the picture
    bool  header = false;
    bool  red    = false;
    int   letters = 0;
};

inline bool isLetter(const wet::Inst& i)
{
    const int type = static_cast<int>(i.type + .5f) % static_cast<int>(wet::Canvas::kAbove);
    return type == static_cast<int>(wet::Shape::Glyph) || type == static_cast<int>(wet::Shape::PinnedGlyph);
}

// The instances stay, since bursts and trails count them.
inline wet::Canvas withoutLetters(const wet::Canvas& g)
{
    wet::Canvas bare = g;
    for (wet::Inst& i : bare.inst)
        if (isLetter(i))
            i.col = {0, 0, 0, 0};
    return bare;
}

namespace contrast {

using Rgb = std::array<double, 3>;

// curve() of final.hlsl and back.
inline double curve(double x)
{
    return std::clamp((x * (2.51 * x + .03)) / (x * (2.43 * x + .59) + .14), 0., 1.);
}
inline double uncurve(double y)
{
    y              = std::min(y, .995);
    const double a = 2.51 - 2.43 * y, b = .03 - .59 * y, c = -.14 * y;
    return (-b + std::sqrt(b * b - 4 * a * c)) / (2 * a);
}
inline double luminance(const Rgb& c) { return .2126 * c[0] + .7152 * c[1] + .0722 * c[2]; }

struct Point {
    float x = 0, y = 0;
};

// The camera of common.hlsli, to pixels from the corner of the picture.
inline Point onPicture(const wet::Style& s, wet::V3 p, int W, int H)
{
    p              = {p.x - s.camX, p.y - s.camY, p.z - s.camZ};
    const float cy = std::cos(s.yaw), sy = std::sin(s.yaw);
    p              = {p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
    const float cp = std::cos(s.pitch), sp = std::sin(s.pitch);
    p              = {p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp};
    const float cr = std::cos(s.roll), sr = std::sin(s.roll);
    p              = {p.x * cr - p.y * sr, p.x * sr + p.y * cr, p.z};
    const float k  = s.dist / std::max(s.dist + p.z, 60.f);
    return {p.x * k + s.ox + static_cast<float>(W) / 2, p.y * k + s.oy + static_cast<float>(H) / 2};
}

} // namespace contrast

// One entry for each area that the look claimed for text and wrote into. `bgra` is the
// picture of withoutLetters(). A title that is just coming or going is left out: its ink
// has an alpha below 1.
inline std::vector<TextContrast> contrastOf(const wet::Canvas& g, const wet::Style& style,
                                            const std::vector<std::uint8_t>& bgra, int W, int H, float scale)
{
    using namespace contrast;
    std::array<double, 256> linear{};
    for (int i = 0; i < 256; ++i) {
        const double v                      = i / 255.;
        linear[static_cast<std::size_t>(i)] = v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
    }

    std::vector<TextContrast> all(g.claims.size());
    for (const wet::Inst& i : g.inst) {
        // Text of its own place lies in front of all. What flies by with a message does not.
        if (!isLetter(i) || i.type < wet::Canvas::kAbove || i.col.a < .98f)
            continue;
        const wet::V3 mid  = i.o + (i.u + i.v) * .5f;
        std::size_t   area = 0;
        while (area < g.claims.size() && !(mid.x >= g.claims[area].c[0].x && mid.x <= g.claims[area].c[2].x &&
                                           mid.y >= g.claims[area].c[0].y && mid.y <= g.claims[area].c[2].y))
            ++area;
        if (area == g.claims.size())
            continue;
        TextContrast& t = all[area];
        ++t.letters;
        t.header |= i.p1 >= .5f;   // Canvas::still
        const bool red = i.col.r > 3 * i.col.g && i.col.r > 3 * i.col.b;
        t.red |= red;

        const Point a = onPicture(style, i.o, W, H), b = onPicture(style, i.o + i.u + i.v, W, H);
        const float cell = std::max(3.f, 4 * scale);
        const int   nx = std::max(1, static_cast<int>(std::lround((b.x - a.x) / cell)));
        const int   ny = std::max(1, static_cast<int>(std::lround((b.y - a.y) / cell)));
        for (int cy = 0; cy < ny; ++cy)
            for (int cx = 0; cx < nx; ++cx) {
                const auto at = [](float from, float to, int k, int n) {
                    return static_cast<int>(std::floor(from + (to - from) * static_cast<float>(k) / static_cast<float>(n)));
                };
                const int x0 = std::clamp(at(a.x, b.x, cx, nx), 0, W - 1), x1 = std::clamp(at(a.x, b.x, cx + 1, nx), x0 + 1, W);
                const int y0 = std::clamp(at(a.y, b.y, cy, ny), 0, H - 1), y1 = std::clamp(at(a.y, b.y, cy + 1, ny), y0 + 1, H);
                Rgb behind{};
                for (int y = y0; y < y1; ++y)
                    for (int x = x0; x < x1; ++x)
                        for (std::size_t c = 0; c < 3; ++c)
                            behind[c] += linear[bgra[(static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4 + 2 - c]];
                // The lens takes light from the corners, as in final.hlsl.
                const double dx = (x0 + x1) * .5 / W - .5, dy = (y0 + y1) * .5 / H - .5;
                const double q = std::clamp((dx * dx + dy * dy - .12) / .5, 0., 1.);
                const double lens = .9 * (1 - style.vignette * q * q * (3 - 2 * q));
                const double ink[3] = {i.col.r, i.col.g, i.col.b};
                Rgb          text{};
                for (std::size_t c = 0; c < 3; ++c) {
                    behind[c] /= (x1 - x0) * (y1 - y0);
                    text[c] = curve(uncurve(behind[c]) * (1 - i.col.a) + ink[c] * lens);
                }
                const double lt = luminance(text), lb = luminance(behind);
                const auto   ratio = static_cast<float>((std::max(lt, lb) + .05) / (std::min(lt, lb) + .05));
                if (ratio < t.worst) {
                    t.worst = ratio;
                    t.x     = (a.x + b.x) / 2;
                    t.y     = (a.y + b.y) / 2;
                }
            }
    }
    std::erase_if(all, [](const TextContrast& t) { return !t.letters; });
    std::sort(all.begin(), all.end(), [](const TextContrast& a, const TextContrast& b) { return a.worst < b.worst; });
    return all;
}

} // namespace cx::check
