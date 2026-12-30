// What the shaders of a look with solids share: numbers, light and textures of the
// frame. surface.hlsl, bg.hlsl and bake.hlsl of a look include this file (the first one
// has it already).
//
// Places and lengths are in look units here, as in the look's C++. `dist`, `view`, `eye`
// and the lights of common.hlsli are in pixels; multiply units by `unit` for those.
//
//     data[i]                what the look put into Solids::data
//     studio[4]              Studio::p
//     baked0, baked1         what psBake of the look drew, sampled with smpClamp
//     eyePlace()             the camera in the scene
#ifndef WET_MATTER_HLSLI
#define WET_MATTER_HLSLI

#include "common.hlsli"

// Has to match struct Solid in draw/solids.h.
struct SolidInst {
    float3 o;  float mesh;
    float3 ux; float hx;
    float3 uy; float hy;
    float3 uz; float hz;
    float4 color;
    float  rough, metal, emit, soft;
    float  kind, scale, round, taper;
    float4 prm;
    float  level;
    float3 unusedInst;
};

SamplerComparisonState smpShadow : register(s2);
SamplerState           smpClamp  : register(s3);

StructuredBuffer<float4> data   : register(t9);
Texture2D                baked0 : register(t10);
Texture2D                baked1 : register(t11);

// Has to match struct SolidConstants in renderer.cpp.
cbuffer SolidConstants : register(b2)
{
    float4 sunDir;       // towards the light, w = softness in shadow uv
    float4 sunColor;     // w = strength of the shadow
    float4 skyColor;     // w = strength of the occlusion
    float4 groundColor;  // w = reach of the occlusion
    float4 shadowX, shadowY, shadowZ;   // place in the shadow map
    float4 boxDir[4];    // w = size
    float4 boxColor[4];  // w = edge
    float4 fogColor;     // w = 1 / length
    float4 fogAt;        // start, lamps, 0, 0
    float  unit;         // one look unit in pixels
    float  shadowLift;   // how far a point is moved off its surface before it asks for shadow
    float  shadowTaps;
    float  unusedSolid;
    float4 studio[4];    // Studio::p
};
cbuffer SolidDraw : register(b3)
{
    uint  firstSolid;
    uint  which;         // in psBake: 0 for baked0, 1 for baked1
    uint2 unusedDraw;
};

float3 eyePlace() { return (turnedBack(float3(0, 0, -dist)) + eye.xyz) / unit; }

// What a mirror sees in this direction. Up is -y.
float3 studioAt(float3 d, float rough)
{
    float3 c = lerp(groundColor.rgb, skyColor.rgb, smoothstep(-0.25 - rough, 0.25 + rough, -d.y));
    [unroll] for (int k = 0; k < 4; k++) {
        float a    = acos(clamp(dot(d, boxDir[k].xyz), -1, 1));
        float edge = boxColor[k].w + rough * 0.9;
        float size = boxDir[k].w;
        c += boxColor[k].rgb * (smoothstep(size + edge, size - edge * 0.5, a) * size / (size + rough * 0.7));
    }
    return c;
}

float2 envBrdf(float rough, float nv)
{
    float4 r = rough * float4(-1, -0.0275, -0.572, 0.022) + float4(1, 0.0425, 1.04, -0.04);
    float  a = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    return float2(-1.04, 1.04) * a + r.zw;
}

// The light of Canvas::lights is made brighter by what the dimming of the background
// takes off, which solids do not go through.
float3 lampColor(int i) { return lcol[i].rgb * ambient; }

#endif
