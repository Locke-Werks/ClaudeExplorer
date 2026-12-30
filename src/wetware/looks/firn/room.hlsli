// The cold room behind the cores: one tall light seen through drifting mist. Used by the
// background, and by the ice for what it shows through itself.
//
// Lengths of the room are in parts of the picture, 2940 to its width, so that the room is
// the same at every size and scale. toRoom() brings pixels there.
#ifndef FIRN_ROOM_HLSLI
#define FIRN_ROOM_HLSLI

#include "matter.hlsli"

static const float kWall = 2700;   // how far behind the cores the light stands

float toRoom() { return 2940 / view.x; }

// n3() from the baked numbers. The slice for the next z is in the second channel.
float noise(float3 x)
{
    float3 i = floor(x), f = frac(x);
    f        = f * f * (3 - 2 * f);
    float2 p = i.xy + float2(37, 17) * i.z;
    p        = frac(p / 256) * 256 + f.xy;
    float2 v = baked0.SampleLevel(smpClamp, (p + 0.5) / 257, 0).rg;
    return lerp(v.x, v.y, f.z);
}

float noise2(float3 p) { return 0.64 * noise(p) + 0.33 * noise(p * 2.03 + 7.1); }

float noise4(float3 p)
{
    return 0.5 * noise(p) + 0.25 * noise(p * 2.03 + 7.1) + 0.125 * noise(p * 4.12 + 21.5) +
           0.09 * noise(p * 8.36 + 50.7);
}

// How strong the light from behind is at a place of the scene.
float backAt(float3 p)
{
    float2 q = (p.xy - float2(620, -180)) / float2(1500, 1250);
    return 0.34 + 0.78 * exp(-dot(q, q));
}

float softBox(float2 p, float2 h, float e)
{
    float2 q = smoothstep(h + e, h - e, abs(p));
    return q.x * q.y;
}

// What a ray meets that leaves the cores backwards.
float3 roomSeen(float3 o, float3 d, float blur)
{
    float  t = (kWall - o.z) / max(d.z, 0.08);
    float2 q = (o + d * t).xy;
    // Panels of the light, at a slant like everything here, with dark joints between them.
    float2 a = float2(q.x * 0.94 + q.y * -0.34, q.x * 0.34 + q.y * 0.94);
    float  e = 220 + blur * 900;
    float  l = softBox(a - float2(1330, 560), float2(1250, 330), e) * 0.62 +
               softBox(a - float2(1600, -620), float2(1000, 210), e) * 0.42 +
               softBox(a - float2(560, 1560), float2(1100, 170), e) * 0.30;
    float2 g = (q - float2(1000, -240)) / float2(2300, 1700);
    float  halo = exp(-dot(g, g) * 1.5);
    float3 c = float3(0.30, 0.55, 0.78) * l * 0.62 + float3(0.050, 0.105, 0.165) * halo;
    c += float3(0.0035, 0.0065, 0.010);
    return c * saturate(d.z * 4 + 0.25);
}

// Breath of cold: how much mist is between the eye and a place, 0 to 1.
float mistNoise(float3 p)
{
    float3 w = p * float3(0.00105, 0.0019, 0.0012);
    float  f = noise(w * 1.4 + float3(time * 0.035, 3.1, -time * 0.02));
    return noise2(w + float3(-time * 0.055, time * 0.018 + f * 0.9, time * 0.03) + f);
}

#endif
