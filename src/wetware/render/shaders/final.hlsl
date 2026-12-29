// Bloom, lens and tone curve, into the output.
//
//   outMode 0   sRGB values, for an 8 bit target
//   outMode 1   linear light, for FP16 and for targets that encode by themselves
//
// HDR is the same picture: `outWhite` says where white is, and only what the curve
// has already brought near white rises above it, up to outPeak times white.
#include "common.hlsli"

Texture2D src     : register(t2);
Texture2D blm     : register(t3);
Texture2D shaftsT : register(t4);

float3 curve(float3 x)
{
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float3 encode(float3 c)
{
    return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(max(c, 1e-6), 1 / 2.4) - 0.055;
}

float3 decode(float3 c)
{
    return c <= 0.04045 ? c / 12.92 : pow((max(c, 0) + 0.055) / 1.055, 2.4);
}

// One factor for all three channels, so the color stays. It is 1 up to a light of 2,
// which the curve shows at 91 percent of white.
float highlight(float3 x)
{
    float t = max(max(x.r, max(x.g, x.b)) - 2, 0);
    return 1 + (outPeak - 1) * (t * t / (t * t + 64));
}

float4 psFinal(Full i) : SV_Target
{
    float2 d  = i.uv - 0.5;
    float  r2 = dot(d, d);
    float2 ab = d * r2 * post.y;
    // Light bends in the front of a shock, by less than the things themselves move.
    float2 uv = i.uv;
    [branch] if (nShocks > 0)
        uv = shockSourceFlat(d * view, 0.3) / view + 0.5;
    float3 c = float3(src.SampleLevel(smpLin, uv - ab, 0).r, src.SampleLevel(smpLin, uv, 0).g,
                      src.SampleLevel(smpLin, uv + ab, 0).b);
    c += blm.SampleLevel(smpLin, uv, 0).rgb * post.x;

    [branch] if (nShafts > 0) {
        float2 size;
        shaftsT.GetDimensions(size.x, size.y);
        float2 t = 0.75 / size;
        float3 s = shaftsT.SampleLevel(smpLin, i.uv + t * float2(1, 1), 0).rgb +
                   shaftsT.SampleLevel(smpLin, i.uv + t * float2(-1, 1), 0).rgb +
                   shaftsT.SampleLevel(smpLin, i.uv + t * float2(1, -1), 0).rgb +
                   shaftsT.SampleLevel(smpLin, i.uv + t * float2(-1, -1), 0).rgb;
        c += s * (0.25 * shafts);
    }

    c *= 1 - post.z * smoothstep(0.12, 0.62, r2);
    if (post.w > 0)
        c *= 1 - post.w * (0.5 + 0.5 * cos(i.pos.y * kTau / 4));

    c        = min(c * 0.9, 1000);
    float up = highlight(c);
    c        = encode(curve(c));
    // Dither against bands in dark haze. It does not move.
    c += (h3(float3(i.pos.xy, 1)) - 0.5) / 255;
    if (outMode == 1)
        c = decode(max(c, 0)) * up * outWhite * outFade;
    else if (outFade < 1)
        c = encode(decode(max(c, 0)) * outFade);
    return float4(c, 1);
}
