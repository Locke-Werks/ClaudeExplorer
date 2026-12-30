// The surface of every drop as seen from above, a tile for each: height, distance to the
// edge (below 0 inside), and the slope along x and z. Marching rays through this costs one
// look for each step, instead of sixty spikes. The slope is worked out here and not from
// neighbours, because steps in the heights would show in the reflections.
#include "drops.hlsli"

float smin(float a, float b, float k)
{
    float h = max(k - abs(a - b), 0) / k;
    return min(a, b) - h * h * k * 0.25;
}

// How far it is to the edge of the liquid, below 0 inside.
float edgeOf(Drop d, float2 p)
{
    float2 q = p - d.c;
    float  l = length(q);
    float2 a = q / max(l, 1e-3);
    float  w = 0.030 * sin(a.x * 2.7 + a.y * 1.9 + time * 0.55 + d.seed * 9)
             + 0.022 * sin(a.x * -4.1 + a.y * 3.3 - time * 0.42 + d.seed * 5);
    float  k = d.R / 170;
    float  e = l - d.r * (1 + w);
    if (d.ring > 0) {
        // Open: a band with a hole, and with a gap in the band.
        float  hole = d.r * (0.45 + 0.05 * sin(a.x * 2.1 - a.y * 1.4 + time * 0.3)) - l;
        float2 g    = float2(0.80, -0.60);
        float  gap  = d.r * 0.20 - abs(q.x * g.y - q.y * g.x);
        if (dot(q, g) < 0) gap = -1e3;
        e = lerp(e, -smin(-max(e, hole), -gap, 26 * k), d.ring);
    }
    // The small ones stay apart from each other, or eight of them would be one lip.
    float small = 1e3;
    [loop] for (uint i = 0; i < d.count; i++) {
        float4 m = data[d.first + i];
        small = smin(small, length(p - m.xy) - m.z, 9 * k);
    }
    return smin(e, small, 34 * k);
}

float bodyAt(Drop d, float x)
{
    float m = 1 - saturate(x / (d.H * 1.15));
    return d.H * sqrt(max(1 - m * m, 0)) + d.H * 0.22 * (1 - exp(-max(x, 0) / 60));
}

void addSpike(float2 q, float h, float w, inout float3 sum)
{
    // Hollow flanks and a round tip, as the field draws them.
    float s = sqrt(dot(q, q) + 5);
    float v = h * exp(-(s - 2.236) / w);
    sum += float3(v, -v / (w * s) * q);
}

float4 psBake(Full i) : SV_Target
{
    uint  tiles = (uint)(data[0].y + 0.5);
    uint2 at    = min((uint2)(i.uv * tiles), tiles - 1);
    uint  s     = at.y * tiles + at.x;
    if (s >= (uint)(data[0].x + 0.5))
        return float4(kDry, 1e3, 0, 0);
    Drop   d = dropAt(s);
    float2 p = d.lo + frac(i.uv * tiles) * d.size;

    float  e  = edgeOf(d, p);
    float2 de = float2(edgeOf(d, p + float2(0.7, 0)) - edgeOf(d, p - float2(0.7, 0)),
                       edgeOf(d, p + float2(0, 0.7)) - edgeOf(d, p - float2(0, 0.7))) / 1.4;
    // Outside the slope of the rim goes on, for what is sampled between in and out.
    float  x  = max(-e, 0.7);
    float  dh = bodyAt(d, x + 0.6) - bodyAt(d, x - 0.6);
    // Flat in the middle, or a smooth drop would show a small star there.
    float2 slope = -de * dh / 1.2 * smoothstep(0, 0.6, length(p - d.c) / d.r);
    if (e > 1.5)
        return float4(max(-e * 0.8, kDry), e, slope);

    float3 sum = 0;
    float  w   = d.r * 0.080;
    [loop] for (uint k = 0; k < 60; k++) {
        float t = (k + 0.5) / 60, sn, cs;
        float r = d.r * 0.885 * sqrt(lerp(t, lerp(0.36, 1.0, t), d.ring));
        sincos(k * 2.3999632 + d.seed * 6.28, sn, cs);
        addSpike(p - d.c - float2(cs, sn) * r, data[d.spikes + (k >> 2)][k & 3], w, sum);
    }
    [loop] for (uint m = 0; m < d.count; m++) {
        float4 a = data[d.first + m];
        addSpike(p - a.xy, a.w, w, sum);
    }
    float u = saturate(-e / 24), in1 = u * u * (3 - 2 * u), din = 6 * u * (1 - u) / 24;
    float h = e > 0 ? -e * 0.8 : bodyAt(d, -e) + sum.x * in1;
    return float4(h, e, slope + sum.yz * in1 - de * (sum.x * din));
}
