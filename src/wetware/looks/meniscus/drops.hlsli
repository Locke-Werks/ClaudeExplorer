// What bake.hlsl and bg.hlsl both know of the drops. All lengths are look units, x and z
// lie on the plate, heights are positive up.
//
// `data`, as look_meniscus.cpp writes it:
//   0        number of drops, tiles in a row of the bake, texels of a tile, number of messages
//   1        left edge of the plate, its edge at the back, half the picture's width, first message
//   2        1 when something is dimmed, the light under a lamp and of a message, where the edge at the back is in
//            the still picture, how much darker than the rest the plate is away from the lamps
//   3 ...    8 for each drop, see Drop; the last two are middle and size of the shade over its
//            words when it is quiet, and of the lamp over the drop, in the still picture
//   then for each drop its 60 spikes, four heights in each, and its small drops:
//            x, z, radius, height of the one spike
//   then 6 for each message, see bg.hlsl
#ifndef MENISCUS_DROPS_HLSLI
#define MENISCUS_DROPS_HLSLI

#include "matter.hlsli"

struct Drop {
    float2 c;
    float  R, r;               // of the mould and of the liquid in it
    float  H;                  // how deep the liquid is
    float  red, ring, over;
    uint   spikes, first, count;   // where its spikes and its small drops are in `data`
    float  seed, mould;
    float2 lo, size;           // the part of the plate that its tile shows
    float  top;                // nothing of it is higher
    float  lamp, wide;         // its lamp from 0 to 1, and how far glow and shade reach
    float4 pool;               // middle and size of its light on the words in the still picture
};

Drop dropAt(uint s)
{
    uint   i = 3 + s * 8;
    float4 a = data[i], b = data[i + 1], c = data[i + 2], e = data[i + 3], f = data[i + 4];
    Drop   d;
    d.c = a.xy; d.R = a.z; d.r = a.w;
    d.H = b.x; d.red = b.y; d.ring = b.z; d.over = b.w;
    d.spikes = (uint)(c.x + 0.5); d.first = (uint)(c.y + 0.5); d.count = (uint)(c.z + 0.5); d.seed = c.w;
    d.lo = e.xy; d.size = e.zw;
    d.top = f.x; d.lamp = f.y; d.wide = f.z; d.mould = f.w;
    d.pool = data[i + 5];
    return d;
}

static const float kDry = -32;   // the height where there is no liquid near

#endif
