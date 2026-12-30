// The tissue behind everything, see parts.h.
#include "matter.hlsli"

float4 psBackground(Full i) : SV_Target
{
    return float4(float3(0.020, 0.008, 0.026) * ambient, 1);
}
