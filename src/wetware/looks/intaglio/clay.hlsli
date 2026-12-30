// What the slab and its two baked pictures share. look_intaglio.cpp fills `data`:
//
//   0        lanes, 1 / lanes in baked1, level outside of the lanes, scale of the cracks
//   1 - 3    from a place on the slab (x, z, 1) to the place in baked0: three rows
//   4 - 6    and back
//   7        raking light: x, z on the slab (towards the light), tangent of its height; x where the words begin
//   8        middle of the pool of light x, z, reach x, reach z
//   9        where the slab gets light at the left: x, width; z of the lower edge of the stream, width
//   10 + 6i  lane i: far edge, near edge, x of the newest field, width of a field
//   11 + 6i  part of the running minute, dryness, level, strength of the relief
//   12 + 6i  how far the newest grain has risen, radius of the seal, x of the seal, heat
//   13 + 6i  lane from, lane to, rows of grains, how much of the channel is there
//   14 + 6i  the ridge of the last call: distance from the seal, width, height
//   15 + 6i  and of the one before
//   then 15 for each lane: calls of 60 minutes, newest first
//
// baked0 is laid over the slab as the camera at rest sees it, a little larger than the
// picture, so it is as fine everywhere as the picture is:
//   slope along x, slope along z, height of what the seals pressed, dryness * (1 + crack)
// baked1 has a strip for each lane, 60 minutes long:
//   height of the grains 0 to 1, its slope for a minute, its slope over the lane
#ifndef INTAGLIO_CLAY_HLSLI
#define INTAGLIO_CLAY_HLSLI

#include "matter.hlsli"

static const int   kLanesAt = 10, kLaneSize = 6;
static const float kFields = 60;

struct Lane {
    float4 a, b, c, d;
};

int  lanes() { return (int)data[0].x; }
Lane laneAt(int i)
{
    Lane l;
    int  at = kLanesAt + i * kLaneSize;
    l.a = data[at];
    l.b = data[at + 1];
    l.c = data[at + 2];
    l.d = data[at + 3];
    return l;
}

float callsAt(int lane, int k)
{
    uint u = (uint)k;
    return data[kLanesAt + lanes() * kLaneSize + lane * 15 + (int)(u >> 2)][u & 3];
}

float2 through(int row, float2 p)
{
    float3 q = float3(p, 1);
    return float2(dot(data[row].xyz, q), dot(data[row + 1].xyz, q)) / dot(data[row + 2].xyz, q);
}
float2 bakedAt(float2 p) { return through(1, p); }
float2 slabAt(float2 uv) { return through(4, uv); }

#endif
