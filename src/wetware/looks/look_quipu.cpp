#include "draw/kit.h"
#include "looks/looks.h"

#include <windows.h>

#include "kBake_quipu.h"
#include "kBg_quipu.h"
#include "kGlass_quipu.h"
#include "kSolid_quipu.h"
#include "kVsShadow_quipu.h"
#include "kVsSolid_quipu.h"

#undef near
#undef far

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

// Quipu: each session is a thick wool cord that hangs from one beam. The knots down it are
// the last hour, the yarn wound around it from below is the context in use, thin cords tied
// to it are its subagents, and a paper label says the rest.
//
// Cords, knots and windings are straight meshes that never change. How they sway, how long
// they are and how far the red dye has run are numbers in Solids::data, and bend() in
// surface.hlsl does the work. Cord::sway here is the same curve, for what is tied to a cord
// and drawn from here: labels and twine.
namespace cx::wet {
namespace {

// The scene is made for this picture. Another one gets the same height or more width.
constexpr float kPictureW = 2940, kPictureH = 1848;

constexpr float kDist = 2250, kPitch = -.21f, kPitchSway = .022f, kYawSway = .075f, kSideSway = 34, kDrop = 6;
constexpr float kBeamR = 50;
constexpr float kR     = 25;         // of a cord, before its size
constexpr float kLabelZ = -190;      // in front of everything that hangs
constexpr float kWallZ  = 740;

constexpr int          kBins  = 12;   // knots of five minutes
constexpr std::int64_t kBinMs = 5 * 60'000;
constexpr float        kSpan  = 660;   // of the hour on a cord, as designed

constexpr int kSideCords = 8;   // of one session. More are counted
constexpr int kLanes     = 4;   // of slips below the beam

constexpr PanelSize kSize{410, 200, 200, 200, 14.6f, 19.5f, 30, 7, 7, 1, 1, 1};

// Has to match surface.hlsl.
enum Kind {
    Strand = 1, Plaster, Paper, Oak, Thin, Wound, Bead, KnotKind, Coil, Fibre, Tassel, Thread, Whip,
};

const Col kDyes[] = {hex(0x46639a), hex(0x7d8a58), hex(0x6a93ab), hex(0x567d66), hex(0x6b6696), hex(0x3f7f7b)};
const Col kPale   = hex(0xb3aa98);
const Col kCream  = hex(0xe9dcc0);
const Col kAmber  = hex(0xf5a31c);

// ------------------------------------------------------------------- layout

// What the look keeps in Place::v of a session. Place::w and h are the most its label takes.
enum { Hang, TextK, CordK, HourEnd, CordEnd, DyeR, DyeG, DyeB };
// And in that of a subagent.
enum { Slot, Side };

// A point of the scene in units from the middle of the picture, for one place of the camera.
V3 seen(V3 p, float yaw, float pitch, float side)
{
    p.x -= side;
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    p              = {p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy};
    p              = {p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp};
    const float k  = kDist / (kDist + p.z);
    return {p.x * k, p.y * k + kDrop, k};
}

// The range of a coordinate over everything the camera does.
template <class F> std::pair<float, float> extremes(V3 p, F pick)
{
    float lo = 1e9f, hi = -1e9f;
    for (const float yaw : {-kYawSway, 0.f, kYawSway})
        for (const float pitch : {kPitch - kPitchSway, kPitch + kPitchSway})
            for (const float side : {-kSideSway, kSideSway}) {
                const float v = pick(seen(p, yaw, pitch, side));
                lo            = std::min(lo, v);
                hi            = std::max(hi, v);
            }
    return {lo, hi};
}

struct Field {
    float beam = 0;                  // y of its middle
    float left = 0, right = 0, bottom = 0;   // what labels may take
};

Field fieldOf(float W, float H, float streamH)
{
    Field f;
    // The turns around the beam stay below the stream.
    f.beam          = std::max(-640.f, -H / 2 + streamH + 62);
    const float low = 640;
    const auto  x   = [](V3 p) { return p.x; };
    const auto  y   = [](V3 p) { return p.y; };
    // Desktop icons stand at the left.
    for (f.left = -W / 2; extremes({f.left, low, kLabelZ}, x).first < -W * .405f;)
        f.left += 4;
    for (f.right = W / 2; extremes({f.right, low, kLabelZ}, x).second > W / 2 - 44;)
        f.right -= 4;
    for (f.bottom = H / 2; std::max(extremes({f.left, f.bottom, kLabelZ}, y).second,
                                    extremes({f.right, f.bottom, kLabelZ}, y).second) > H / 2 - 34;)
        f.bottom -= 4;
    return f;
}

struct Plan {
    int   tiers = 1;
    float hang = 893, gap = 0, w = 0, h = 0, between = 0, k = 1;
};

constexpr float kApart = 40;    // between two labels in a row
constexpr float kLeast = 142;   // height of a label for a name, a state, two lines of a question and one more

// How many rows of labels, how long the hour above them and how large the text. The words
// have to be readable first, then a label wants its rows, then the hour its length.
Plan planFor(int n, const Field& f, float least)
{
    Plan        best;
    float       top  = -1;
    const float room = f.right - f.left, deep = f.bottom - f.beam;
    for (int r = 1; r <= std::clamp(n, 1, 6); ++r)
        for (const float hang : {893.f, 850.f, 800.f, 740.f, 680.f, 620.f, 560.f, 500.f, 450.f, 400.f}) {
            Plan p;
            p.tiers   = r;
            p.hang    = hang;
            p.gap     = (room + kApart) / static_cast<float>(n - 1 + r);
            p.w       = static_cast<float>(r) * p.gap - kApart;
            p.between = 58;
            p.h       = (deep - hang - p.between * static_cast<float>(r - 1)) / static_cast<float>(r);
            if (p.h <= 20)
                continue;
            p.k = std::max(std::min({p.w / 410, p.h / 240, 1.5f}), least);
            const float q = std::pow(std::min(p.w / (410 * p.k), 1.f), 1.45f) * std::min(p.h / (240 * p.k), 1.f) *
                            std::pow(p.k, .7f) * std::pow(hang / 893, .7f) *
                            std::pow(std::min(p.h / (kLeast * p.k), 1.f), 3.f);
            if (q > top) {
                top  = q;
                best = p;
            }
        }
    best.w = std::min(best.w, 465 * best.k);
    best.h = std::min(best.h, 265 * best.k);
    // With hundreds of sessions a name and a state still have to fit.
    best.k = std::min({best.k, best.h / 74, best.w / 120});
    if (best.tiers == 1)
        best.gap = std::min(best.gap, best.w * 1.9f);
    return best;
}

bool layout(LayoutTask& task, Layout& out)
{
    const Scene& s = task.scene;
    out.scale      = std::min(task.W / kPictureW, task.H / kPictureH);

    if (task.previous) {
        // Everything follows from how many sessions there are, and that is the same.
        out.scale = task.previous->scale;
        out.extra = task.previous->extra;
        for (const int i : task.sessions)
            if (const Place* p = task.previous->session(s.sessions[static_cast<std::size_t>(i)].key))
                out.sessions.push_back(*p);
    } else {
        const float W = task.W / out.scale, H = task.H / out.scale;
        const Field f = fieldOf(W, H, task.streamH() / out.scale);
        const int   n = static_cast<int>(task.sessions.size());
        const Plan  p = planFor(n, f, 14.05f * task.ui / out.scale / kSize.text * task.floor);
        out.extra     = {f.beam};

        const float size = n <= 3 ? 1.6f : std::clamp(.42f + .58f * p.gap / 240, .74f, 1.6f);
        const float mid  = (f.left + f.right) / 2;
        std::array<std::size_t, 3> last;
        last.fill(std::size(kDyes));
        for (int i = 0; i < n; ++i) {
            const Session& q = s.sessions[static_cast<std::size_t>(task.sessions[static_cast<std::size_t>(i)])];
            const int      tier = i % p.tiers;
            Place          at;
            at.key = q.key;
            at.x   = mid + p.gap * (static_cast<float>(i) - static_cast<float>(n - 1) / 2);
            at.y   = f.beam;
            at.z   = p.tiers > 1 ? (tier == 0 ? -10.f : 70.f) : 0.f;
            at.hw  = 40 * size;
            at.hh  = 80;
            at.w   = p.w;
            at.h   = p.h;

            at.v[Hang]    = p.hang + static_cast<float>(tier) * (p.h + p.between);
            at.v[TextK]   = p.k;
            at.v[CordK]   = size;
            at.v[HourEnd] = p.hang - 44;
            at.v[CordEnd] = f.bottom - f.beam + 24;
            // Neighbours are told apart by their dye. It belongs to the session, so that it stays
            // when others come and go.
            std::size_t dye = hashOf(q.key) % std::size(kDyes);
            while (std::find(last.begin(), last.end(), dye) != last.end())
                dye = (dye + 1) % std::size(kDyes);
            last[static_cast<std::size_t>(i) % last.size()] = dye;

            at.v[DyeR] = kDyes[dye].r;
            at.v[DyeG] = kDyes[dye].g;
            at.v[DyeB] = kDyes[dye].b;
            out.sessions.push_back(at);
        }
    }

    // Who hangs where on each cord. One that is there keeps its place.
    std::vector<std::vector<int>> taken(s.sessions.size());
    const auto                    keeps = [&](const Wanted& w) {
        const Place* p = task.previous ? task.previous->panel(w.key) : nullptr;
        return p;
    };
    for (const Wanted& w : task.wanted)
        if (const Place* p = keeps(w); p && w.kind == PanelKind::Agent)
            taken[static_cast<std::size_t>(w.session)].push_back(static_cast<int>(std::lround(p->v[Slot])));

    for (const Wanted& w : task.wanted) {
        const Place* at = out.session(s.sessions[static_cast<std::size_t>(w.session)].key);
        if (!at)
            continue;
        Place p = placeFor(w);
        if (const Place* was = keeps(w)) {
            p.x = was->x, p.y = was->y, p.z = was->z, p.hw = was->hw, p.hh = was->hh, p.v = was->v;
        } else if (w.kind == PanelKind::Agent) {
            auto& here = taken[static_cast<std::size_t>(w.session)];
            int   slot = 0;
            while (std::find(here.begin(), here.end(), slot) != here.end())
                ++slot;
            here.push_back(slot);
            p.x       = at->x;
            p.y       = at->y + 250 + 62 * static_cast<float>(std::min(slot, kSideCords));
            p.hw      = 60;
            p.hh      = 100;
            p.v[Slot] = static_cast<float>(slot);
            p.v[Side] = slot % 2 ? 1.f : -1.f;
        } else {
            p.x  = at->x;
            p.y  = at->y + at->v[Hang] + at->h / 2;
            p.z  = kLabelZ;
            p.hw = at->w / 2;
            p.hh = at->h / 2;
        }
        out.panels.push_back(p);
    }
    return true;
}

// ------------------------------------------------------------------- meshes
// All in the axes of a cord: y is the way down in units before its size, x and z are across.

V3 around(float a, float r) { return {std::cos(a) * r, 0, std::sin(a) * r}; }

MeshPtr ropeMesh(Solids& s)
{
    return s.keep(keyOf("quipu rope"), 1, [](Form& f) {
        // Long enough for the thinnest cord to reach out of the picture.
        constexpr int   kSteps  = 270;
        constexpr float kLength = 2600, kPly = kR * 7.2f;
        for (int k = 0; k < 3; ++k) {
            const std::size_t from = f.vertices.size();
            std::vector<V3>   pts;
            for (int i = 0; i <= kSteps; ++i) {
                const float d = kLength * static_cast<float>(i) / kSteps;
                pts.push_back(around(d / kPly * kTau + static_cast<float>(k) * kTau / 3, kR * .47f) + V3{0, d, 0});
            }
            f.tube(pts, 9, [](float) { return kR * .56f; });
            // Which yarn it is, for its end.
            for (std::size_t i = from; i < f.vertices.size(); ++i)
                f.vertices[i].u += static_cast<float>(4 * k);
        }
    });
}

// Loose hairs that stand off a cord.
MeshPtr fibreMesh(Solids& s)
{
    return s.keep(keyOf("quipu fibres"), 1, [](Form& f) {
        for (std::uint64_t i = 0; i < 950; ++i) {
            const std::uint64_t q = i * 13 + 977;
            const V3            o = around(h01(q + 1) * kTau, 1);
            const V3            p = o * (kR * .9f) + V3{0, 45 + 1900 * h01(q), 0};
            const float         l = 6 + 22 * h01(q + 2) * h01(q + 3);
            const V3            m = p + (o + V3{0, h01(q + 4) - .5f, 0}) * (l * .6f);
            const V3 e = m + V3{h01(q + 5) - .5f, h01(q + 6) - .3f, h01(q + 7) - .5f} * (l * .9f);
            f.tube(std::array{p, m, e}, 3, [](float u) { return .62f - .4f * u; });
        }
    });
}

constexpr int kKnotSizes = 16;
float         knotR(float g) { return 6.5f + 10.5f * g; }

MeshPtr knotMesh(Solids& s, int size)
{
    return s.keep(keyOf("quipu knot"), static_cast<std::uint64_t>(size) + 1, [size](Form& f) {
        const float g = static_cast<float>(size) / kKnotSizes, r = knotR(g), turns = 1.15f + g;
        const float ring = kR + r * .35f, h = turns * r * 1.75f;
        std::vector<V3> pts;
        const int       n = 20 + static_cast<int>(18 * g);
        for (int i = 0; i <= n; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(n), a = u * turns * kTau - 1.9f;
            const float in = ease(std::min(u, 1 - u) * 7);
            pts.push_back(around(-a, kR * .55f + (ring - kR * .55f) * in) +
                          V3{0, (u - .5f) * h + std::cos(a) * r * .35f, 0});
        }
        f.tube(pts, 9, [&](float u) { return r * (.6f + .4f * std::min(1.f, std::min(u, 1 - u) * 9)); });
        // The end that goes across the turns and holds them.
        pts.clear();
        for (int i = 0; i <= 12; ++i) {
            const float u = static_cast<float>(i) / 12, a = lerp(-.9f, .9f, u);
            const float o = ring + r * 1.05f * std::sin(u * kPi);
            pts.push_back({std::sin(a) * o, (u - .5f) * (h + r * 1.6f), -std::cos(a) * o});
        }
        f.tube(pts, 8, [&](float u) { return r * .8f * (.55f + .45f * std::sin(u * kPi)); });
    });
}

// Yarn wound around a cord in open turns, upwards from the end of the hour. The shader cuts
// it off where the context ends and lifts it over the knots.
MeshPtr windingMesh(Solids& s)
{
    return s.keep(keyOf("quipu winding"), 1, [](Form& f) {
        constexpr float kPly = 34, kLength = 1000;
        const int       n = static_cast<int>(kLength / kPly * 15);
        std::vector<V3> pts;
        for (int i = 0; i <= n; ++i) {
            const float d = kLength * static_cast<float>(i) / static_cast<float>(n);
            pts.push_back(around(d / kPly * kTau, kR * 1.02f + 2) + V3{0, -d, 0});
        }
        f.tube(pts, 7, [](float) { return 5.4f; });
    });
}

// Three turns around the beam, in units of the scene.
MeshPtr coilMesh(Solids& s, float size)
{
    return s.keep(keyOf("quipu coil"), Hash{}.add(size, .02f).value, [size](Form& f) {
        const float r = kR * size;
        for (int q = 0; q < 3; ++q) {
            std::vector<V3> pts;
            for (int j = 0; j <= 40; ++j) {
                const float u = static_cast<float>(j) / 40, a = u * kTau + 1.6f;
                const float o = (1 - .45f * ease(1 - std::min(u, 1 - u) * 12)) * (kBeamR + r * .55f);
                pts.push_back({(static_cast<float>(q) - 1) * r * 1.5f + (u - .5f) * r * 1.3f, std::sin(a) * o,
                               std::cos(a) * o});
            }
            f.tube(pts, 16, [&](float) { return r * .72f; });
        }
    });
}

// The cord of a subagent, its bead and what ties it: see kThin in surface.hlsl.
MeshPtr thinMesh(Solids& s)
{
    return s.keep(keyOf("quipu thin"), 1, [](Form& f) {
        constexpr int kSteps = 30;
        const auto    grid   = [&f](int rows, float shift, auto at) {
            constexpr int kAround = 8;
            const auto    base    = static_cast<std::uint32_t>(f.vertices.size());
            for (int j = 0; j <= rows; ++j)
                for (int i = 0; i <= kAround; ++i) {
                    const float w = static_cast<float>(i) / kAround;
                    SolidVertex v = at(static_cast<float>(j) / static_cast<float>(rows), w * kTau);
                    v.u           = w + shift;
                    f.vertices.push_back(v);
                }
            f.weave(base, kAround + 1, rows + 1);
        };
        grid(kSteps, 0, [](float u, float a) {
            // More steps where it leaves its cord.
            const float d = u * (.35f + .65f * u);
            return SolidVertex{around(a, 5.6f) + V3{0, d, 0}, around(a, 1), 0, d * 320};
        });
        grid(6, 4, [](float u, float a) {
            const float b = u * kPi;
            return SolidVertex{around(a, 9.5f * std::pow(std::sin(b), .5f)) + V3{0, -11 * std::cos(b), 0},
                               norm(around(a, std::sin(b)) - V3{0, std::cos(b), 0}), 0, u * 22};
        });
        // A ring around the cord it hangs on.
        std::vector<V3> pts;
        for (int i = 0; i <= 24; ++i)
            pts.push_back(around(static_cast<float>(i) / 24 * kTau, kR * 1.05f));
        const std::size_t from = f.vertices.size();
        f.tube(pts, 7, [](float) { return 5.2f; });
        for (std::size_t i = from; i < f.vertices.size(); ++i)
            f.vertices[i].u += 8;
    });
}

// The end of a cord: four turns so that it does not fray.
MeshPtr whipMesh(Solids& s)
{
    return s.keep(keyOf("quipu whip"), 1, [](Form& f) {
        std::vector<V3> pts;
        for (int i = 0; i <= 80; ++i) {
            const float u = static_cast<float>(i) / 80;
            pts.push_back(around(u * 4 * kTau, kR * .98f) + V3{0, -42 + 34 * u, 0});
        }
        f.tube(pts, 7, [](float) { return 5.2f; });
    });
}

// Or the one that has come untwisted.
MeshPtr tasselMesh(Solids& s)
{
    return s.keep(keyOf("quipu tassel"), 1, [](Form& f) {
        for (std::uint64_t j = 0; j < 60; ++j) {
            const std::uint64_t q = 31 + j * 7;
            const float         a = h01(q) * kTau, o = (.3f + 1.7f * h01(q + 1)) * kR, d = -130 * h01(q + 2);
            std::vector<V3>     pts;
            for (int e = 0; e <= 6; ++e) {
                const float u = static_cast<float>(e) / 6;
                pts.push_back(around(a + .5f * u * (h01(q + 5) - .5f), kR * .6f + o * u * (1.35f - .35f * u)) +
                              V3{0, d + u * (90 + 60 * h01(q + 3)), 0});
            }
            f.tube(pts, 5, [](float u) { return 3.1f * (1 - .6f * u); });
        }
    });
}

MeshPtr threadMesh(Solids& s)
{
    return s.keep(keyOf("quipu thread"), 1, [](Form& f) {
        const auto base = static_cast<std::uint32_t>(f.vertices.size());
        for (int j = 0; j <= 40; ++j)
            for (int i = 0; i <= 6; ++i) {
                const float u = static_cast<float>(j) / 40, w = static_cast<float>(i) / 6;
                f.vertices.push_back({around(w * kTau, 3.4f) + V3{0, u, 0}, around(w * kTau, 1), w, u * 600});
            }
        f.weave(base, 7, 41);
    });
}

// ------------------------------------------------------------------- cords

struct Pull {
    float age = 0, power = 0;
};
struct Knot {
    float d = 0, g = 0;   // place, size 0 to 1
};

struct Cord {
    V3    top;
    float size = 1, hour0 = 190, hour1 = 850, end = 1455;
    float depth = 0;                      // how far behind the beam it hangs
    float amp = 0, snap = 0, slide = 0;   // slide: how far it is drawn up over the beam
    float a1 = 0, a2 = 0, a3 = 0;
    float light = 1, there = 1;
    Col   dye;
    std::array<Pull, 4> pulls{};
    std::vector<Knot>   knots;
    int                 row = 0;   // in Solids::data

