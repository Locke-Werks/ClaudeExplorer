// Night sky and wet ground. The horizon is that of the camera, so both move with it.
#include "common.hlsli"

// The same as in look_arcology.cpp, for a picture kWide pixels wide.
static const float kWide   = 2940;
static const float kGround = 500;
static const float kDist   = 2100;

float3 sky(float3 v)
{
    float up = max(-v.y, 0);
    float n  = fbm(float3(v.xy * kDist * float2(0.0011, 0.0034), time * 0.012));
    return haze0.rgb * (0.45 + 0.9 * n) + haze1.rgb * exp(-up * 9) * (0.5 + n);
}

// `s` in pixels from the middle of the screen, `w` on the ground, both for kWide.
float3 street(float2 s, float2 w, float unit)
{
    float far    = saturate(w.y / 5200);
    float puddle = smoothstep(0.38, 0.62, fbm(float3(w * 0.0042, 3)));
    float ripple = n3(float3(w * float2(0.05, 0.018), time * 0.5)) - 0.5;
    float3 c     = haze0.rgb * 0.30 + haze1.rgb * far * far * 1.1;

    // Each session's light lies on the wet ground: a pool, and a long reflection
    // towards the viewer.
    for (int i = 0; i < nLights; i++) {
        float2 d = s - lpos[i].xy / unit;
        float  R = max(lpos[i].z / unit, 1);
        d.x += ripple * 46 * saturate(abs(d.y) / R + 0.2);
        float pool   = exp(-(d.x * d.x + d.y * d.y * 7) / (R * R * 1.1));
        float streak = exp(-abs(d.x) / (R * 0.30)) * exp(-max(d.y, 0) / (R * 1.25)) *
                       smoothstep(-R * 0.2, R * 0.1, d.y);
        c += lcol[i].rgb * (pool * (0.10 + 0.50 * puddle) +
                            streak * (0.12 + 1.9 * puddle) * (0.75 + 1.1 * ripple));
    }
    return c;
}

float4 psBackground(Full i) : SV_Target
{
    float  unit = view.x / kWide;
    Ray    r    = eyeRay(i.uv);
    float3 v    = r.d * r.perDepth;

    // Both sides meet over a few pixels, or the horizon would crawl as it moves.
    float  below = smoothstep(-0.001, 0.002, v.y);
    float3 c     = 0;
    if (below < 1)
        c = sky(v);
    if (below > 0) {
        float  t   = (kGround * unit - r.o.y) / max(v.y, 5e-4);
        float3 hit = shockSource(r.o + v * t);
        float2 s   = (i.uv - 0.5) * view / unit;
        // Far away the street takes on the light of the sky, so no edge is left there.
        float  away = saturate(hit.z / unit / 9000);
        float3 g    = lerp(street(s, hit.xz / unit, unit), sky(float3(v.x, 0, v.z)), away * away);
        c           = lerp(c, g, below);
    }
    return float4(min(max(c, 0), 1000), 1);
}
