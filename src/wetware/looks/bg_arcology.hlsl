// Night sky and wet ground. The horizon is that of the camera, so both move with it.
//
// look_arcology.cpp fills `user`:
//
//   0       lights that lie on the ground (the first of all lights), surges, red columns,
//           how empty the city is
//   1+2i    a surge: the foot it starts from (x, z), how far it has come, power
//   2+2i      its color
//   13+i    where a red column enters the clouds, in the scene, and its power
#include "common.hlsli"

// The same as in look_arcology.cpp, for a picture kWide pixels wide.
static const float  kWide   = 2940;
static const float  kGround = 500;
static const float  kDist   = 2100;
static const float2 kAlong  = float2(0.7960838, 0.6051864);
static const int    kSurges = 1;
static const int    kClouds = 13;

float sq(float x) { return x * x; }

float3 sky(float3 v)
{
    float  up = max(-v.y, 0);
    // Banks of cloud that slide over each other.
    float3 p  = float3(v.xy * kDist * float2(0.0019, 0.0130), 0) + float3(0.110, 0.010, 0.020) * time;
    float  a  = n3(p * 0.9 + float3(time * 0.03, 0, 7));
    float  n  = fbm(p + float3(1.5 * a, 0.9 * a, 0));
    float  k  = 1 + 0.45 * user[0].w;
    float3 c  = haze0.rgb * (0.35 + 1.1 * n) + haze1.rgb * (exp(-up * 9) * k * (0.35 + 1.3 * n));

    // Searchlights from behind the skyline. They stand in the cloud and turn slowly.
    [unroll] for (int i = 0; i < 3; i++) {
        float2 q    = v.xy - float2(-0.50 + 0.46 * i, 0.24);
        float  turn = 0.50 * sin(time * (0.105 + 0.021 * i) + i * 2.1) + 0.10 * (1 - i);
        float  ang  = atan2(q.x, max(-q.y, 1e-3)) - turn;
        c += float3(0.026, 0.010, 0.050) * ((0.7 * exp(-sq(ang * 26)) + 0.5 * exp(-sq(ang * 9))) *
                                            (0.10 + 2.0 * n * n) * k);
    }
    // The clouds are red from below where a session calls for the user.
    float3 d = normalize(v);
    for (int j = 0; j < (int)user[0].z; j++) {
        float4 r = user[kClouds + j];
        float  x = dot(d, normalize(r.xyz - eye.xyz - turnedBack(float3(0, 0, -dist))));
        c += float3(0.115, 0.004, 0.006) * (r.w * exp((x - 1) * 70) * (0.15 + 1.7 * n * n));
    }
    return c;
}

// Light that runs along the streets from an impact. `w` on the ground for kWide.
float3 surges(float2 w, float wet)
{
    // How far from the middle of the nearest street, on both of their axes.
    float2 g    = float2(dot(w, kAlong), dot(w, float2(-kAlong.y, kAlong.x)));
    float2 lane = abs(frac(g / 150) - 0.5) * 150;
    float  road = exp(-sq(lane.x / 17)) + exp(-sq(lane.y / 17));
    float3 c    = 0;
    for (int i = 0; i < (int)user[0].y; i++) {
        float4 s   = user[kSurges + 2 * i];
        float2 d   = w - s.xy;
        float  way = abs(dot(d, kAlong)) + abs(dot(d, float2(-kAlong.y, kAlong.x)));
        float  x   = s.z - way;
        float  k   = x < 0 ? exp(-sq(x / 60)) : exp(-x / 260);
        c += user[kSurges + 2 * i + 1].rgb * (s.w * k * (0.05 + 0.50 * road) * (0.5 + 0.8 * wet));
    }
    return c;
}

// `s` in pixels from the middle of the screen, `w` on the ground, both for kWide.
float3 street(float2 s, float2 w, float unit)
{
    float far    = saturate(w.y / 5200);
    float puddle = smoothstep(0.38, 0.62, fbm(float3(w * 0.0042, 3)));
    // Rain keeps the water moving.
    float ripple = 0.6 * n3(float3(w * float2(0.05, 0.018), time * 1.1)) +
                   0.4 * n3(float3(w * float2(0.13, 0.05) + time * 0.4, time * 2.3)) - 0.5;
    float3 c     = haze0.rgb * 0.34 + haze1.rgb * far * far * 1.1;

    // Each session's light lies on the wet ground: a pool, and a long reflection
    // towards the viewer.
    for (int i = 0; i < min(nLights, (int)user[0].x); i++) {
        float2 d = s - lpos[i].xy / unit;
        float  R = max(lpos[i].z / unit, 1);
        d.x += ripple * 60 * saturate(abs(d.y) / R + 0.2);
        float pool   = exp(-(d.x * d.x + d.y * d.y * 7) / (R * R * 1.1));
        float streak = exp(-abs(d.x) / (R * 0.30)) * exp(-max(d.y, 0) / (R * 1.25)) *
                       smoothstep(-R * 0.2, R * 0.1, d.y);
        c += lcol[i].rgb * (pool * (0.10 + 0.50 * puddle) +
                            streak * (0.12 + 1.9 * puddle) * (0.75 + 1.3 * ripple));
    }
    return c + surges(w, puddle);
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
