#include "draw/core.h"
#include "looks/looks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <windows.h>

#include "kBg_ridgeline.h"

// Ridgeline: every session is a mountain range that is one hour wide. Now is at the
// right, an hour ago at the left, and its height is how dense its calls were.
//
// The land is measured in units of a picture 2940 wide ("land units"), so that it is
// the same on every monitor, and only panels and names follow the scale of the
// layout. All depths and distances of the camera are in land units too.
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

constexpr float kFar  = 600;    // depth of the range on the skyline
constexpr float kNear = -250;   // and of the one in front

// The room that is left for a moving camera, and what it does today.
constexpr Sway  kSway{.032f, .014f, .13f, 70, 16, 26};
constexpr float kYawNow = .012f, kPitchNow = .005f;

// ------------------------------------------------------------------ terrain

constexpr float kStep = 10;
constexpr float kOver = 160;   // how far the land reaches past the picture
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
// every range, so that heights can be compared.
constexpr float kLeastTop = 6;
float rise(float density, float top)
{
    return std::log1p(density * .7f) / std::log1p(top * .7f);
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

float zOf(float depth) { return kFar + (kNear - kFar) * depth; }
float growth(float z) { return (kDist + z) / kDist; }

float crestOf(const Stand& s, const Profile& h, float x)
{
    return s.base + bow(x) - s.amp * heightAt(h, x);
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
                               : -H / 2 + top + amp0 + (n < 4 ? 70.f : 52.f) * tall;
    const float front = H / 2 - std::max((n < 4 ? 190.f : 128.f) * tall, under);

    const auto weight = [&](std::size_t k) {
        return isPlain(k) ? 0.f : 1 + .5f * static_cast<float>(k) / static_cast<float>(n);
    };
    float sum = 0;
    for (std::size_t k = 1; k < n; ++k)
        sum += weight(k);
    const float all  = front - back;
    const float low  = sum > 0 ? std::min(92 * tall, all / static_cast<float>(n))
                               : all / std::max(1.f, static_cast<float>(n) - 1);
    const float rest = all - (sum > 0 ? low * static_cast<float>(plains.size()) : 0);

    std::vector<Stand> out(n);
    float              y = back;
    for (std::size_t k = 0; k < n; ++k) {
        const float gap = k == 0 ? 0 : isPlain(k) ? low : rest * weight(k) / std::max(sum, 1.f);
        y += gap;
        Stand& s = out[order[k]];
        s.base   = y;
        s.gap    = k ? gap : 300 * tall;
        s.depth  = n > 1 ? static_cast<float>(k) / static_cast<float>(n - 1) : .25f;
        s.tint   = n < 3 ? (k ? 1.f : .16f) : s.depth;
        const float most = (n < 4 ? 470.f : 215 + 165 * s.depth) * tall;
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
                const float       h    = heightAt(heights[i], x);
                const float       y    = crestOf(stands[i], heights[i], x);
                const float       foot = std::min(roof, stands[i].base);
                for (float v = y; v < foot; v += kCell)
                    at(c + 1, row(v) + 1) += h * h * (v == y ? 1.f : .06f);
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

// The free ground for boxes, in land units.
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

    void put(const Box& b)
    {
        Area a;
        a.x  = b.x;
        a.y  = b.y;
        a.hw = halfW(b, b.x) + gap;
        a.hh = halfH(b, b.x, b.y) + gap;
        taken_.push_back(a);
    }

    // Whether b may stand at (x, y). If something is in the way, `next` is the first x
    // to the right where that one no longer is.
    bool free(const Box& b, float x, float y, float& next) const
    {
        const float hw = halfW(b, x), hh = halfH(b, x, y);
        next           = x;
        if (y - hh < y0 || y + hh > y1 || x + hw > x1) {
            next = std::numeric_limits<float>::max();
            return false;
        }
        if (x - hw < x0) {
            next = x0 + b.hw;
            return false;
        }
        for (const Area& a : taken_) {
            if (std::fabs(a.x - x) < a.hw + hw && std::fabs(a.y - y) < a.hh + hh) {
                next = a.x + a.hw + b.hw;
                return false;
            }
        }
        return true;
    }

    // The cheapest free place. `cost` gets (x, y).
    template <class F> bool best(Box& b, float yFrom, float yTo, F cost) const
    {
        constexpr float kDx = 14, kDy = 12;
        float           least = std::numeric_limits<float>::max();
        Box             found = b;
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
        float x, y, hw, hh;
    };
    std::vector<Area> taken_;
};

Box boxOf(float w, float h, float depth)
{
    const float z = zOf(depth), k = growth(z);
    Box         b;
    reach(b, w * k, h * k, z, kDist, kRight, kSway);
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
    std::vector<Box>                names, panels;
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
        Box               name  = boxOf(s.nameW[i] / s.u, nameH, stand.depth);

        const int t = terminal[i];
        if (t >= 0 && !s.placed[static_cast<std::size_t>(t)]) {
            Box&        term = s.panels[static_cast<std::size_t>(t)];
            const float right = s.field.x1 - term.hw;
            const float left  = n < 3 ? 0.f : s.field.x0 + 200 + term.hw;
            const float want =
                right - (right - left) * static_cast<float>((k * 2) % static_cast<std::size_t>(cols)) /
                            static_cast<float>(cols - 1);
            const float shift = term.hw - name.hw;

            // What a name would cost under a terminal at x, on either side of it.
            const auto nameAt = [&](float x) { return stand.base + bow(x) + nameGap + nameH / 2; };
            Box        bestName = name;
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
        const float want = s.field.x1 - name.hw;
        const bool  ok   = s.field.best(name, foot - 16, foot + 130, [&](float x, float y) {
            return std::fabs(y - foot - bow(x)) * 8 + (want - x) * .15f +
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
            Box&        b    = s.panels[j];
            const Box&  home = t >= 0 && s.placed[static_cast<std::size_t>(t)]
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
    Room   whole;
    whole.W         = kWide;
    whole.H         = H;
    const float side = 20 + edgeSway(whole, kDist, kSway);
    // Up and down the picture moves less: by the shift, and by what the turns and the
    // way towards it enlarge it at its corners.
    const float level = kSway.y + H / 2 *
                        (kSway.z + kRight * kSway.yaw + H / 2 * kSway.pitch) / kDist;
    s.field.x0  = kLeft + side;
    s.field.x1  = std::min(kRight - side, kNowX - 34);
    s.field.y0  = -H / 2 + top + level;
    s.field.y1  = H / 2 - 14 - level;
    s.field.gap = 14 / s.u;

    for (std::size_t i = 0; i < n; ++i)
        s.heights.push_back(densityOf(sessionAt(task, i), task.scene.madeMs,
                                      [](std::int64_t) { return 1.f; }));
    const float most = topOf(s.heights);
    for (Profile& p : s.heights)
        for (float& v : p)
            v = rise(v, most);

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
        const float under = H / 2 - s.field.y1 +
                            (kNameH * growth(kNear) + kNameGap) / s.u + 24;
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
        Box b = boxOf(w.w / s.u, w.h / s.u, s.stands[i].depth);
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
            Box          b = boxOf(s.nameW[i] / s.u, kNameH / s.u, s.stands[i].depth);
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

// How a state looks, as numbers that can be mixed while it changes.
struct Mood {
    float light = 1;   // of everything that glows
    float hue   = 1;   // 1 the color of the range, 0 ash
    float need  = 0;   // 1 red, with a fire
    float dash  = 0;   // 1 a broken crest
};

Mood moodFor(State s)
{
    switch (s) {
    case State::Working: return {1, 1, 0, 0};
    case State::NeedsYou: return {.85f, 1, 1, 0};
    case State::Awaiting: return {.55f, 1, 0, 1};
    case State::Idle: break;
    }
    return {.50f, .12f, 0, 0};
}

Mood moodOf(const Frame& f, const Session& s)
{
    const float u = ease(static_cast<float>(std::min<std::int64_t>(
                             sinceSeen(f.scene, s.stateMs, f.now), 900)) / 900.f);
    const Mood  a = moodFor(s.before), b = moodFor(s.state);
    const auto  m = [u](float x, float y) { return x + (y - x) * u; };
    return {m(a.light, b.light), m(a.hue, b.hue), m(a.need, b.need), m(a.dash, b.dash)};
}

Col tintOf(float t)
{
    if (t < .16f)
        return mix(kPlum, kOrchid, t / .16f);
    if (t < .42f)
        return mix(kOrchid, kCoral, (t - .16f) / .26f);
    return mix(kCoral, kPeach, (t - .42f) / .58f);
}

Col rockOf(float depth)
{
    constexpr Col kBack{.046f, .016f, .078f}, kMiddle{.016f, .0040f, .012f},
        kFront{.0085f, .0024f, .0030f};
    return depth < .4f ? mix(kBack, kMiddle, depth / .4f) : mix(kMiddle, kFront, (depth - .4f) / .6f);
}

// ------------------------------------------------------------------ the land

struct Range {
    const Session* s     = nullptr;
    const Place*   place = nullptr;
    int            index = 0;   // into Scene::sessions
    Stand          at;
    float          z = 0, k = 1;   // depth, and how much that enlarges
    float          there = 0;
    Mood           mood;
    float          light = 0;   // of the mood and its presence
    float          hot   = 0;   // just called
    Col            tint, crest, rock;
    Profile        density{}, h{};
    std::vector<float> callX;   // of each of its calls
    Profile        roof{};   // what lies below this y is behind nearer ranges
};

// The parts of a frame, for a function each.
struct Picture {
    Frame&             f;
    float              u    = 1;   // look units for one land unit
    float              H    = 0;   // of the picture in land units
    std::vector<Range> ranges;     // far to near
    std::vector<int>   of;         // from an index into Scene::sessions, -1 for none

    const Range* range(int session) const
    {
        const int i = of[static_cast<std::size_t>(session)];
        return i < 0 ? nullptr : &ranges[static_cast<std::size_t>(i)];
    }
};

// ---- anchors: fixed points that motion can start from and land on, in land units.
// Times Picture::u they are what panel, flights and conflicts work with.

// Where something on a range has to be so that it is seen at (x, y).
V3 pointOn(const Range& r, float x, float y, float nearer = 0)
{
    const float z = r.z - nearer, k = growth(z);
    return {x * k, y * k, z};
}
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
// The body of a session: the crest above its name.
float bodyX(const Picture& p, const Range& r) { return r.place->x / p.u; }
V3    bodyPoint(const Picture& p, const Range& r) { return crestPoint(r, bodyX(p, r), 2); }

float riverY(const Picture& p, const Range& r, float x)
{
    const float below = std::max(26.f, (kNameGap + kNameH + 9) / p.u);
    return r.at.base + below + bow(x) +
           2.5f * std::sin(x * .011f + r.at.depth * 9 + static_cast<float>(std::fmod(p.f.t * .21, kTau)));
}
// The mouth of the river, where the context is used up to.
float riverEnd(const Session& s) { return kLeft + kWide * std::clamp(s.context, 0.f, 1.f); }

// The middle of a panel, and its two posts from the crest to its edge.
constexpr float kPanelNearer = 24;
V3 panelPoint(const Picture& p, const Range& r, const Place& q)
{
    return pointOn(r, q.x / p.u, q.y / p.u, kPanelNearer);
}
struct Post {
    V3 foot, edge;
};
Post postOf(const Picture& p, const Range& r, const Place& q, int side)
{
    const float x = (q.x + static_cast<float>(side) * q.w * .41f) / p.u;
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
                                                               420 + 260 * h01(key)));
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

std::int64_t sinceLastCall(const Frame& f, const Session& s)
{
    return sinceSeen(f.scene, s.lastCallMs, f.now);
}

Picture survey(Frame& f)
{
    Picture p{f, f.W / kWide, f.H * kWide / f.W, {}, {}};
    p.of.assign(f.scene.sessions.size(), -1);
    for (std::size_t i = 0; i < f.scene.sessions.size(); ++i) {
        const Session& s = f.scene.sessions[i];
        const Place*   q = f.layout.session(s.key);
        if (!q)
            continue;
        Range r;
        r.s     = &s;
        r.place = q;
        r.index = static_cast<int>(i);
        r.at    = {q->v[0], q->v[1], q->v[2], q->v[3], q->v[4]};
        r.z     = zOf(r.at.depth);
        r.k     = growth(r.z);
        r.there = presence(s.life, f.now);
        r.mood  = moodOf(f, s);
        r.light = r.mood.light * r.there;
        r.tint  = tintOf(r.at.tint);
        r.crest = mix(mix(kAsh, r.tint, r.mood.hue), kEmber, r.mood.need);
        r.rock  = rockOf(r.at.depth);
        if (const std::int64_t age = sinceLastCall(f, s); age < 1600) {
            const auto a = static_cast<float>(age);
            r.hot        = ease(a / 90) * (1 - ease(a / 1600)) * r.there;
        }
        // It rises out of the ground when it comes and sinks back when it goes.
        r.density = densityOf(s, f.now, [&](std::int64_t at) {
            const std::int64_t age = sinceSeen(f.scene, at, f.now);
            return age < 1100 ? ease(static_cast<float>(age) / 1100.f) : 1.f;
        }, &r.callX);
        for (float& v : r.density)
            v *= r.there;
        p.ranges.push_back(std::move(r));
    }
    std::stable_sort(p.ranges.begin(), p.ranges.end(),
                     [](const Range& a, const Range& b) { return a.at.base < b.at.base; });

    float top = kLeastTop;
    for (const Range& r : p.ranges)
        top = std::max(top, *std::max_element(r.density.begin(), r.density.end()));
    for (std::size_t i = 0; i < p.ranges.size(); ++i) {
        Range& r = p.ranges[i];
        for (std::size_t j = 0; j < r.h.size(); ++j)
            r.h[j] = rise(r.density[j], top);
        p.of[static_cast<std::size_t>(r.index)] = static_cast<int>(i);
    }
    return p;
}

// What nearer ranges hide needs no shapes. The roof leaves room for the camera, which
// shifts them against each other.
void findRoofs(Picture& p)
{
    constexpr int   kAside = 5;    // samples
    constexpr float kBelow = 40;   // land units
    Profile         nearest;
    nearest.fill(std::numeric_limits<float>::max());
    for (std::size_t i = p.ranges.size(); i-- > 0;) {
        Range& r = p.ranges[i];
        for (int j = 0; j < kSamples; ++j) {
            const auto a = nearest.begin() + std::max(0, j - kAside);
            const auto b = nearest.begin() + std::min(kSamples, j + kAside + 1);
            r.roof[static_cast<std::size_t>(j)] = *std::max_element(a, b) + kBelow;
        }
        // One that comes or goes can be seen through.
        if (r.there < 1)
            continue;
        for (int j = 0; j < kSamples; ++j) {
            const auto  at = static_cast<std::size_t>(j);
            const float y  = r.at.base + bow(sampleX(j)) - r.at.amp * r.h[at];
            nearest[at]    = std::min(nearest[at], y);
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
    constexpr int    kLongest = 12;
    constexpr float  kError   = .4f;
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
    g.quad(pointOn(r, kFirstX, y0, -40), V3{(kWide + 2 * kOver) * r.k, 0, 0},
           V3{0, (y1 - y0) * r.k, 0}, c * (.014f * (1 - .75f * d)), 0, 0, 1, 1, 0);
    constexpr int kPuffs = 14;
    for (int i = 0; i < kPuffs; ++i) {
        const float x = kLeft + (static_cast<float>(i) + .5f) * kWide / kPuffs;
        const float h = heightAt(behind.h, x);
        if (h > .01f)
            g.glow(pointOn(r, x, r.at.base - 10, -40), 330 * r.k, c * (.065f * (1 - .5f * d) * h),
                   1.8f, .34f);
    }
}

// The body of the range. It hides what lies behind it, down to `bottom`.
void slopes(Picture& p, const Range& r, const std::vector<int>& corners, float bottom)
{
    const float down = std::max(bottom - r.at.base, 240.f) + r.at.amp;
    for (std::size_t i = 0; i + 1 < corners.size(); ++i) {
        const float x0 = sampleX(corners[i]), x1 = sampleX(corners[i + 1]);
        const V3    a = crestPoint(r, x0), b = crestPoint(r, x1);
        p.f.g.quad(a, b - a, V3{0, down * r.k, 0}, r.rock * r.there, .42f, .42f, .05f, .05f, r.there);
    }
}

// Shoulders: the same profile lower and smoother row by row, each lit by how steep it
// is.
void shoulders(Picture& p, const Range& r)
{
    Canvas&           g     = p.f.g;
    const std::size_t n     = p.ranges.size();
    const int         rows  = n > 9 ? 4 : 6;
    const float       drop  = .93f / static_cast<float>(rows);
    const Col         face  = mix(r.rock, r.tint, .10f) * (r.there * (.45f + .55f * r.mood.light));
    const Col         edge  = mix(r.crest, r.tint, .35f * r.mood.need) * (.34f * r.light);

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
        return h[static_cast<std::size_t>(j)] * (.42f + 1.25f / (1 + std::exp((slope - .10f) * 5.5f)));
    };

    Profile upper = r.h, lower = r.h, work{};
    for (int row = 0; row < rows; ++row) {
        for (int pass = 0; pass < 2 + row * 2; ++pass) {
            work = lower;
            for (std::size_t j = 1; j + 1 < kSamples; ++j)
                lower[j] = (work[j - 1] + work[j] * 2 + work[j + 1]) * .25f;
        }
        const float fade = (1 - static_cast<float>(row) * .11f) * (n < 4 ? .62f : 1.f);
        // The lower rows are smooth and need fewer corners.
        const int skip = n < 4 ? 1 : std::min(2 + row, n > 9 && row > 1 ? 6 : 4);
        float     right = lit(upper, 0) * fade;
        for (int j = 0; j + 1 < kSamples; j += skip) {
            const int   next = std::min(j + skip, kSamples - 1);
            const float left = right;
            right            = lit(upper, next) * fade;
            const float h0 = upper[static_cast<std::size_t>(j)];
            const float h1 = upper[static_cast<std::size_t>(next)];
            if (h0 + h1 < .02f)
                continue;
            const float x0 = sampleX(j), x1 = sampleX(next);
            const float y0 = y(upper, j, row), y1 = y(upper, next, row);
            if (hidden(r, x0, y0) && hidden(r, x1, y1))
                continue;
            const float down = std::max({8.f, y(lower, j, row + 1) - y0, y(lower, next, row + 1) - y1});
            const V3    a = pointOn(r, x0, y0), b = pointOn(r, x1, y1);
            g.quad(a, b - a, V3{0, down * r.k, 0}, face, 1.7f * left, 1.7f * right, .14f * left, .14f * right, 0);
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
    constexpr int kPieces = 14;
    const float   wide    = (kWide + 2 * kOver) / kPieces;
    for (int row = 1; row <= 4; ++row) {
        const Col c = r.crest * (.13f * r.light * (1 - static_cast<float>(row) * .17f));
        for (int i = 0; i < kPieces; ++i) {
            const float x = kFirstX + static_cast<float>(i) * wide, e = x + wide;
            const float y = r.at.base + static_cast<float>(row) * 6;
            if (hidden(r, x, y) && hidden(r, x + wide / 2, y) && hidden(r, e, y))
                continue;
            p.f.g.line(pointOn(r, x, y + bow(x)), pointOn(r, e, y + bow(e)), r.k, r.k, c);
        }
    }
}

// The crest: dim on the plain, molten on the summits, brightest at the present.
// Broken into dashes while the session waits for its own background work.
void crest(Picture& p, const Range& r, const std::vector<int>& corners)
{
    Canvas&    g     = p.f.g;
    const float need = r.mood.need;
    const auto light = [&](float x) {
        const float age = std::clamp((kNowX - x) / (kNowX - kLeft), 0.f, 1.f);
        return .7f + .6f * std::exp(-age * 7) + 1.6f * r.hot * std::exp(-age * 30);
    };
    const auto piece = [&](float x0, float x1, float w0, float w1, float bright, bool halo) {
        const float h0 = heightAt(r.h, x0), h1 = heightAt(r.h, x1);
        const Col   c  = mix(mix(r.crest, kPeach, .55f * (h0 + h1) / 2 * r.mood.hue), kEmber * 1.5f, need) *
                      (bright * r.light);
        const float flat = halo ? .3f : .42f + .33f * need, high = halo ? 1.f : 1.1f;
        g.line(crestPoint(r, x0), crestPoint(r, x1), w0 * r.k, w1 * r.k, c,
               (flat + high * h0) * light(x0), (flat + high * h1) * light(x1));
    };

    for (std::size_t i = 0; i + 1 < corners.size(); ++i)
        piece(sampleX(corners[i]), sampleX(corners[i + 1]), 15, 15, .075f, true);

    const float w = 2.7f + .9f * need;
    if (r.mood.dash <= .001f) {
        for (std::size_t i = 0; i + 1 < corners.size(); ++i)
            piece(sampleX(corners[i]), sampleX(corners[i + 1]), w, w, 1.25f, false);
        return;
    }
    constexpr float kPeriod = 30, kLit = 18;
    const float     gap     = 1 - r.mood.dash;
    for (float x = kFirstX; x < kRight + kOver; x += kPeriod) {
        // Half brightness is for the mood, the dashes themselves have to be seen.
        piece(x, x + kLit, w, w, 1.25f * (1 + .45f * r.mood.dash), false);
        if (gap > .01f)
            piece(x + kLit, x + kPeriod, w, w, 1.25f * gap, false);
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
        const float lit   = shown(most, dense, dice);
        if (lit <= 0 || hidden(r, x, crestY(r, x)))
            continue;
        const std::int64_t seen = sinceSeen(p.f.scene, at, p.f.now);
        const float grown = (seen < 1100 ? ease(static_cast<float>(seen) / 1100.f) : 1.f) * fading(age);

        if (const float cut = shown(most * .35f, dense, dice) * grown; cut > 0) {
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

// The flash of a new call, on the summit that it raises.
void flash(Picture& p, const Range& r)
{
    if (r.hot <= 0)
        return;
    const V3    a    = callPoint(r, r.s->lastCallMs, p.f.now);
    const float wide = 1 - r.hot;
    Canvas&     g    = p.f.g;
    g.glow(a, (60 + 120 * wide) * r.k, kPeach * (.9f * r.hot), 3);
    g.glow(a, 26 * r.k, kCream * (2.4f * r.hot), 2);
    g.line(a, a + V3{0, -(90 + 160 * wide) * r.k, 0}, 3 * r.k, .5f, kCream * (1.3f * r.hot), 1, 0);
}

// How much of the context is used, from the left edge. Amber when it runs out.
void river(Picture& p, const Range& r)
{
    const Session& s = *r.s;
    if (s.context < 0)
        return;
    constexpr float kPiece = 60;
    Canvas&         g      = p.f.g;
    const float     end    = riverEnd(s);
    const Col       c      = s.context > .8f ? kAmber : kWater;
    const auto      at     = [&](float x) { return pointOn(r, x, riverY(p, r, x)); };
    for (float x = kFirstX; x < kRight + kOver; x += kPiece) {
        g.line(at(x), at(x + kPiece), r.k, r.k, kWater * (.10f * r.there));
        if (x >= end)
            continue;
        const V3 a = at(x), b = at(std::min(x + kPiece, end));
        g.line(a, b, 2.6f * r.k, 2.6f * r.k, c * (.62f * r.light));
        g.line(a, b, 16 * r.k, 16 * r.k, c * (.05f * r.light));
    }
    g.glow(at(end), 20 * r.k, c * (1.1f * r.light), 2.5f);
}

void drawLand(Picture& p)
{
    for (std::size_t i = 0; i < p.ranges.size(); ++i) {
        const Range& r = p.ranges[i];
        if (r.there <= .002f)
            continue;

        // As far down as the next one that stays covers it.
        float bottom = p.H / 2 + 100;
        for (std::size_t j = i + 1; j < p.ranges.size(); ++j) {
            const Life& l = p.ranges[j].s->life;
            if (!l.goneMs && p.ranges[j].there >= 1) {
                bottom = p.ranges[j].at.base + 60;
                break;
            }
        }
        const std::vector<int> corners = cornersOf(r);
        if (i)
            mist(p, r, p.ranges[i - 1]);
        slopes(p, r, corners, bottom);
        shoulders(p, r);
        contours(p, r);
        crest(p, r, corners);
        calls(p, r);
        flash(p, r);
        river(p, r);
    }
}

// Signal fires of the sessions that wait for the user, above all land so that none is
// hidden. On ranges that lie close together they burn lower and can be counted.
void fires(Picture& p)
{
    Canvas& g = p.f.g;
    for (const Range& r : p.ranges) {
        const float on = r.mood.need * r.there;
        if (on <= .002f)
            continue;
        const float  size  = std::clamp(r.at.gap / 170, .52f, 1.f);
        const float  k     = r.k * size;
        const float  y     = crestY(r, kNowX);
        const double phase = h01(r.s->key) * kTau;
        const auto   wave  = [&](double speed, double at) {
            return static_cast<float>(std::sin(p.f.t * speed + at));
        };
        const float flicker = 1 + .10f * wave(2.1, phase) + .06f * wave(5.3, phase * 2);
        const V3    at      = pointOn(r, kNowX, y, 4);
        const auto  above   = [&](float dx, float dy) { return pointOn(r, kNowX + dx, y - dy, 4); };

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

// The two posts a panel stands on, and the pulse of a call that runs up on them.
void posts(Picture& p, const Range& r, const Drawable& d)
{
    Canvas&            g   = p.f.g;
    const Col          c   = inkFor(p, r, d).frame * (inkFor(p, r, d).bright * d.presence);
    const std::int64_t age = sinceSeen(p.f.scene, lastOf(p, r, d), p.f.now);
    for (const int side : {-1, 1}) {
        const Post post = postOf(p, r, *d.place, side);
        const V3   edge = mix(post.foot, post.edge, d.presence);
        // A long way down is only hinted at, or a full picture would be a forest.
        const float faint = std::min(1.f, 110 / std::max(len(edge - post.foot), 1.f));
        g.line(post.foot, edge, 1.5f * r.k, 1.5f * r.k, c * .55f, faint, .55f * faint);
        g.glow(post.foot, 15 * r.k, c * .9f, 2.3f);
        if (age >= 1500)
            continue;
        const float u    = ease(static_cast<float>(age) / 1500.f);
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
    const V3       ux = kX * r.k, uy = kY * r.k;
    const V3       c  = pointOn(r, q.x / p.u, q.y / p.u) * p.u;
    const float    hw = q.w / 2, hh = q.h / 2, most = q.w - 20;
    const float    need = r.mood.need;

    if (!s.life.goneMs)
        g.claim(c, ux, uy, hw, hh);
    g.rect(c, ux, uy, hw, hh, 8, 0, r.rock * r.there, .30f, .94f * r.there);

    const Col awake = mix(kCream, r.crest, .18f) * (.45f + .70f * r.mood.light + r.hot);
    const Col name  = mix(mix(kAsh * 1.4f, awake, r.mood.hue), kRed * 1.7f, need) * r.there;
    const Col state = mix(mix(r.crest, kCream, .45f) * .85f, kRed * 1.6f, need) * r.there;
    const V3  o     = c + ux * (10 - hw) + uy * (kNameSize - hh);
    const V3  below = o + uy * (kStateSize + 9);

    g.busy = s.state == State::Working && !s.life.goneMs;
    g.text(Font::Head, kNameSize, o, ux, uy, name, s.name, most);
    const float used = g.text(Font::Mono, kStateSize, below, ux, uy, state, stateLine(s, f.now), most) + 18;
    if (s.state == State::NeedsYou && most - used > 90)
        g.text(Font::Mono, kStateSize, below + ux * used, ux, uy, state * .6f, s.attention, most - used);
    g.busy = false;
}

void slab(Picture& p, const Range& r, const Drawable& d)
{
    const Place& q    = *d.place;
    const float  turn = -kSway.tilt * std::clamp(q.x / (p.f.W / 2), -1.f, 1.f);
    const V3     ux   = V3{std::cos(turn), 0, std::sin(turn)} * r.k, uy = kY * r.k;
    const V3     c    = panelPoint(p, r, q) * p.u;
    PanelInk     ink  = inkFor(p, r, d);
    panel(p.f, d, c, ux, uy, ink);

    // The sill it stands on, at the edge that is still opening.
    const float head = p.f.look.size.head;
    const float open = head + (q.h - head) * ease(d.presence);
    const V3    y    = c + uy * (open - q.h / 2);
    const float w    = 3 * r.k;
    p.f.g.line(y - ux * (q.w / 2), y + ux * (q.w / 2), w, w, ink.frame * (.9f * ink.bright * d.presence));
}

// --------------------------------------------------------- air and the camera

void setStyle(Frame& f)
{
    const float land = f.layout.W / kWide;
    Style&      st   = f.style;
    st               = {};
    st.dist          = kDist * land;
    st.yaw           = kYawNow * static_cast<float>(std::sin(f.t * .05));
    st.pitch         = kPitchNow * static_cast<float>(std::sin(f.t * .041 + 1));
    st.fogLen        = 5200 * land;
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
        p.f.g.lights.push_back({at * (p.f.layout.W / kWide), 420 * p.f.layout.W / kWide,
                                c * (.005f * r.light)});
    }
    p.f.style.user[0] = 1 - there;
    p.f.style.user[1] = .10f;
}

// ------------------------------------------------------------------- picture

void draw(Frame& f)
{
    setStyle(f);
    Picture p = survey(f);
    findRoofs(p);
    air(p);

    Canvas&     g    = f.g;
    const float look = g.scale(), land = f.layout.W / kWide;

    std::vector<Drawable> panels = drawables(f);
    std::erase_if(panels, [&](const Drawable& d) { return !p.range(d.session); });
    std::stable_sort(panels.begin(), panels.end(), [&](const Drawable& a, const Drawable& b) {
        return p.of[static_cast<std::size_t>(a.session)] < p.of[static_cast<std::size_t>(b.session)];
    });

    g.setScale(land);
    drawLand(p);
    fires(p);
    for (const Drawable& d : panels)
        posts(p, *p.range(d.session), d);
    g.setScale(look);

    conflicts(f, kCream * .40f, [&](int a, int b) {
        const V3 from = bodyPoint(p, *p.range(a)) * p.u, to = bodyPoint(p, *p.range(b)) * p.u;
        return Curve{from, mix(from, to, .33f), mix(from, to, .67f), to};
    });
    FlightInk ink;
    ink.hot   = Col{1.0f, .74f, .52f} * 2.0f;
    ink.cold  = mix(kOrchid, kPeach, .6f) * .8f;
    ink.link  = mix(kOrchid, kPeach, .6f) * .035f;
    ink.width = 3.2f;
    flights(f, ink, [&](const Flight& m) { return messagePath(p, m); });

    for (const Range& r : p.ranges)
        nameOf(p, r);
    for (const Drawable& d : panels)
        slab(p, *p.range(d.session), d);

    stream(f, kPeach * 1.1f, Col{.86f, .60f, .72f} * .75f);}

} // namespace

const Look kRidgeline{"ridgeline", L"Ridgeline", {}, layout, draw, kBg_ridgeline};

} // namespace cx::wet
