#include "draw/canvas.h"

#include <algorithm>

namespace cx::wet {
namespace {

constexpr char32_t kEllipsis = 0x2026;

// Room around a shape for its soft edge, in units.
constexpr float kRectEdge = 2;
constexpr float kArcEdge  = 3;

Inst shape(Shape s)
{
    Inst i{};
    i.type = static_cast<float>(s);
    return i;
}

void corners(Inst& i, float x0, float y0, float x1, float y1)
{
    i.uv[0] = x0;
    i.uv[1] = y0;
    i.uv[2] = x1;
    i.uv[3] = y1;
}

} // namespace

// ------------------------------------------------------------------- basics

std::uint32_t hashOf(std::uint64_t x)
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return static_cast<std::uint32_t>(x);
}

void stroke(Canvas& g, const Curve& k, int n, float w0, float w1, Col c, float a0, float a1,
            float from, float to)
{
    V3 p = k.at(from);
    for (int i = 1; i <= n; ++i) {
        const float s0 = (i - 1.f) / n;
        const float s1 = static_cast<float>(i) / n;
        const V3    q  = k.at(from + (to - from) * s1);
        g.line(p, q, w0 + (w1 - w0) * s0, w0 + (w1 - w0) * s1, c, a0 + (a1 - a0) * s0,
               a0 + (a1 - a0) * s1);
        p = q;
    }
}

char32_t Canvas::decode(const std::string& s, std::size_t& i)
{
    const auto byte = [&](std::size_t at) { return static_cast<unsigned char>(s[at]); };

    const unsigned char c = byte(i++);
    if (c < 0x80)
        return c;
    if (c < 0xC0)
        return 0xFFFD;   // in the middle of a character that was cut

    int      more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
    char32_t v    = c & (0x3F >> more);
    while (more > 0 && i < s.size() && (byte(i) & 0xC0) == 0x80) {
        v = (v << 6) | (byte(i++) & 0x3F);
        --more;
    }
    return more == 0 ? v : 0xFFFD;
}

void Canvas::begin(Glyphs& glyphs, float scale, float dist)
{
    glyphs_ = &glyphs;
    scale_  = scale;
    dist_   = dist;
    busy    = false;
    still   = false;
    level   = 1;
    inst.clear();
    lights.clear();
    claims.clear();
    drawn.clear();
    bursts.clear();
    shocks.clear();
    trails.clear();
    raised_.clear();
    solids.begin(scale);
    trailsBefore = kOnTop;
}

void Canvas::push(Inst i)
{
    i.o   = i.o * scale_;
    i.u   = i.u * scale_;
    i.col = i.col * level;
    if (i.type == static_cast<float>(Shape::Line)) {
        i.v.x *= scale_;
        i.v.y *= scale_;
    } else {
        i.v = i.v * scale_;
    }
    inst.push_back(i);
}

// --------------------------------------------------------------------- text

float Canvas::widthOf(Font f, float size, const std::string& s) const
{
    float w = 0;
    forEach(s, [&](char32_t c) { w += glyphs_->advance(f, c); });
    return w * size;
}

float Canvas::width(Font f, float size, const Text& t) const { return widthOf(f, size, t.str()); }

void Canvas::note(const std::string& s, float size)
{
    if (record && !s.empty())
        drawn.push_back({s, size * scale_, busy, level});
}

void Canvas::glyph(Font f, char32_t ch, float size, V3 o, V3 ux, V3 uy, Col c)
{
    // How large it lands on screen decides which size of it is sampled.
    const float depth = std::max(dist_ + o.z * scale_, dist_ * 0.1f);
    const float px    = size * scale_ * len(uy) * dist_ / depth;

    GlyphBox g;
    if (!glyphs_->find(f, ch, px, g) || g.x1 <= g.x0)
        return;

    Inst i = shape(Shape::Glyph);
    i.o    = o + ux * (g.x0 * size) + uy * (g.y0 * size);
    i.u    = ux * ((g.x1 - g.x0) * size);
    i.v    = uy * ((g.y1 - g.y0) * size);
    corners(i, g.u0, g.v0, g.u1, g.v1);
    i.col = c;
    i.p1  = still ? 1.f : 0.f;
    push(i);
}

