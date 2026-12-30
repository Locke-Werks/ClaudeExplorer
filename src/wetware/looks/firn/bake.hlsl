// Random numbers for noise() in room.hlsli: one lookup there instead of eight sums.
#include "matter.hlsli"

float numberAt(uint2 p)
{
    uint h = (p.x & 255) * 1597334677u ^ (p.y & 255) * 3812015801u;
    h      = (h ^ (h >> 15)) * 2246822519u;
    h      = (h ^ (h >> 13)) * 3266489917u;
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0;
}

float4 psBake(Full i) : SV_Target
{
    uint2 p = (uint2)i.pos.xy;
    return float4(numberAt(p), numberAt(p + uint2(37, 17)), 0, 0);
}
