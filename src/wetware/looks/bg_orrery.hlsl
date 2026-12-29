// The room behind the dials: haze that the dials light, shafts that fall between their
// rings, and large wheels far behind, seen as dim shapes in the haze. The wheels are
// scenery and stand for nothing. look_orrery.cpp fills `user`:
//
//   0       number of dials, unit (1 for a picture 2940 wide), strike of a landing, empty
//   1       how far the three wheels have turned
//   8+2i    a dial: place on the picture plane, radius, how much light falls out of it
//   9+2i      its color, how far its shafts have turned
#include "common.hlsli"

static const int kSteps  = 14;
static const int kDials  = 8;
static const int kWheels = 3;

float sq(float x) { return x * x; }

// x is how thick it is, y how much of the fine structure is in it.
float2 hazeAt(float3 p)
{
    float  t    = time;
    float3 w    = p / view.y * float3(2.5, 3.1, 1.3) + float3(-t * 0.081, t * 0.022, t * 0.030);
    float  fold = n3(w * 1.3 + 3.1);
    float  n    = fbm2(w + 1.5 * fold);
    float  fine = fbm2(w * 3.6 + float3(-t * 0.05, t * 0.03, 9));
    return float2(smoothstep(0.38, 0.80, n) * (0.22 + 1.5 * fine), fine);
}

// How much of a wheel is at p, seen from the front. `soft` is the blur of the distance.
float wheel(float2 p, float r, float turn, float teeth, float soft)
{
    float d = length(p), a = atan2(p.y, p.x) + turn;
    if (d > r * 1.2)
        return 0;
    float cog  = smoothstep(-0.35, 0.35, cos(a * teeth)) * 0.055 * r;
    float ring = smoothstep(soft, -soft, d - r - cog) * smoothstep(-soft, soft, d - r * 0.86);
    float hub  = smoothstep(soft, -soft, abs(d - r * 0.27) - r * 0.045);
    float arm  = abs(sin(a * 2.5)) * d / 2.5;
    float bars = smoothstep(soft, -soft, arm - r * 0.024) * step(r * 0.27, d) * step(d, r * 0.9);
    return max(max(ring, hub), bars);
}

// Light that falls out between the rings of one dial, turning slowly.
float shaftsOf(float2 way, float d, float r, float turn)
{
    float a = atan2(way.y, way.x);
    float x = 0.46 + 0.24 * cos(5 * (a - turn)) + 0.20 * cos(9 * (a + turn * 0.7) + 1.3) +
              0.14 * cos(17 * (a - turn * 1.2) + 0.4);
    float open = smoothstep(r * 0.92, r * 1.10, d);
    return sq(saturate(x)) * open * exp(-(d - r) / (r * 0.95 + 90 * user[0].y));
}

float4 psBackground(Full i) : SV_Target
{
    float2 at   = (i.uv - 0.5) * view - rot.zw;
    Ray    r    = eyeRay(shockSourceFlat(at, 0.7) / view + 0.5);
    float  near_ = rayTo(r, -0.45 * view.y);
    float  far_  = rayTo(r, 1.50 * view.y);
    float  dt    = (far_ - near_) / kSteps;
    float  off   = jitter(i.pos.xy);
    float  u     = user[0].y;

    // The haze, and how thick it is around the plane of the dials.
    float3 c     = 0;
    float  trans = 1, here = 0;
    for (int s = 0; s < kSteps; s++) {
        float  t0 = near_ + s * dt;
        float3 p  = rayAt(r, t0 + off * dt);
        float2 h  = hazeAt(p);
        float3 own = (haze0.rgb + haze1.rgb * smoothstep(0.45, 0.85, h.y)) * (2.2 / kSteps);
        c += trans * h.x * (own + 1.5 * lightsAlong(r, t0, t0 + dt));
        trans *= exp(-h.x * dt / (1.5 * view.y));
        here += h.x * exp(-sq(p.z / (0.30 * view.y)));
    }
    here = saturate(here * 0.30);

    // Shafts, thick where there is haze to show them.
    int    n     = (int)(user[0].x + 0.5);
    float3 fall  = 0;
    float3 plane = rayAt(r, rayTo(r, 60 * u));
    [loop] for (int k = 0; k < n; k++) {
        float4 q   = user[kDials + 2 * k];
        float4 e   = user[kDials + 2 * k + 1];
        float2 way = plane.xy - q.xy;
        float  d   = length(way);
        if (d < q.z * 5 && d > q.z * 0.9)
            fall += e.rgb * (q.w * shaftsOf(way, d, q.z, e.w));
    }
    c += fall * (0.25 + 1.5 * here);

    // The wheels, in front of the last haze: they catch the light of what is before them.
    static const float4 kAt[kWheels] = {float4(-0.30, 0.30, 0.95, 0.62), float4(0.33, -0.26, 1.25, 0.86),
                                        float4(0.10, 0.62, 0.70, 0.36)};
    static const float kTeeth[kWheels] = {34, 42, 22};
    float3 glow = haze0.rgb * 1.1 + lightsAlong(r, near_, far_) * 0.50;
    [unroll] for (int w = 0; w < kWheels; w++) {
        float  z = kAt[w].z * view.y;
        float3 p = rayAt(r, rayTo(r, z));
        float2 q = p.xy - kAt[w].xy * view * (1 + kAt[w].z * 0.5);
        float  R = kAt[w].w * view.y;
        float  turn = w == 0 ? user[1].x : w == 1 ? user[1].y : user[1].z;
        float  a = wheel(q, R, turn, kTeeth[w], (9 + 9 * kAt[w].z) * u);
        // Lit along its upper edge.
        float edge = a - wheel(q + float2(9, 15) * u, R, turn, kTeeth[w], (9 + 9 * kAt[w].z) * u);
        c += trans * glow * (a * 0.42 + max(edge, 0) * 0.9) * (1.1 - 0.45 * kAt[w].z);
    }
    c *= 1 + 0.5 * user[0].z;
    return float4(min(c, 1000), 1);
}
