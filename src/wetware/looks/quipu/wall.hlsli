// The wall behind the cords, for the bake and for surface.hlsl.
//
// studio[0] = the middle of the part that is baked, and half its size, in units.
#ifndef QUIPU_WALL_HLSLI
#define QUIPU_WALL_HLSLI

float2 wallUv(float2 p) { return (p - studio[0].xy) / (studio[0].zw * 2) + 0.5; }
float2 wallAt(float2 uv) { return studio[0].xy + (uv - 0.5) * 2 * studio[0].zw; }

#endif
