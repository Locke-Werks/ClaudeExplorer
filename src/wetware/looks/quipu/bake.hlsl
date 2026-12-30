// The trowel marks of the plaster: x is its shade, yz the slope of its surface. They stand
// still, and there are ten octaves of noise in them.
#include "matter.hlsli"
#include "wall.hlsli"

float2 plaster(float2 p)
{
    float3 q  = float3(p, 740) * 0.004;
    float  t  = fbm(float3(q.xy * float2(1.0, 1.7), 3));
    float  tr = fbm(float3(q.x * 2.4 + t * 1.6, q.y * 5.2 + t * 2.4, 9));
    return float2(0.70 + 0.5 * t + 0.22 * (tr - 0.45), (t + tr) * 9);
}

float4 psBake(Full i) : SV_Target
{
    float2 p = wallAt(i.uv);
    float  e = 1.5;
    float2 c = plaster(p);
    return float4(c.x, (plaster(p + float2(e, 0)).y - c.y) / e, (plaster(p + float2(0, e)).y - c.y) / e, 1);
}
