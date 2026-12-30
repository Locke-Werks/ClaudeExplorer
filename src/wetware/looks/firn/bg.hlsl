#include "room.hlsli"

float4 psBackground(Full i) : SV_Target
{
    Ray    r = eyeRay(i.uv);
    float  k = toRoom();
    float3 c = roomSeen(r.o * k, r.d, 0.12);

    // Mist in front of the light, thick at the bottom of the room.
    const int kSteps = 14;
    float     far = rayTo(r, kWall / k), near = rayTo(r, 700 / k), dt = (far - near) / kSteps;
    float     trans = 1;
    float3    sum = 0;
    float     off = jitter(i.pos.xy);
    for (int s = 0; s < kSteps; s++) {
        float  t = near + (s + off) * dt;
        float3 p = rayAt(r, t) * k;
        float  d = smoothstep(0.34, 0.78, mistNoise(p)) * (0.55 + 0.9 * smoothstep(-300, 1300, p.y));
        float  a = 1 - exp(-d * dt * k / 1500);
        float3 l = float3(0.085, 0.165, 0.235) * backAt(p) * 0.95 + lightsAlong(r, t - dt * 0.5, t + dt * 0.5) * 2.2;
        sum += trans * a * l;
        trans *= 1 - a * 0.85;
    }
    c = c * trans + sum;
    // Calm and dark behind the icons at the left.
    float x = (i.uv.x - 0.5) * 2940;
    c *= lerp(0.30, 1, smoothstep(-1500, -250, x));
    return float4(c, 1);
}
