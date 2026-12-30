// The slab fills the picture, so there is nothing behind it to work out.
#include "common.hlsli"

float4 psBackground(Full i) : SV_Target { return float4(0, 0, 0, 1); }
