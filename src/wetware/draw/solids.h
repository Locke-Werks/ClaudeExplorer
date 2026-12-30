#pragma once

#include "draw/math.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

// Solid, lit matter: meshes with a depth buffer, a shadow map, ambient occlusion and
// reflections of a made studio. A part of the Canvas, and nothing of the device.
//
// The space is that of the canvas: x right, y DOWN, z away from the viewer, all in
// look units. The renderer multiplies by the scale of the canvas, and a look's shader
// sees look units too. A look that puts nothing in here pays nothing.
namespace cx::wet {

struct Vec4 {
    float x = 0, y = 0, z = 0, w = 0;
};

// What a thing is made of. Colors are linear light, about 0.02 (black) to 0.85 (white)
// for albedo. `emit` multiplies the color as light of its own.
struct Mat {
    Col   color{.5f, .5f, .5f, 1};
    float rough = .5f, metal = 0, emit = 0;
    float soft   = 0;      // light that comes through: paper, wool, wax, 0 to 1
    float kind   = 0;      // for the look's own surface(): which pattern
    float scale  = 1;
    float p[4]   = {};     // the look's own, reaches surface() as s.prm
    bool  shadow = true;   // throws one. Small things that nobody misses should not
};

// Has to match SolidInst in matter.hlsli.
struct Solid {
    V3    o;
    float mesh;   // 0 box, 1 round, 2 torus, 3 free form, 4 free form that bend() moves
    V3    ux;
    float hx;
    V3    uy;
    float hy;
    V3    uz;
    float hz;
    Col   color;
    float rough, metal, emit, soft;
    float kind, scale, round, taper;
    float p[4];
    float level;   // of its light, see Canvas::level
    float unused[3];
};
static_assert(sizeof(Solid) == 144);

struct SolidVertex {
    V3            p, n;
    float         u = 0, v = 0;
    std::uint32_t inst = 0;
};
static_assert(sizeof(SolidVertex) == 36);

// Free forms. `inst` is the number that goes into each vertex, 0 for a Mesh.
struct Form {
    std::vector<SolidVertex>   vertices;
    std::vector<std::uint32_t> indices;

