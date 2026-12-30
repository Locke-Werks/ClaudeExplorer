// The matter of organs, buds, stalks and nodes. s.kind is Skin in parts.h.
#define WET_BENDS

#include "node.hlsli"
#include "organ.hlsli"

void bend(inout float3 p, inout float3 n, float2 uv, SolidInst s)
{
    if (s.kind < 1.5)
        bendNode(p, n, uv, s);
    else
        bendOrgan(p, n, uv, s);
}

void surface(inout Surf s, In i)
{
    if (s.kind < 0.5)
        return;
    if (s.kind < 1.5)
        nodeSurface(s, i);
    else
        organSurface(s, i);
}