float Canvas::text(Font f, float size, V3 o, V3 ux, V3 uy, Col c, const Text& t, float maxW,
                   float share)
{
    const std::string& s = t.str();
    if (s.empty() || maxW <= 0 || share <= 0)
        return 0;
    note(s, size);

    const float ellipsis = glyphs_->advance(f, kEllipsis) * size;
    const bool  cut      = maxW < 1e8f && widthOf(f, size, s) > maxW;
    const auto  end      = share < 1 ? static_cast<std::size_t>(share * static_cast<float>(s.size()))
                                     : s.size();

    float w    = 0;
    bool  done = false;
    for (std::size_t i = 0; i < end && !done;) {
        const char32_t ch  = decode(s, i);
        const float    adv = glyphs_->advance(f, ch) * size;
        if (cut && w + adv > maxW - ellipsis) {
            glyph(f, kEllipsis, size, o + ux * w, ux, uy, c);
            w += ellipsis;
            done = true;
        } else {
            glyph(f, ch, size, o + ux * w, ux, uy, c);
            w += adv;
        }
    }
    return w;
}

float Canvas::ringText(Font f, float size, V3 centre, float r, float a0, float a1, Col c,
                       const Text& t)
{
    const std::string& s = t.str();
    float              a = a0;
    note(s, size);
    for (std::size_t i = 0; i < s.size();) {
        const char32_t ch  = decode(s, i);
        const float    adv = glyphs_->advance(f, ch) * size;
        const float    da  = adv / std::max(r, 1.f);
        if (a + da > a1)
            break;
        const float m = a + da / 2;
        const V3    d{std::sin(m), -std::cos(m), 0};
        const V3    u{-d.y, d.x, 0};
        glyph(f, ch, size, centre + d * r - u * (adv / 2), u, d * -1.f, c);
        a += da;
    }
    return a;
}

// ------------------------------------------------------------------- shapes

void Canvas::rect(V3 c, V3 ux, V3 uy, float hw, float hh, float radius, float border, Col col,
                  float fill, float occ)
{
    const float x = hw + kRectEdge;
    const float y = hh + kRectEdge;

    Inst i = shape(Shape::Rect);
    i.o    = c - ux * x - uy * y;
    i.u    = ux * (2 * x);
    i.v    = uy * (2 * y);
    corners(i, -x, -y, x, y);
    i.col    = col;
    i.p0     = occ;
    i.p1     = fill;
    i.prm[0] = hw;
    i.prm[1] = hh;
    i.prm[2] = radius;
    i.prm[3] = border;
    push(i);
}

void Canvas::dashedRect(V3 c, V3 ux, V3 uy, float hw, float hh, float border, Col col, float fill,
                        float occ, float dash, float phase)
{
    // The shader tells it by the radius, see common.hlsli.
    col.a = std::max(dash, 1.f);
    rect(c, ux, uy, hw, hh, -1 - (phase - std::floor(phase)), border, col, fill, occ);
}

void Canvas::arc(V3 c, V3 ux, V3 uy, float r, float w, float a0, float a1, Col col, float dashes,
                 float duty)
{
    const float R = r + w + kArcEdge;

    Inst i = shape(Shape::Arc);
    i.o    = c - ux * R - uy * R;
    i.u    = ux * (2 * R);
    i.v    = uy * (2 * R);
    corners(i, -1, -1, 1, 1);
    i.col    = col;
    i.p0     = dashes;
    i.p1     = duty;
    i.prm[0] = r / R;
    i.prm[1] = w / R;
    i.prm[2] = a0;
    i.prm[3] = a1;
    push(i);
}

void Canvas::glow(V3 c, float r, Col col, float power, float squash)
{
    Inst i = shape(Shape::Glow);
    i.o    = c - V3{r, r * squash, 0};
    i.u    = {2 * r, 0, 0};
    i.v    = {0, 2 * r * squash, 0};
    corners(i, -1, -1, 1, 1);
    i.col    = col;
    i.prm[0] = power;
    push(i);
}

void Canvas::shade(V3 c, float hw, float hh, float soft, float amount)
{
    // A glow in nine parts: its four quarters at the corners, stretched in between.
    const float x[] = {-hw - soft, -hw, hw, hw + soft}, y[] = {-hh - soft, -hh, hh, hh + soft};
    const float at[] = {-1, 0, 0, 1};
    for (std::size_t j = 0; j < 3; ++j)
        for (std::size_t k = 0; k < 3; ++k) {
            Inst i = shape(Shape::Glow);
            i.o    = c + V3{x[k], y[j], 0};
            i.u    = {x[k + 1] - x[k], 0, 0};
            i.v    = {0, y[j + 1] - y[j], 0};
            corners(i, at[k], at[j], at[k + 1], at[j + 1]);
            i.col    = {0, 0, 0, amount};
            i.prm[0] = 1.7f;
            push(i);
        }
}

void Canvas::quad(V3 o, V3 u, V3 v, Col col, float a00, float a10, float a01, float a11, float occ)
{
    Inst i = shape(Shape::Quad);
    i.o    = o;
    i.u    = u;
    i.v    = v;
    corners(i, 0, 0, 1, 1);
    i.col    = col;
    i.p0     = occ;
    i.prm[0] = a00;
    i.prm[1] = a10;
    i.prm[2] = a01;
    i.prm[3] = a11;
    push(i);
}

