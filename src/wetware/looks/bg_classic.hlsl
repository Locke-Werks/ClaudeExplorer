// The canvas of Claude Explorer is black, without haze.
#include "common.hlsli"

float4 psBackground(Full i) : SV_Target { return float4(0, 0, 0, 1); }
