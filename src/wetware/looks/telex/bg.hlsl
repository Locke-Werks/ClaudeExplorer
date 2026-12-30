// Deep space with a little haze, lit from the upper right and from within the bundle.
#include "common.hlsli"

float4 psBackground(Full i) : SV_Target
{
    Ray    r = eyeRay(i.uv);
    float3 d = r.d;
    float2 q = d.xy / max(d.z, 0.2);

    float3 c = lerp(float3(0.0035, 0.0055, 0.0105), float3(0.009, 0.014, 0.024), smoothstep(-0.5, 0.6, q.x - q.y * 0.4));

    // Shafts that fan out from the lamp far outside of the picture.
    float2 s   = q - float2(0.95, -0.95);
    float  ang = atan2(s.y, s.x), far = length(s);
    float  fan = fbm2(float3(ang * 7, 0.7, time * 0.035)) * fbm2(float3(ang * 19, 3.1, time * 0.05));
    float  fall = exp(-far * 1.35) * smoothstep(-0.62, 0.05, q.x);
    c += float3(0.27, 0.25, 0.215) * (pow(abs(fan), 2.4) * fall * 3.2);

    // Slow cloud.
    float cloud = fbm(float3(q * 2.6 + float2(time * 0.006, 0), time * 0.012));
    c *= 0.62 + 0.8 * cloud;
    c += float3(0.030, 0.020, 0.011) * exp(-dot(q - float2(0.07, -0.04), q - float2(0.07, -0.04)) * 7) * (0.6 + 0.8 * cloud);
    return float4(c, 1);
}