void Canvas::line(V3 a, V3 b, float wa, float wb, Col col, float aa, float ab, float dash)
{
    Inst i   = shape(Shape::Line);
    i.o      = a;
    i.u      = b;
    i.v      = {wa * .5f, wb * .5f, 0};
    i.col    = col;
    i.prm[0] = aa;
    i.prm[1] = ab;
    i.prm[2] = dash;
    push(i);
}

// ------------------------------------------------------------------- motion

void Canvas::emit(const Emitter& e)
{
    if (e.count <= 0 || (e.age >= 0 && e.age > e.life + e.stagger))
        return;

    // Lengths scale with everything else, times and shares do not.
    const auto s = [this](V3 v) { return v * scale_; };
    Burst      b;
    b.e          = e;
    b.e.at       = s(e.at);
    b.e.spreadX  = s(e.spreadX);
    b.e.spreadY  = s(e.spreadY);
    b.e.velocity = s(e.velocity);
    b.e.gravity  = s(e.gravity);
    b.e.target   = s(e.target);
    b.e.curve    = {s(e.curve.a), s(e.curve.b), s(e.curve.c), s(e.curve.d)};
    b.e.depth *= scale_;
    b.e.ball *= scale_;
    b.e.width *= scale_;
    b.e.outward *= scale_;
    b.e.wander *= scale_;
    b.e.size *= scale_;
    b.e.sizeEnd *= scale_;
    b.e.color    = e.color * level;
    b.e.colorEnd = e.colorEnd * level;
    b.before = inst.size();
    bursts.push_back(b);
}

void Canvas::shock(const Shock& s)
{
    constexpr float kFelt = .1f;   // units; less than that nobody sees
    const auto      left  = [](const Shock& q) { return q.power * std::exp(-q.age * q.decay); };
    if (s.age < 0 || left(s) < kFelt || s.width <= 0)
        return;

    Shock q = s;
    q.p     = s.p * scale_;
    q.power *= scale_;
    q.speed *= scale_;
    q.width *= scale_;
    const bool full = q.call && std::count_if(shocks.begin(), shocks.end(), [](const Shock& a) {
                                    return a.call;
                                }) >= kMostCallShocks;
    if (!full && shocks.size() < kMostShocks) {
        shocks.push_back(q);
        return;
    }
    // One of a call only takes the place of another when all of theirs are used.
    Shock* weakest = nullptr;
    for (Shock& a : shocks)
        if ((!full || a.call) && (!weakest || left(a) < left(*weakest)))
            weakest = &a;
    if (weakest && left(*weakest) < left(q))
        *weakest = q;
}

void Canvas::trail(std::size_t from)
{
    // Also when nothing leaves one right now: the old ones are still fading.
    trailsBefore = std::min(trailsBefore, from);
    trails.insert(trails.end(), inst.begin() + static_cast<std::ptrdiff_t>(from), inst.end());
}

void Canvas::overlay(std::size_t from)
{
    for (std::size_t i = from; i < inst.size(); ++i)
        if (inst[i].type < kAbove)
            inst[i].type += kAbove;
}

void Canvas::sortByDepth(std::size_t from)
{
    const auto depth = [](const Inst& i) {
        return i.type == static_cast<float>(Shape::Line) ? (i.o.z + i.u.z) * .5f
                                                         : i.o.z + (i.u.z + i.v.z) * .5f;
    };
    std::stable_sort(inst.begin() + static_cast<std::ptrdiff_t>(from), inst.end(),
                     [&](const Inst& a, const Inst& b) { return depth(a) > depth(b); });
}

void Canvas::liftRaised()
{
    for (const auto& [from, to] : raised_)
        for (std::size_t i = from; i < to; ++i) {
            const Inst top = inst[i];
            // An empty one stays, because bursts and trails count instances.
            inst[i]   = {};
            inst[i].o = top.o;
            inst.push_back(top);
        }
    raised_.clear();
}

void Canvas::claim(V3 c, V3 ux, V3 uy, float hw, float hh)
{
    const V3 x = ux * (hw * scale_), y = uy * (hh * scale_), m = c * scale_;
    claims.push_back({{m - x - y, m + x - y, m + x + y, m - x + y}});
}

void Canvas::pin(std::size_t from)
{
    for (std::size_t i = from; i < inst.size(); ++i) {
        if (inst[i].type == static_cast<float>(Shape::Glyph))
            inst[i].type = static_cast<float>(Shape::PinnedGlyph);
    }
}

} // namespace cx::wet