    // As in surface.hlsl.
    V3 sway(float d) const
    {
        const float u = d / 1400, k = amp * std::pow(std::max(u, 0.f), 1.35f);
        V3          o{k * std::sin(a1 - u * 1.5f) + k * .35f * std::sin(a2 - u * 3), 0,
             k * 1.5f * std::sin(a3 - u) + depth * ease(d / 260)};
        for (const Pull& p : pulls) {
            const float tau = p.age - d / 1500;
            if (p.power == 0 || tau <= 0)
                continue;
            const float grip = p.power * std::min(d / 160, 1.f);
            o.x += grip * std::sin(tau * kTau * 1.9f) * std::exp(-tau * 2.3f);
            o.z -= grip * .8f * std::sin(tau * kTau * 1.5f) * std::exp(-tau * 2.0f);
        }
        const float s = std::min(d / 1700, 1.f);
        o.x += snap * (std::sin(s * kPi) + .4f * std::sin(s * kTau));
        return o;
    }
    V3 at(float d) const { return top + sway(d) + V3{0, d, 0}; }
};

float secondsSince(std::int64_t at, std::int64_t now)
{
    return at == 0 ? 1e6f : static_cast<float>(now - at) / 1000;
}

// What a state means for something, on the way from the one before.
template <class F> float eased(const Session& s, std::int64_t now, F of)
{
    return lerp(of(s.before), of(s.state), ease(secondsSince(s.stateMs, now) / .9f));
}

float knotSize(float calls) { return calls <= 0 ? 0 : std::min(std::sqrt(calls / 55), 1.f); }

// A knot holds the calls of five minutes of the clock and moves down with time.
std::vector<Knot> knotsOf(const Frame& f, const Session& s, const Cord& k)
{
    std::vector<Knot>  out;
    const std::int64_t bin = f.now / kBinMs;
    float              count[kBins + 1]{};
    for (const std::int64_t at : s.calls)
        if (const std::int64_t b = bin - at / kBinMs; at <= f.now && b >= 0 && b <= kBins)
            count[b] += sat(secondsSince(at, f.now) / .45f - .55f);
    for (int b = 0; b <= kBins; ++b) {
        const float start = static_cast<float>(f.now - (bin - b) * kBinMs) / 60'000, stop = std::max(start - 5, 0.f);
        const float age = (start + stop) / 2;
        if (count[b] > .01f && age < 60)
            out.push_back({lerp(k.hour0, k.hour1, age / 60), knotSize(count[b]) * std::min((60 - age) / 2, 1.f)});
    }
    return out;
}

Cord cordOf(const Frame& f, const std::vector<Beat>& all, int index, const Place& p)
{
    const Session& s     = f.scene.sessions[static_cast<std::size_t>(index)];
    const float    phase = h01(s.key) * kTau, speed = .85f + .3f * h01(s.key + 3);
    const float    since = secondsSince(s.stateMs, f.now);
    const auto     angle = [&](double period, float by) {
        return static_cast<float>(std::fmod(f.t * kTau * speed / period + by, static_cast<double>(kTau)));
    };

    Cord k;
    k.size  = p.v[CordK];
    k.top   = {p.x, p.y, 0};
    k.depth = p.z;
    k.hour1 = p.v[HourEnd];
    k.hour0 = std::min(130 + 60 * k.size, k.hour1 * .4f);
    k.a1    = angle(7.3, phase);
    k.a2    = angle(3.1, phase * 2);
    k.a3    = angle(8.9, phase * 1.7f);
    k.amp   = eased(s, f.now, [](State q) {
        return q == State::Working ? 20.f : q == State::Awaiting ? 13.f : q == State::Idle ? 5.f : 1.6f;
    });
    // A red one is held from below the picture.
    k.end = eased(s, f.now, [&](State q) {
        return q == State::NeedsYou   ? p.v[CordEnd] + 330
               : q == State::Awaiting ? p.v[CordEnd] - 95 * k.size
                                      : p.v[CordEnd];
    });
    k.light = eased(s, f.now, [](State q) { return q == State::Idle ? .36f : q == State::Awaiting ? .55f : 1.f; });
    k.dye   = mix(Col{p.v[DyeR], p.v[DyeG], p.v[DyeB], 1}, kPale,
                  eased(s, f.now, [](State q) { return q == State::Idle ? 1.f : 0.f; }));
    if (s.state == State::NeedsYou)
        k.snap = 26 * ringing(since, 4.6f, 1.5f) + .9f * wave(f.t, .37f);

    // It falls from the beam when it comes and is pulled up over it when it goes.
    const float born = secondsSince(s.life.bornMs, f.now);
    const float gone = s.life.goneMs ? secondsSince(s.life.goneMs, f.now) : -1;
    k.slide = 1500 * std::max(1 - out3(born / 1.1f), gone < 0 ? 0 : in3(gone / 1.3f));
    k.there = std::min(ease(born / .3f), 1 - ease((gone - 1.2f) / .4f));

    std::size_t have = 0;
    for (auto b = all.rbegin(); b != all.rend() && have < k.pulls.size(); ++b) {
        if (b->session != index || b->age > 4)
            continue;
        if (b->kind == EventKind::CallStarts && b->agent < 0)
            k.pulls[have++] = {b->age, 22 * b->room * (.5f + .5f * b->flash)};
        if (b->kind == EventKind::MessageLands)
            k.pulls[have++] = {b->age, -38 * b->room};
    }
    k.knots = knotsOf(f, s, k);
    return k;
}

void pushCord(Solids& s, Cord& k, const Session& q, std::int64_t now)
{
    const float since = secondsSince(q.stateMs, now);
    const float red   = q.state == State::NeedsYou    ? out3(since / .9f)
                        : q.before == State::NeedsYou ? 1 - ease(since / 1.2f)
                                                      : 0;
    const float loose = eased(q, now, [](State w) { return w == State::Awaiting ? 1.f : 0.f; });

    std::array<Vec4, 12> d{};
    d[0] = {k.amp, k.snap, k.a1, k.a2};
    d[1] = {k.a3, k.depth, k.slide, k.end};
    d[2] = {red * 2400, loose, static_cast<float>(q.key % 97), 0};
    d[3] = {k.pulls[0].age, k.pulls[0].power, k.pulls[1].age, k.pulls[1].power};
    d[4] = {k.pulls[2].age, k.pulls[2].power, k.pulls[3].age, k.pulls[3].power};
    for (std::size_t i = 0; i < std::min<std::size_t>(k.knots.size(), 14); ++i) {
        Vec4& r = d[5 + i / 2];
        (i % 2 ? r.z : r.x) = k.knots[i].d;
        (i % 2 ? r.w : r.y) = k.knots[i].g;
    }
    k.row = s.push(d);
}

// How much a subagent still runs, 1 to 0 when it ends.
float runsNow(const Frame& f, const Agent& a)
{
    for (const Event& e : f.scene.events)
        if (e.subject == a.key && e.kind == EventKind::AgentFinishes)
            return a.running ? 1 : 1 - ease(secondsSince(e.seenMs ? e.seenMs : e.atMs, f.now) / 1.1f);
    return a.running ? 1.f : 0.f;
}

void sideCords(Frame& f, Solids& s, const std::vector<Beat>& all, const Cord& k, int index)
{
    const Session& q     = f.scene.sessions[static_cast<std::size_t>(index)];
    const float    tight = (k.hour1 - k.hour0) / kSpan;
    for (const int j : agentsOf(f.scene, index)) {
        const Agent& a  = f.scene.agents[static_cast<std::size_t>(j)];
        const Place* p  = f.layout.panel(a.key);
        const float  in = presence(a.life, f.now) * presence(q.life, f.now);
        if (!p || p->v[Slot] > kSideCords - .5f || in <= 0)
            continue;
        const float slot = p->v[Slot], runs = runsNow(f, a);
        const float tie  = k.hour0 + (60 + 62 * slot + 20 * h01(a.key)) * tight;
        const float full = std::min((300 + 90 * h01(a.key + 1)) * (.35f + .65f * tight), k.hour1 + 30 - tie);
        const float out  = (54 + 13 * std::floor(slot / 2)) * k.size;
        const float grow = a.life.bornMs ? out3(secondsSince(a.life.bornMs, f.now) / .8f) : 1;
        float       pull = 0;
        for (const Beat& b : all)
            if (b.kind == EventKind::CallStarts && b.agent == j)
                pull += b.room * ringing(b.age, 1.8f, 1.8f);
        const double turn = f.t * kTau / (5.2 + 2 * h01(a.key + 2)) + h01(a.key) * 6;
        const std::array<Vec4, 2> d{
            Vec4{tie, p->v[Side] * out, std::max(lerp(130 * tight, full, runs) * grow * in, 1.f),
                 static_cast<float>(std::fmod(turn, static_cast<double>(kTau)))},
            Vec4{std::clamp(pull, -1.5f, 1.5f), 3 * slot, in, 0}};

        const AtLevel level(f.g, std::min(agentLevel(f, j), f.level(index)));
        Mat           m{.color = mix(kPale * .4f, mix(k.dye * 1.25f, kCream, .25f) * std::max(k.light, .75f), runs),
                        .rough = .95f, .soft = .5f, .kind = Thin};
        m.p[0] = static_cast<float>(k.row);
        m.p[1] = static_cast<float>(s.push(d));
        m.p[2] = static_cast<float>(a.key % 91);
        s.mesh(thinMesh(s), k.top, Axes{}, V3{1, 1, 1} * k.size, m, true);
    }
}

void drawCord(Frame& f, Solids& s, const std::vector<Beat>& all, const Cord& k, int index)
{
    const Session& q = f.scene.sessions[static_cast<std::size_t>(index)];
    if (k.there <= 0)
        return;
    const AtLevel level(f.g, f.level(index));
    const V3      size = V3{1, 1, 1} * k.size;
    const auto    of   = [&](Kind kind, float at = 0) {
        Mat m{.color = k.dye * (k.light * 1.05f), .rough = .95f, .soft = .5f, .kind = static_cast<float>(kind)};
        m.p[0] = static_cast<float>(k.row);
        m.p[1] = at;
        return m;
    };

    s.mesh(coilMesh(s, k.size), k.top, Axes{}, {1, lerp(.45f, 1, k.there), lerp(.45f, 1, k.there)}, of(Coil));
    s.mesh(ropeMesh(s), k.top, Axes{}, size, of(Strand), true);
    Mat hair    = of(Fibre);
    hair.shadow = false;
    s.mesh(fibreMesh(s), k.top, Axes{}, size, hair, true);

    // The end: whipped, or loose while it waits on something else.
    const float loose = eased(q, f.now, [](State w) { return w == State::Awaiting ? 1.f : 0.f; });
    const float whole =
        eased(q, f.now, [](State w) { return w == State::Awaiting || w == State::NeedsYou ? 0.f : 1.f; });
    if (loose > .01f)
        s.mesh(tasselMesh(s), k.top, Axes{}, size * std::max(loose, .05f), of(Tassel, k.end), true);
    if (whole > .5f) {
        Mat m   = of(Whip, k.end);
        m.color = kCream * (.7f * k.light);
        s.mesh(whipMesh(s), k.top, Axes{}, size, m, true);
    }

    // The hour.
    const float small = std::clamp((k.hour1 - k.hour0) / (kSpan * k.size), .62f, 1.f);
    const auto  knot  = [&](float d, float g, float loop) {
        const int step = std::clamp(static_cast<int>(std::lround(g * kKnotSizes)), 0, kKnotSizes);
        // Between two sizes of the mesh, and closer together on a short cord.
        const float grow = knotR(g) / knotR(static_cast<float>(step) / kKnotSizes);
        Mat         m    = of(KnotKind, d);
        m.p[3]           = loop;
        s.mesh(knotMesh(s, step), k.top, Axes{}, V3{1, 1, 1} * (k.size * grow), m, true);
    };
    for (const Knot& w : k.knots)
        knot(w.d, w.g * small, 0);
    // A new call: a loose loop that is pulled tight.
    for (const Beat& b : all)
        if (b.kind == EventKind::CallStarts && b.session == index && b.age < .5f) {
            const float u = out3(b.age / .42f);
            knot(k.hour0 - 46 * (1 - u) * k.size, .45f * small, 38 * (1 - u));
        }

    // Context in use.
    if (q.context > 0) {
        const float share = std::min(q.context, 1.f);
        Mat         m     = of(Wound, k.hour1);
        m.color           = mix(kCream, kAmber, smooth(.79f, .81f, q.context)) * std::clamp(k.light * 1.1f, .45f, .85f);
        m.soft            = .4f;
        m.p[2]            = lerp(k.hour1, k.hour0, share);
        m.p[3]            = small;
        s.mesh(windingMesh(s), k.top, Axes{}, size, m, true);
    }
    sideCords(f, s, all, k, index);
}

// ------------------------------------------------------------------- labels

struct Label1 {
    std::vector<Text> name, ask;
    float             nameSize = 27, askSize = 21, askLine = 26, pad = 14;
    std::vector<Row> rows;                   // the last ones that say something
    Text              file, other, others;    // changed by another session too, and how many more
    bool              hard  = false;          // the same file, not only the same repository
    bool              apart = false;          // the file has a line of its own
    bool              joint = false;          // the file stands before the subagents, on their line
    std::vector<Text> agents;
    Text              more;
    const TaskList*   tasks = nullptr;
    float             h     = 0;
};

constexpr float kNameLine = 30, kStateLine = 25, kFileLine = 21, kAgentLine = 22, kRowLine = 19.5f;
constexpr float kBetween = 13;   // from the name of one agent to the next

// What the tasks take of their line, before the scale of the text: the stitches go first.
bool  stitches(const Place& p) { return p.w > 300 * p.v[TextK]; }
float taskWidth(const Place& p) { return stitches(p) ? 134.f : 46.f; }

// What the count of the others takes at the end of the line about shared files.
float othersWidth(const Frame& f, const Label1& l, float k)
{
    return l.others.empty() ? 0 : f.g.width(Font::Palatino, 16.5f * k, l.others) + 7 * k;
}

// Whether the file, the words after it and some of a name fit on one line.
bool fileBeside(const Frame& f, const Label1& l, float in, float k)
{
    const float also = f.g.width(Font::Palatino, 16.5f * k, label(Label::AlsoChangedBy));
    return in * .4f + also + othersWidth(f, l, k) + 80 * k < in;
}

// What the file takes before the subagents when both are on one line.
float jointWidth(const Frame& f, const Label1& l, float in, float k)
{
    return std::min(f.g.width(Font::Palatino, 16.5f * k, l.file), in * .45f) + othersWidth(f, l, k) + kBetween * k;
}

Label1 labelFor(const Frame& f, int index, const Place& p)
{
    const Session& s = f.scene.sessions[static_cast<std::size_t>(index)];
    const Metrics& m = f.g.metrics();
    const float    k = p.v[TextK], in = p.w - 36 * k;
    Label1         l;
    if (p.h / k < 170)
        l.pad = 10, l.askSize = 18.5f, l.askLine = 22;
    float          room = p.h / k - (2 * l.pad + kStateLine);
    const auto    take = [&](float h) {
        if (room < h)
            return false;
        room -= h;
        return true;
    };

    // Rather a little smaller than a second line, and two lines rather than cut.
    take(kNameLine);
    const float fits = 27 * in / std::max(f.g.width(Font::PalatinoBold, 27 * k, s.name), 1.f);
    if (fits < 23 && room > 95) {
        l.name = wrap(m, Font::PalatinoBold, 27 * k, s.name, in, 2);
        if (l.name.size() > 1)
            take(kNameLine);
    } else {
        l.name     = {s.name};
        l.nameSize = std::clamp(fits * .995f, 20.f, 27.f);
    }

    // Who works for it, and its list of tasks at the end of the line.
    l.tasks = tasksOf(f.scene, index);
    if (l.tasks && l.tasks->life.goneMs)
        l.tasks = nullptr;
    std::vector<const Agent*> run;
    int                       hidden = 0;
    for (const int j : agentsOf(f.scene, index)) {
        const Agent& a = f.scene.agents[static_cast<std::size_t>(j)];
        if (a.life.goneMs == 0 && a.running)
            run.push_back(&a);
    }

    // One it shares files with by name, rather one with the same file, and how many more.
    std::vector<int> with;
    const Conflict*  named = nullptr;
    for (const Conflict& c : f.scene.conflicts) {
        const int other = c.a == index ? c.b : c.b == index ? c.a : -1;
        if (other < 0 || f.scene.sessions[static_cast<std::size_t>(other)].life.goneMs)
            continue;
        if (std::find(with.begin(), with.end(), other) == with.end())
            with.push_back(other);
        if (!named || (c.sameFile && !named->sameFile))
            named = &c;
    }
    if (named) {
        l.file  = named->name;
        l.other = f.scene.sessions[static_cast<std::size_t>(named->a == index ? named->b : named->a)].name;
        l.hard  = named->sameFile;
        if (with.size() > 1)
            l.others = moreText(static_cast<int>(with.size()) - 1);
    }

    // What it asks goes before all but one line for the rest.
    const bool work = l.tasks || !run.empty();
    if (s.state == State::NeedsYou && room >= l.askLine) {
        const float free = room - (work || named ? kAgentLine : 0);
        const int   most = std::clamp(static_cast<int>(free / l.askLine), 1, 3);
        // Rather smaller than cut.
        const auto cut = [&] {
            return wrap(m, Font::Palatino, l.askSize * k, s.attention, in, most + 1).size() >
                   static_cast<std::size_t>(most);
        };
        while (l.askSize > 16.5f && cut())
            l.askSize -= .5f;
        l.ask = wrap(m, Font::Palatino, l.askSize * k, s.attention, in, most);
        take(l.askLine * static_cast<float>(l.ask.size()));
    }

    l.joint = named && work && room < kAgentLine + kFileLine;
    if (work && take(kAgentLine)) {
        const float most = in - (l.tasks ? taskWidth(p) * k : 0) - 34 * k - (l.joint ? jointWidth(f, l, in, k) : 0);
        float       used = 0;
        for (const Agent* a : run) {
            const float wide = f.g.width(Font::Palatino, 16.5f * k, a->type);
            if ((l.agents.empty() && most > 60 * k) || used + wide <= most) {
                l.agents.push_back(a->type);
                used += wide + kBetween * k;
            } else {
                ++hidden;
            }
        }
        if (hidden)
            l.more = moreText(hidden);
    } else {
        l.tasks = nullptr;
        l.joint = false;
    }
    if (named && !l.joint) {
        if (take(kFileLine))
            // Two lines only when the terminal still gets one.
            l.apart = !fileBeside(f, l, in, k) && (s.rows.empty() || room >= kFileLine + kRowLine) && take(kFileLine);
        else
            l.file = {};
    }

    for (auto r = s.rows.rbegin(); r != s.rows.rend() && take(kRowLine); ++r) {
        if (r->text.empty())
            room += kRowLine;
        else
            l.rows.push_back(*r);
    }
    std::reverse(l.rows.begin(), l.rows.end());
    l.h = p.h - std::max(room, 0.f) * k;
    return l;
}

// Ink on paper that may be dark: the colors are those of a lit label.
struct Pens {
    Col   dark, soft, alarm, blue;
    Inks  rows;
};

struct Tag {
    V3    o;   // the middle of its upper edge
    Axes  a;
    float in = 1;   // how much of it is there
};

void drawLabel(Frame& f, Solids& s, int index, const Place& p, const Tag& t, const Label1& l, float light)
{
    const Session& q = f.scene.sessions[static_cast<std::size_t>(index)];
    Canvas&        g = f.g;
    const float    k = p.v[TextK], w = p.w, words = f.panelLevel(index);
    const bool     red = q.state == State::NeedsYou;

    const V3 mid = t.a.at(t.o, 0, l.h / 2 * t.in, 0);
    {
        // The words lose more than the paper when it is quiet, so they stay dark on it.
        const AtLevel level(g, words + (1 - words) * .3f);
        Mat           m{.color = kCream * (.90f * light), .rough = .9f, .soft = .25f, .kind = Paper};
        m.p[0] = w / 2 * t.in;
        m.p[1] = l.h / 2 * t.in;
        m.p[2] = static_cast<float>(q.key % 89);
        s.box(mid, t.a, w / 2 * t.in, l.h / 2 * t.in, 2.2f, 2.2f, m);
    }

    const AtLevel level(g, words);
    const Pens    pen{ink(.001f, .001f, .001f), ink(.006f, .004f, .003f), ink(.15f, 0, .001f), ink(.003f, .010f, .045f),
                      {ink(0, .006f, .012f), ink(.001f, .001f, .001f), ink(.008f, .006f, .005f)}};
    const Col     amber = ink(.070f, .014f, 0);
    const V3      ux = t.a.x * t.in, uy = t.a.y * t.in;
    const auto    at = [&](float x, float y) { return t.a.at(t.o, (x - w / 2) * t.in, y * t.in, -4.2f); };
    const float   x0 = 18 * k, in = w - 36 * k;
    float         y  = l.pad * k;

    g.busy = q.state == State::Working && !q.life.goneMs;
    for (const Text& n : l.name) {
        y += kNameLine * k;
        g.text(Font::PalatinoBold, l.nameSize * k, at(x0, y - 8 * k), ux, uy, pen.dark, n, in);
    }

    y += kStateLine * k;
    float share = 0;
    if (q.context >= 0) {
        const Text c = percentText(q.context);
        share        = g.width(Font::Palatino, 18 * k, c) + 14 * k;
        g.text(Font::Palatino, 18 * k, at(w - x0 - share + 14 * k, y - 8 * k), ux, uy,
               q.context > .8f ? amber : pen.soft, c);
    }
    {
        const AtLevel   own(g, red ? f.level(index) : words);
        const Text      full = stateLine(q, f.now);
        const bool      fits = g.width(Font::Palatino, 18 * k, full) <= in - share;
        g.text(Font::Palatino, 18 * k, at(x0, y - 8 * k), ux, uy, red ? pen.alarm : pen.soft,
               fits ? full : stateLine(q, f.now, false), in - share);
        for (const Text& n : l.ask) {
            y += l.askLine * k;
            g.text(Font::Palatino, l.askSize * k, at(x0, y - 8 * k), ux, uy, pen.alarm, n, in);
        }
    }

    if (l.tasks || !l.agents.empty() || !l.more.empty()) {
        y += kAgentLine * k;
        float right = w - x0;
        if (l.tasks) {
            const auto& items = l.tasks->items;
            const Text  done  = doneText(*l.tasks);
            // One stitch for each task, as long as there is room for all.
            const float pitch = std::min(8 * k, 84 * k / static_cast<float>(items.size()));
            const bool  stitch = stitches(p) && pitch >= 4 * k;
            const float number = g.width(Font::Palatino, 16.5f * k, done);
            if (l.agents.empty() && l.more.empty() && !l.joint)
                right = x0 + number + (stitch ? 6 * k + pitch * static_cast<float>(items.size()) : 0);
            right -= number;
            g.text(Font::Palatino, 16.5f * k, at(right, y - 8 * k), ux, uy, pen.soft, done);
            if (stitch) {
                right -= 6 * k + pitch * static_cast<float>(items.size());
                for (std::size_t i = 0; i < items.size(); ++i) {
                    const bool  over = items[i].state == TodoState::Done, now = items[i].state == TodoState::Active;
                    const float hh = now ? 11 * k : 8 * k;
                    g.quad(at(right + pitch * static_cast<float>(i), y - 9 * k - hh), ux * (pitch * .55f), uy * hh,
                           now ? ink(.16f, .05f, 0) : ink(.012f, .03f, .075f), 1, 1, 1, 1, over || now ? .9f : .38f);
                }
            }
            right -= 12 * k;
        }
        const float more = l.more.empty() ? 0 : g.width(Font::Palatino, 16.5f * k, l.more) + 8 * k;
        float       x    = x0;
        if (l.joint) {
            const Col   c    = l.hard ? amber : pen.soft;
            const float wide = g.text(Font::Palatino, 16.5f * k, at(x, y - 8 * k), ux, uy, c, l.file, in * .45f);
            if (!l.others.empty())
                g.text(Font::Palatino, 16.5f * k, at(x + wide + 7 * k, y - 8 * k), ux, uy, c, l.others);
            x += jointWidth(f, l, in, k);
        }
        for (const Text& a : l.agents)
            x += kBetween * k +
                 g.text(Font::Palatino, 16.5f * k, at(x, y - 8 * k), ux, uy, pen.blue, a, right - x - more);
        if (more > 0)
            g.text(Font::Palatino, 16.5f * k, at(x, y - 8 * k), ux, uy, pen.blue, l.more);
    }

    if (!l.file.empty() && !l.joint) {
        y += kFileLine * k;
        const Col  c    = l.hard ? amber : pen.soft;
        const auto word = [&](float x, Col tone, const Text& t, float most) {
            return x + g.text(Font::Palatino, 16.5f * k, at(x, y - 8 * k), ux, uy, tone, t, most);
        };
        // With one narrow line there is only room for the two names.
        const bool beside = fileBeside(f, l, in, k);
        float      x      = x0;
        if (l.apart) {
            word(x, c, l.file, in);
            y += kFileLine * k;
        } else {
            x = word(x, c, l.file, in * (beside ? .4f : .58f)) + (beside ? 7 : kBetween) * k;
        }
        if (beside || l.apart)
            x = word(x, pen.soft, label(Label::AlsoChangedBy), in) + 6 * k;
        x = word(x, beside || l.apart ? c : pen.soft, l.other, w - x0 - x - othersWidth(f, l, k)) + 7 * k;
        if (!l.others.empty())
            word(x, c, l.others, in);
    }

    y += kRowLine * k;
    terminal(f, l.rows, at(x0, y - 6 * k), ux, uy, in, kSize.text * k, kRowLine * k, static_cast<int>(l.rows.size()),
             pen.rows);
    g.busy = false;
    if (t.in > .02f)
        g.claim(mid, t.a.x, t.a.y, w / 2 * t.in, l.h / 2 * t.in);
}

void hangLabel(Frame& f, Solids& s, int index, const Place& p, const Cord& k)
{
    const Session& q = f.scene.sessions[static_cast<std::size_t>(index)];
    float          in = presence(q.life, f.now);
    if (q.life.bornMs)
        in = std::min(in, ease((secondsSince(q.life.bornMs, f.now) - .5f) / .35f));   // after its cord
    if (in <= .02f)
        return;

    const float  ts = p.v[TextK], hang = p.v[Hang], tie = hang - 50;
    const Label1 l  = labelFor(f, index, p);
    // It follows its cord, but never as far as its neighbour.
    constexpr float kMost = kApart * .27f;
    const float     lean  = kMost * std::tanh(.7f * k.sway(hang).x / kMost);
    const float     phase = h01(q.key) * kTau;
    Tag             t{{k.top.x + lean, k.top.y + hang, kLabelZ},
          Axes{}
              .turned(kX, .15f)
              .turned(kY, .045f * wave(f.t, 9.7f, phase * 2))
              .turned(matter::kZ, .008f * wave(f.t, 6.1f, phase) - lean * .0006f),
          in};
    const float light = eased(
        q, f.now, [](State w) { return w == State::Idle ? .74f : w == State::Awaiting ? .84f : 1.f; });
    drawLabel(f, s, index, p, t, l, light);

    const AtLevel level(f.g, f.level(index));
    const Mat     twine{.color = kCream * .4f, .rough = .9f};
    const float   thin = std::min(ts, 1.5f);
    const V3      knot = k.at(tie) + V3{0, 0, -kR * k.size - 3};
    for (const float side : {-.30f, .30f})
        s.rod(knot, t.a.at(t.o, p.w * side * in, 7, -2), 1.8f * thin, .5f, twine);
    s.torus(k.at(tie), Axes{}, kR * k.size * 1.08f, 3 * thin, twine);
}

// ------------------------------------------------------------------- between cords

// Two that changed the same file: a thread from one to the other.
void threads(Frame& f, Solids& s, const std::vector<std::optional<Cord>>& cords)
{
    int n = 0;
    for (const Conflict& c : f.scene.conflicts) {
        const auto &a = cords[static_cast<std::size_t>(c.a)], &b = cords[static_cast<std::size_t>(c.b)];
        const float in = std::min(presence(f.scene.sessions[static_cast<std::size_t>(c.a)].life, f.now),
                                  presence(f.scene.sessions[static_cast<std::size_t>(c.b)].life, f.now));
        if (!a || !b || in <= 0 || a->slide > 0 || b->slide > 0)
            continue;
        const AtLevel level(f.g, std::max(f.level(c.a), f.level(c.b)));
        const float   d = 104 + 9 * static_cast<float>(n++ % 3), R = kR * .9f;
        const V3      from = a->at(d) + V3{0, 0, -R * a->size}, to = b->at(d) + V3{0, 0, -R * b->size};
        const std::array<Vec4, 2> way{Vec4{from.x, from.y, from.z, 26 + .055f * std::fabs(to.x - from.x)},
                                      Vec4{to.x, to.y, to.z, 0}};
        Mat m{.color = (c.sameFile ? hex(0xe8842c) : kCream * .55f), .rough = .95f, .soft = .5f, .kind = Thread};
        m.p[0] = static_cast<float>(s.push(way));
        m.p[2] = 7;
        const float w = c.sameFile ? 1 : .7f;
        s.mesh(threadMesh(s), {}, Axes{}, {1, 1, 1}, m, true).o = {0, 0, 0};
        for (const auto& [k, end] : {std::pair{&*a, from}, std::pair{&*b, to}}) {
            Mat ring  = m;
            ring.kind = 0;
            s.torus(k->at(d), Axes{}, kR * k->size * 1.08f, 4 * w, ring);
        }
    }
}

struct Lane {
    int   row  = 0;
    float wait = 0;   // seconds until it is free
};

// Which of the lanes below the beam the slip of each message has: the first that was free
// when it was sent, so that it keeps it, or else the one that is free soonest.
Lane laneOf(const Frame& f, const Message& m, float seconds, int lanes)
{
    const auto                 stay = kFlyMs + static_cast<std::int64_t>(seconds * 1000);
    std::vector<const Message*> all;
    for (const Message& o : f.scene.messages)
        if (o.seenMs && !o.words.empty() && o.seenMs <= m.seenMs && o.seenMs + 60'000 > m.seenMs)
            all.push_back(&o);
    std::stable_sort(all.begin(), all.end(), [](const Message* a, const Message* b) { return a->seenMs < b->seenMs; });
    std::vector<std::int64_t> until(static_cast<std::size_t>(lanes), 0);
    for (const Message* o : all) {
        auto i = std::find_if(until.begin(), until.end(), [&](std::int64_t t) { return t <= o->seenMs; });
        if (i == until.end())
            i = std::min_element(until.begin(), until.end());
        const std::int64_t from = std::max(*i, o->seenMs);
        *i                      = from + stay;
        if (o == &m)
            return {static_cast<int>(i - until.begin()), static_cast<float>(from - o->seenMs) / 1000};
    }
    return {};
}

// A message: a ring that slides along the beam with its words on a slip of paper.
void messages(Frame& f, Solids& s, const std::vector<std::optional<Cord>>& cords, float least)
{
    constexpr float kStays = 2.8f, kWaits = 60;
    const AtLevel   level(f.g, 1);
    const float     size = std::max(22.f, least * 1.15f), line = size * 1.23f;
    // The slips hang above the labels, in as many lanes as fit there.
    constexpr float kFirst = kBeamR + 84;
    const float     step   = 54 + 2 * line;
    float           hang   = 893;
    for (const Place& p : f.layout.sessions)
        hang = std::min(hang, p.v[Hang]);
    const int lanes = std::clamp(static_cast<int>((hang - kFirst - 24 - 2 * line - 12) / step) + 1, 1, kLanes);

    for (const Flying& m : flying(f, kStays + kWaits)) {
        const auto &a = cords[static_cast<std::size_t>(m.m->from)], &b = cords[static_cast<std::size_t>(m.m->to)];
        const auto  [lane, wait] = laneOf(f, *m.m, kStays, lanes);
        // More at once than there are lanes: the ring stays where it landed until there is room.
        const float open = over(m.time.charge, 1.2f) * (1 - in3((m.time.landed - wait - 2.2f) / .5f));
        if (!a || !b || open <= .02f)
            continue;
        const float x     = lerp(a->top.x, b->top.x, m.time.head) + 9 * ringing(m.time.landed, 5, 6);
        const float y     = a->top.y;
        const float sign  = b->top.x > a->top.x ? 1.f : -1.f;
        const float speed = m.time.landed < 0 ? std::sin(sat(m.time.launch / 1.5f) * kPi) : 0;
        const float most  = std::max(486.f, size * 21);
        const float swing = sign * (.09f * speed - .10f * ringing(m.time.landed, 1.1f, 1.6f));
        const float r     = lerp(kBeamR * .6f, kBeamR + 52, open);
        s.torus({x, y, 0}, Axes{{0, 1, 0}, {1, 0, 0}, {0, 0, 1}}, r, 13,
                {.color = hex(0xd9b777), .rough = .32f, .kind = Bead});
        const float since = secondsSince(m.m->seenMs, f.now) - wait;
        const float slip  = wait > 0 ? std::min(open, sat(since / .5f)) : open;
        if (slip <= .02f || m.m->words.empty())
            continue;

        const auto words = wrap(f.g.metrics(), Font::Palatino, size, m.m->words, most - 40, 2);
        float      w     = 180;
        for (const Text& t : words)
            w = std::clamp(f.g.width(Font::Palatino, size, t) + 42, w, most);
        const float h    = (24 + line * static_cast<float>(words.size())) * std::min(slip * 4, 1.f);
        const Axes  q    = Axes{}.turned(kX, .15f + 1.45f * (1 - std::min(slip, 1.f))).turned(matter::kZ, swing);
        // It hangs beside its ring rather than out of the picture.
        const float edge = f.W / 2 * .86f - w / 2;
        const V3    o{std::clamp(x, -edge, edge), y + kFirst + static_cast<float>(lane) * step, kLabelZ - 10};
        Mat         paper{.color = kCream * .78f, .rough = .9f, .soft = .3f, .kind = Paper};
        paper.p[0] = w / 2;
        paper.p[1] = h / 2;
        s.box(q.at(o, 0, h / 2, 0), q, w / 2, h / 2, 2.2f, 2.2f, paper);
        for (const float side : {-.3f, .3f})
            s.rod({x, y + r * .8f, -r * .7f}, q.at(o, w * side, 6, 2), 1.8f, .5f, {.color = kCream * .4f});
        if (slip <= .6f)
            continue;
        for (std::size_t j = 0; j < words.size(); ++j)
            f.g.text(Font::Palatino, size, q.at(o, 20 - w / 2, 10 + line * (static_cast<float>(j) + .82f), -4.2f), q.x,
                     q.y, ink(.002f, .002f, .002f), words[j], w - 40);
        f.g.claim(q.at(o, 0, h / 2, 0), q.x, q.y, w / 2, h / 2);
    }
}

// ------------------------------------------------------------------- the picture

void room(Frame& f, Solids& s, float beam)
{
    const float wide = std::max(1.f, f.W / kPictureW);

    f.style.aberration = 0;       // print has no colored edges
    f.style.vignette   = .55f;
    f.style.bloom      = .010f;   // more is a veil of the paper's light over the ink on it
    f.style.blur       = 0;       // the labels hang in front of the focus, and blur makes ink pale

    Studio& l   = s.studio;
    l.sun       = {-.62f, -.40f, -.70f};
    l.sunColor  = {3.9f, 3.25f, 2.5f};
    l.sunSize   = 10;
    l.sky       = {.085f, .10f, .135f};
    l.ground    = {.05f, .04f, .032f};
    l.centre    = {150, 60, 250};
    l.radius    = 2500 * wide;
    l.ao        = 1;
    l.aoRadius  = 80;

    // What of the wall the camera can see, for its bake.
    l.p[0] = 0;
    l.p[1] = -230;
    l.p[2] = 2250 * wide;
    l.p[3] = 1700;
    l.p[4] = wide;
    s.bakes[0] = {1800, 1360, Hash{}.add(wide, .001f).value, false};

    s.box({200, 0, kWallZ + 20}, Axes{}, 3400 * wide, 2200, 20, 2,
          {.color = hex(0xb3a998), .rough = .95f, .kind = Plaster}, true);
    s.cylinder({0, beam, 0}, Axes{{0, 1, 0}, {1, 0, 0}, {0, 0, 1}}, kBeamR, 4200 * wide, 6,
               {.color = hex(0x6b4a31), .rough = .7f, .kind = Oak}, true);

    // Light in the dust between the cords and the wall.
    for (int i = 0; i < 4; ++i) {
        const float q = static_cast<float>(i), b = .020f + .009f * wave(f.t, 11 + 3 * q, q * 2);
        const V3    o{-1050 + 620 * q + 60 * wave(f.t, 37, q), -1700, 420}, d{1100, 2900, 0}, w{150 + 45 * q, 0, 0};
        f.g.quad(o, w, d, {b, b * .82f, b * .58f, 0}, 0, 1, 0, .25f, 0);
        f.g.quad(o + w, w, d, {b, b * .82f, b * .58f, 0}, 1, 0, .25f, 0, 0);
    }
}

void dust(Frame& f)
{
    Emitter e;
    e.at       = {300, 0, 100};
    e.spreadX  = {1500, 0, 0};
    e.spreadY  = {0, 950, 0};
    e.depth    = 700;
    e.velocity = {7, 9, 0};
    e.wander   = 60;
    e.count    = 420;
    e.life     = 16;
    e.size     = 1.6f;
    e.sizeEnd  = 1.2f;
    e.color    = {.34f, .27f, .18f, 0};
    e.colorEnd = {.2f, .16f, .1f, 0};
    e.twinkle  = .4f;
    f.g.emit(e);
}

void draw(Frame& f)
{
    Solids& s = solids(f);
    camera(f, kDist, {kSideSway * wave(f.t, 29, .8f), 0, 0}, kYawSway * wave(f.t, 29),
           kPitch + kPitchSway * wave(f.t, 34, 1));
    f.style.oy = kDrop * f.g.scale();

    const float beam = f.layout.extra.empty() ? -640.f : f.layout.extra[0];
    room(f, s, beam);

    const std::vector<Beat>          all = beats(f.scene, f.now);
    const auto&                      sessions = f.scene.sessions;
    std::vector<std::optional<Cord>> cords(sessions.size());
    for (std::size_t i = 0; i < sessions.size(); ++i)
        if (const Place* p = f.layout.session(sessions[i].key)) {
            cords[i] = cordOf(f, all, static_cast<int>(i), *p);
            pushCord(s, *cords[i], sessions[i], f.now);
            drawCord(f, s, all, *cords[i], static_cast<int>(i));
        }
    threads(f, s, cords);
    dust(f);
    for (std::size_t i = 0; i < sessions.size(); ++i)
        if (const Place* p = f.layout.session(sessions[i].key))
            hangLabel(f, s, static_cast<int>(i), *p, *cords[i]);
    messages(f, s, cords, 14 * f.layout.ui / f.g.scale());

    stream(f, {.95f, .62f, .26f, 0}, {.72f, .68f, .62f, 0});
}

} // namespace

const Look kQuipu{"quipu", L"Quipu", kSize, layout, draw, kBg_quipu,
                  {.solid = kSolid_quipu, .glass = kGlass_quipu, .vsSolid = kVsSolid_quipu, .vsShadow = kVsShadow_quipu,
                   .bake = kBake_quipu}};

} // namespace cx::wet