    // A grid of nu x nv points, at(u, v) with u, v from 0 to 1. Normals come from the
    // neighbours; flip when it is lit from the wrong side. Both sides are drawn.
    template <class F>
    void sheet(int nu, int nv, F at, bool flip = false, std::uint32_t inst = 0)
    {
        const auto base = static_cast<std::uint32_t>(vertices.size());
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                SolidVertex x;
                x.u    = static_cast<float>(i) / static_cast<float>(nu - 1);
                x.v    = static_cast<float>(j) / static_cast<float>(nv - 1);
                x.p    = at(x.u, x.v);
                x.inst = inst;
                vertices.push_back(x);
            }
        const auto p = [&](int i, int j) {
            return vertices[base + static_cast<std::uint32_t>(std::clamp(j, 0, nv - 1) * nu +
                                                              std::clamp(i, 0, nu - 1))]
                .p;
        };
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                const V3 n = norm(matter::cross(p(i + 1, j) - p(i - 1, j), p(i, j + 1) - p(i, j - 1)));
                vertices[base + static_cast<std::uint32_t>(j * nu + i)].n = flip ? n * -1.f : n;
            }
        weave(base, nu, nv);
    }

    // A body of revolution around a.y: radius(v) and height(v), v from 0 to 1, height
    // along a.y. uv.x runs around.
    template <class R, class H>
    void lathe(V3 c, const matter::Axes& a, int around, int rows, R radius, H height, std::uint32_t inst = 0)
    {
        const auto base = static_cast<std::uint32_t>(vertices.size());
        for (int j = 0; j <= rows; ++j) {
            const float v = static_cast<float>(j) / static_cast<float>(rows), e = .25f / static_cast<float>(rows);
            const float r = radius(v), h = height(v);
            const float v0 = std::max(0.f, v - e), v1 = std::min(1.f, v + e);
            const float dr = radius(v1) - radius(v0), dh = height(v1) - height(v0);
            const float l = std::max(std::sqrt(dr * dr + dh * dh), 1e-5f);
            // Out of the body: at right angles to the profile.
            const float nr = std::fabs(dh) / l, nh = (dh > 0 ? -dr : dr) / l;
            for (int i = 0; i <= around; ++i) {
                const float w = static_cast<float>(i) / static_cast<float>(around), t = w * kTau;
                const V3    d = a.x * std::cos(t) + a.z * std::sin(t);
                vertices.push_back({c + d * r + a.y * h, norm(d * nr + a.y * nh), w, v, inst});
            }
        }
        weave(base, around + 1, rows + 1);
    }

    // A tube along points, radius(t) with t from 0 to 1 over them. uv.x runs around,
    // uv.y is the distance from the start in units.
    template <class R>
    void tube(std::span<const V3> pts, int around, R radius, std::uint32_t inst = 0)
    {
        if (pts.size() < 2)
            return;
        const auto base = static_cast<std::uint32_t>(vertices.size());
        V3         side = matter::along(pts[1] - pts[0]).x;
        float      s    = 0;
        for (std::size_t k = 0; k < pts.size(); ++k) {
            const V3 d  = norm(pts[std::min(k + 1, pts.size() - 1)] - pts[k ? k - 1 : 0]);
            side        = norm(side - d * matter::dot(side, d));
            const V3 up = matter::cross(d, side);
            if (k)
                s += len(pts[k] - pts[k - 1]);
            const float r = radius(static_cast<float>(k) / static_cast<float>(pts.size() - 1));
            for (int i = 0; i <= around; ++i) {
                const float w = static_cast<float>(i) / static_cast<float>(around), t = w * kTau;
                const V3    n = side * std::cos(t) + up * std::sin(t);
                vertices.push_back({pts[k] + n * r, n, w, s, inst});
            }
        }
        weave(base, around + 1, static_cast<int>(pts.size()));
    }

    // Two triangles for each field of a grid of points that starts at `base`.
    void weave(std::uint32_t base, int nu, int nv)
    {
        for (int j = 0; j + 1 < nv; ++j)
            for (int i = 0; i + 1 < nu; ++i) {
                const auto a = base + static_cast<std::uint32_t>(j * nu + i);
                const auto b = a + static_cast<std::uint32_t>(nu);
                for (const std::uint32_t k : {a, a + 1, b, b, a + 1, b + 1})
                    indices.push_back(k);
            }
    }
    void clear()
    {
        vertices.clear();
        indices.clear();
    }
};

// A free form that stays on the card. Nothing changes it: another form is another Mesh.
struct Mesh {
    Form          form;
    std::uint64_t id = 0;   // never used twice
};
using MeshPtr = std::shared_ptr<const Mesh>;
MeshPtr makeMesh(Form form);

struct Softbox {
    V3    dir{0, -1, 0};   // from the scene towards it
    float size = .3f;      // radians, half
    Col   c{};
    float edge = .15f;
};

struct Studio {
    V3    sun{-.5f, -.8f, -.5f};   // direction TOWARDS the light
    Col   sunColor{1.8f, 1.74f, 1.62f};
    float sunSize = 2.5f;          // softness of the shadow, in texels of a map of 4096
    Col   sky{.16f, .175f, .19f}, ground{.06f, .055f, .05f};   // ambient from above, from below
    std::array<Softbox, 4> box{};                              // only seen in reflections
    // What the shadow map covers: a ball. Smaller is sharper.
    V3    centre{0, 0, 200};
    float radius = 2200;
    Col   fog{};                          // color far away
    float fogStart = 1e6f, fogLen = 2000;
    float ao = 1, aoRadius = 60;          // strength and reach in units. 0 saves the passes
    float shadow = 1;                     // 0 saves the pass
    float lamps  = 1;                     // how much Canvas::lights shine on solids
    float p[16]  = {};                    // the look's own, `studio[4]` in the shader

    // ---- what it costs
    int  shadowSize = 4096;    // of the map, down to 1024
    int  shadowTaps = 12;      // looks into it for each pixel, 4 to 12
    bool depthFirst = false;   // draws the depth alone first, so that each pixel is lit
                               // once. Pays when large things with a dear surface() overlap
};

class Solids {
public:
    enum List { BoxLow, BoxHigh, RoundLow, RoundHigh, Torus, kShapes };
    // The second half throws no shadow.
    static constexpr int kLists = 2 * kShapes;

