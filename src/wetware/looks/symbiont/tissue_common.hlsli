// What bake.hlsl and bg.hlsl share: the numbers of tissue(), the tile of small structure and
// the shape of the mantle. Everything is in look units. Heights grow toward the viewer, from
// the plane z = kFloorZ.
//
//   baked0   a tile that repeats, drawn once: r distance to the border of a cell (foam),
//            g wrinkles, b capillaries, a small bumps
//   baked1   the tissue, drawn in every frame: r height, gb its slope, a above 0 a vessel,
//            below 0 a hole
#ifndef WET_TISSUE_HLSLI
#define WET_TISSUE_HLSLI

#include "matter.hlsli"

static const float kFloorZ = 200;       // where the height is 0
static const float kTile   = 512;       // units of the tile at scale 1
static const float kGutter = 1.0 / 64;  // the tile goes on by that much at each side, for the filter
static const float kTexels = 1024 * (1 - 2 * kGutter);

struct Organ {
    float2 c, h;       // chamber
    float2 at;
    float  R, M;
    float3 light;
    float  red, calm, work, here;
    float  since, power, seed;
    float  squeeze, struck, blow, leaves;
};

Organ organAt(uint i)
{
    uint   j = (uint)(data[0].z + 0.5) + i * 6;
    float4 a = data[j], b = data[j + 1], c = data[j + 2], d = data[j + 3], e = data[j + 4], f = data[j + 5];
    Organ  o;
    o.c = a.xy;     o.h = max(a.zw, 20);
    o.at = b.xy;    o.R = max(b.z, 1);  o.M = max(b.w, b.z + 1);
    o.light = c.rgb;
    o.red = d.x;    o.calm = d.y;       o.work = d.z;    o.here = saturate(d.w);
    o.since = e.x;  o.power = e.y;      o.seed = e.z;
    o.squeeze = f.x; o.struck = f.y;    o.blow = f.z;    o.leaves = f.w;
    return o;
}

uint organCount() { return (uint)(data[0].x + 0.5); }
uint budCount() { return (uint)(data[0].y + 0.5); }

// A wave that fits into the wrapped clock, so that nothing jumps when it starts over.
float slow(float period, float phase) { return sin(data[1].z * kTau * round(1024 / period) / 1024 + phase); }

// Half the size of what baked1 covers.
float2 bakeHalf() { return data[1].xy * 1.09 + 36; }

// The tile at u, 1 for a whole tile. The sampler clamps, so the repeat is done here.
float4 tile(float2 u, float lod)
{
    return baked0.SampleLevel(smpClamp, kGutter + frac(u) * (1 - 2 * kGutter), min(lod, 4));
}
float lodOf(float unitsPerPixel, float scale) { return log2(max(unitsPerPixel * scale * kTexels / kTile, 1)); }

float hash1(float2 p)
{
    float3 q = frac(p.xyx * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

// Smooth noise of two numbers from -1 to 1.
float2 soft2(float2 p)
{
    float2 i = floor(p), f = p - i;
    f = f * f * f * (f * (f * 6 - 15) + 10);
    float4 k = float4(hash1(i), hash1(i + float2(1, 0)), hash1(i + float2(0, 1)), hash1(i + float2(1, 1)));
    float4 l = frac(k * 57.31);
    float2 a = lerp(float2(k.x, l.x), float2(k.y, l.y), f.x), b = lerp(float2(k.z, l.z), float2(k.w, l.w), f.x);
    return lerp(a, b, f.y) * 2 - 1;
}

// The rim of the mantle in the direction a (in turns): it is frilled.
float rimOf(Organ o, float a)
{
    float t = a * kTau, s = o.seed * 40;
    float f = 0.050 * sin(3 * t + s) + 0.034 * sin(7 * t - s * 1.7 + 0.5 * slow(17, s))
            + 0.020 * sin(17 * t + s * 2.3 + 0.7 * slow(11, s * 3));
    // It spreads out when the organ comes and is drawn in when it goes.
    return max(o.M * (1.05 + f * (1 + o.squeeze)) * o.here, 1);
}

#endif
