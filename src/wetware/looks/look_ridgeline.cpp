#include "draw/core.h"
#include "draw/motion.h"
#include "looks/looks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <windows.h>

#include "kBg_ridgeline.h"

// Two old macros of windows.h.
#undef near
#undef far

// Ridgeline: every session is a mountain range that is one hour wide. Now is at the
// right, an hour ago at the left, and its height is how dense its calls were.
//
// What happens to a session happens to its ground: it is thrust up, breaks, sinks and
// shakes, and light runs along its crest and down its slopes. The wind blows from now
// into the past.
//
// The land is measured in units of a picture 2940 wide ("land units"), so that it is
// the same on every monitor, and only panels and names follow the scale of the
// layout. All depths and distances of the camera are in land units too.
//
// Every range stands on a plane of its own, and all of them on one ground that recedes:
// the further back, the narrower towards the middle, the higher up and the fainter. x
// along a range is its own, in time, and `Range::w` takes it to the picture. Heights and
// places of panels are those of the picture.
namespace cx::wet {
namespace {

constexpr Col kPeach{1.0f, .46f, .35f};
constexpr Col kCoral{1.0f, .30f, .30f};
constexpr Col kOrchid{.80f, .27f, .62f};
constexpr Col kPlum{.36f, .20f, .78f};
constexpr Col kCream{1.0f, .84f, .70f};
constexpr Col kAsh{.42f, .36f, .56f};
constexpr Col kWater{.20f, .62f, .74f};
// kRed for what is bright enough to bloom, which would turn it pink.
constexpr Col kEmber{1.0f, .014f, .018f};
constexpr Col kAmber{1.0f, .44f, .07f};

constexpr float kWide  = 2940;
constexpr float kLeft  = -kWide / 2;
constexpr float kRight = kWide / 2;
constexpr float kDist  = 2600;         // of the camera
constexpr float kNowX  = kRight - 122;   // far enough in to stay in the picture

constexpr float kFarWide = .64f;   // how wide the range on the skyline is, the one in front is 1
constexpr float kStill   = .82f;   // and one where the camera's way moves nothing

// The camera goes round an ellipse and keeps looking at the middle of the land: what is
// near slides one way and what is far the other. The layout leaves it the room.
constexpr float  kAside = 230, kUp = 80;
constexpr double kOnce  = 28;   // seconds

constexpr float kFarLight = .55f;   // what the air leaves of the light on the skyline
constexpr float  kTilt  = .13f;  // of the panels at the sides

// ------------------------------------------------------------------ terrain

constexpr float kStep = 10;
constexpr float kOver = 160;   // how far the land reaches past its hour
constexpr float kEdge = kRight + 160;   // from the middle to beyond the picture, wherever the camera is
constexpr int   kSamples = static_cast<int>((kWide + 2 * kOver) / kStep) + 1;
using Profile = std::array<float, kSamples>;

constexpr float        kFirstX = kLeft - kOver;
constexpr std::int64_t kHour   = 3'600'000;

float sampleX(int j) { return kFirstX + static_cast<float>(j) * kStep; }

// 0 is now, .5 is five minutes ago, 1 is an hour ago.
float axis(std::int64_t age)
{
    static const float whole = std::log(121.f);
    return std::log(1 + static_cast<float>(std::max<std::int64_t>(age, 0)) / 30'000.f) / whole;
}
float xOfAge(std::int64_t age) { return kNowX - axis(age) * (kNowX - kLeft); }

// What one call adds to the land: a wide part for the massif and a narrow one for the
// summit. The same for every call, wherever it lies.
constexpr int   kReach     = 45;    // samples to either side
constexpr float kBumpArea  = 155;   // land units
const std::array<float, 2 * kReach + 1>& bump()
{
    static const auto table = [] {
        std::array<float, 2 * kReach + 1> t{};
        const auto at = [](float x) { return .60f / std::cosh(x / 62) + .80f / std::cosh(x / 15); };
        for (int i = -kReach; i <= kReach; ++i)
            t[static_cast<std::size_t>(i + kReach)] =
                at(static_cast<float>(i) * kStep) - at(kReach * kStep);
        return t;
    }();
    return table;
}

// The last minutes of a call's hour, so that it does not vanish from one frame to the
// next.
float fading(std::int64_t age)
{
    return std::clamp(static_cast<float>(kHour - age) / 300'000.f, 0.f, 1.f);
}

// How dense the calls are along the hour. `grown` says how much of a call is there. Puts
// the x of each call of the session into `xs`, for those that need it again.
template <class F>
Profile densityOf(const Session& s, std::int64_t now, F grown, std::vector<float>* xs = nullptr)
{
    if (xs)
        xs->reserve(s.calls.size());
    // Into bins first: there may be thousands of calls and only a few hundred bins.
    constexpr int               kBins = kSamples + 2 * kReach;
    std::array<float, kBins>    bins{};
    for (const std::int64_t at : s.calls) {
        const std::int64_t age = now - at;
        const bool         in  = age >= 0 && age < kHour;
        const float        x   = in ? xOfAge(age) : 0;
        if (xs)
            xs->push_back(x);
        if (!in)
            continue;
        const float w = grown(at) * fading(age);
        const float q = (x - kFirstX) / kStep + kReach;
        const int   j = std::clamp(static_cast<int>(q), 0, kBins - 2);
        const float u = q - static_cast<float>(j);
        bins[static_cast<std::size_t>(j)] += w * (1 - u);
        bins[static_cast<std::size_t>(j) + 1] += w * u;
    }

    Profile     d{};
    const auto& k = bump();
    for (int b = 0; b < kBins; ++b) {
        const float w = bins[static_cast<std::size_t>(b)];
        if (w <= 0)
            continue;
        const int   middle = b - kReach;
        const int   from = std::max(0, middle - kReach), to = std::min(kSamples - 1, middle + kReach);
        const float* t = k.data() + (from - middle + kReach);
        float*       o = d.data() + from;
        for (int i = 0; i <= to - from; ++i)
            o[i] += w * t[i];
    }
    return d;
}

// From density to height, 0 to 1. Steep piles are compressed, by the same curve for
// every range, so that heights can be compared. With many hundred calls that alone
// would leave a flat table, so the denser it gets the more of the differences between
// neighbors is given back.
constexpr float kLeastTop = 6;
void shape(Profile& p, float top)
{
    const float whole = std::log1p(top * .7f), each = 1 / whole;
    for (float& v : p)
        v = v > 0 ? std::log1p(v * .7f) * each : 0;
    const float dense = std::clamp(whole - 3, 0.f, 1.6f);
    if (dense <= 0)
        return;

    constexpr int                    kAround = 14;   // samples
    std::array<float, kSamples + 1> sum{};
    for (std::size_t j = 0; j < kSamples; ++j)
        sum[j + 1] = sum[j] + p[j];
    for (int j = 0; j < kSamples; ++j) {
        const int   a = std::max(0, j - kAround), b = std::min(kSamples, j + kAround + 1);
        const float wide = (sum[static_cast<std::size_t>(b)] - sum[static_cast<std::size_t>(a)]) /
                           static_cast<float>(b - a);
        float&      v    = p[static_cast<std::size_t>(j)];
        if (v > 0)
            v = std::clamp(std::pow(v, 1 + .45f * dense) + 1.1f * dense * (v - wide), 0.f, 1.08f);
    }
}
float topOf(const std::vector<Profile>& all)
{
    float top = kLeastTop;
    for (const Profile& p : all)
        top = std::max(top, *std::max_element(p.begin(), p.end()));
    return top;
}

float heightAt(const Profile& h, float x)
{
    const float f = std::clamp((x - kFirstX) / kStep, 0.f, kSamples - 1.01f);
    const auto  j = static_cast<std::size_t>(f);
    return h[j] + (h[j + 1] - h[j]) * (f - static_cast<float>(j));
}

// The ground is curved a little, like a horizon.
float bow(float x)
{
    const float u = x / kRight;
    return -16 * u * u;
}

// ------------------------------------------------------- where a range stands

// In land units. Kept in Place::v, which is blended as it is.
struct Stand {
    float base  = 0;   // y of its foot
    float amp   = 0;   // its highest possible summit
    float depth = 0;   // 0 on the skyline, 1 in front
    float tint  = 0;   // its color, from plum over coral to peach
    float gap   = 0;   // to the range behind it
};

// Goes evenly with the height of the foot in the picture, as on a level ground.
float wideOf(float depth) { return kFarWide + (1 - kFarWide) * depth; }
float zOf(float depth) { return kDist * (kStill / wideOf(depth) - 1); }
float growth(float z) { return (kDist + z) / kDist; }
// How far the picture at this depth moves for one unit of the camera's way.
float slideOf(float depth) { return 1 - wideOf(depth) / kStill; }

float crestOf(const Stand& s, const Profile& h, float x)
{
    return s.base + bow(x) - s.amp * heightAt(h, x);
}
// The same at an x of the picture.
float crestSeen(const Stand& s, const Profile& h, float x)
{
    return crestOf(s, h, x / wideOf(s.depth));
}

// The greatest range on the skyline, the plains close together below it, then ranges
// that grow towards the eye. `order` is from far to near, `under` the room that the
// front range needs below it for its name.
std::vector<Stand> standsFor(const std::vector<Profile>& heights, float H, float top,
                             float under, std::vector<std::size_t>& order)
{
    const std::size_t  n = heights.size();
    std::vector<float> mass(n);
    for (std::size_t i = 0; i < n; ++i) {
        for (const float v : heights[i])
            mass[i] += v / kSamples;
    }

    std::vector<std::size_t> hills, plains;
    for (std::size_t i = 0; i < n; ++i)
        (mass[i] > .012f ? hills : plains).push_back(i);
    std::stable_sort(hills.begin(), hills.end(),
                     [&](std::size_t a, std::size_t b) { return mass[a] > mass[b]; });
    if (hills.size() > 2)
        std::reverse(hills.begin() + 1, hills.end());
    const std::size_t first = std::min<std::size_t>(1, hills.size());
    order                   = hills;
    order.insert(order.begin() + static_cast<std::ptrdiff_t>(first), plains.begin(), plains.end());
    const auto isPlain = [&](std::size_t k) { return k >= first && k < first + plains.size(); };

    // Heights are for a picture of 1848 and follow its shape.
    const float tall  = (H - top) / 1598;
    const float amp0  = (n == 1 ? 760.f : n < 3 ? 640.f : n < 4 ? 470.f : 262.f) * tall;
    const float back  = n == 1 ? H / 2 - std::max(310 * tall, under)
                               : -H / 2 + top + amp0 + (n < 4 ? 78.f : 52.f) * tall;   // see kCeiling
    const float front = H / 2 - std::max((n < 4 ? 190.f : 128.f) * tall, under);

    // A few ranges share the whole height, also those with little on them, or the middle
    // of the picture would be empty.
    const bool few    = n < 7;
    const auto weight = [&](std::size_t k) {
        return isPlain(k) ? (few ? .75f : 0.f)
                          : 1 + .5f * static_cast<float>(k) / static_cast<float>(n);
    };
    float sum = 0;
    for (std::size_t k = 1; k < n; ++k)
        sum += weight(k);
    const float all  = front - back;
    const float low  = sum > 0 ? std::min(92 * tall, all / static_cast<float>(n))
                               : all / std::max(1.f, static_cast<float>(n) - 1);
    const float rest = all - (sum > 0 && !few ? low * static_cast<float>(plains.size()) : 0);

    std::vector<Stand> out(n);
    float              y = back;
    for (std::size_t k = 0; k < n; ++k) {
        const float gap = k == 0               ? 0
                          : isPlain(k) && !few ? low
                                               : rest * weight(k) / (few ? sum : std::max(sum, 1.f));
        y += gap;
        Stand& s = out[order[k]];
        s.base   = y;
        s.gap    = k ? gap : 300 * tall;
        s.depth  = n > 1 ? (y - back) / std::max(all, 1.f) : .75f;
        s.tint   = n < 3 ? (k ? 1.f : .16f) : static_cast<float>(k) / static_cast<float>(n - 1);
        const float most = (n < 4 ? 470.f : 380.f) * wideOf(s.depth) * tall;
        s.amp            = k ? std::min(most, std::max(150 * tall, gap * 2.1f)) : amp0;
    }
    return out;
}

// ------------------------------------------------------------------- places

constexpr float kNameSize = 27, kStateSize = 14.5f;
constexpr float kNameH    = kNameSize + kStateSize + 20;   // of the box of a name, look units
constexpr float kNameGap  = 9;                             // from the foot of the range to it

// How much mountain an area hides. Counts the crests that can be seen in it, and
// their slopes a little.
class Cover {
public:
    Cover(const std::vector<Stand>& stands, const std::vector<Profile>& heights,
          const std::vector<std::size_t>& order, float H)
        : top_(-H / 2), rows_(static_cast<int>(H / kCell) + 1),
          sum_(static_cast<std::size_t>((kCols + 1) * (rows_ + 1)))
    {
        for (int c = 0; c < kCols; ++c) {
            const float x    = kLeft + (static_cast<float>(c) + .5f) * kCell;
            float       roof = H / 2;   // the highest crest in front
            for (std::size_t k = order.size(); k-- > 0;) {
                const std::size_t i    = order[k];
                const float       own  = x / wideOf(stands[i].depth);
                const float       h    = heightAt(heights[i], own);
                const float       y    = crestSeen(stands[i], heights[i], x);
                const float       foot = std::min(roof, stands[i].base);
                for (float v = y; v < foot; v += kCell)
                    at(c + 1, row(v) + 1) += h * h * (v == y ? 1.f : .06f);
                // Where the newest calls appear, and the fire of one that waits.
                if (std::fabs(own - kNowX) < 50)
                    for (float v = stands[i].base - 150; v < stands[i].base; v += kCell)
                        at(c + 1, row(v) + 1) += 3;
                roof = std::min(roof, y);
            }
        }
        for (int r = 1; r <= rows_; ++r)
            for (int c = 1; c <= kCols; ++c)
                at(c, r) += at(c - 1, r) + at(c, r - 1) - at(c - 1, r - 1);
    }

    // About 7 for an area that hides one whole summit over its full width.
    float of(float x, float y, float hw, float hh) const
    {
        const int   c0 = col(x - hw), c1 = col(x + hw) + 1;
        const int   r0 = row(y - hh), r1 = row(y + hh) + 1;
        const float s  = at(c1, r1) - at(c0, r1) - at(c1, r0) + at(c0, r0);
        return s * 7 / static_cast<float>(c1 - c0);
    }

private:
    static constexpr float kCell = 20;
    static constexpr int   kCols = static_cast<int>(kWide / kCell);

    int col(float x) const { return std::clamp(static_cast<int>((x - kLeft) / kCell), 0, kCols - 1); }
    int row(float y) const { return std::clamp(static_cast<int>((y - top_) / kCell), 0, rows_ - 1); }
    std::size_t index(int c, int r) const { return static_cast<std::size_t>(r * (kCols + 1) + c); }
    float&      at(int c, int r) { return sum_[index(c, r)]; }
    float       at(int c, int r) const { return sum_[index(c, r)]; }

    float              top_;
    int                rows_;
    std::vector<float> sum_;
};

// A name or a panel, in land units, and how the camera's way moves it: see slideOf().
struct Stood : Box {
    float slide = 0;
};

// The free ground for them. It leaves two of them as much room as the camera can take
// from it, which is little between neighbors in depth and much between near and far.
class Field {
public:
    float x0 = 0, x1 = 0, y0 = 0, y1 = 0, gap = 0;

    static float halfW(const Box& b, float x)
    {
        const float u = std::min(std::fabs(x) / kRight, 1.f);
        return b.hw * (1 + b.bulge * u * u);
    }
    static float halfH(const Box& b, float x, float y)
    {
        const float u = std::min(std::fabs(x) / kRight, 1.f);
        return b.hh + b.lean * u * std::fabs(y);
    }

    void put(const Stood& b)
    {
        Area a;
        a.x     = b.x;
        a.y     = b.y;
        a.hw    = halfW(b, b.x) + gap;
        a.hh    = halfH(b, b.x, b.y) + gap;
        a.slide = b.slide;
        taken_.push_back(a);
    }

    // Whether b may stand at (x, y). If something is in the way, `next` is the first x
    // to the right where that one no longer is.
    bool free(const Stood& b, float x, float y, float& next) const
    {
        const float hw = halfW(b, x), hh = halfH(b, x, y);
        const float aside = kAside * std::fabs(b.slide), up = kUp * std::fabs(b.slide);
        next              = x;
        if (y - hh - up < y0 || y + hh + up > y1 || x + hw + aside > x1) {
            next = std::numeric_limits<float>::max();
            return false;
        }
        if (x - hw - aside < x0) {
            next = x0 + b.hw + aside;
            return false;
        }
        for (const Area& a : taken_) {
            const float apart = std::fabs(a.slide - b.slide);
            if (std::fabs(a.x - x) < a.hw + hw + kAside * apart &&
                std::fabs(a.y - y) < a.hh + hh + kUp * apart) {
                next = a.x + a.hw + b.hw + kAside * apart;
                return false;
            }
        }
        return true;
    }

    // The cheapest free place. `cost` gets (x, y).
    template <class F> bool best(Stood& b, float yFrom, float yTo, F cost) const
    {
        constexpr float kDx = 14, kDy = 12;
        float           least = std::numeric_limits<float>::max();
        Stood           found = b;
        for (float y = std::max(yFrom, y0 + b.hh); y <= yTo; y += kDy) {
            for (float x = x0 + b.hw; x <= x1;) {
                float next = 0;
                if (!free(b, x, y, next)) {
                    if (next > x1)
                        break;
                    x += kDx * std::max(1.f, std::floor((next - x) / kDx));
                    continue;
                }
                if (const float c = cost(x, y); c < least) {
                    least   = c;
                    found.x = x;
                    found.y = y;
                }
                x += kDx;
            }
        }
        b = found;
        return least < std::numeric_limits<float>::max();
    }

private:
    struct Area {
        float x, y, hw, hh, slide;
    };
    std::vector<Area> taken_;
};

Stood boxOf(float w, float h, float depth)
{
    const float z = zOf(depth), k = growth(z);
    Stood       b;
    reach(b, w * k, h * k, z, kDist, kRight, {0, 0, kTilt, 0, 0, 0});
    b.slide = slideOf(depth);
    return b;
}

// Everything the search for places works on, in land units.
struct Search {
    LayoutTask&                     task;
    float                           u;   // look units for one land unit
    Field                           field;
    std::vector<Stand>              stands;
    std::vector<Profile>            heights;
    std::vector<std::size_t>        order;
    std::vector<float>              nameW;   // look units
    std::vector<Stood>              names, panels;
    std::vector<char>               placed;   // panels
    int                             homeless = 0;
};

const Session& sessionAt(const LayoutTask& t, std::size_t i)
{
    return t.scene.sessions[static_cast<std::size_t>(t.sessions[i])];
}

// The width stays the same whatever the state says, since a name keeps its place.
float nameWidth(const Metrics& m, const Session& s, std::size_t n)
{
    float w = 0;
    Canvas::forEach(s.name.str(), [&](char32_t c) { w += m.advance(Font::Head, c) * kNameSize; });
    return std::clamp(w, n < 10 ? 360.f : 330.f, n < 10 ? 540.f : 440.f) + 20;
}

// Each terminal together with the name under it, standing on the crest of its range.
void placeNames(Search& s, const Cover& cover, const std::vector<int>& terminal)
{
    const std::size_t n    = s.stands.size();
    const int         cols = n < 3 ? 2 : 5;
    const float       nameH = kNameH / s.u, nameGap = kNameGap / s.u;

    for (std::size_t k = 0; k < n; ++k) {
        const std::size_t i     = s.order[k];
        const Stand&      stand = s.stands[i];
        const float       wide  = wideOf(stand.depth);
        Stood             name  = boxOf(s.nameW[i] / s.u, nameH, stand.depth);

        const int t = terminal[i];
        if (t >= 0 && !s.placed[static_cast<std::size_t>(t)]) {
            Stood&      term = s.panels[static_cast<std::size_t>(t)];
            const float right = s.field.x1 * wide - term.hw;
            const float left  = n < 3 ? 0.f : (s.field.x0 + 200) * wide + term.hw;
            const float want =
                right - (right - left) * static_cast<float>((k * 2) % static_cast<std::size_t>(cols)) /
                            static_cast<float>(cols - 1);
            const float shift = term.hw - name.hw;

            // What a name would cost under a terminal at x, on either side of it.
            const auto nameAt = [&](float x) { return stand.base + bow(x / wide) + nameGap + nameH / 2; };
            Stood      bestName = name;
            const auto cost     = [&](float x, float y) {
                float least = std::numeric_limits<float>::max();
                for (const int side : {0, 1}) {
                    const float nx = side ? x + shift : x - shift, ny = nameAt(nx);
                    float       next = 0;
                    if (y + term.hh + s.field.gap > ny - name.hh || !s.field.free(name, nx, ny, next))
                        continue;
                    least = std::min(least, static_cast<float>(side) * 8 +
                                                160 * cover.of(nx, ny, name.hw, name.hh));
                }
                if (least == std::numeric_limits<float>::max())
                    return least;
                const float up = stand.base - 14 - term.hh - y;
                return least + std::fabs(x - want) * .4f + std::fabs(up) * 3.4f +
                       420 * cover.of(x, y, term.hw, term.hh);
            };
            if (s.field.best(term, stand.base - 440 - term.hh, stand.base + 40 - term.hh, cost)) {
                float least = std::numeric_limits<float>::max();
                for (const int side : {0, 1}) {
                    const float nx = side ? term.x + shift : term.x - shift, ny = nameAt(nx);
                    float       next = 0;
                    if (term.y + term.hh + s.field.gap > ny - name.hh ||
                        !s.field.free(name, nx, ny, next))
                        continue;
                    const float c =
                        static_cast<float>(side) * 8 + 160 * cover.of(nx, ny, name.hw, name.hh);
                    if (c < least) {
                        least      = c;
                        bestName.x = nx;
                        bestName.y = ny;
                    }
                }
                s.names[i] = bestName;
                s.field.put(term);
                s.field.put(bestName);
                s.placed[static_cast<std::size_t>(t)] = 1;
                continue;
            }
        }

        // Without a terminal, or without room for both: the name alone, as close to
        // the foot of its range as it gets.
        const float foot = stand.base + nameGap + nameH / 2;
        const float want = s.field.x1 * wide - name.hw;
        const bool  ok   = s.field.best(name, foot - 16, foot + 130, [&](float x, float y) {
            return std::fabs(y - foot - bow(x / wide)) * 8 + std::fabs(want - x) * .15f +
                   160 * cover.of(x, y, name.hw, name.hh);
        });
        if (!ok) {
            name.x = 0;
            name.y = foot;
            ++s.homeless;
        }
        s.names[i] = name;
        s.field.put(name);
    }
}

// Subagents, tools and task lists along the range of their session, next to its
// terminal.
void placePanels(Search& s, const Cover& cover, const std::vector<int>& terminal,
                 const std::vector<std::size_t>& slot)
{
    for (const std::size_t i : s.order) {
        const Stand& stand = s.stands[i];
        const int    t     = terminal[i];
        for (std::size_t j = 0; j < s.panels.size(); ++j) {
            if (s.placed[j] || slot[j] != i)
                continue;
            Stood&       b    = s.panels[j];
            const Stood& home = t >= 0 && s.placed[static_cast<std::size_t>(t)]
                                   ? s.panels[static_cast<std::size_t>(t)]
                                   : s.names[i];
            // Once one has no place the attempt has failed, and the rest need no search.
            const bool ok =
                s.homeless == 0 &&
                s.field.best(b, s.field.y0, s.field.y1, [&](float x, float y) {
                    const float foot = y + b.hh - (stand.base - 14);
                    const float dx   = std::max(0.f, std::fabs(x - home.x) - home.hw - b.hw);
                    return dx + (foot < 0 ? -foot * .9f : foot * 2.2f) + (x < home.x ? 30.f : 0.f) +
                           260 * cover.of(x, y, b.hw, b.hh);
                });
            if (!ok) {
                b.x = std::clamp(home.x, s.field.x0 + b.hw, std::max(s.field.x0 + b.hw, s.field.x1 - b.hw));
                b.y = std::clamp(stand.base - b.hh, s.field.y0 + b.hh,
                                 std::max(s.field.y0 + b.hh, s.field.y1 - b.hh));
                ++s.homeless;
            }
            s.field.put(b);
            s.placed[j] = 1;
        }
    }
}

bool layout(LayoutTask& task, Layout& out)
{
    const std::size_t n = task.sessions.size();
    if (n == 0) {
        out.scale = task.fitScale(1, .5f, 1.2f);
        return true;
    }

    float area = static_cast<float>(n) * 520 * 84;
    for (const Wanted& w : task.wanted)
        area += (w.w + 34) * (w.h + 34);
    out.scale = task.previous ? task.previous->scale
                              : task.fitScale(area, n < 3 ? .27f : .64f, n < 3 ? 1.45f : 1.08f);

    const float land = task.W / kWide;   // pixels for one land unit
    const float H    = task.H / land;
    const float top  = task.streamH() / land + 14;

    Search s{task, land / out.scale, {}, {}, {}, {}, {}, {}, {}, {}, 0};
    s.field.x0  = kLeft + 20;
    s.field.x1  = std::min(kRight - 20, kNowX - 34);
    s.field.y0  = -H / 2 + top;
    s.field.y1  = H / 2 - 14;
    s.field.gap = 14 / s.u;

    for (std::size_t i = 0; i < n; ++i)
        s.heights.push_back(densityOf(sessionAt(task, i), task.scene.madeMs,
                                      [](std::int64_t) { return 1.f; }));
    const float most = topOf(s.heights);
    for (Profile& p : s.heights)
        shape(p, most);

    s.names.resize(n);
    s.nameW.resize(n);
    if (task.previous) {
        s.stands.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const Place* p = task.previous->session(sessionAt(task, i).key);
            s.stands[i]    = {p->v[0], p->v[1], p->v[2], p->v[3], p->v[4]};
            s.nameW[i]     = p->w;
            s.order.push_back(i);
        }
        std::stable_sort(s.order.begin(), s.order.end(), [&](std::size_t a, std::size_t b) {
            return s.stands[a].base < s.stands[b].base;
        });
    } else {
        const float under = H / 2 - s.field.y1 + kUp * std::fabs(slideOf(1)) +
                            (kNameH + kNameGap) / s.u + 24;
        s.stands = standsFor(s.heights, H, top, under, s.order);
        for (std::size_t i = 0; i < n; ++i)
            s.nameW[i] = nameWidth(task.metrics, sessionAt(task, i), n);
    }
    const Cover cover(s.stands, s.heights, s.order, H);

    std::vector<int>         terminal(n, -1);
    std::vector<std::size_t> slot;
    for (std::size_t j = 0; j < task.wanted.size(); ++j) {
        const Wanted& w = task.wanted[j];
        const auto    i = static_cast<std::size_t>(
            std::find(task.sessions.begin(), task.sessions.end(), w.session) - task.sessions.begin());
        slot.push_back(i);
        if (w.kind == PanelKind::Terminal)
            terminal[i] = static_cast<int>(j);
        Stood b = boxOf(w.w / s.u, w.h / s.u, s.stands[i].depth);
        if (const Place* p = task.kept(w)) {
            b.x = p->x / s.u;
            b.y = p->y / s.u;
            s.field.put(b);
            s.placed.push_back(1);
        } else {
            s.placed.push_back(0);
        }
        s.panels.push_back(b);
    }

    if (task.previous) {
        for (std::size_t i = 0; i < n; ++i) {
            const Place* p = task.previous->session(sessionAt(task, i).key);
            Stood        b = boxOf(s.nameW[i] / s.u, kNameH / s.u, s.stands[i].depth);
            b.x            = p->x / s.u;
            b.y            = p->y / s.u;
            s.names[i]     = b;
            s.field.put(b);
        }
    } else {
        placeNames(s, cover, terminal);
    }
    placePanels(s, cover, terminal, slot);

    const auto fill = [&](Place& p, const Box& b, const Stand& stand) {
        p.x  = b.x * s.u;
        p.y  = b.y * s.u;
        p.hw = b.hw * s.u;
        p.hh = b.hh * s.u;
        p.z  = zOf(stand.depth) * s.u;
    };
    for (std::size_t i = 0; i < n; ++i) {
        const Stand& q = s.stands[i];
        Place        p;
        p.key = sessionAt(task, i).key;
        p.w   = s.nameW[i];
        p.h   = kNameH;
        p.v   = {q.base, q.amp, q.depth, q.tint, q.gap};
        fill(p, s.names[i], q);
        out.sessions.push_back(p);
    }
    for (std::size_t j = 0; j < task.wanted.size(); ++j) {
        Place p = placeFor(task.wanted[j]);
        fill(p, s.panels[j], s.stands[slot[j]]);
        out.panels.push_back(p);
    }
    return s.homeless == 0;
}

// ------------------------------------------------------------ state and color

// How a state looks, as numbers that can be mixed while it changes, and where the
// session stands in its own story. Ages in seconds, below 0 for what has not happened.
struct Mood {
    float light = 1;   // of everything that glows
    float hue   = 1;   // 1 the color of the range, 0 ash
    float dash  = 0;   // 1 a broken crest

    float need  = 0;   // 1 red
    float needs = -1, wake = -1;
    float beat  = 0;   // of the signal fire
    float born = -1, gone = -1, compact = -1, rest = -1;
    float bornRoom = 1, goneRoom = 1, needsRoom = 1, wakeRoom = 1, compactRoom = 1, restRoom = 1;
    float there = 1;   // how solid its ground is
    float card  = 1;   // its name and panels
};

constexpr float kRedAt   = .30f;   // seconds of standstill before the red spreads
constexpr float kFireAt  = .90f;   // when the signal fire strikes up
constexpr float kBeat    = .62f;   // from its first beat to the second
constexpr float kFireRun = .55f;   // the crest of a new range catches fire, from 1.15 s on
constexpr float kLongAgo = 1e6f;

Mood moodFor(State s)
{
    Mood m;
    m.light = s == State::Working ? 1.f : s == State::NeedsYou ? .85f : s == State::Awaiting ? .55f : .50f;
    m.hue   = s == State::Idle ? .12f : 1.f;
    m.dash  = s == State::Awaiting ? 1.f : 0.f;
    return m;
}

float secondsSince(const Scene& s, std::int64_t at, std::int64_t now)
{
    return static_cast<float>(std::min<std::int64_t>(sinceSeen(s, at, now), 1'000'000'000)) / 1000;
}

Mood moodOf(const Frame& f, int i, const std::vector<Beat>& all)
{
    const Session& s     = f.scene.sessions[static_cast<std::size_t>(i)];
    const float    since = secondsSince(f.scene, s.stateMs, f.now);
    const float    u     = ease(since / .9f);
    const Mood     a = moodFor(s.before), b = moodFor(s.state);
    const auto     mixed = [u](float x, float y) { return x + (y - x) * u; };
    Mood           m;
    m.light = mixed(a.light, b.light);
    m.hue   = mixed(a.hue, b.hue);
    m.dash  = mixed(a.dash, b.dash);

    // Waiting for the user, and the way out of it. A turn that has to wait for another
    // big moment of the session has not begun yet.
    if (s.state == State::NeedsYou) {
        const Beat* w = newest(all, EventKind::SessionWaits, i);
        m.needs       = w ? w->age : since < 2 ? -1 : since;
        m.needsRoom   = w ? w->room : 1;
    } else if (s.before == State::NeedsYou && since < 4) {
        const Beat* w = newest(all, EventKind::SessionWakes, i);
        m.needs       = kLongAgo;
        m.wake        = w ? w->age : s.state == State::Working && since < 1 ? 0 : since;
        m.wakeRoom    = w ? w->room : 1;
    }
    if (m.needs >= 0) {
        m.need = sat((m.needs - kRedAt) / .6f) * (m.wake < 0 ? 1 : 1 - sat(m.wake / .7f));
        if (m.needs < .5f)
            m.light *= .45f + .55f * sat((m.needs - kRedAt) / .2f);   // it stops short
        if (const float x = m.needs - kFireAt; x >= 0 && m.wake < 0) {
            m.beat = (hit(x, .04f, 3.2f) + .8f * hit(x - kBeat, .04f, 3.2f)) * m.needsRoom;
            // Then slowly, on and on.
            if (x > 2) {
                const double from = m.needs >= kLongAgo ? f.t : static_cast<double>(x) - 2;
                m.beat += .30f * hit(static_cast<float>(std::fmod(from, 2.6)), .25f, 1.7f);
            }
        }
    }

    if (const Beat* w = newest(all, EventKind::SessionAppears, i); w && w->age < 5) {
        m.born     = w->age;
        m.bornRoom = w->room;
        m.there    = ease(w->age / .3f);
        m.card     = sat((w->age - 1.95f) / .5f);
    } else if (s.life.bornMs > f.now || (!w && secondsSince(f.scene, s.life.bornMs, f.now) < 1.1f)) {
        m.there = m.card = 0;
    }
    if (s.life.goneMs && s.life.goneMs <= f.now) {
        const Beat* w = newest(all, EventKind::SessionEnds, i);
        m.gone        = static_cast<float>(f.now - s.life.goneMs) / 1000;
        m.goneRoom    = w ? w->room : 1;
        m.there       = 1 - ease((m.gone - 1.5f) / 1.6f);
        m.card        = 1 - sat(m.gone / .38f);
    }
    if (const Beat* w = newest(all, EventKind::SessionCompacts, i); w && w->age < 5) {
        m.compact     = w->age;
        m.compactRoom = w->room;
    }
    if (const Beat* w = newest(all, EventKind::SessionRests, i); w && w->age < 5) {
        m.rest     = w->age;
        m.restRoom = w->room;
    }
    return m;
}

Col tintOf(float t)
{
    constexpr float kFirst = .26f, kSecond = .60f;
    if (t < kFirst)
        return mix(kPlum, kOrchid, t / kFirst);
    if (t < kSecond)
        return mix(kOrchid, kCoral, (t - kFirst) / (kSecond - kFirst));
    return mix(kCoral, kPeach, (t - kSecond) / (1 - kSecond));
}

Col rockOf(float depth)
{
    constexpr Col kBack{.046f, .016f, .078f}, kMiddle{.016f, .0040f, .012f},
        kFront{.0085f, .0024f, .0030f};
    return depth < .4f ? mix(kBack, kMiddle, depth / .4f) : mix(kMiddle, kFront, (depth - .4f) / .6f);
}

// ------------------------------------------------------------------ the land

// Light that runs along a crest to both sides of where something struck, and down the
// slopes below it. The ground lifts under it.
struct Run {
    float x = 0, age = 0;
    float speed = 1500;    // land units per second
    float tail  = 4;       // how fast it dies behind the front, per second
    float power = 1;
    float reach = 600;     // how far it gets
    float lift  = 0;       // land units
};

// A wave that runs along the crest into the past. The land rises where its front passes
// and light goes with it, and behind it everything is as it was.
struct Swell {
    float x = 0, age = 0;    // where it began
    float power = 1;         // 1 lifts the land by a fifth
    float speed = 950;       // land units per second
    float wide  = 1;
    float light = 1;
    Key   seed  = 0;

    float front() const { return x - speed * age; }
};

// A message on its way lights the land it passes.
struct Lamp {
    float x = 0, y = 0, power = 0;   // where it is seen in the picture
};

struct Range {
    const Session* s     = nullptr;
    const Place*   place = nullptr;
    int            index = 0;   // into Scene::sessions
    Stand          at;
    float          z = 0;
    float          w = 1;          // how wide its plane is in the picture
    float          g = 1, k = 1;   // for lengths as seen in the picture, and for those of its land
    float          level = 1;      // see AtLevel
    float          there = 0;
    Mood           mood;
    float          light = 0;   // of the mood, its presence and the air in front of it
    Col            tint, crest, rock;
    Profile        density{}, h{};
    std::vector<float> callX;   // of each of its calls
    Profile        roof{};   // what lies below this y is behind nearer ranges
    Profile        sheen{};  // the light of the sky that wanders over it, around 1
    Profile        band{};   // the light of the waves that run along it
    std::vector<Run>   runs;
    std::vector<Lamp>  lamps;
    std::vector<Swell> swells;

    // Further down the slope the light of a wave comes a little later.
    float bandAt(int j, int row) const
    {
        return swells.empty() ? 0 : band[static_cast<std::size_t>(std::max(0, j - 3 * row))];
    }

    // How much of its crest burns at x: a new one catches fire from left to right, and
    // one that ends goes out the same way.
    float lit(float x) const
    {
        constexpr float kAll = kWide + 2 * kOver;
        float           v    = 1;
        if (mood.born >= 0 && mood.born < 2)
            v = sat((kFirstX + kAll * (mood.born - 1.15f) / kFireRun - x) / 60);
        if (mood.gone >= 0)
            v *= 1 - sat((kFirstX + kAll * (mood.gone - .15f) / .7f - x) / 200);
        return v;
    }
    // How red it is at x. The red comes out of the present and leaves the same way.
    float red(float x) const
    {
        if (mood.needs < 0)
            return 0;
        const float way = std::max(0.f, kNowX - x);
        return sat((mood.needs - kRedAt - way / 4600) / .12f) *
               (mood.wake < 0 ? 1 : 1 - sat((mood.wake - way / 2800) / .10f));
    }
    // The light of what just happened at (x, y), `row` shoulders below the crest.
    float flare(float x, float y, float row) const
    {
        float v = 0;
        for (const Run& r : runs) {
            const float d = std::fabs(x - r.x);
            if (const float a = r.age - d / r.speed - row * .05f; a > 0)
                v += r.power * hit(a, .03f, r.tail) * std::exp(-d / r.reach);
        }
        for (const Lamp& l : lamps) {
            const float dx = (x * w - l.x) / 260, dy = (y - l.y) / 230, q = dx * dx + dy * dy;
            if (q < 9)
                v += l.power * std::exp(-q);
        }
        if (mood.compact >= 0 && mood.compact < 2.6f) {
            // All of it is in one line while the peaks are gone.
            const float across = (x - kLeft) / kWide;
            v += 1.0f * mood.compactRoom * (1 - .8f * sat(row)) * in3((mood.compact - .35f * across) / .4f) *
                 (1 - sat((mood.compact - 1.55f - .45f * across) / .4f));
        }
        return v;
    }
    bool quiet() const { return runs.empty() && lamps.empty() && (mood.compact < 0 || mood.compact >= 2.6f); }
};

// The parts of a frame, for a function each.
struct Picture {
    Frame&             f;
    float              u    = 1;   // look units for one land unit
    float              H    = 0;   // of the picture in land units
    std::vector<Range> ranges;     // far to near
    std::vector<int>   of;         // from an index into Scene::sessions, -1 for none
    std::vector<Beat>  beats;
    float              camX = 0, camY = 0;   // where the camera is, in land units

    // sin of something that turns `perSecond`, exact after days as well.
    float wave(double perSecond, double phase = 0) const
    {
        return static_cast<float>(std::sin(std::fmod(f.t * perSecond, 2 * 3.14159265358979) + phase));
    }
    // How far something at `speed` has come on its way round a loop of `length`.
    float round(double speed, float length, float from) const
    {
        const double at = std::fmod(f.t * speed + from * length, length);
        return static_cast<float>(at < 0 ? at + length : at);
    }

    const Range* range(int session) const
    {
        const int i = of[static_cast<std::size_t>(session)];
        return i < 0 ? nullptr : &ranges[static_cast<std::size_t>(i)];
    }
};

// ---- anchors: fixed points that motion can start from and land on, in land units.
// Times Picture::u they are what panel, flights and conflicts work with.

// Where something at the depth of a range has to be so that it is seen at (x, y).
V3 seenAt(const Range& r, float x, float y, float nearer = 0)
{
    const float z = r.z - nearer, k = growth(z);
    return {x * k, y * k, z};
}
// The same for an x along the range.
V3 pointOn(const Range& r, float x, float y, float nearer = 0)
{
    return seenAt(r, x * r.w, y, nearer);
}
// And back: the x along the range of a point in space.
float alongOf(const Range& r, V3 p) { return p.x / growth(p.z) / r.w; }
float crestY(const Range& r, float x) { return crestOf(r.at, r.h, x); }
V3    crestPoint(const Range& r, float x, float nearer = 0)
{
    return pointOn(r, x, crestY(r, x), nearer);
}
// Where new calls appear, and where the signal fire burns.
V3 nowPoint(const Range& r) { return crestPoint(r, kNowX, 2); }
V3 callPoint(const Range& r, std::int64_t at, std::int64_t now)
{
    return crestPoint(r, xOfAge(now - at), 2);
}
// The land below a place. Names and panels of a far range may stand beside its hour.
float landX(const Picture& p, const Range& r, const Place& q)
{
    return std::clamp(q.x / p.u / r.w, kLeft + 60, kNowX);
}
// The body of a session: the crest above its name.
float bodyX(const Picture& p, const Range& r) { return landX(p, r, *r.place); }
V3    bodyPoint(const Picture& p, const Range& r) { return crestPoint(r, bodyX(p, r), 2); }

float riverY(const Picture& p, const Range& r, float x)
{
    const float below = std::max(26.f, (kNameGap + kNameH + 9) / p.u);
    float       y     = r.at.base + below + bow(x) +
              3.5f * std::sin(x * .011f + r.at.depth * 9 + static_cast<float>(std::fmod(p.f.t * .9, kTau)));
    // It rises in waves where the ground was struck.
    for (const Run& q : r.runs) {
        const float d = (std::fabs(x - q.x) - 620 * q.age) / 130;
        if (q.lift > 0 && d * d < 9)
            y -= 1.3f * q.lift * std::exp(-d * d - 1.3f * q.age) * std::cos(d * 4);
    }
    return y;
}
// The mouth of the river, where the context is used up to.
float riverEnd(const Session& s) { return kLeft + kWide * std::clamp(s.context, 0.f, 1.f); }

// The middle of a panel, and its two posts from the crest to its edge.
constexpr float kPanelNearer = 24;
V3 panelPoint(const Picture& p, const Range& r, const Place& q)
{
    return seenAt(r, q.x / p.u, q.y / p.u, kPanelNearer);
}
struct Post {
    V3 foot, edge;
};
Post postOf(const Picture& p, const Range& r, const Place& q, int side)
{
    const float x = (q.x + static_cast<float>(side) * q.w * .41f) / p.u / r.w;
    const float y = crestY(r, x), middle = q.y / p.u, half = q.h / 2 / p.u;
    return {pointOn(r, x, y, kPanelNearer - 4),
            pointOn(r, x, y > middle ? middle + half : middle - half, kPanelNearer - 4)};
}

// The way of a message, in look units. It leaves and lands anywhere along the two
// crests: the points are set wide apart, so that the words stay close to level.
Curve messagePath(const Picture& p, const Flight& m)
{
    const Range &a = *p.range(m.from), &b = *p.range(m.to);
    // The same way for every message between these two in this direction, so that an
    // hour of them leaves one trace and not a fan.
    const Key    key = a.s->key * 3 + b.s->key;
    const float  lo = kLeft + 90, hi = kNowX - 30;
    const float  need = std::min(hi - lo, std::max(1000.f, 1.7f * std::fabs(b.at.base - a.at.base) +
                                                               420 + 260 * h01(key)) * 2 / (a.w + b.w));
    float x0 = bodyX(p, a), x1 = bodyX(p, b);
    if (std::fabs(x1 - x0) < need) {
        const float dir = x0 != x1 ? (x1 > x0 ? 1.f : -1.f) : h01(key + 1) < .5f ? 1.f : -1.f;
        const float mid = std::clamp((x0 + x1) / 2, lo + need / 2, hi - need / 2);
        x0              = mid - dir * need / 2;
        x1              = mid + dir * need / 2;
    }
    const float ya = crestY(a, x0), yb = crestY(b, x1);
    const float dx = x1 - x0, dy = yb - ya, up = .11f * std::fabs(dx);
    const float sky = -p.H / 2 + LayoutTask::kStreamH * p.f.layout.ui * kWide / p.f.layout.W + 40;
    return {pointOn(a, x0, ya, 4) * p.u,
            pointOn(a, x0 + dx * .3f, std::max(sky, ya + dy * .3f - up), 4) * p.u,
            pointOn(b, x0 + dx * .7f, std::max(sky, ya + dy * .7f - up), 4) * p.u,
            pointOn(b, x1, yb, 4) * p.u};
}

// ---- making the ranges

// Smooth heights from 0 to 1, always the same for the same key.
float rough(Key key, float x)
{
    const float i = std::floor(x), u = ease(x - i);
    const auto  k = static_cast<std::uint64_t>(static_cast<std::int64_t>(i) + 4096) * 7919;
    return h01(key + k) * (1 - u) + h01(key + k + 7919) * u;
}

// ---- the relief that travels
//
// The profile stays where it is, since x is time. What wanders over it from the present
// into the past is a relief that multiplies it: around 1 on average, so that ranges can
// still be compared, and where there were no calls there is nothing to move.

struct Wavelength {
    float wide, much, fast;   // land units, share of the height, times the speed of the range
};
constexpr std::array<Wavelength, 3> kRelief{{{330, .21f, .75f}, {135, .17f, 1.10f}, {52, .06f, 1.45f}}};
constexpr float kMostRelief = .30f;

// Adds one relief that travels at `speed` to `all`, and what is small in it to `fine`.
void addRelief(Profile& all, Profile& fine, Key key, double t, float speed, float share)
{
    for (std::size_t w = 0; w < kRelief.size(); ++w) {
        const Wavelength&  q    = kRelief[w];
        const double       way  = t * speed * q.fast / q.wide;
        const double       full = std::floor(way);   // apart, so that it is exact after days
        const auto         base = static_cast<std::int64_t>(full);
        const Key          seed = key + 311 * (w + 1);
        const auto         dice = [&](std::int64_t i) {
            return 2 * h01(seed + static_cast<std::uint64_t>(i + base + 4096) * 7919) - 1;
        };
        float        at   = (kFirstX - kLeft + 2 * kOver) / q.wide + static_cast<float>(way - full);
        std::int64_t i    = static_cast<std::int64_t>(std::floor(at));
        float        a    = dice(i), b = dice(i + 1);
        const float  step = kStep / q.wide;
        for (std::size_t j = 0; j < kSamples; ++j, at += step) {
            while (at >= static_cast<float>(i + 1)) {
                ++i;
                a = b;
                b = dice(i + 1);
            }
            const float v = (a + (b - a) * ease(at - static_cast<float>(i))) * share;
            all[j] += v * q.much;
            if (w)
                fine[j] += v * (w == 1 ? .7f : .5f);
        }
    }
}

// Near ranges travel faster than the one on the skyline, and those that do not work
// slowly. Speeds are never blended, or hours of way would pass in a moment: what is
// blended are two reliefs that each keep their own.
void travel(Range& r, const Frame& f)
{
    constexpr int   kSteps = 2;
    constexpr float kFast[kSteps + 1]{52, 70, 90}, kSlow[kSteps + 1]{18, 23, 28};

    const Session& s     = *r.s;
    const auto     works = [](State q) { return q == State::Working ? 1.f : 0.f; };
    const float    busy  = works(s.before) +
                       (works(s.state) - works(s.before)) * ease(sat(secondsSince(f.scene, s.stateMs, f.now) / 2.5f));
    const float at   = std::clamp(r.at.depth, 0.f, 1.f) * kSteps;
    const int   low  = std::min(static_cast<int>(at), kSteps - 1);
    const float high = ease(sat((at - static_cast<float>(low) - .4f) / .2f));

    Profile all{}, fine{};
    float   squares = 0;
    const auto add = [&](float speed, float share) {
        if (share > .001f) {
            addRelief(all, fine, s.key, f.t, speed, share);
            squares += share * share;
        }
    };
    for (const int k : {0, 1}) {
        const float share = k ? high : 1 - high;
        add(kFast[low + k], share * busy);
        add(kSlow[low + k], share * (1 - busy));
    }
    // Two that are mixed are flatter than one.
    const float whole = 1 / std::sqrt(std::max(squares, .01f));
    for (std::size_t j = 0; j < kSamples; ++j) {
        const float v = all[j] * whole / kMostRelief;
        r.h[j] *= 1 + kMostRelief * v / std::sqrt(1 + v * v);
        r.sheen[j] = std::max(.2f, r.sheen[j] + .42f * fine[j] * whole);
    }
}

// The three thrusts that push a new range out of the ground.
constexpr std::array<float, 3> kThrusts{.40f, .75f, 1.10f};

// What a big moment does to the shape of a range, for as long as it lasts.
void deform(Range& r)
{
    const Mood& m = r.mood;
    if (m.born >= 0 && m.born < 4) {
        float up = 0, shake = 0;
        for (const float at : kThrusts) {
            up += out3((m.born - at) / .13f) / kThrusts.size();
            shake += .10f * ringing(m.born - at - .05f, 6, 6);
        }
        // A new session has no calls yet. The ground still heaves, and settles.
        const float heave = (up + shake) * .42f * (1 - ease((m.born - 1.8f) / 1.7f));
        for (int j = 0; j < kSamples; ++j) {
            const float x = sampleX(j), side = x / (kRight + kOver);
            const float n = .25f + .55f * rough(r.s->key, x / 190) + .35f * rough(r.s->key + 5, x / 47);
            float&      v = r.h[static_cast<std::size_t>(j)];
            v = v * std::max(0.f, up + shake) + std::max(0.f, heave) * n * (1 - .7f * side * side);
        }
    }
    if (m.gone >= 0) {
        // It breaks in blocks, the highest first.
        const float top = std::max(.05f, *std::max_element(r.h.begin(), r.h.end()));
        for (int j = 0; j < kSamples; ++j) {
            const float x     = sampleX(j);
            const auto  block = static_cast<Key>(std::floor((x + 4000) / 58));
            float&      v     = r.h[static_cast<std::size_t>(j)];
            const float at    = .50f + .40f * (1 - v / top) + .22f * h01(r.s->key + block);
            v *= 1 - in3((m.gone - at) / .50f);
        }
    }
    if (m.compact >= 0 && m.compact < 3) {
        for (int j = 0; j < kSamples; ++j) {
            const float across = (sampleX(j) - kLeft) / kWide;
            const float in     = in3((m.compact - .35f * across) / .40f);
            const float out    = m.compact < 1.5f ? 0 : over((m.compact - 1.55f - .45f * across) / .55f, 1.6f);
            r.h[static_cast<std::size_t>(j)] *= 1 - .94f * in * (1 - out);
        }
    }
}

// The rock below a new call is thrust up in 80 ms and swings before it settles.
void thrust(Range& r, float x0, float age, float power)
{
    const float up = power * hit(age, .08f, 3.4f) * (1 + .5f * ringing(age - .08f, 4, 3));
    const auto  at = static_cast<int>((x0 - kFirstX) / kStep);
    for (int j = std::max(0, at - 14); j < std::min(kSamples, at + 15); ++j) {
        const float d = (sampleX(j) - x0) / 38;
        r.h[static_cast<std::size_t>(j)] += up * std::exp(-std::fabs(d) * 1.3f - .2f * d * d);
    }
}

Picture survey(Frame& f)
{
    Picture p{f, f.W / kWide, f.H * kWide / f.W, {}, {}, beats(f.scene, f.now),
              f.style.camX * kWide / f.layout.W, f.style.camY * kWide / f.layout.W};
    p.of.assign(f.scene.sessions.size(), -1);
    p.ranges.reserve(f.scene.sessions.size());
    for (std::size_t i = 0; i < f.scene.sessions.size(); ++i) {
        const Session& s = f.scene.sessions[i];
        const Place*   q = f.layout.session(s.key);
        if (!q)
            continue;
        Range& r = p.ranges.emplace_back();
        r.s     = &s;
        r.place = q;
        r.index = static_cast<int>(i);
        r.at    = {q->v[0], q->v[1], q->v[2], q->v[3], q->v[4]};
        r.z     = zOf(r.at.depth);
        r.w     = wideOf(r.at.depth);
        r.g     = growth(r.z);
        r.k     = r.g * r.w;
        r.level = f.level(r.index);
        r.mood  = moodOf(f, static_cast<int>(i), p.beats);
        r.there = r.mood.there;
        // The air takes light from what is far, but not from one that waits.
        const float air = kFarLight + (1 - kFarLight) * std::clamp(r.at.depth, 0.f, 1.f);
        r.light = r.mood.light * r.there * (air + (1 - air) * .8f * r.mood.need);
        r.tint  = tintOf(r.at.tint);
        r.crest = mix(mix(kAsh, r.tint, r.mood.hue), kEmber, r.mood.need);
        r.rock  = rockOf(r.at.depth);
        r.density = densityOf(s, f.now, [&](std::int64_t at) {
            const std::int64_t age = sinceSeen(f.scene, at, f.now);
            return age < 1100 ? out3(static_cast<float>(age) / 1100.f) : 1.f;
        }, &r.callX);
    }
    std::stable_sort(p.ranges.begin(), p.ranges.end(),
                     [](const Range& a, const Range& b) { return a.at.base < b.at.base; });

    // One that comes or goes changes the measure of all slowly.
    float top = kLeastTop;
    for (const Range& r : p.ranges)
        top = std::max(top, r.there * *std::max_element(r.density.begin(), r.density.end()));
    for (std::size_t i = 0; i < p.ranges.size(); ++i) {
        Range& r = p.ranges[i];
        r.h      = r.density;
        shape(r.h, top);
        p.of[static_cast<std::size_t>(r.index)] = static_cast<int>(i);

        // Curtains of light from the sky wander over the slopes with the wind, and a
        // working range smolders unevenly from the present into the past. An idle one
        // breathes.
        const float  busy  = sat((r.mood.light - .55f) / .45f) * (1 - r.mood.need);
        const double phase = h01(r.s->key) * kTau;
        const float  still = (1 - busy) * (1 - r.mood.need) * .16f * (breathe(f.t, 7, static_cast<float>(phase)) - .5f);
        const float  sky = p.wave(.30, 0), sky2 = p.wave(.30, kPi / 2);
        const float  a = p.wave(1.7, phase), a2 = p.wave(1.7, phase + kPi / 2);
        const float  b = p.wave(2.9, phase * 3), b2 = p.wave(2.9, phase * 3 + kPi / 2);
        // The sums of angles are taken apart, so that the waves cost no sine each.
        static const auto turns = [] {
            std::array<std::array<float, 6>, kSamples> t{};
            for (int j = 0; j < kSamples; ++j) {
                const float x = sampleX(j);
                t[static_cast<std::size_t>(j)] = {std::sin(x * .0031f), std::cos(x * .0031f), std::sin(x * .0085f),
                                                  std::cos(x * .0085f), std::sin(x * .0141f), std::cos(x * .0141f)};
            }
            return t;
        }();
        for (std::size_t j = 0; j < kSamples; ++j) {
            const auto& t = turns[j];
            const float curtain = t[0] * sky2 + t[1] * sky;
            const float ember   = (t[2] * a2 + t[3] * a) * (.6f + .4f * (t[4] * b2 + t[5] * b));
            r.sheen[j] = 1 + .26f * curtain + .26f * busy * ember + still;
        }
        travel(r, f);
        deform(r);
    }
    return p;
}

// The waves that events send along the crests. Each kind has its own: a call one front, a
// result a low narrow one, a subagent two close together, a message a wide high one from
// where it struck, waking a fast one and rest a slow one that hardly shines. Those that
// come, go or are compacted move their whole range already.
void swells(Picture& p)
{
    const Beat* cause = nullptr;
    const auto  add   = [&](Range& r, Swell q) {
        q.power *= r.mood.card;   // none before a range stands, and they die with it
        q.seed = cause->subject + static_cast<Key>(cause->kind) * 13 + r.swells.size();
        if (q.age >= 0 && q.power > .02f && q.front() > kFirstX - 500)
            r.swells.push_back(q);
    };

    // Calls and results may come many times a second. The first in each stretch of time
    // sends the wave for all of them, and a weaker one when the last was a moment ago.
    // Which one that is depends on its neighbors only, so no wave ever changes later.
    constexpr std::int64_t kStretch = 2200;
    constexpr float        kApart   = 1500;
    struct First {
        std::int64_t stretch = -1, at = 0;
    };
    std::vector<First> last(p.ranges.size());
    for (const Beat& b : p.beats) {
        const int i = b.session < 0 ? -1 : p.of[static_cast<std::size_t>(b.session)];
        if (i < 0)
            continue;
        Range& r = p.ranges[static_cast<std::size_t>(i)];
        cause    = &b;
        switch (b.kind) {
        case EventKind::CallStarts:
        case EventKind::ResultArrives: {
            const std::int64_t at = p.f.now - std::llround(b.age * 1000), stretch = at / kStretch;
            First&             was = last[static_cast<std::size_t>(i)];
            if (was.stretch == stretch)
                break;
            const float apart = was.stretch < 0 ? 1 : sat(static_cast<float>(at - was.at) / kApart);
            was               = {stretch, at};
            const bool  call  = b.kind == EventKind::CallStarts;
            const float k     = b.room * apart * apart;
            add(r, {kNowX + 150, b.age, (call ? 1.1f : .7f) * k, 950, call ? 1.f : .6f,
                    (call ? 1.5f : 1.2f) * (.5f + .5f * b.flash)});
            break;
        }
        case EventKind::AgentBorn:
        case EventKind::AgentFinishes:
            if (const Place* q = p.f.layout.panel(b.subject)) {
                const float strike = b.kind == EventKind::AgentBorn ? .9f : 1.f;
                add(r, {landX(p, r, *q), b.age - strike, .8f * b.room, 800, .7f});
                add(r, {landX(p, r, *q), b.age - strike - .38f, .6f * b.room, 800, .7f});
            }
            break;
        case EventKind::MessageLands:
            for (const Flight& q : flightsOf(p.f))
                if (p.f.scene.messages[static_cast<std::size_t>(q.index)].key == b.subject && p.range(q.from) &&
                    p.range(q.to)) {
                    const V3 end = messagePath(p, q).d * (1 / p.u);
                    add(r, {alongOf(r, end), b.age, 1.15f * b.room, 1050, 1.5f, 1.2f});
                }
            break;
        case EventKind::SessionWakes: add(r, {kNowX + 150, b.age, 1.1f * b.room, 1500, 1.4f, 1.1f}); break;
        case EventKind::SessionWaits: add(r, {kNowX + 150, b.age - kFireAt, .8f * b.room, 1200, .8f, .8f}); break;
        case EventKind::SessionRests: add(r, {kNowX + 150, b.age, .8f * b.room, 520, 2.2f, .35f}); break;
        default: break;
        }
    }

    constexpr float kLift = .20f, kRipple = 5;   // of the height, and land units
    for (Range& r : p.ranges) {
        if (r.swells.empty())
            continue;
        Profile lift{};
        for (const Swell& q : r.swells) {
            const float front = q.front(), ahead = 1 / (75 * q.wide), behind = 1 / (190 * q.wide);
            const float grown = q.power * sat(q.age / .25f);
            for (int j = 0; j < kSamples; ++j) {
                const float d = sampleX(j) - front, u = d * (d < 0 ? ahead : behind);
                if (sampleX(j) > q.x || u * u > 7)
                    continue;
                // It begins at a point, not with a step.
                const float v = grown * std::exp(-u * u) * sat((q.x - sampleX(j)) / 120);
                lift[static_cast<std::size_t>(j)] += v;
                r.band[static_cast<std::size_t>(j)] += v * q.light;
            }
        }
        for (std::size_t j = 0; j < kSamples; ++j) {
            const float v = lift[j];
            if (v <= 0)
                continue;
            // Several at once do not pile up. A plain only ripples.
            const float up = v / std::sqrt(1 + .5f * v * v);
            r.h[j] += kLift * up * r.h[j] + kRipple / std::max(r.at.amp, 60.f) * up * (1 - sat(r.h[j] * 8));
            r.band[j] = std::min(r.band[j], 1.3f);
        }
    }
}

// Finds what strikes whom, before anything is drawn.
void gather(Picture& p)
{
    swells(p);
    const auto run = [](Range& r, Run q) {
        if (q.age >= 0 && q.age < 4)
            r.runs.push_back(q);
    };
    for (Range& r : p.ranges) {
        const Mood& m = r.mood;
        if (m.needs >= kFireAt && m.wake < 0 && m.needs < 6)
            for (const float at : {kFireAt, kFireAt + kBeat})
                run(r, {kNowX, m.needs - at, 3400, 3, 1.1f * m.needsRoom, 1500, 13 * m.needsRoom});
        if (m.wake >= 0)
            run(r, {kNowX, m.wake, 2800, 1.9f, 1.5f * m.wakeRoom, 1e5f, 12 * m.wakeRoom});
        if (m.born >= 0) {
            for (const float at : kThrusts)
                run(r, {bodyX(p, r), m.born - at, 1700, 5, .7f * m.bornRoom, 900, 15 * m.bornRoom});
            run(r, {kRight, m.born - 1.62f, 3200, 2.2f, 1.2f * m.bornRoom, 1e5f, 16 * m.bornRoom});
        }
        if (m.gone >= 0)
            run(r, {bodyX(p, r), m.gone - 1.4f, 1500, 3, .8f * m.goneRoom, 900, 26 * m.goneRoom});
    }
    for (const Beat& b : p.beats) {
        const int at = b.session < 0 ? -1 : p.of[static_cast<std::size_t>(b.session)];
        if (at < 0)
            continue;
        Range&      r = p.ranges[static_cast<std::size_t>(at)];
        const Mood& m = r.mood;
        if (b.kind == EventKind::CallStarts && b.age < 1.8f && m.card >= 1) {
            const float loud = b.room * (b.agent < 0 ? 1.f : .7f), x = xOfAge(p.f.now - b.atMs);
            thrust(r, x, b.age, (b.front ? .17f : .08f) * loud);
            run(r, {x, b.age, 1500, 5, 1.1f * loud * b.flash, 300, 0});
        } else if (b.kind == EventKind::AgentBorn || b.kind == EventKind::AgentFinishes) {
            const float strike = b.kind == EventKind::AgentBorn ? .9f : 1.f;
            if (const Place* q = p.f.layout.panel(b.subject))
                run(r, {landX(p, r, *q), b.age - strike, 1100, 3, .9f * b.room, 380, 13 * b.room});
        }
    }
    for (const Flight& q : flightsOf(p.f)) {
        if (!q.flies || !p.range(q.from) || !p.range(q.to))
            continue;
        const float      room = roomOf(p.beats, p.f.scene.messages[static_cast<std::size_t>(q.index)].key);
        const FlightTime t    = flightTime(q.age);
        const Curve      c    = messagePath(p, q);
        Range &from = p.ranges[static_cast<std::size_t>(p.of[static_cast<std::size_t>(q.from)])],
              &to   = p.ranges[static_cast<std::size_t>(p.of[static_cast<std::size_t>(q.to)])];
        const auto seen = [&](V3 v) {
            const V3 l = v * (1 / p.u);
            return V3{l.x / growth(l.z), l.y / growth(l.z), l.z};
        };
        const V3 start = seen(c.a), end = seen(c.d);
        if (t.launch < .25f)
            from.lamps.push_back({start.x, start.y, .9f * room * t.charge * t.charge * (1 - sat(t.launch / .25f))});
        run(from, {start.x / from.w, t.launch, 1300, 5, .7f * room, 420, 10 * room});
        if (t.launch >= 0 && t.landed < .3f) {
            const V3    head  = seen(c.at(t.head));
            const float light = .8f * room * sat(t.launch * 5) * (1 - sat(t.landed / .3f));
            for (Range& r : p.ranges)
                r.lamps.push_back({head.x, head.y, light});
            const AtLevel full(p.f.g, 1);
            p.f.g.light(c.at(t.head) * p.f.layout.scale, 330 * p.f.layout.W / kWide,
                        Col{1, .55f, .34f} * (.030f * light));
        }
        run(to, {end.x / to.w, t.landed, 1900, 2.3f, 1.7f * room, 1700, 30 * room});
    }
    // The ground lifts as a wave that runs with the light.
    for (Range& r : p.ranges)
        for (const Run& q : r.runs) {
            const float up = q.lift * std::exp(-1.8f * q.age) / std::max(r.at.amp, 60.f);
            if (up < .002f)
                continue;
            for (int j = 0; j < kSamples; ++j) {
                const float d = (std::fabs(sampleX(j) - q.x) - .55f * q.speed * q.age) / 75;
                if (d * d < 9)
                    r.h[static_cast<std::size_t>(j)] += up * std::exp(-d * d);
            }
        }
    // Whatever comes together, no summit outgrows the room the layout has for it.
    constexpr float kFree = .90f, kCeiling = 1.18f, kSoft = kCeiling - kFree;
    for (Range& r : p.ranges)
        for (float& h : r.h)
            if (h > kFree) {
                const float v = (h - kFree) / kSoft;
                h             = kFree + kSoft * v / std::sqrt(1 + v * v);
            }
}

// What nearer ranges hide needs no shapes. Where they stand against each other follows
// from where the camera is.
void findRoofs(Picture& p)
{
    constexpr float kBelow = 24;   // land units
    for (std::size_t i = 0; i < p.ranges.size(); ++i) {
        Range& r = p.ranges[i];
        r.roof.fill(std::numeric_limits<float>::max());
        for (std::size_t k = i + 1; k < p.ranges.size(); ++k) {
            const Range& n = p.ranges[k];
            // One that comes or goes can be seen through.
            if (n.there < 1)
                continue;
            const float apart = slideOf(r.at.depth) - slideOf(n.at.depth);
            const float left = p.camX * apart, up = p.camY * apart;
            for (int j = 0; j < kSamples; ++j) {
                const float x = (sampleX(j) * r.w + left) / n.w;
                const auto  q = static_cast<std::size_t>(
                    std::clamp((x - kFirstX) / kStep, 0.f, static_cast<float>(kSamples - 2)));
                const float y = n.at.base + bow(x) - n.at.amp * std::min(n.h[q], n.h[q + 1]) - up;
                float&      roof = r.roof[static_cast<std::size_t>(j)];
                roof             = std::min(roof, y + kBelow);
            }
        }
    }
}
bool hidden(const Range& r, float x, float y)
{
    const float j = std::clamp((x - kFirstX) / kStep, 0.f, kSamples - 1.f);
    return y > r.roof[static_cast<std::size_t>(j)];
}

// The corners of a crest that are needed to draw it within half a pixel. Long
// plains take a few pieces and summits take many.
std::vector<int> cornersOf(const Range& r)
{
    constexpr int    kLongest = 16;
    constexpr float  kError   = .8f;
    const auto       y        = [&](int j) { return r.at.amp * r.h[static_cast<std::size_t>(j)]; };
    std::vector<int> out{0};
    int              from = 0;
    while (from < kSamples - 1) {
        int to = from + 1;
        while (to + 1 < kSamples && to + 1 - from <= kLongest) {
            const float a = y(from), slope = (y(to + 1) - a) / static_cast<float>(to + 1 - from);
            bool        fits = true;
            for (int j = from + 1; j <= to && fits; ++j)
                fits = std::fabs(a + slope * static_cast<float>(j - from) - y(j)) < kError;
            if (!fits)
                break;
            ++to;
        }
        out.push_back(to);
        from = to;
    }
    return out;
}

// ---- its parts, from far to near. The scale of the canvas is that of the land here.

// Mist in the valley behind a range, lit by the one it lies against.
void mist(Picture& p, const Range& r, const Range& behind)
{
    Canvas&     g = p.f.g;
    const Col   c = mix(behind.crest, behind.tint, behind.mood.need * .8f) * (behind.light * r.there);
    const float d = r.at.depth;
    const float y0 = r.at.base - std::min(r.at.gap * .95f, 260.f), y1 = r.at.base + 8;
    // From edge to edge of the picture, wherever the land of a far range ends.
    g.quad(seenAt(r, -kEdge, y0, -40), V3{2 * kEdge * r.g, 0, 0}, V3{0, (y1 - y0) * r.g, 0},
           c * (.014f * (1 - .75f * d)), 0, 0, 1, 1, 0);
    // Banks of it flow through the valley, no two alike, the near ones faster.
    constexpr int   kPuffs = 15;
    constexpr float kLoop  = kWide + 900;
    const float     wind   = 58 + 26 * d;
    for (int i = 0; i < kPuffs; ++i) {
        const auto  key  = static_cast<Key>(i) * 31 + r.s->key;
        const float seen = kRight + 450 - p.round(wind, kLoop, (static_cast<float>(i) + .7f * h01(key)) / kPuffs);
        const float x    = seen / r.w;
        const float h    = heightAt(behind.h, seen / behind.w) + .10f;
        const float size = 210 + 260 * h01(key + 1);
        const float y    = r.at.base - 6 - 34 * h01(key + 2) - 7 * p.wave(.35, h01(key + 3) * kTau);
        const float glow = 1 + .8f * std::min(1.5f, r.quiet() ? 0.f : r.flare(x, r.at.base, 3));
        g.glow(pointOn(r, x, y, -40), size * r.k,
               c * ((.035f + .085f * h01(key + 4)) * (1 - .5f * d) * h * glow), 1.7f, .24f + .12f * h01(key + 5));
    }
    // Low light runs through it faster than the mist, and swells and fades on its way.
    constexpr int kGleams = 5;
    for (int i = 0; i < kGleams; ++i) {
        const auto  key = static_cast<Key>(i) * 37 + r.s->key + 600;
        const float x   = (kRight + 450 - p.round(125 + 45 * d, kLoop, (static_cast<float>(i) + .8f * h01(key)) / kGleams)) / r.w;
        const float k   = .55f + .45f * std::sin(x * .006f + h01(key + 1) * kTau);
        g.glow(pointOn(r, x, r.at.base - 16 - 22 * h01(key + 2) + bow(x), -40), (230 + 150 * h01(key + 3)) * r.k,
               mix(c, kCream * (behind.light * r.there), .25f) * (.15f * (1 - .4f * d) * k), 2.0f, .085f);
    }
}

// The air behind a crest, that swallows the light of what lies further back, so that two
// ranges never run into one.
void depthBehind(Picture& p, const Range& r)
{
    constexpr int kEvery = 8;   // samples
    for (int j = kEvery / 2; j < kSamples; j += kEvery) {
        const float x = sampleX(j), h = heightAt(r.h, x), y = crestY(r, x);
        if (h < .04f || hidden(r, x, y))
            continue;
        p.f.g.glow(pointOn(r, x, y + 12), 150 * r.k, Col{0, 0, 0, .62f * r.there * std::min(1.f, h * 4)}, 1.5f);
    }
}

// The body of the range. It hides what lies behind it, down to `bottom`. Beyond its hour
// the land goes on as a plain, without a crest that could be read as calls.
void slopes(Picture& p, const Range& r, const std::vector<int>& corners, float bottom)
{
    const float down = std::max(bottom - r.at.base, 240.f) + r.at.amp;
    V3          a    = crestPoint(r, sampleX(corners[0]));
    for (const float side : {-1.f, 1.f}) {
        const float end = side < 0 ? kFirstX : sampleX(kSamples - 1), out = side * kEdge / r.w;
        if (side * (out - end) <= 0)
            continue;
        const V3 from = crestPoint(r, end), to = pointOn(r, out, r.at.base + bow(out));
        p.f.g.quad(from, to - from, V3{0, down * r.g, 0}, r.rock * r.there, .42f, .42f, .05f, .05f, r.there);
        const float away = end + side * std::min(side * (out - end), 520.f);
        p.f.g.line(from, pointOn(r, away, r.at.base + bow(away)), 1.6f * r.k, r.k, r.crest * (.34f * r.light), 1, 0);
    }
    for (std::size_t i = 1; i < corners.size(); ++i) {
        const float x0 = sampleX(corners[i - 1]), x1 = sampleX(corners[i]);
        const V3    b = crestPoint(r, x1);
        if (!hidden(r, x0, crestY(r, x0)) || !hidden(r, x1, crestY(r, x1)))
            p.f.g.quad(a, b - a, V3{0, down * r.g, 0}, r.rock * r.there, .42f, .42f, .05f, .05f, r.there);
        a = b;
    }
}

// The ground that all ranges stand on: the same moments of the hour run on it from the
// foot of one range to that of the next, and to the lower edge of the picture.
void ground(Picture& p, const Range& r, const Range* next)
{
    constexpr std::array<std::int64_t, 9> kMinutes{0, 1, 2, 5, 10, 20, 30, 45, 60};

    // In front of the first range it goes on as steeply as between the last ones.
    const Range& back  = p.ranges.front();
    const float  steep = r.at.base - back.at.base > 1 ? (r.w - back.w) / (r.at.base - back.at.base)
                                                      : (1 - kFarWide) / (.6f * p.H);
    const float  y     = next ? next->at.base : p.H / 2 + 60;
    const float  w     = next ? next->w : r.w + steep * (y - r.at.base);
    const float  g     = kStill / w;
    const Col    c     = mix(r.crest, r.tint, .5f) * (.30f * r.light);
    for (const std::int64_t m : kMinutes) {
        const float x = xOfAge(m * 60'000), much = m == 0 ? 2.2f : 1.f;
        const V3    a = pointOn(r, x, r.at.base + bow(x));
        const V3    b{x * w * g, (y + bow(x)) * g, kDist * (g - 1)};
        p.f.g.line(a, b, 1.2f * r.k, 1.2f * w * g, c * much);
    }
}

// Shoulders: the same profile lower and smoother row by row, each lit by how steep it
// is.
void shoulders(Picture& p, const Range& r, const std::vector<int>& corners)
{
    Canvas&           g     = p.f.g;
    const std::size_t n     = p.ranges.size();
    const bool        quiet = r.quiet() && r.mood.gone < 0 && r.mood.born < 0;
    const int         rows  = n > 11 ? 3 : n > 9 ? 4 : 6;
    const float       drop  = .93f / static_cast<float>(rows);
    const Col         face  = mix(r.rock, r.tint, .10f) * (r.there * (.45f + .55f * r.mood.light));
    // In a full picture the lines step back, or panels drown in them.
    const Col         edge  = mix(r.crest, r.tint, .35f * r.mood.need) * ((n > 9 ? .20f : .34f) * r.light);
    const float       beat  = 1 + .45f * r.mood.beat;

    const auto y = [&](const Profile& h, int j, int row) {
        return r.at.base + bow(sampleX(j)) -
               r.at.amp * h[static_cast<std::size_t>(j)] * (1 - static_cast<float>(row) * drop) +
               static_cast<float>(row) * 5.5f;
    };
    // Light comes from the right, from where the present is.
    const auto lit = [&](const Profile& h, int j) {
        const int   a = std::max(0, j - 1), b = std::min(kSamples - 1, j + 1);
        const float slope = (h[static_cast<std::size_t>(a)] - h[static_cast<std::size_t>(b)]) *
                            r.at.amp / (static_cast<float>(b - a) * kStep);
        // Close to 1 / (1 + exp(steep)), without its cost.
        const float steep = (slope - .10f) * 2.4f;
        return h[static_cast<std::size_t>(j)] * r.sheen[static_cast<std::size_t>(j)] *
               (.42f + .625f * (1 - steep / std::sqrt(1 + steep * steep)));
    };
    const auto struck = [&](int j, float y0, int row) {
        const float x = sampleX(j), band = .9f * r.bandAt(j, row);
        return quiet ? beat + band
                     : (.25f + .75f * r.lit(x)) *
                           (beat + 1.15f * std::min(band + r.flare(x, y0, static_cast<float>(row)), 1.6f));
    };

    // The first row follows the corners of the crest. The lower ones are smoother and
    // need fewer.
    static constexpr std::array<int, 6> kSkip{0, 3, 4, 5, 6, 8}, kSkipFew{0, 1, 2, 2, 3, 3};

    Profile upper = r.h, lower = r.h, work{};
    for (int row = 0; row < rows; ++row) {
        for (int pass = 0; pass < 2 + row * 2; ++pass) {
            work = lower;
            for (std::size_t j = 1; j + 1 < kSamples; ++j)
                lower[j] = (work[j - 1] + work[j] * 2 + work[j + 1]) * .25f;
        }
        // Dark towards the foot, so that the next crest stands out against it.
        const float low  = static_cast<float>(row) / static_cast<float>(rows);
        const float fade = n < 4 ? .62f * (1 - .66f * low) : 1.08f * std::exp(-2.3f * low);
        const int   skip = (n < 4 ? kSkipFew : kSkip)[static_cast<std::size_t>(row)];
        float       y1 = y(upper, 0, row), right = lit(upper, 0) * fade * struck(0, y1, row);
        std::size_t corner = 0;
        for (int j = 0, next = 0; j + 1 < kSamples; j = next) {
            next = row ? std::min(j + skip, kSamples - 1) : corners[++corner];
            const float left = right, y0 = y1;
            y1               = y(upper, next, row);
            const float h0 = upper[static_cast<std::size_t>(j)];
            const float h1 = upper[static_cast<std::size_t>(next)];
            right          = h1 > .001f ? lit(upper, next) * fade * struck(next, y1, row) : 0;
            if (h0 + h1 < .02f)
                continue;
            const float x0 = sampleX(j), x1 = sampleX(next);
            if (hidden(r, x0, y0) && hidden(r, x1, y1))
                continue;
            const float down = std::max({8.f, y(lower, j, row + 1) - y0, y(lower, next, row + 1) - y1});
            const V3    a = pointOn(r, x0, y0), b = pointOn(r, x1, y1);
            g.quad(a, b - a, V3{0, down * r.g, 0}, face, 1.7f * left, 1.7f * right, .14f * left, .14f * right, 0);
            if (row) {
                // Where the land gets flat the line runs out.
                const auto ends = [](float h) { return (.10f + h) * std::clamp(h * 25 - .25f, 0.f, 1.f); };
                g.line(a, b, r.k, r.k, edge * fade, ends(h0), ends(h1));
            }
        }
        upper = lower;
    }
}

void contours(Picture& p, const Range& r)
{
    constexpr int kPieces = 9;
    const float   wide    = (kWide + 2 * kOver) / kPieces;
    const int     rows    = p.ranges.size() > 9 ? 2 : 4;
    for (int row = 1; row <= rows; ++row) {
        const Col c = r.crest * (.13f * r.light * (1 - static_cast<float>(row) * .17f));
        for (int i = 0; i < kPieces; ++i) {
            const float x = kFirstX + static_cast<float>(i) * wide, e = x + wide;
            const float y = r.at.base + static_cast<float>(row) * 6;
            if (hidden(r, x, y) && hidden(r, x + wide / 2, y) && hidden(r, e, y))
                continue;
            p.f.g.line(pointOn(r, x, y + bow(x)), pointOn(r, e, y + bow(e)), r.k, r.k, c, i ? 1.f : 0.f,
                       i + 1 < kPieces ? 1.f : 0.f);
        }
    }
}

// The crest: dim on the plain, molten on the summits, brightest at the present.
// Broken into dashes while the session waits for its own background work.
void crest(Picture& p, const Range& r, const std::vector<int>& corners)
{
    // A place on the crest with all that is needed to draw it.
    struct Spot {
        V3    p;
        float h = 0, light = 0, calm = 0, flare = 0, red = 0;   // `calm` without the flare
    };
    Canvas&     g     = p.f.g;
    const bool  quiet = r.quiet();
    const float beat  = .35f * r.mood.beat;
    const auto  spot  = [&](float x) {
        const float age = std::clamp((kNowX - x) / (kNowX - kLeft), 0.f, 1.f);
        const float h = heightAt(r.h, x), y = r.at.base + bow(x) - r.at.amp * h;
        const auto  j = static_cast<std::size_t>(std::clamp((x - kFirstX) / kStep, 0.f, kSamples - 1.f));
        Spot        s;
        s.p     = pointOn(r, x, y);
        s.h     = h;
        s.flare = std::min(r.bandAt(static_cast<int>(j), 0) + (quiet ? 0 : r.flare(x, y, 0)), 2.f);
        s.red   = r.red(x);
        const float own = (.7f + .6f * std::exp(-age * 7)) * (.4f + .6f * r.sheen[j]) * r.lit(x);
        s.light         = own * (1 + s.flare + beat * s.red);
        s.calm          = own * (1 + beat * s.red);
        return s;
    };
    const auto piece = [&](const Spot& a, const Spot& b, float bright, bool halo) {
        if (a.light + b.light < .004f)
            return;
        const float need = (a.red + b.red) / 2, white = std::min(.7f, .3f * (a.flare + b.flare)) * (1 - need);
        // The mood itself is ash or the color of the range, the red comes over it.
        const Col   own = mix(mix(kAsh, r.tint, r.mood.hue), kPeach, .55f * (a.h + b.h) / 2 * r.mood.hue);
        const Col   c   = mix(mix(own, kCream, white), kEmber * 1.5f, need) * (bright * r.light);
        const float flat = halo ? .3f : .42f + .33f * need, high = halo ? 1.f : 1.1f;
        if (halo) {
            g.line(a.p, b.p, 15 * r.k, 15 * r.k, c, (flat + high * a.h) * a.calm, (flat + high * b.h) * b.calm);
            return;
        }
        // What was struck gets wider.
        const float w = (2.7f + .9f * need) * r.k;
        g.line(a.p, b.p, w * (1 + .5f * a.flare), w * (1 + .5f * b.flare), c, (flat + high * a.h) * a.light,
               (flat + high * b.h) * b.light);
    };

    std::vector<Spot> spots;
    spots.reserve(corners.size());
    for (const int j : corners)
        spots.push_back(spot(sampleX(j)));
    // What lies behind a nearer range costs as much as what is seen. The halo is wide
    // and soft and needs every third corner only.
    const auto covered = [&](std::size_t i) {
        const float x = sampleX(corners[i]);
        return hidden(r, x, crestY(r, x));
    };
    const std::size_t last = spots.size() - 1;
    for (std::size_t i = 0; i < last; i += 3)
        if (const std::size_t to = std::min(i + 3, last); !covered(i) || !covered(to))
            piece(spots[i], spots[to], .075f, true);

    // The light around what was struck is soft: as a wide line it would show its joints.
    if (!quiet || !r.swells.empty())
        for (int j = 0; j < kSamples; j += 4) {
            const float x = sampleX(j), y = crestY(r, x);
            const float v = std::min(r.bandAt(j, 0) + (quiet ? 0 : r.flare(x, y, 0)), 2.f) * r.lit(x);
            if (v < .03f || hidden(r, x, y))
                continue;
            const Col c = mix(mix(r.crest, kCream, .30f * (1 - r.red(x))), kEmber, .6f * r.red(x));
            g.glow(pointOn(r, x, y), (62 + 26 * v) * r.k, c * (.17f * v * r.light * (.35f + .65f * r.h[static_cast<std::size_t>(j)])), 2.2f);
        }

    if (r.mood.dash <= .001f) {
        for (std::size_t i = 0; i < last; ++i)
            if (!covered(i) || !covered(i + 1))
                piece(spots[i], spots[i + 1], 1.25f, false);
        return;
    }
    constexpr float kPeriod = 30, kLit = 18;
    const float     gap     = 1 - r.mood.dash;
    Spot            a       = spot(kFirstX);
    for (float x = kFirstX; x < kRight + kOver; x += kPeriod) {
        // Half brightness is for the mood, the dashes themselves have to be seen.
        const Spot b = spot(x + kLit), c = spot(x + kPeriod);
        piece(a, b, 1.25f * (1 + .45f * r.mood.dash), false);
        if (gap > .01f)
            piece(b, c, 1.25f * gap, false);
        a = c;
    }
}

// One spark on the crest for each call, and a gully down from it. Where calls lie
// closer than anyone can tell apart some are left out: which ones follows from the
// call itself, and they fade as it gets denser.
void calls(Picture& p, const Range& r)
{
    Canvas&           g     = p.f.g;
    const std::size_t n     = std::max<std::size_t>(p.ranges.size(), 1);
    const float       most  = std::min(.12f, 2100.f / (static_cast<float>(n) * kWide));   // per land unit
    const auto        shown = [](float cap, float dense, float dice) {
        const float share = dense > cap ? cap / dense : 1.15f;
        return std::clamp((share * 1.15f - dice) / .15f, 0.f, 1.f);
    };
    const Col spark = mix(mix(mix(kAsh, kPeach, .35f + .65f * r.mood.hue), kEmber, r.mood.need), kCream, .30f - .15f * r.mood.need);
    const Col fresh = mix(spark, kCream, .5f);

    for (std::size_t i = 0; i < r.s->calls.size(); ++i) {
        const std::int64_t at  = r.s->calls[i];
        const std::int64_t age = p.f.now - at;
        if (age < 0 || age >= kHour)
            continue;
        const float x     = r.callX[i];
        const float dense = heightAt(r.density, x) / kBumpArea;
        const float dice  = h01(r.s->key ^ (static_cast<std::uint64_t>(at) * 2654435761u));
        const float lit   = shown(most, dense, dice) * r.lit(x);
        if (lit <= 0 || hidden(r, x, crestY(r, x)))
            continue;
        const std::int64_t seen = sinceSeen(p.f.scene, at, p.f.now);
        const float grown = (seen < 1100 ? ease(static_cast<float>(seen) / 1100.f) : 1.f) * fading(age);

        if (const float cut = shown(most * .35f, dense, dice) * grown * r.lit(x) * (n > 9 ? .6f : 1.f); cut > 0) {
            const float h = heightAt(r.h, x), y = crestY(r, x);
            const float dir  = std::clamp((heightAt(r.h, x + 24) - heightAt(r.h, x - 24)) * -3.2f, -.75f, .75f);
            const float foot = r.at.amp * h * .92f + 14;
            const float rec  = std::exp(-static_cast<float>(age) / 420'000.f);
            const float w    = (1 + .8f * rec) * r.k;
            const Col   c    = mix(r.crest, r.tint, .35f * r.mood.need) * ((.12f + .30f * rec) * cut * r.light);
            constexpr int kPieces = 3;
            V3            a       = pointOn(r, x, y + 2);
            for (int q = 1; q <= kPieces; ++q) {
                const float u = static_cast<float>(q) / kPieces, before = u - 1.f / kPieces;
                const float gx = x + dir * foot * u * (.35f + .65f * u);
                const V3    b  = pointOn(r, gx, std::max(y + foot * u, crestY(r, gx) + 3));
                g.line(a, b, w, w, c, 1 - before * .95f, 1 - u * .95f);
                a = b;
            }
        }

        const float rec = std::exp(-static_cast<float>(age) / 260'000.f);
        g.glow(crestPoint(r, x, 2), (5 + 9 * rec) * r.k,
               mix(spark, fresh, rec) * ((.55f + .75f * rec) * lit * grown * r.light), 2.2f);
    }
}

// ---- what flies off the land

// Grains that start all along a stretch of the crest, or of the foot of the range.
Emitter grains(const Range& r, float x0, float x1, bool foot = false)
{
    const auto at = [&](float x) { return foot ? pointOn(r, x, r.at.base + bow(x), 4) : crestPoint(r, x, 4); };
    const V3   a = at(x0), b = at(x1);
    Emitter    e;
    e.at      = (a + b) * .5f;
    e.spreadX = (b - a) * .5f;
    e.spreadY = kY * (4 * r.k);
    return e;
}

// All grains of an emitter start with one velocity and would fly as a flat row. In
// layers, each faster and with fewer grains than the one below, they make a cloud.
void toss(Canvas& g, Emitter e)
{
    const V3  way   = e.velocity;
    const int count = e.count;
    e.spreadY       = e.spreadY + way * .035f;
    for (const float fast : {.30f, .60f, .95f, 1.40f}) {
        e.velocity = way * fast;
        e.count    = static_cast<int>(static_cast<float>(count) * (.42f - .22f * fast));
        e.seed += 1009;
        g.emit(e);
    }
}

// Dust that is thrown up along the whole foot, thickest around `x`.
void dust(Picture& p, const Range& r, float x, float age, float power, Key seed)
{
    if (age < 0 || age > 2.8f || power < .05f)
        return;
    // The nearer to the blow, the higher it flies.
    for (const float half : {170.f, 380.f, 640.f, 960.f, 1400.f}) {
        const float near = 1 - half / 1700;
        Emitter     e    = grains(r, std::max(kLeft, x - half), std::min(kRight, x + half), true);
        e.velocity = V3{-40, -90 - 330 * near, 0} * r.k;
        e.spreadY  = kY * ((8 + 26 * near) * r.k);
        e.outward  = 60 * r.k;
        e.gravity  = kY * ((70 + 150 * near) * r.k);
        e.drag     = 1.1f;
        e.wander   = 60 * r.k;
        e.count    = static_cast<int>(130 * power);
        e.life     = 2.7f;
        e.vary     = .6f;
        e.age      = age;
        e.stagger  = .10f;
        e.size     = 3.2f * r.k;
        e.sizeEnd  = 5.5f * r.k;
        e.color    = mix(r.tint, kCream, .45f) * .55f;
        e.colorEnd = r.tint * .10f;
        e.seed     = seed + static_cast<Key>(half);
        p.f.g.emit(e);
    }
    // What is too fine to be grains: a bank that wells up and thins out.
    const float up = 1 - std::exp(-age * 2.2f), k = power * hit(age, .12f, 1.5f);
    for (int i = -4; i <= 4; ++i) {
        const float at = x + static_cast<float>(i) * (190 + 60 * up);
        if (at > kFirstX && at < kRight + kOver)
            p.f.g.glow(pointOn(r, at, r.at.base - 70 * up, 6), (190 + 150 * up) * r.k,
                       mix(r.tint, kCream, .2f) * (.10f * k / (1 + .12f * static_cast<float>(i * i))), 1.8f, .42f);
    }
}

// Stones and sparks from the summit that a new call raises.
void strikes(Picture& p, const Range& r)
{
    Canvas& g = p.f.g;
    for (const Beat& b : p.beats) {
        if (b.session != r.index || b.age > 1.5f || r.mood.card < 1)
            continue;
        const AtLevel fresh(g, callLevel(p.f, r.index, b.age));
        if (b.kind == EventKind::CallStarts) {
            const float loud = b.room * (b.agent < 0 ? 1.f : .7f);
            const V3    a    = callPoint(r, b.atMs, p.f.now);
            if (b.front)
                g.shock({a, b.age, 7 * loud, 900, 90, 3.6f, true});
            if (b.age < .09f)
                g.glow(a, 20 * r.k, kCream * (2.0f * loud * b.flash * hit(b.age, .02f, 26)), 1.8f);
            Emitter e;
            e.at       = a;
            e.ball     = 9 * r.k;
            e.velocity = V3{-80, -420, 0} * r.k;
            e.outward  = 130 * r.k;
            e.gravity  = kY * (720 * r.k);
            e.drag     = .8f;
            e.count    = static_cast<int>((b.front ? 70 : 30) * loud);
            e.life     = 1.1f;
            e.vary     = .55f;
            e.age      = b.age;
            e.size     = 3.0f * r.k;
            e.sizeEnd  = 1.2f * r.k;
            e.stretch  = .035f;
            e.color    = mix(kPeach, kCream, .5f) * 1.5f;
            e.colorEnd = r.tint * .5f;
            e.seed     = b.subject + 3;
            toss(g, e);
        } else if (b.kind == EventKind::ResultArrives && b.age < 1.2f) {
            // A glimmer runs down the slope, and the river takes it on.
            const float x = kNowX - 60 - 160 * h01(b.subject), top = crestY(r, x);
            const auto  at = [&](float u) {
                return pointOn(r, x - 46 * std::sin(u * 5) * u, top + (riverY(p, r, x) - top) * u, 3);
            };
            const float u = b.age / .42f, loud = .8f * b.room;
            if (u < 1.25f) {
                const float head = sat(u);
                for (int i = 0; i < 5; ++i) {
                    const float c = head - static_cast<float>(i) * .07f;
                    if (c > .07f)
                        g.line(at(c - .07f), at(c), 1.5f * r.k, 3.5f * r.k, kCream * loud, .8f - .16f * static_cast<float>(i + 1),
                               .8f - .16f * static_cast<float>(i));
                }
                g.glow(at(head), 22 * r.k, kPeach * (1.1f * loud * (1 - sat((u - 1) * 4))), 2.4f);
            } else {
                const float w = b.age - .52f, run = 260 * w + 30, k = loud * std::exp(-3.5f * w);
                for (const float s : {-1.f, 1.f})
                    g.line(pointOn(r, x + s * run * .3f, riverY(p, r, x + s * run * .3f), 2),
                           pointOn(r, x + s * run, riverY(p, r, x + s * run), 2), 3 * r.k, 2 * r.k, kWater * (1.6f * k), 0, 1);
            }
        }
    }
}

// Glowing cracks in the ground around x, that grow and close again.
void cracks(Picture& p, const Range& r, float grown, float light)
{
    if (light <= .01f)
        return;
    for (std::uint64_t i = 0; i < 9; ++i) {
        const Key   key = r.s->key + i * 101;
        const float to  = (h01(key) < .5f ? -1.f : 1.f) * (260 + 620 * h01(key + 1)) * grown;
        float       x = bodyX(p, r) + (h01(key + 2) - .5f) * 260, y = r.at.base + 2;
        V3          a = pointOn(r, x, y + bow(x), 3);
        for (std::uint64_t q = 0; q < 6; ++q) {
            x += to / 6 * (.5f + h01(key + q * 7 + 3));
            y += (h01(key + q * 7 + 4) - .30f) * 15;
            const V3    b = pointOn(r, x, y + bow(x), 3);
            const float u = static_cast<float>(q) / 6;
            p.f.g.line(a, b, (5 - 4 * u) * r.k, (4.3f - 4 * u) * r.k, mix(kPeach, kCream, .3f) * light, 1 - u, .83f - u);
            p.f.g.line(a, b, 26 * r.k, 22 * r.k, r.tint * (.16f * light), 1 - u, .83f - u);
            a = b;
        }
    }
}

// The big moments of the session itself, each with a shape of its own.
void moments(Picture& p, const Range& r)
{
    Canvas&     g = p.f.g;
    const Mood& m = r.mood;
    const Key   key = r.s->key;
    if (m.born >= 0) {
        const float a = m.born, x = bodyX(p, r);
        cracks(p, r, out3(a / .35f), 1.3f * m.bornRoom * hit(a, .15f, .4f) * (1 - sat((a - 1.5f) / .8f)));
        for (std::size_t i = 0; i < kThrusts.size(); ++i) {
            const float w = a - kThrusts[i];
            g.shock({pointOn(r, x, r.at.base), w, 13 * m.bornRoom, 1000, 150, 3.2f});
            dust(p, r, x, w, (.6f + .2f * static_cast<float>(i)) * m.bornRoom, key + i * 17);
        }
        // Fire runs along the crest from left to right and throws sparks off.
        constexpr int kParts = 8;
        constexpr float kAll = kWide + 2 * kOver;
        for (int i = 0; i < kParts; ++i) {
            const float x0 = kFirstX + kAll * static_cast<float>(i) / kParts, w = a - 1.15f - kFireRun * static_cast<float>(i) / kParts;
            if (w < 0 || w > 1.9f)
                continue;
            Emitter e  = grains(r, x0, x0 + kAll / kParts);
            e.velocity = V3{120, -190, 0} * r.k;
            e.outward  = 70 * r.k;
            e.gravity  = kY * (190 * r.k);
            e.drag     = 1.2f;
            e.wander   = 20 * r.k;
            e.count    = static_cast<int>(80 * m.bornRoom);
            e.life     = 1.6f;
            e.vary     = .6f;
            e.age      = w;
            e.stagger  = kFireRun / kParts;
            e.size     = 3.4f * r.k;
            e.sizeEnd  = 1.2f * r.k;
            e.stretch  = .03f;
            e.color    = mix(kPeach, kCream, .5f) * 1.6f;
            e.colorEnd = r.tint * .5f;
            e.seed     = key + static_cast<Key>(i) + 40;
            toss(g, e);
        }
        if (const float u = (a - 1.15f) / kFireRun; u > 0 && u < 1) {
            const float at = kFirstX + kAll * u;
            g.glow(crestPoint(r, at, 4), 120 * r.k, kPeach * (.8f * m.bornRoom), 2.8f);
            g.glow(crestPoint(r, at, 4), 20 * r.k, kCream * (1.8f * m.bornRoom), 1.8f);
        }
        g.shock({pointOn(r, x, r.at.base), a - 1.62f, 15 * m.bornRoom, 1500, 170, 1.9f});
    }
    if (m.gone >= 0 && m.gone < 3.9f) {
        const float a = m.gone, x = bodyX(p, r);
        // Blocks break out of the crest and fall, then the ground takes the blow.
        for (int i = 0; i < 6; ++i) {
            Emitter e  = grains(r, kLeft + kWide * static_cast<float>(i) / 6, kLeft + kWide * static_cast<float>(i + 1) / 6);
            e.velocity = V3{-20, -210, 0} * r.k;
            e.outward  = 46 * r.k;
            e.wander   = 30 * r.k;
            e.gravity  = kY * (430 * r.k);
            e.count    = static_cast<int>(130 * m.goneRoom);
            e.life     = 1.2f;
            e.age      = a - .42f;
            e.stagger  = .55f;
            e.size     = 5.0f * r.k;
            e.sizeEnd  = 2.5f * r.k;
            e.stretch  = .03f;
            e.color    = mix(r.crest, kCream, .35f) * 1.1f;
            e.colorEnd = r.tint * .25f;
            e.seed     = key + static_cast<Key>(i) + 60;
            if (e.age >= 0)
                toss(g, e);
        }
        const float w = a - 1.4f;
        g.shock({pointOn(r, x, r.at.base), w, 17 * m.goneRoom, 1100, 190, 1.7f});
        dust(p, r, x, w, 1.3f * m.goneRoom, key + 71);
        cracks(p, r, 1, 1.2f * m.goneRoom * hit(w, .04f, 2.2f));
        // Mist rises where the range stood.
        if (a > .5f)
            for (int i = 0; i < 12; ++i) {
                const float at = kLeft + (static_cast<float>(i) + h01(key + static_cast<Key>(i))) * kWide / 12;
                const float up = (a - .5f) * (26 + 30 * h01(key + static_cast<Key>(i) + 20));
                g.glow(pointOn(r, at - 30 * a, r.at.base - up, 8), (230 + 50 * a) * r.k,
                       mix(r.tint, kAsh, .4f) * (.075f * m.goneRoom * ease((a - .5f) / .9f) * (1 - ease((a - 1.9f) / 1.9f))), 1.7f, .36f);
            }
    }
    if (m.compact >= 0) {
        const float a = m.compact;
        g.shock({pointOn(r, kRight, r.at.base), a - .75f, 8 * m.compactRoom, 1300, 130, 2.4f});
        // New summits break out of the line, from left to right.
        for (int i = 0; i < 7; ++i) {
            const float across = static_cast<float>(i) / 7, w = a - 1.62f - .45f * across;
            if (w < 0)
                continue;
            Emitter e  = grains(r, kLeft + kWide * across, kLeft + kWide * (across + 1.f / 7));
            e.velocity = V3{0, -210, 0} * r.k;
            e.outward  = 40 * r.k;
            e.gravity  = kY * (330 * r.k);
            e.count    = static_cast<int>(45 * m.compactRoom);
            e.life     = 1.2f;
            e.vary     = .6f;
            e.age      = w;
            e.stagger  = .10f;
            e.size     = 2.6f * r.k;
            e.stretch  = .03f;
            e.color    = mix(r.crest, kCream, .5f) * 1.3f;
            e.colorEnd = r.tint * .4f;
            e.seed     = key + static_cast<Key>(i) + 80;
            toss(g, e);
        }
    }
    if (m.rest >= 0 && m.rest < 4.5f) {
        // The wind drops: what it carried sinks down onto the slopes, and a last glow
        // draws back along the crest into the present.
        for (int i = 0; i < 4; ++i) {
            Emitter e  = grains(r, kLeft + kWide * static_cast<float>(i) / 4, kLeft + kWide * static_cast<float>(i + 1) / 4);
            e.at       = e.at + kY * (-46 * r.k);
            e.spreadY  = kY * (34 * r.k);
            e.velocity = V3{0, 26, 0} * r.k;
            e.wander   = 16 * r.k;
            e.count    = static_cast<int>(90 * m.restRoom);
            e.life     = 4.2f;
            e.vary     = .4f;
            e.age      = m.rest;
            e.size     = 2.6f * r.k;
            e.sizeEnd  = 2.0f * r.k;
            e.color    = mix(r.tint, kCream, .6f) * .9f;
            e.colorEnd = r.tint * .3f;
            e.twinkle  = .5f;
            e.seed     = key + static_cast<Key>(i) + 90;
            g.emit(e);
        }
        if (const float u = m.rest / 1.5f; u < 1) {
            const float x = kLeft + (kNowX - kLeft) * ease(u);
            g.glow(crestPoint(r, x, 3), 90 * r.k, mix(r.tint, kPeach, .5f) * (.8f * (1 - u * u) * m.restRoom), 2.6f, .5f);
        }
    }
}

// Snow that the wind takes off the crest of a range while its session works.
void snow(Picture& p, const Range& r)
{
    const float busy = sat((r.mood.light - .55f) / .45f) * (1 - r.mood.need) * r.there * (r.mood.born >= 0 && r.mood.born < 2 ? 0.f : 1.f);
    if (busy < .05f)
        return;
    const bool many  = p.ranges.size() > 9;
    const int  parts = many ? 2 : 4;
    for (int i = 0; i < parts; ++i) {
        const float x0 = kLeft + kWide * static_cast<float>(i) / static_cast<float>(parts), wide = kWide / static_cast<float>(parts);
        // It runs along the crest with the wind and lifts off on the way.
        const auto y = [&](float u) { return crestY(r, x0 + wide * (1 - u)); };
        const float y0 = y(0), y1 = y(1.f / 3), y2 = y(2.f / 3), y3 = y(1);
        const float ya = (-5 * y0 + 18 * y1 - 9 * y2 + 2 * y3) / 6, yb = (2 * y0 - 9 * y1 + 18 * y2 - 5 * y3) / 6;
        Emitter     e;
        e.along    = true;
        e.curve    = {pointOn(r, x0 + wide, y0, 3), pointOn(r, x0 + wide * 2 / 3, ya, 3), pointOn(r, x0 + wide / 3, yb, 3), pointOn(r, x0, y3, 3)};
        e.width    = 9 * r.k;
        e.outward  = 7 * r.k;
        e.velocity = V3{-22, -17, 0} * r.k;
        e.wander   = 26 * r.k;
        e.count    = many ? 110 : 150;
        e.life     = many ? 9.f : 5.5f;
        e.vary     = .5f;
        e.size     = 2.3f * r.k;
        e.sizeEnd  = 1.6f * r.k;
        e.stretch  = .018f;
        e.color    = mix(r.tint, kCream, .6f) * (.85f * busy);
        e.colorEnd = r.tint * (.5f * busy);
        e.twinkle  = .5f;
        e.seed     = r.s->key + static_cast<Key>(i) + 120;
        p.f.g.emit(e);
    }
}

// What the front of a wave shakes off the crest it passes under.
void spray(Picture& p, const Range& r)
{
    constexpr int   kParts = 7;
    constexpr float kLife  = 1.5f;
    for (const Swell& q : r.swells)
        for (int i = 0; i < kParts; ++i) {
            const float wide = (kRight - kLeft) / kParts, x1 = std::min(kRight - wide * static_cast<float>(i), q.x);
            const float x0 = kRight - wide * static_cast<float>(i + 1), age = q.age - (q.x - x1) / q.speed;
            if (x1 - x0 < 60 || age < 0 || age > kLife + wide / q.speed)
                continue;
            // Each part starts at once along its whole length, so it is short and its
            // grains are thrown one after the other.
            Emitter e  = grains(r, x0, x1);
            e.velocity = V3{-.16f * q.speed, -105, 0} * r.k;
            e.outward  = 34 * r.k;
            e.gravity  = kY * (120 * r.k);
            e.drag     = 1.1f;
            e.wander   = 26 * r.k;
            e.count    = static_cast<int>(64 * q.power * r.there);
            e.life     = kLife;
            e.vary     = .6f;
            e.age      = age;
            e.stagger  = wide / q.speed;
            e.size     = 2.7f * r.k;
            e.sizeEnd  = 1.3f * r.k;
            e.stretch  = .025f;
            e.color    = mix(mix(r.tint, kCream, .65f), kEmber, r.mood.need) * (1.0f * q.light);
            e.colorEnd = r.tint * .35f;
            e.twinkle  = .4f;
            e.seed     = q.seed + static_cast<Key>(i) + 200;
            p.f.g.emit(e);
        }
}

// How much of the context is used, from the left edge. Amber when it runs out.
void river(Picture& p, const Range& r)
{
    const Session& s = *r.s;
    if (s.context < 0)
        return;
    Canvas&     g      = p.f.g;
    const bool  waves  = std::any_of(r.runs.begin(), r.runs.end(), [](const Run& q) { return q.lift > 0 && q.age < 2.8f; });
    const float piece  = waves ? 30.f : 90.f;
    const float end    = riverEnd(s);
    const Col   c      = s.context > .8f ? kAmber : kWater;
    const auto  at     = [&](float x) { return pointOn(r, x, riverY(p, r, x)); };
    V3          a      = at(kFirstX);
    for (float x = kFirstX; x < kRight + kOver; x += piece) {
        const V3 next = at(x + piece);
        g.line(a, next, r.k, r.k, kWater * (.10f * r.there));
        if (x < end) {
            const V3 b = x + piece > end ? at(end) : next;
            g.line(a, b, 2.6f * r.k, 2.6f * r.k, c * (.62f * r.light));
            g.line(a, b, 16 * r.k, 16 * r.k, c * (.05f * r.light));
        }
        a = next;
    }
    // Glints drift down to its mouth.
    const float long_ = end - kFirstX;
    const int   n     = p.ranges.size() > 9 ? 3 : 6;
    for (int i = 0; i < n && long_ > 60; ++i) {
        const float u = p.round(95 + 30 * h01(s.key + static_cast<Key>(i)), long_, static_cast<float>(i) / static_cast<float>(n));
        const float x = kFirstX + u, k = sat(u / 80) * sat((long_ - u) / 60);
        g.line(at(std::max(kFirstX, x - 70)), at(x), 1.5f * r.k, 4 * r.k, mix(c, kCream, .3f) * (.75f * k * r.light), 0, 1);
    }
    g.glow(at(end), 20 * r.k, c * ((1.0f + .15f * p.wave(1.3, h01(s.key) * kTau)) * r.light), 2.5f);
}

// Still water below the front range gives its crest back, broken by ripples.
void mirror(Picture& p, const Range& r)
{
    // Level strokes that thin out at both ends and come and go, longer towards the eye.
    constexpr int kStrokes = 60;
    const float   deepest  = std::max(40.f, p.H / 2 + 30 - r.at.base - 40);
    for (int i = 0; i < kStrokes; ++i) {
        const Key   key  = r.s->key + static_cast<Key>(i) * 53;
        const float down = h01(key), u = (static_cast<float>(i) + h01(key + 1)) / kStrokes;
        const float x    = kFirstX + (kWide + 2 * kOver) * u + 14 * p.wave(.5, h01(key + 2) * kTau);
        const float half = (50 + 120 * h01(key + 3)) * (.5f + down);
        const float k    = sat(.35f + .65f * p.wave(.7 + .9 * h01(key + 4), h01(key + 5) * kTau)) * r.lit(x);
        const float f    = r.quiet() ? 0 : std::min(1.5f, r.flare(x, r.at.base, 2));
        // What stands high is mirrored far down.
        const float seen = sat(1.5f * heightAt(r.h, x) + .25f - .7f * down);
        const Col   c    = mix(r.crest, kWater, .25f) * (r.light * k * seen * .30f * (1 + f));
        const V3    m    = pointOn(r, x, riverY(p, r, x) + 14 + (deepest - 14) * down, 2), side = kX * (half * r.k);
        const float w    = (3 + 4 * down) * r.k;
        for (const float s : {-1.f, 1.f}) {
            p.f.g.line(m, m + side * s, w, .6f * r.k, c, 1, 0);
        }
        p.f.g.glow(m, half * .8f * r.k, c * .22f, 1.8f, .10f);
    }
}

void drawLand(Picture& p)
{
    for (std::size_t i = 0; i < p.ranges.size(); ++i) {
        const Range& r = p.ranges[i];
        if (r.there <= .002f)
            continue;

        // As far down as the next one that stays covers it.
        float        bottom = p.H / 2 + 100;
        const Range* next   = nullptr;
        for (std::size_t j = i + 1; j < p.ranges.size() && !next; ++j) {
            const Life& l = p.ranges[j].s->life;
            if (!l.goneMs && p.ranges[j].there >= 1) {
                next   = &p.ranges[j];
                bottom = next->at.base + 60 + kUp * (slideOf(r.at.depth) - slideOf(next->at.depth));
            }
        }
        const std::vector<int> corners = cornersOf(r);
        if (i) {
            const AtLevel its(p.f.g, p.ranges[i - 1].level);
            mist(p, r, p.ranges[i - 1]);
            depthBehind(p, r);
        }
        const AtLevel its(p.f.g, r.level);
        slopes(p, r, corners, bottom);
        ground(p, r, next);
        shoulders(p, r, corners);
        contours(p, r);
        crest(p, r, corners);
        calls(p, r);
        snow(p, r);
        spray(p, r);
        river(p, r);
        if (i + 1 == p.ranges.size())
            mirror(p, r);
        moments(p, r);
        strikes(p, r);
    }
}

// Lightning that gathers inside the range before a message leaves it.
void lightning(Picture& p, const Range& r, float x0, float age, float charge, float power)
{
    if (power <= .02f)
        return;
    const V3 to = crestPoint(r, x0, 4);
    for (std::uint64_t i = 0; i < 7; ++i) {
        // A bolt stands for a few frames, then another takes its place.
        const auto  turn = static_cast<Key>(age / .07f + h01(i) * 3);
        const Key   key  = r.s->key + i * 977 + turn * 131;
        const float side = (h01(key) - .5f) * 760 * (.4f + .6f * charge);
        const float x    = std::clamp(x0 + side, kLeft, kRight), y = crestY(r, x);
        const float deep = y + (r.at.base - y) * (.25f + .6f * h01(key + 1)) + 6;
        V3          a    = pointOn(r, x, deep, 4);
        const V3    from = a;
        for (std::uint64_t q = 1; q <= 5; ++q) {
            const float u = static_cast<float>(q) / 5, off = (1 - u) * 34 * r.k;
            const V3    b = mix(from, to, u) + V3{(h01(key + q * 5) - .5f) * off, (h01(key + q * 5 + 1) - .5f) * off, 0};
            const float k = power * charge * (.35f + .65f * u);
            p.f.g.line(a, b, 2.4f * r.k, 2.6f * r.k, mix(kPeach, kCream, .6f) * (1.1f * k));
            p.f.g.line(a, b, 18 * r.k, 18 * r.k, r.tint * (.18f * k));
            a = b;
        }
    }
}

// A message comes down on a crest at x0. The rock is torn open from there to both sides,
// what breaks off flies up and rolls down the slope.
void strike(Picture& p, const Range& r, float x0, float age, float power, Key seed)
{
    Canvas& g = p.f.g;
    if (age < .10f)
        g.glow(crestPoint(r, x0, 5), 24 * r.k, kCream * (2.6f * power * hit(age, .02f, 28)), 1.8f);
    for (int i = -4; i <= 4; ++i) {
        const auto  far_ = static_cast<float>(std::abs(i));
        const float x = x0 + static_cast<float>(i) * 130, w = age - far_ * 130 / 1900;
        if (w < 0 || w > 2 || x < kLeft || x > kRight)
            continue;
        const float dir = i < 0 ? -1.f : i > 0 ? 1.f : 0.f, k = power / (1 + .35f * far_);
        Emitter     e  = grains(r, x - 65, x + 65);
        e.velocity = V3{230 * dir, -620 / (1 + .3f * far_), 0} * r.k;
        e.outward  = 120 * r.k;
        e.gravity  = kY * (640 * r.k);
        e.drag     = .9f;
        e.wander   = 20 * r.k;
        e.count    = static_cast<int>(150 * k);
        e.life     = 1.7f;
        e.vary     = .6f;
        e.age      = w;
        e.stagger  = .06f;
        e.size     = 3.4f * r.k;
        e.sizeEnd  = 1.2f * r.k;
        e.stretch  = .035f;
        e.color    = mix(kPeach, kCream, .5f) * 1.6f;
        e.colorEnd = r.tint * .5f;
        e.seed     = seed + static_cast<Key>(i + 5);
        toss(g, e);
    }
    // Rubble with light in it goes down the gullies.
    if (age < 1.6f)
        for (std::uint64_t i = 0; i < 9; ++i) {
            const float from = x0 + (h01(seed + i) - .5f) * 620, u = in3(sat(age / (.7f + .7f * h01(seed + i + 20)))) * .8f + .2f * sat(age);
            const float top = crestY(r, from), foot = r.at.base + bow(from);
            const auto  at  = [&](float v) { return pointOn(r, from + 18 * std::sin(v * 9 + static_cast<float>(i)), top + (foot - top) * v, 4); };
            const float k   = power * (1 - sat(age / 1.5f));
            V3          a   = at(std::max(0.f, u - .35f));
            for (int q = 1; q <= 4; ++q) {
                const float s = static_cast<float>(q) / 4;
                const V3    b = at(std::max(0.f, u - .35f * (1 - s)));
                g.line(a, b, 2 * r.k, 4.5f * r.k, mix(kPeach, kCream, .4f) * (1.3f * k), s - .25f, s);
                a = b;
            }
        }
    dust(p, r, x0, age, .8f * power, seed + 30);
}

void blows(Picture& p)
{
    for (const Flight& q : flightsOf(p.f)) {
        const Range *from = p.range(q.from), *to = p.range(q.to);
        if (!q.flies || !from || !to)
            continue;
        const FlightTime t    = flightTime(q.age);
        const Key        key  = p.f.scene.messages[static_cast<std::size_t>(q.index)].key;
        const float      room = roomOf(p.beats, key);
        const Curve      c    = messagePath(p, q);
        const AtLevel    full(p.f.g, 1);
        if (t.launch < .12f)
            lightning(p, *from, alongOf(*from, c.a * (1 / p.u)), static_cast<float>(q.age) / 1000, t.charge,
                      room * from->there * (1 - sat(t.launch / .12f)));
        if (t.landed >= 0)
            strike(p, *to, alongOf(*to, c.d * (1 / p.u)), t.landed, room * to->there, key);
    }
}

// The meteors themselves, with their words and the trace they leave. The core has the
// same, but its impact is a ball of sparks in the air, and here the ground is hit.
void messages(Picture& p)
{
    constexpr float kWidth = 3.2f, kWordsGo = .2f;
    const Col       hot = Col{1.0f, .74f, .52f} * 2.0f, cold = mix(kOrchid, kPeach, .6f);
    Canvas&         g = p.f.g;
    for (const Flight& q : flightsOf(p.f)) {
        const Range *from = p.range(q.from), *to = p.range(q.to);
        if (!from || !to)
            continue;
        const Message&   m     = p.f.scene.messages[static_cast<std::size_t>(q.index)];
        const Curve      c     = messagePath(p, q);
        const FlightTime t     = flightTime(q.age);
        const float      there = std::min(from->mood.card, to->mood.card);
        const float      reach = q.flies ? t.head : 1;
        const float      warm  = std::max(0.f, 1 - static_cast<float>(q.old) / static_cast<float>(kWarmMs));
        const float      hour  = 1 - static_cast<float>(q.old) / static_cast<float>(kLinkMs);
        if (there <= 0)
            continue;
        if (reach > 0) {
            const AtLevel trace(g, flightLevel(p.f, q));
            stroke(g, c, 40, kWidth * .5f, kWidth * .5f, cold * (.035f * hour + .44f * warm * warm), there, there, 0, reach);
        }
        if (!q.flies || t.launch < 0)
            continue;
        const AtLevel full(g, 1);
        const float room = there * roomOf(p.beats, m.key);
        g.shock({c.at(0), t.launch, 9 * room, 1500, 110, 2.4f});
        if (t.landed < 0) {
            const Col   k    = hot * room;
            const float tail = std::max(0.f, t.head - .30f - .10f * t.launch);
            const V3    head = c.at(t.head);
            stroke(g, c, 46, .5f, kWidth * 2.6f, k, 0, 1, tail, t.head);
            stroke(g, c, 30, .5f, kWidth * 11, k * .10f, 0, 1, tail + (t.head - tail) * .4f, t.head);
            g.glow(head, kWidth * 26, k * .45f, 3.4f);
            g.glow(head, kWidth * 5, k * 1.8f, 2);
            Emitter e;
            e.along    = true;
            e.curve    = c;
            e.from     = std::max(0.f, t.head - .5f);
            e.to       = t.head;
            e.width    = 7;
            e.outward  = 34;
            e.wander   = 16;
            e.gravity  = kY * 90;
            e.count    = 420;
            e.life     = .8f;
            e.size     = 2.2f;
            e.sizeEnd  = .6f;
            e.color    = k * .45f;
            e.colorEnd = cold * (.35f * room);
            e.twinkle  = .6f;
            e.seed     = m.key + 1;
            g.emit(e);
        } else {
            g.shock({c.at(1), t.landed, 18 * room, 1500, 160, 1.5f});
        }
        if (t.landed < kWordsGo) {
            float L = 0;
            for (int i = 0; i < 24; ++i)
                L += len(c.at(static_cast<float>(i + 1) / 24) - c.at(static_cast<float>(i) / 24));
            flightWords(p.f, m, [&](float u) { return c.at(u); }, L, t.head,
                        hot * (.5f * there * (1 - std::max(0.f, t.landed) / kWordsGo)), 17, 150);
        }
    }
}

// Signal fires of the sessions that wait for the user, above all land so that none is
// hidden. On ranges that lie close together they burn lower and can be counted.
void fires(Picture& p)
{
    Canvas& g = p.f.g;
    for (const Range& r : p.ranges) {
        const Mood& m = r.mood;
        if (m.needs < kFireAt || m.wake > 2)
            continue;
        const AtLevel its(g, r.level);
        const float up   = m.needs - kFireAt;
        const float grow = up < .5f ? over(up / .28f, 2.6f) : 1;
        // A gust tears it off to the left and blows it out.
        const float torn = m.wake < 0 ? 0 : out3(m.wake / .55f);
        const float beat = 1 + .45f * m.beat;
        const float on   = r.there * (1 - torn) * std::min(1.f, grow) * beat;
        const float size = std::clamp(r.at.gap / 170, .52f, 1.f);
        const float k    = r.k * size;
        const V3    foot = pointOn(r, kNowX, crestY(r, kNowX), 4);

        if (m.wake >= 0 || up < 2.6f) {
            const float age = m.wake >= 0 ? m.wake : up, room = m.wake >= 0 ? m.wakeRoom : m.needsRoom;
            Emitter     e;
            e.at       = foot + kY * (-60 * k);
            e.spreadY  = kY * (60 * k);
            e.spreadX  = kX * (14 * k);
            e.velocity = m.wake >= 0 ? V3{-1250, -120, 0} * r.k : V3{-30, -420, 0} * r.k;
            e.outward  = 80 * r.k;
            e.gravity  = kY * ((m.wake >= 0 ? 60.f : 230.f) * r.k);
            e.drag     = 1.5f;
            e.wander   = 34 * r.k;
            e.count    = static_cast<int>(320 * room);
            e.life     = 1.9f;
            e.vary     = .6f;
            e.age      = age;
            e.stagger  = m.wake >= 0 ? .16f : .30f;
            e.size     = 3.4f * r.k;
            e.sizeEnd  = 1.3f * r.k;
            e.stretch  = .05f;
            e.color    = Col{1, .20f, .10f} * 1.5f;
            e.colorEnd = m.wake >= 0 ? mix(r.tint, kPeach, .5f) * .6f : kEmber * .7f;
            e.seed     = r.s->key + (m.wake >= 0 ? 31u : 30u);
            toss(g, e);
            if (m.wake >= 0)
                g.shock({foot, m.wake, 14 * room, 1700, 170, 2});
            else
                for (const float at : {0.f, kBeat})
                    g.shock({foot, up - at, 13 * room, 1300, 150, 2.4f});
        }
        if (on <= .002f)
            continue;
        const float  y     = crestY(r, kNowX);
        const double phase = h01(r.s->key) * kTau;
        const auto   wave  = [&](double speed, double at) {
            return static_cast<float>(std::sin(p.f.t * speed + at));
        };
        const float flicker = 1 + .10f * wave(2.1, phase) + .06f * wave(5.3, phase * 2);
        const V3    at      = foot;
        const auto  above   = [&](float dx, float dy) {
            return pointOn(r, kNowX + dx - torn * dy * 2.4f, y - dy * (1 - .6f * torn) * grow, 4);
        };

        g.line(at, above(0, 270 * size * size), 11 * k, 1, kEmber * (1.2f * on), 1, 0);
        g.line(at, above(0, 200 * size * size), 44 * k, 8 * k, kEmber * (.20f * on), 1, 0);
        constexpr int kFlames = 7;
        for (int i = 0; i < kFlames; ++i) {
            const float u = static_cast<float>(i) / (kFlames - 1);
            g.glow(above(wave(1.9, i * .9 + phase) * 9 * u, 6 + 104 * u * flicker * size * on),
                   (58 - 40 * u) * k * flicker, kEmber * ((1.7f - .7f * u) * on), 2.1f, 1.4f);
        }
        g.glow(above(0, 14), 250 * k, kEmber * (.34f * flicker * on), 2.6f);
        g.glow(above(0, 8), 17 * k, Col{1, .16f, .10f} * (3 * on), 2);
    }
}

// ------------------------------------------------------------ panels and names

// The color of a session's panels. Red stays on the range, its name and its fire.
Col panelTone(const Range& r)
{
    const Col awake = mix(r.tint, kPeach, .30f);
    return mix(mix(kAsh, awake, r.mood.hue), mix(kAsh, awake, .5f), r.mood.need);
}

PanelInk inkFor(const Picture& p, const Range& r, const Drawable& d)
{
    PanelInk i;
    i.frame   = panelTone(r);
    i.command = kCream * 1.05f;
    i.prose   = mix(Col{.95f, .50f, .42f}, Col{.62f, .46f, .80f}, .55f) * .85f;
    i.quiet   = {.36f, .22f, .44f};
    i.fill    = .035f;
    i.occ     = 1;
    i.radius  = 3;
    i.border  = 1.5f;
    i.header  = .20f;
    i.bright  = .62f + .38f * std::clamp((r.mood.light - .5f) * 2, 0.f, 1.f);
    if (d.kind == PanelKind::Agent) {
        i.frame  = mix(i.frame, kCream, .35f);
        i.bright = p.f.scene.agents[static_cast<std::size_t>(d.index)].running ? 1.f : .5f;
    } else if (d.kind == PanelKind::Work) {
        i.bright = 1;   // while it is there it runs, whatever its session does
    }
    return i;
}

std::int64_t lastOf(const Picture& p, const Range& r, const Drawable& d)
{
    const auto i = static_cast<std::size_t>(d.index);
    switch (d.kind) {
    case PanelKind::Terminal: return r.s->lastCallMs;
    case PanelKind::Agent: return p.f.scene.agents[i].lastCallMs;
    case PanelKind::Work: return p.f.scene.work[i].startedMs;
    case PanelKind::Tasks: break;
    }
    return 0;
}

// How far a thing with a panel is open. A subagent's opens when its boulder arrives,
// and is shut before its sparks climb home.
struct Agency {
    float born = kLongAgo, gone = -1, room = 1;
};
Agency agencyOf(const Picture& p, const Drawable& d)
{
    Agency a;
    if (d.kind != PanelKind::Agent)
        return a;
    const Life& life = p.f.scene.agents[static_cast<std::size_t>(d.index)].life;
    const Beat* came = newest(p.beats, EventKind::AgentBorn, d.session, d.place->key);
    const Beat* left = newest(p.beats, EventKind::AgentFinishes, d.session, d.place->key);
    a.born = came ? came->age : life.bornMs > p.f.now ? -1 : secondsSince(p.f.scene, life.bornMs, p.f.now);
    if (life.goneMs && life.goneMs <= p.f.now)
        a.gone = static_cast<float>(p.f.now - life.goneMs) / 1000;
    a.room = left ? left->room : came ? came->room : 1;
    return a;
}
float openness(const Picture& p, const Drawable& d)
{
    const Mood& m = p.range(d.session)->mood;
    if (d.kind == PanelKind::Terminal)
        return m.born >= 0 ? sat((m.born - 2.2f) / .4f) * m.card : m.card;
    if (d.kind != PanelKind::Agent)
        return d.presence * m.card;
    const Agency a = agencyOf(p, d);
    return sat((a.born - .90f) / .40f) * (a.gone < 0 ? 1 : 1 - sat(a.gone / .32f)) * m.card;
}

// A subagent breaks off the crest as a boulder of light, rolls down to where its panel
// opens, and in the end climbs back up as sparks.
void boulder(Picture& p, const Range& r, const Drawable& d)
{
    const Agency a = agencyOf(p, d);
    if ((a.born < 0 || a.born > 2.6f) && (a.gone < 0 || a.gone > 2))
        return;
    Canvas&     g  = p.f.g;
    // On its way it shines whatever its panel does.
    const float   past = a.gone < 0 ? a.born : a.gone;
    const AtLevel its(g, std::max(d.level, callLevel(p.f, d.session, past)));
    const float x1 = landX(p, r, *d.place), dir = x1 + 640 < kNowX ? 1.f : -1.f, x0 = x1 + 640 * dir;
    const V3    box = panelPoint(p, r, *d.place);
    const float kx = d.place->w / 2 / p.u * r.g, ky = d.place->h / 2 / p.u * r.g;
    const auto  way = [&](float u) {
        const float x = x0 + (x1 - x0) * sat(u / .82f), hop = std::fabs(std::sin(u * 11)) * 40 * (1 - u);
        return mix(crestPoint(r, x, 8) + V3{0, -(14 + hop) * r.k, 0}, box, ease((u - .74f) / .26f));
    };
    if (a.gone < 0 && a.born < .92f) {
        const float u = in3(a.born / .9f) * .45f + .55f * sat(a.born / .9f);
        const V3    c = way(u);
        const float size = 17 * r.k * (.5f + .5f * sat(a.born / .1f)), turn = -dir * u * 21;
        V3          last{};
        for (int i = 0; i <= 6; ++i) {
            const float w = turn + static_cast<float>(i % 6) * kTau / 6, s = size * (.8f + .45f * h01(d.place->key + static_cast<Key>(i % 6)));
            const V3    q = c + V3{std::cos(w), std::sin(w), 0} * s;
            if (i)
                g.line(last, q, 3 * r.k, 3 * r.k, kCream * (1.3f * a.room));
            if (i % 2)
                g.line(c, q, 1.5f * r.k, 1.5f * r.k, kPeach * (1.2f * a.room));
            last = q;
        }
        g.glow(c, 95 * r.k, kPeach * (.55f * a.room), 2.6f);
        // Where it broke off the rock glows.
        g.glow(crestPoint(r, x0, 6), 60 * r.k, kPeach * (1.1f * a.room * hit(a.born, .03f, 4)), 2.3f);
        Emitter e;
        e.at       = c;
        e.ball     = 12 * r.k;
        e.velocity = V3{dir * 190, -60, 0} * r.k;
        e.gravity  = kY * (300 * r.k);
        e.outward  = 60 * r.k;
        e.count    = static_cast<int>(130 * a.room);
        e.life     = .5f;
        e.size     = 2.8f * r.k;
        e.stretch  = .04f;
        e.color    = mix(kPeach, kCream, .5f) * 1.2f;
        e.colorEnd = r.tint * .4f;
        e.seed     = d.place->key + 1;
        g.emit(e);
    } else if (a.gone < 0) {
        // It bursts along the lower edge of its panel, and the ground gives.
        const float w = a.born - .9f;
        g.shock({box, w, 9 * a.room, 1000, 110, 3});
        for (const float side : {-1.f, 1.f}) {
            Emitter e;
            e.at       = box + kY * (side * ky);
            e.spreadX  = kX * kx;
            e.velocity = kY * (side * 210 * r.k);
            e.outward  = 90 * r.k;
            e.drag     = 2.6f;
            e.gravity  = kY * (170 * r.k);
            e.count    = static_cast<int>(100 * a.room);
            e.life     = 1.2f;
            e.vary     = .5f;
            e.age      = w;
            e.size     = 3 * r.k;
            e.sizeEnd  = 1.1f * r.k;
            e.stretch  = .03f;
            e.color    = mix(kPeach, kCream, .6f) * 1.4f;
            e.colorEnd = r.tint * .4f;
            e.seed     = d.place->key + (side > 0 ? 2u : 3u);
            toss(g, e);
        }
    } else {
        const float w = a.gone - .22f;
        Emitter     e;
        e.at       = box;
        e.spreadX  = kX * kx;
        e.spreadY  = kY * (.4f * ky);
        e.outward  = 90 * r.k;
        e.drag     = 2;
        e.wander   = 22 * r.k;
        e.target   = crestPoint(r, x1, 6);
        e.pull     = 1;
        e.count    = static_cast<int>(260 * a.room);
        e.life     = .80f;
        e.vary     = .12f;
        e.age      = w;
        e.size     = 3.2f * r.k;
        e.sizeEnd  = 2.6f * r.k;
        e.stretch  = .035f;
        e.color    = mix(kPeach, kCream, .4f) * .9f;
        e.colorEnd = kCream * 1.2f;
        e.seed     = d.place->key + 4;
        if (w >= 0)
            g.emit(e);
        const float home = a.gone - 1.0f;
        g.shock({e.target, home, 8 * a.room, 1000, 100, 3});
        if (home >= 0)
            g.glow(e.target, (40 + 60 * out3(home * 2)) * r.k, kPeach * (1.0f * a.room * hit(home, .03f, 4)), 2.3f, .7f);
    }
}

// The two posts a panel stands on, and the pulse of a call that runs up on them.
void posts(Picture& p, const Range& r, const Drawable& d)
{
    Canvas&            g   = p.f.g;
    if (d.presence <= .004f)
        return;
    const AtLevel      its(g, d.level);
    const PanelInk     ink = inkFor(p, r, d);
    const Col          c   = ink.frame * (ink.bright * d.presence);
    const std::int64_t age = sinceSeen(p.f.scene, lastOf(p, r, d), p.f.now);
    const float        few = p.ranges.size() > 9 ? .55f : 1.f;
    for (const int side : {-1, 1}) {
        const Post post = postOf(p, r, *d.place, side);
        const V3   edge = mix(post.foot, post.edge, d.presence);
        // A long way down is only hinted at, or a full picture would be a forest.
        const float faint = std::min(1.f, 110 / std::max(len(edge - post.foot), 1.f));
        g.line(post.foot, edge, 1.5f * r.g, 1.5f * r.g, c * (.55f * few), faint, .55f * faint);
        g.glow(post.foot, 15 * r.k, c * (.9f * few), 2.3f);
        if (age >= 700)
            continue;
        const float u    = out3(static_cast<float>(age) / 700.f);
        const float on   = d.presence * (1 - u * u);
        const V3    head = mix(post.foot, edge, u);
        g.line(mix(post.foot, edge, std::max(0.f, u - .4f)), head, r.k, 5 * r.k, kCream * (1.3f * on), 0, 1);
        g.glow(head, 24 * r.k, kPeach * (1.4f * on), 2.5f);
    }
}

// The name and state of a session, cut into the slope below its crest.
void nameOf(Picture& p, const Range& r)
{
    Frame&         f  = p.f;
    Canvas&        g  = f.g;
    const Session& s  = *r.s;
    const Place&   q  = *r.place;
    const V3       ux = kX * r.g, uy = kY * r.g;
    const V3       c  = seenAt(r, q.x / p.u, q.y / p.u) * p.u;
    const AtLevel  its(g, r.level);
    const float    hw = q.w / 2, hh = q.h / 2, most = q.w - 20;
    const float    need = r.mood.need, card = r.mood.card;
    if (card <= .004f)
        return;

    if (!s.life.goneMs)
        g.claim(c, ux, uy, hw, hh);
    g.rect(c, ux, uy, hw, hh, 8, 0, r.rock * card, .30f, .94f * card);

    const Col awake = mix(kCream, r.crest, .18f) * (.45f + .70f * std::max(.5f, r.mood.light));
    const Col name  = mix(mix(kAsh * 1.4f, awake, r.mood.hue), kRed * 1.7f, need) * card;
    const Col state = mix(mix(r.crest, kCream, .45f) * .85f, kRed * 1.6f, need) * card;
    const V3  o     = c + ux * (10 - hw) + uy * (kNameSize - hh);
    const V3  below = o + uy * (kStateSize + 9);

    g.busy  = s.state == State::Working && !s.life.goneMs;
    g.still = true;
    g.text(Font::Head, kNameSize, o, ux, uy, name, s.name, most);
    const float used = g.text(Font::Mono, kStateSize, below, ux, uy, state, stateLine(s, f.now), most) + 18;
    if (s.state == State::NeedsYou && most - used > 90)
        g.text(Font::Mono, kStateSize, below + ux * used, ux, uy, state * .6f, s.attention, most - used);
    g.still = false;
    g.busy  = false;
}

void slab(Picture& p, const Range& r, const Drawable& d)
{
    const Place& q    = *d.place;
    const float  turn = -kTilt * std::clamp(q.x / (p.f.W / 2), -1.f, 1.f);
    const V3     ux   = V3{std::cos(turn), 0, std::sin(turn)} * r.g, uy = kY * r.g;
    const V3     c    = panelPoint(p, r, q) * p.u;
    PanelInk     ink  = inkFor(p, r, d);
    panel(p.f, d, c, ux, uy, ink);

    // The sill it stands on, at the edge that is still opening.
    const float head = p.f.look.size.head;
    const float open = head + (q.h - head) * ease(d.presence);
    const V3    y    = c + uy * (open - q.h / 2);
    const float w    = 3 * r.g;
    const AtLevel its(p.f.g, d.level);
    p.f.g.line(y - ux * (q.w / 2), y + ux * (q.w / 2), w, w, ink.frame * (.9f * ink.bright * d.presence));
}

// --------------------------------------------------------- air and the camera

void setStyle(Frame& f)
{
    const float land = f.layout.W / kWide;
    Style&      st   = f.style;
    st               = {};
    st.dist          = kDist * land;
    const auto turn  = static_cast<float>(std::fmod(f.t / kOnce, 1.0) * 2 * 3.14159265358979);
    st.camX = st.ox  = kAside * land * std::sin(turn);
    st.camY = st.oy  = kUp * land * std::cos(turn);
    // The air is in Range::light: fog would take it from names and panels as well.
    st.fogLen        = 9000 * land;
    st.blur          = 0;
    st.bloom         = .23f;
    st.aberration    = .0014f;
    st.vignette      = .62f;
}

void air(Picture& p)
{
    float there = 0;
    for (const Range& r : p.ranges) {
        there = std::max(there, r.there);
        // In front of the present, where the newest calls are.
        const V3  at = pointOn(r, kNowX - 300, r.at.base - r.at.amp * .5f);
        const Col c  = mix(r.crest, r.tint, .7f * r.mood.need);
        const float land = p.f.layout.W / kWide;
        const AtLevel its(p.f.g, r.level);
        p.f.g.light(at * land, 420 * land, c * (.005f * r.light));
        // The signal fire on the clouds.
        if (r.mood.beat > .01f && r.mood.wake < 0)
            p.f.g.light(pointOn(r, kNowX, r.at.base - 260) * land, 760 * land, kEmber * (.045f * r.mood.beat));
    }
    float* user = p.f.style.user;
    user[0]     = 1 - there;
    user[1]     = .10f;

    // Sheet lightning behind the clouds where something big has struck.
    std::size_t row   = 1;
    const auto  sheet = [&](const Range& r, float x, float age, float power) {
        if (age < 0 || age > 1.6f || row > 4)
            return;
        // Twice, like thunder that has not made up its mind, but soft.
        user[4 * row]     = x * r.w / p.H;
        user[4 * row + 1] = (r.at.base - r.at.amp) / p.H;
        user[4 * row + 2] = p.f.inBackground(1) * power * (hit(age, .05f, 4) + .35f * hit(age - .30f, .08f, 3));
        user[4 * row + 3] = h01(r.s->key);
        ++row;
    };
    for (const Range& r : p.ranges) {
        sheet(r, bodyX(p, r), r.mood.born - 1.62f, .8f * r.mood.bornRoom);
        sheet(r, bodyX(p, r), r.mood.gone - 1.4f, .7f * r.mood.goneRoom);
    }
    for (const Flight& q : flightsOf(p.f))
        if (q.flies && p.range(q.from) && p.range(q.to)) {
            const V3 at = messagePath(p, q).d * (1 / p.u);
            sheet(*p.range(q.to), alongOf(*p.range(q.to), at), flightTime(q.age).landed,
                  roomOf(p.beats, p.f.scene.messages[static_cast<std::size_t>(q.index)].key));
        }
}

// What flies between the eye and the land: few large and quick, many fine and slow.
void motes(Picture& p)
{
    const auto mote = [&](int count, float z, float size, float bright, V3 way, float life, Key seed) {
        const float k = growth(z);
        Emitter     e;
        e.at       = {120 * k, 0, z};
        e.spreadX  = kX * (1750 * k);
        e.spreadY  = kY * (1000 * k);
        e.depth    = 160;
        e.count    = count;
        e.life     = life;
        e.velocity = way;
        e.wander   = 46;
        e.size     = size;
        e.sizeEnd  = size * 1.15f;
        e.color    = Col{.80f, .34f, .40f} * bright;
        e.colorEnd = Col{.55f, .26f, .60f} * bright;
        e.twinkle  = .7f;
        e.seed     = seed;
        p.f.g.emit(e);
    };
    mote(8, -1500, 34, .020f, {-68, 10, 0}, 17, 41);
    mote(26, -1300, 13, .045f, {-74, 16, 0}, 15, 42);
    mote(90, -900, 4.5f, .12f, {-64, 20, 0}, 13, 43);
    mote(300, -500, 2.0f, .42f, {-52, 24, 0}, 10, 44);
    mote(420, 200, 1.7f, .50f, {-50, 14, 0}, 12, 45);
}

// ------------------------------------------------------------------- picture

void draw(Frame& f)
{
    setStyle(f);
    Picture p = survey(f);
    gather(p);
    findRoofs(p);
    air(p);

    Canvas&     g    = f.g;
    const float look = g.scale(), land = f.layout.W / kWide;

    std::vector<Drawable> panels = drawables(f);
    std::erase_if(panels, [&](const Drawable& d) { return !p.range(d.session); });
    std::stable_sort(panels.begin(), panels.end(), [&](const Drawable& a, const Drawable& b) {
        return p.of[static_cast<std::size_t>(a.session)] < p.of[static_cast<std::size_t>(b.session)];
    });

    for (Drawable& d : panels)
        d.presence = openness(p, d);

    g.setScale(land);
    drawLand(p);
    fires(p);
    blows(p);
    for (const Drawable& d : panels)
        posts(p, *p.range(d.session), d);
    for (const Drawable& d : panels)
        boulder(p, *p.range(d.session), d);
    g.setScale(look);

    conflicts(f, kCream * .40f, [&](int a, int b) {
        const V3 from = bodyPoint(p, *p.range(a)) * p.u, to = bodyPoint(p, *p.range(b)) * p.u;
        return Curve{from, mix(from, to, .33f), mix(from, to, .67f), to};
    });
    messages(p);

    g.setScale(land);
    motes(p);
    g.setScale(look);

    for (const Range& r : p.ranges)
        nameOf(p, r);
    for (const Drawable& d : panels)
        slab(p, *p.range(d.session), d);

    stream(f, kPeach * 1.1f, Col{.86f, .60f, .72f} * .75f);
}

} // namespace

const Look kRidgeline{"ridgeline", L"Ridgeline", {}, layout, draw, kBg_ridgeline};

} // namespace cx::wet