    // By Canvas::begin(). `unit` is one look unit in pixels.
    void  begin(float unit);
    float unit() const { return unit_; }

    // Says that this picture belongs to a look with solids, or with dark ink, glass or
    // data for its background: letters are then hidden by solids, dark ones get a little
    // heavier, and studio, data and bakes reach the shaders. solids() in draw/kit.h.
    void use() { used_ = true; }
    bool used() const { return used_; }
    // Whether there is anything to draw.
    bool any() const;

    // How much of its light everything keeps that is made now. Follows Canvas::level,
    // see AtLevel in look.h.
    float level = 1;

    // Everything of the canvas drawn so far lies under the glass (it is seen through
    // it), everything later on top. Without a call all of it is drawn after the glass.
    static constexpr std::size_t kNoGlass = static_cast<std::size_t>(-1);
    std::size_t                  glassAt  = kNoGlass;   // Canvas::inst.size()

    // A box with rounded edges: half sizes, radius of the edge. `fine` for large ones
    // near the camera.
    Solid& box(V3 c, const matter::Axes& a, float hx, float hy, float hz, float round, const Mat& m,
               bool fine = false)
    {
        return put(opaque[at(fine ? BoxHigh : BoxLow, m)], 0, c, a, hx, hy, hz, round, 0, m);
    }
    // Upright along a.y: half height hy, radius r at the bottom (+y), r * (1 + taper) at
    // the top (-y). `round` is the radius of the edge: r for a ball or a capsule.
    Solid& cylinder(V3 c, const matter::Axes& a, float r, float hy, float round, const Mat& m,
                    bool fine = false, float taper = 0)
    {
        return put(opaque[at(fine ? RoundHigh : RoundLow, m)], 1, c, a, r, hy, r, round, taper, m);
    }
    Solid& ball(V3 c, float r, const Mat& m, bool fine = false)
    {
        return cylinder(c, matter::Axes{}, r, r, r, m, fine);
    }
    // Between two points.
    Solid& rod(V3 from, V3 to, float r, float round, const Mat& m, bool fine = false, float taper = 0)
    {
        return cylinder((from + to) * .5f, matter::along(to - from), r, len(to - from) / 2, round, m, fine,
                        taper);
    }
    // A ring around a.y.
    Solid& torus(V3 c, const matter::Axes& a, float r, float thick, const Mat& m)
    {
        return put(opaque[at(Torus, m)], 2, c, a, r, thick, r, thick, 0, m);
    }

    // The same in glass: m.color is what is left of white light after 100 units of it,
    // color.a how much of the look through it is hidden (0 clear, 1 milk).
    Solid& glassBox(V3 c, const matter::Axes& a, float hx, float hy, float hz, float round, const Mat& m)
    {
        return put(glass[BoxHigh], 0, c, a, hx, hy, hz, round, 0, m);
    }
    Solid& glassCylinder(V3 c, const matter::Axes& a, float r, float hy, float round, const Mat& m,
                         float taper = 0)
    {
        return put(glass[RoundHigh], 1, c, a, r, hy, r, round, taper, m);
    }

    // ------------------------------------------------------------- free forms
    // For what has a new form in every frame. All of one call share a material. uv reach
    // surface(). They always throw shadows. Prefer keep() and mesh(): these are built and
    // sent again every time.
    struct Free {
        Form               form;
        std::vector<Solid> mats;
    };
    // Starts one: the returned number goes into each vertex.
    std::uint32_t material(const Mat& m, bool isGlass = false);
    template <class F>
    void sheet(int nu, int nv, const Mat& m, F at, bool isGlass = false, bool flip = false)
    {
        const std::uint32_t inst = material(m, isGlass);
        (isGlass ? glassForm : form).form.sheet(nu, nv, at, flip, inst);
    }
    template <class R, class H>
    void lathe(V3 c, const matter::Axes& a, int around, int rows, const Mat& m, R radius, H height,
               bool isGlass = false)
    {
        const std::uint32_t inst = material(m, isGlass);
        (isGlass ? glassForm : form).form.lathe(c, a, around, rows, radius, height, inst);
    }
    template <class R>
    void tube(std::span<const V3> pts, int around, const Mat& m, R radius, bool isGlass = false)
    {
        const std::uint32_t inst = material(m, isGlass);
        (isGlass ? glassForm : form).form.tube(pts, around, radius, inst);
    }

