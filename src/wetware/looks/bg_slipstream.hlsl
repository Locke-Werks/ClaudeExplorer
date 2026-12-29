// The wall of the tunnel and the fog in it. The wall is an octagon that runs along z
// without an end, so each pixel is met with it and moves with the camera like the
// lanes do.
//
// user[0]: half width and half height of the mouth in pixels, height of the stream
// at the top as a part of the picture.
#include "common.hlsli"

// Where a ray from inside meets the wall. `corner` is 1 on the four slanted faces.
float3 onWall(Ray r, float2 mouth, out float corner)
{
    float2 o = r.o.xy / mouth, d = r.d.xy / mouth;
    float2 w = abs(d) + 1e-6;
    float2 flat_ = (1 - o * sign(d)) / w;

    float2 way   = float2(d.x + d.y, d.x - d.y);
    float2 from  = float2(o.x + o.y, o.x - o.y);
    float2 slant = (1.5 - from * sign(way)) / (abs(way) + 1e-6);

    float a = min(flat_.x, flat_.y), b = min(slant.x, slant.y);
    corner  = smoothstep(-0.004, 0.004, (a - b) / max(a, 1));
    return rayAt(r, min(min(a, b), 1e7));
}

float4 psBackground(Full i) : SV_Target
{
    float2 mouth = max(user[0].xy, 1);
    float2 p     = (i.uv - 0.5) * view;
    float  corner;
    float3 q = shockSource(onWall(eyeRay(i.uv), mouth, corner));

    // 1 at the mouth, 0 at the far end. The logarithm is even in what one sees.
    float  s   = max(dist / max(dist + q.z, 1), 1e-4);
    float  lz  = log(s);
    float2 dir = normalize(q.xy / mouth);

    // Fog drawn out along the way, sliding from the viewer into the depth.
    float t      = time * drift;
    float smoke  = 0.6 * n3(float3(dir * 3.1, lz * 1.3 + t * 0.05)) +
                   0.4 * n3(float3(dir * 9.0, lz * 1.9 + t * 0.09));
    float streak = n3(float3(dir * 46.0, lz * 0.9 + t * 0.16));
    streak       = pow(saturate(streak * 1.25 - 0.25), 5);
    float deep   = exp(-s * 2.6);

    const float3 kViolet = float3(0.105, 0.022, 0.36), kPlum = float3(0.16, 0.018, 0.17);

    float3 c = lerp(kViolet, kPlum, smoothstep(0.35, 0.7, smoke)) *
               (smoothstep(0.25, 0.85, smoke) * (0.02 + 0.98 * deep) * 0.42);
    c += kViolet * (streak * (0.16 + 0.84 * deep) * smoothstep(0.03, 0.2, s) * 0.55);
    // The slanted faces catch a little less light.
    c *= 1 - 0.38 * corner;
    c += float3(0.20, 0.05, 0.62) * (exp(-s * 9.0) * 0.55);

    for (int k = 0; k < nLights; k++) {
        float2 d  = p - lpos[k].xy;
        float  r2 = dot(d, d) / max(lpos[k].z * lpos[k].z, 1);
        c += lcol[k].rgb * ((0.3 + smoke) / (1 + r2 * 3.5));
    }

    // Dark behind the stream, so that it can be read.
    c *= 1 - 0.75 * (1 - smoothstep(0.68, 0.86, i.uv.x)) *
                 (1 - smoothstep(user[0].z * 0.8, user[0].z * 1.35, i.uv.y));
    return float4(c, 1);
}
