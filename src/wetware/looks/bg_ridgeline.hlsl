// The sky before dawn: a plum night, a warm band low on the right where the present
// is, slow aurora curtains and star haze without single stars. With no session there
// is no land either, and still water lies under the sky.
//
// user[0].x  how empty the place is, 1 without any session
// user[0].y  where the water begins, in heights of the picture from its middle
// user[1-4]  sheet lightning behind the clouds: x, y in heights of the picture from its
//            middle, light, seed
#include "common.hlsli"

float3 skyAt(float2 q)
{
    float  up = saturate((0.02 - q.y) / 0.52);   // 0 at the horizon, 1 at the top edge
    float3 c  = lerp(float3(0.024, 0.0065, 0.028), float3(0.0018, 0.0012, 0.0075), pow(up, 0.55));

    // Dawn behind the farthest range, and its last echo on the other side.
    float2 dawn = (q - float2(0.52, -0.10)) * float2(0.75, 2.3);
    c += float3(0.085, 0.031, 0.026) * exp(-dot(dawn, dawn) * 7.0);
    float2 dusk = (q - float2(-0.45, -0.08)) * float2(0.8, 3.2);
    c += float3(0.045, 0.012, 0.052) * exp(-dot(dusk, dusk) * 5.0);

    // Rays of the dawn turn slowly, 3.5 degrees in a second.
    float2 from = q - float2(0.62, 0.02);
    float  far  = length(from), rs, rc;
    sincos(time * 0.061, rs, rc);
    float2 aim  = float2(from.x * rc - from.y * rs, from.x * rs + from.y * rc) / max(far, 0.01);
    float  beam = smoothstep(0.45, 0.85, n3(float3(aim * 4.5, 0.5)));
    c += float3(0.050, 0.019, 0.026) * beam * exp(-far * 2.6) * smoothstep(0.05, 0.25, far);

    // Folded curtains, brighter at their lower hem. Light falls down in them.
    float fold    = fbm(float3(q.x * 1.5 + time * 0.012, 0.3, time * 0.045));
    float hem     = -0.24 - 0.17 * fold + 0.05 * sin(q.x * 3.1 + time * 0.16);
    float above   = hem - q.y;
    float ray     = 0.45 + 0.75 * n3(float3(q.x * 15 + fold * 6 + time * 0.35, q.y * 3.0 - time * 0.40, time * 0.16));
    float curtain = smoothstep(0.0, 0.03, above) * exp(-max(above, 0) * 9.0) * ray *
                    smoothstep(0.25, 0.75, fold) * lerp(0.22, 1, smoothstep(0.60, 0.05, q.x));
    c += lerp(float3(0.012, 0.046, 0.050), float3(0.042, 0.012, 0.062), saturate(above * 6)) *
         curtain;

    // Thin clouds go with the wind, 60 pixels in a second of a picture 1848 high.
    float cloud = fbm2(float3(q.x * 1.7 + time * 0.055, q.y * 6.5, time * 0.03));
    c *= 0.72 + 0.56 * smoothstep(0.30, 0.68, cloud);
    for (int k = 1; k <= 4; k++) {
        [branch] if (user[k].z > 0.002) {
            float2 d = (q - user[k].xy) * float2(1.5, 2.6);
            c += float3(0.30, 0.13, 0.17) * user[k].z * exp(-dot(d, d) * 3.2) *
                 smoothstep(0.28, 0.72, cloud);
        }
    }

    float dust = fbm(float3(q * 3.2 + 4, 2.0));
    float way  = (q.y + 0.36 - q.x * 0.10) * 5.0;
    c += float3(0.010, 0.007, 0.018) * smoothstep(0.20, 0.85, dust) * exp(-way * way);
    return c;
}

// The same sky upside down, broken by ripples that get wider towards the viewer.
float3 waterAt(float2 q, float shore)
{
    float  deep   = max(q.y - shore, 0);
    float  far    = 1 / (deep + 0.035);
    float2 at     = float2(q.x * far * 0.9, far * 2.6);
    float  ripple = n3(float3(at.x * 2.0, at.y * 3.0 - time * 0.10, time * 0.12)) +
                   0.5 * n3(float3(at.x * 5.0, at.y * 7.0 + time * 0.07, time * 0.17)) - 0.75;
    float2 seen = float2(q.x + ripple * 0.035 * saturate(deep * 6),
                         shore - deep * 0.95 + ripple * 0.10 * saturate(deep * 4));
    float3 c = skyAt(seen) * (0.62 - 0.45 * saturate(deep * 1.7));
    return c * (1 + 0.55 * ripple * saturate(deep * 9));
}

float4 psBackground(Full i) : SV_Target
{
    // The sky is behind the farthest range: it goes the same way, a little further.
    float2 p = (i.uv - 0.5) * view - rot.zw * 0.35;
    p        = shockSourceFlat(p, 0.4);
    float2 q = (p - float2(rot.y, -rot.x) * dist) / view.y;

    float3 c     = skyAt(q);
    float  empty = user[0].x;
    if (empty > 0.001) {
        float shore = user[0].y;
        float under = smoothstep(-0.002, 0.004, q.y - shore);
        c           = lerp(c, waterAt(q, shore), under * empty);

        // Mist where the two meet.
        float off = (q.y - shore) * 16;
        c += float3(0.030, 0.011, 0.024) * exp(-off * off) * empty *
             (0.5 + 0.7 * n3(float3(q.x * 3 - time * 0.02, 1, time * 0.015)));
    }

    // Each session lights the air around its newest calls a little.
    float2 s = (i.uv - 0.5) * view;
    for (int k = 0; k < nLights; k++) {
        float2 d = (s - lpos[k].xy) / max(lpos[k].z, 1);
        c += lcol[k].rgb / (1 + 6 * dot(d, d)) * exp(-1.5 * dot(d, d));
    }
    return float4(c, 1);
}
