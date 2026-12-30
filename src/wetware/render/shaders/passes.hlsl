// The passes between the shapes and the output: bloom, light shafts, trails.
#include "common.hlsli"

Texture2D src  : register(t2);
Texture2D more : register(t3);

float2 texel(Texture2D t)
{
    float2 size;
    t.GetDimensions(size.x, size.y);
    return 1 / size;
}

// Half the size. The limit keeps one very bright spot from filling the picture.
float4 psDown(Full i) : SV_Target
{
    float2 t = texel(src);
    float3 c = src.SampleLevel(smpLin, i.uv, 0).rgb * 4;
    c += src.SampleLevel(smpLin, i.uv + t * float2(1, 1), 0).rgb;
    c += src.SampleLevel(smpLin, i.uv + t * float2(-1, 1), 0).rgb;
    c += src.SampleLevel(smpLin, i.uv + t * float2(1, -1), 0).rgb;
    c += src.SampleLevel(smpLin, i.uv + t * float2(-1, -1), 0).rgb;
    return float4(min(c / 8, 40), 1);
}

float3 tent(Texture2D from, float2 uv)
{
    float2 t = texel(from);
    float3 c = 0;
    [unroll] for (int y = -1; y <= 1; y++)
        [unroll] for (int x = -1; x <= 1; x++)
            c += from.SampleLevel(smpLin, uv + t * float2(x, y), 0).rgb * (2 - abs(x)) *
                 (2 - abs(y));
    return c / 16;
}

// Smooth on the way up.
float4 psUp(Full i) : SV_Target { return float4(tent(src, i.uv), 1); }

// The same for one step of the bloom: the wider ones, and this one.
float4 psUpAdd(Full i) : SV_Target { return float4(tent(src, i.uv) + tent(more, i.uv), 1); }

// Each pixel collects what is bright on the way to a light.
float4 psShafts(Full i) : SV_Target
{
    static const int kTaps = 20;

    float3 sum    = 0;
    float  off    = jitter(i.pos.xy);
    float2 aspect = float2(view.x / view.y, 1);
    for (int k = 0; k < nShafts; k++) {
        float2 way   = shaft[k].xy - i.uv;
        float2 to    = way * aspect;
        float  reach = shaft[k].z * 3 + 0.12;
        float  fall  = 1 / (1 + dot(to, to) / (reach * reach));

        float3 c = 0;
        float  w = 1, all = 0;
        for (int s = 0; s < kTaps; s++) {
            float3 x = src.SampleLevel(smpLin, i.uv + way * ((s + off) / kTaps * shaftLength), 0).rgb;
            float  l = max(x.r, max(x.g, x.b));
            c += x * (w * smoothstep(0.02, 0.5, l));
            all += w;
            w *= 0.93;
        }
        sum += c / all * (fall * shaft[k].w);
    }
    return float4(min(sum, 40), 1);
}

// The trails of the last frame, a little weaker and moved.
float4 psTrailOld(Full i) : SV_Target
{
    float2 uv = (i.uv - 0.5) / trailScale + 0.5 - trailShift;
    if (any(uv < 0) || any(uv > 1))
        return float4(0, 0, 0, 1);
    float3 c = src.SampleLevel(smpLin, uv, 0).rgb;
    return float4(clamp(c * trailKeep - trailLoss, 0, 1000), 1);
}

// Leaves the background only a part of its light.
float4 psDim(Full i) : SV_Target { return float4(0, 0, 0, 1 - ambient); }

// Light on top of what is there.
float4 psAdd(Full i) : SV_Target { return float4(src.SampleLevel(smpLin, i.uv, 0).rgb, 0); }
