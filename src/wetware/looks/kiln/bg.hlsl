// Bench and wall fill the picture, so nothing behind them needs work.
#include "common.hlsli"

float4 psBackground(Full i) : SV_Target { return float4(0, 0, 0, 1); }
