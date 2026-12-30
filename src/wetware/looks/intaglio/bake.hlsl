// What stands still on the slab, see clay.hlsli: its surface and the pressed channels in
// baked0, the grains of the hour in baked1. Both are drawn again only when they change.
#include "clay.hlsli"

// ---------------------------------------------------------------- the grains

// One minute is an ear of corn that stands in its field: one grain for each call, two
// side by side, from the near edge up. q counts minutes from the newest field, v runs
// from the near edge to the far one. Returns the height from 0 to 1 or so.
float ear(int lane, float rows, float rise0, float q, float v)
{
    if (q < 0 || q >= kFields)
        return 0;
    int   k = (int)floor(q);
    float n = callsAt(lane, k);
    if (n < 0.5)
        return 0;
    // A very busy minute has smaller grains, up to twice as many.
    rows       = max(rows, min(n * 0.5, rows * 2));
    float f    = frac(q);
    float side = f < 0.5 ? 0 : 1;
    float gx   = (f * 2 - side - 0.5) * (side > 0.5 ? 1 : -1);   // away from the stem
    float most = floor(rows + 0.01);
    float full = min(n, most * 2);
    // The rows lean outward like grains on a stem.
    float y    = v * (rows + 0.6) - 0.25 - gx * 0.55;
    float row  = floor(y);
    float gy   = y - row - 0.5;
    float h    = 0;
    if (row >= 0 && row < most) {
        float nth  = row * 2 + side;
        float rise = saturate(full - nth);
        if (k == 0 && nth > full - 1.5)
            rise *= rise0;
        float d = gx * gx * 5.2 + gy * gy * 4.6 + gx * gy * 1.6;
        h       = sqrt(saturate(1 - d)) * rise;
        h      *= 0.72 + 0.28 * saturate(1 - abs(gx) * 6);
    }
    float tall = ceil(full * 0.5) / (rows + 0.6);
    float stem = saturate(1 - abs(f - 0.5) * 13) * saturate((tall + 0.03 - v) * 30);
    return max(h, stem * 0.5) * lerp(0.62, 1.12, saturate(n / 20));
}

float4 grains(float2 uv)
{
    float at   = uv.y / data[0].y;
    int   lane = min((int)at, lanes() - 1);
    Lane  l    = laneAt(lane);
    float q = uv.x * kFields, v = (frac(at) - 0.05) / 0.9;
    float eq = 0.8 / l.a.w, ev = 0.8 / (l.a.x - l.a.y);
    float4 o = 0;
    o.x = ear(lane, l.d.z, l.c.x, q, v);
    o.y = (ear(lane, l.d.z, l.c.x, q + eq, v) - ear(lane, l.d.z, l.c.x, q - eq, v)) / (2 * eq);
    o.z = (ear(lane, l.d.z, l.c.x, q, v + ev) - ear(lane, l.d.z, l.c.x, q, v - ev)) / (2 * ev * 0.9);
    return o;
}

// ---------------------------------------------------------------- the slab

// Noise by slopes: smooth in all directions, where n3 would show its grid.
float2 leaning(float2 i)
{
    float a = frac(sin(dot(i, float2(127.1, 311.7))) * 43758.5453) * kTau;
    return float2(cos(a), sin(a));
}

float waves(float2 p)
{
    float2 i = floor(p), f = p - i, u = f * f * f * (f * (f * 6 - 15) + 10);
    return lerp(lerp(dot(leaning(i), f), dot(leaning(i + float2(1, 0)), f - float2(1, 0)), u.x),
                lerp(dot(leaning(i + float2(0, 1)), f - float2(0, 1)), dot(leaning(i + float2(1, 1)), f - float2(1, 1)), u.x),
                u.y);
}