    // ------------------------------------------------- forms that stay on the card
    // The form that belongs to `key` in the version `version`, made by make(Form&) when
    // it is not there yet. `version` is a hash of all that the form depends on, see
    // Hash. What no picture has asked for in a while is given back.
    template <class F> MeshPtr keep(std::uint64_t key, std::uint64_t version, F make)
    {
        Kept& k = kept_[key ^ (version * 0x9E3779B97F4A7C15ull + (version >> 29))];
        k.used  = frame_;
        if (!k.mesh) {
            Form f;
            make(f);
            k.mesh = makeMesh(std::move(f));
        }
        return k.mesh;
    }
    // Draws one at `o`, turned by `a` and stretched by `size` along its own axes. The same
    // mesh several times is one draw. With `bent` the look's bend() moves its vertices:
    //
    //     #define WET_BENDS
    //     void bend(inout float3 p, inout float3 n, float2 uv, SolidInst s)
    //
    // in surface.hlsl, in the mesh's own axes before it is placed. s.prm is Mat::p, and
    // `data` is what is below.
    Solid& mesh(const MeshPtr& m, V3 o, const matter::Axes& a, V3 size, const Mat& mat, bool bent = false,
                bool isGlass = false);
    struct Group {
        MeshPtr            mesh;
        bool               shadow = true;
        std::vector<Solid> solids;
    };

    // ------------------------------------------------------- numbers for the shaders
    // `data[i]` in every shader of the look, its background and bakes too. As many as it
    // wants. Returns where the first of them is.
    int push(std::span<const Vec4> v)
    {
        const int at = static_cast<int>(data.size());
        data.insert(data.end(), v.begin(), v.end());
        return at;
    }
    std::vector<Vec4> data;

    // Textures that the look draws itself, with psBake in looks/<id>/bake.hlsl, and
    // reads as `baked0` and `baked1` in all its other shaders. They have four FP16
    // channels. `which` tells the shader which of the two it is drawing. One is drawn
    // again when `version` or the size changes, and in every frame when it is 0.
    struct Bake {
        int           w = 0, h = 0;   // 0 for none
        std::uint64_t version = 0;
        bool          mips    = false;
    };
    std::array<Bake, 2> bakes{};

    std::array<std::vector<Solid>, kLists> opaque, glass;
    Free                                   form, glassForm;
    std::vector<Group>                     groups, glassGroups;
    Studio                                 studio;

private:
    static std::size_t at(List l, const Mat& m)
    {
        return static_cast<std::size_t>(m.shadow ? l : l + kShapes);
    }
    void   fill(Solid& s, const Mat& m) const;
    Solid& put(std::vector<Solid>& to, float mesh, V3 c, const matter::Axes& a, float hx, float hy, float hz,
               float round, float taper, const Mat& m) const;

    struct Kept {
        MeshPtr       mesh;
        std::uint64_t used = 0;
    };
    std::unordered_map<std::uint64_t, Kept> kept_;
    std::uint64_t                           frame_ = 0;
    float                                   unit_  = 1;
    bool                                    used_  = false;
};

// For versions: h.add(a).add(b).value. A float counts in steps of `step`, so that what
// nobody would see makes no new form.
struct Hash {
    std::uint64_t value = 1469598103934665603ull;
    Hash&         add(std::uint64_t x)
    {
        value = (value ^ x) * 1099511628211ull;
        value ^= value >> 32;
        return *this;
    }
    Hash& add(float x, float step) { return add(static_cast<std::uint64_t>(std::llround(x / step))); }
};

// The shaders of a look with solids, made by the build from looks/<id>/, see
// looks/CMakeLists.txt. Empty ones are those of the core.
struct LookShaders {
    using Code = std::span<const std::uint8_t>;
    Code solid, glass;                       // surface.hlsl
    Code vsSolid, vsShadow;                  // surface.hlsl with WET_BENDS
    Code bake;                               // bake.hlsl
};

} // namespace cx::wet
