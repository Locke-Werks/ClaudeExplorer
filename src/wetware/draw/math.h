#pragma once

#include <cmath>

// Places, directions and colors, for the canvas and for the solids.
namespace cx::wet {

struct V3 {
    float x = 0, y = 0, z = 0;
};
inline V3    operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3    operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3    operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
inline V3    norm(V3 a)
{
    const float l = len(a);
    return l > 1e-5f ? a * (1 / l) : V3{1, 0, 0};
}
inline V3 mix(V3 a, V3 b, float t) { return a + (b - a) * t; }

struct Col {
    float r = 0, g = 0, b = 0, a = 0;
};
inline Col operator*(Col c, float s) { return {c.r * s, c.g * s, c.b * s, c.a}; }
inline Col operator+(Col a, Col b) { return {a.r + b.r, a.g + b.g, a.b + b.b, a.a + b.a}; }
inline Col mix(Col a, Col b, float t)
{
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
            a.a + (b.a - a.a) * t};
}

inline constexpr float kPi  = 3.14159265f;
inline constexpr float kTau = 6.2831853f;
inline constexpr V3    kX{1, 0, 0};
inline constexpr V3    kY{0, 1, 0};

// What only solids need. In a namespace of its own, because several looks have helpers
// of the same names. draw/kit.h opens it.
namespace matter {

inline constexpr V3 kZ{0, 0, 1};

inline V3 cross(V3 a, V3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Turns v around the unit axis k by a (radians).
inline V3 spin(V3 v, V3 k, float a)
{
    const float c = std::cos(a), s = std::sin(a);
    return v * c + cross(k, v) * s + k * (dot(k, v) * (1 - c));
}

// Three unit axes at right angles.
struct Axes {
    V3   x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    Axes turned(V3 k, float a) const { return {spin(x, k, a), spin(y, k, a), spin(z, k, a)}; }
    V3   at(V3 o, float a, float b, float c) const { return o + x * a + y * b + z * c; }
};
// Axes whose y points along `dir`.
inline Axes along(V3 dir)
{
    Axes a;
    a.y       = norm(dir);
    const V3 h = std::fabs(a.y.z) < .9f ? kZ : kX;
    a.x       = norm(cross(a.y, h));
    a.z       = cross(a.x, a.y);
    return a;
}

} // namespace matter

} // namespace cx::wet