// Clay smoothed by hand: broad dents, long strokes and a little grit.
float smoothed(float2 p)
{
    float2 r = float2(p.x * 0.97 - p.y * 0.24, p.x * 0.24 + p.y * 0.97);
    return waves(r * 0.0031 + 3.3) * 30 + waves(float2(p.x * 0.0043, p.y * 0.0115)) * 9 +
           waves(float2(r.x * 0.011, r.y * 0.041)) * 1.9 +
           // Two that lie across each other, or their fields would look woven.
           waves(float2(r.x * 0.8 - r.y * 0.6, r.x * 0.6 + r.y * 0.8) * 0.061) * 0.34 +
           waves(float2(r.x * 0.33 + r.y * 0.94, r.y * 0.33 - r.x * 0.94) * 0.093 + 0.5) * 0.19;
}

// The rolled channels, with the clay that they pressed out at both sides.
float pressed(float2 p)
{
    float h = 0;
    for (int i = 0; i < lanes(); i++) {
        Lane  l    = laneAt(i);
        float out_ = min(abs(p.y - l.a.x), abs(p.y - l.a.y));
        if (p.y > l.a.x + 24 || p.y < l.a.y - 24)
            continue;
        float v    = (p.y - l.a.y) / (l.a.x - l.a.y);
        float age  = (l.a.z - p.x) / l.a.w;
        float end  = smoothstep(-0.4, 0.4, age + l.c.y / l.a.w) * smoothstep(kFields + 0.6, kFields - 0.2, age);
        float in_  = smoothstep(-0.012, 0.012, v) * smoothstep(1.012, 0.988, v);
        h += (4.5 * exp(-out_ * out_ / 30) * (1 - in_ * 0.7) - 6 * in_) * end * l.d.w;
    }
    return h;
}

// Cracks: the borders of cells.
float cracks(float2 p)
{
    float2 i = floor(p), f = p - i;
    float  a = 9, b = 9;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) {
            float2 o = float2(x, y);
            float2 c = o + 0.5 + 0.42 * (float2(h3(float3(i + o, 1)), h3(float3(i + o, 2))) * 2 - 1) - f;
            float  d = length(c);
            if (d < a) { b = a; a = d; }
            else if (d < b) b = d;
        }
    return b - a;
}
float crackAt(float2 p)
{
    p *= data[0].w;
    return cracks(p + (n3(float3(p * 2.5, 4)) - 0.5) * 0.34);
}

float4 slab(float2 uv)
{
    float2 p = slabAt(uv);
    // Slopes are taken by hand and not from the pixels around, which would show as blocks.
    float  e  = 0.8, g1 = 1.4;
    float2 sl = float2(pressed(p + float2(e, 0)) - pressed(p - float2(e, 0)),
                       pressed(p + float2(0, e)) - pressed(p - float2(0, e))) / (2 * e) * 0.95;
    float  g0 = smoothed(p);
    sl += float2(smoothed(p + float2(g1, 0)) - g0, smoothed(p + float2(0, g1)) - g0) / g1;

    // Dry clay ends in a ragged, damp border.
    float rag = (n3(float3(p * 0.03, 6)) - 0.5) * 26 + (n3(float3(p * 0.11, 7)) - 0.5) * 8;
    float dry = 0;
    for (int i = 0; i < lanes(); i++) {
        Lane l = laneAt(i);
        dry    = max(dry, l.b.y * smoothstep(-4, 16, min(l.d.x - p.y, p.y - l.d.y) + rag));
    }
    float crack = 0;
    [branch] if (dry > 0.01) {
        // Whole at the left edge of the picture, where the icons of the desktop are.
        float c0 = crackAt(p), split = dry * smoothstep(0.10, 0.19, uv.x);
        crack    = smoothstep(0.06, 0.01, c0) * split;
        float2 c = float2(smoothstep(0.12, 0.0, crackAt(p + float2(e, 0))), smoothstep(0.12, 0.0, crackAt(p + float2(0, e))));
        sl += (c - smoothstep(0.12, 0.0, c0)) / e * (2.2 * split);
    }
    return float4(sl, pressed(p), dry * (1 + crack));
}

float4 psBake(Full i) : SV_Target
{
    if (which == 0)
        return slab(i.uv);
    return lanes() > 0 ? grains(i.uv) : 0;
}
