// The board itself: copper in dark lacquer, a low light that rakes across it, and the
// haze above. The copper is only there to take light. What lights it are the chips and
// what happens to them. look_substrate.cpp fills `user`, all lengths in pixels:
//
//   0        unit (1 for a picture 2940 wide), depth of the copper, chips, fronts
//   1        direction of the low light in radians, its strength, strength of the haze
//   2+3i     a chip: middle x and y, half width, half height
//   3+3i       the light it feeds into the copper, how strong its current is
//   4+3i       how scorched the board around it is, how high it hovers, how solid it
//              is, a number of its own
//   50+3j    a front: the box it starts from, as for a chip
//   51+3j      how far it has come, length of its tail (below 0: the tail is outside,
//              for one that runs inward), how evenly it spreads, a number of its own
//   52+3j      its light
#include "common.hlsli"

static const int   kChips  = 2;
static const int   kFronts = 50;
static const float kCell   = 116;
static const float kLanes  = 4;

float sq(float x) { return x * x; }

float h2(float2 p, float k)
{
    float3 q = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973) + k * 0.1373);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

// From the edge of a box, measured the way copper runs: straight or at 45 degrees.
float wayFrom(float2 p, float4 box)
{
    float2 q = max(abs(p - box.xy) - box.zw, 0);
    return max(max(q.x, q.y), (q.x + q.y) * 0.7071);
}

// ---------------------------------------------------------------- copper

// Whether a lane crosses this edge of a cell. Both cells at the edge get the same answer.
float has(float2 edge, float side, float lane)
{
    // Either most lanes of a district are there or few, so that ends are rare.
    float busy = h2(floor(edge / 4), 5);
    return step(h2(edge + lane * 17.3, side), busy > 0.45 ? 0.90 : 0.14);
}

// One lane between two edges, `u` along it and `d` across, in cells. Where it only comes
// from one side it ends in a via. x is how much copper, y which side of it faces us.
float2 lane(float u, float d, float len, float a, float b, float px)
{
    const float w = 0.0165;
    float on  = max(a * step(u, b > 0.5 ? 2 : 0.5), b * step(a > 0.5 ? -1 : 0.5, u));
    float m   = on * saturate((w - abs(d)) / px + 0.5);
    float one = abs(a - b);
    float r   = length(float2((u - 0.5) * len, d));
    float via = one * saturate((0.046 - r) / px + 0.5);
    m         = max(m, via) * (1 - one * saturate((0.020 - r) / px + 0.5));
    return float2(m, clamp(d / w, -1, 1));
}

// Buses of four lanes that go straight on or turn by 45 degrees in each cell. The last
// two values are the direction across the copper, for the low light.
float4 copper(float2 q, float px)
{
    float2 c = floor(q), f = q - c;
    float  kind = h2(c, 9);
    float  dg = px * 0.7071;
    float4 found;
    [branch] if (kind < 0.62) {
        bool  flip = kind < 0.31;
        float x    = flip ? 1 - f.x : f.x;
        float s    = x + f.y;
        bool  low  = s < 1;
        float t    = low ? s : s - 1;
        float i    = floor(t * kLanes), j = kLanes - 1 - i;
        float d    = (frac(t * kLanes) - 0.5) / kLanes * 0.7071;
        float len  = low ? s : 2 - s;
        // From the upright edge to the level one.
        float  up    = low == flip ? 1 : 0;
        float  level = low ? 0 : 1;
        float  a = has(c + float2(up, 0), 1, i);
        float  b = has(c + float2(0, level), 2, flip ? j : i);
        float  u = low ? x / max(s, 1e-3) : (1 - x) / max(2 - s, 1e-3);
        found     = float4(lane(u, d, len * 1.4142, a, b, dg), flip ? -0.7071 : 0.7071, 0.7071);
    } else {
        float  i = floor(f.y * kLanes), k = floor(f.x * kLanes);
        float2 m = lane(f.x, (frac(f.y * kLanes) - 0.5) / kLanes, 1, has(c, 1, i),
                        has(c + float2(1, 0), 1, i), px);
        float2 n = lane(f.y, (frac(f.x * kLanes) - 0.5) / kLanes, 1, has(c, 2, k),
                        has(c + float2(0, 1), 2, k), px);
        // The upright ones pass below.
        n.x *= 0.55 * (1 - m.x);
        found = m.x > n.x ? float4(m, 0, 1) : float4(n, 1, 0);
    }
    return found;
}

// ---------------------------------------------------------------- light

// The low light comes from `to` and is cut by the chips, which throw long shadows.
float shadowAt(float2 p, float2 to)
{
    float  lit = 1;
    float2 inv = 1 / (abs(to) < 1e-3 ? 1e-3 : to);
    for (int i = 0; i < (int)user[0].z; i++) {
        float4 box = user[kChips + 3 * i], c = user[kChips + 3 * i + 2];
        float2 q   = p + to * c.y - box.xy;
        float2 a   = (-box.zw - q) * inv, b = (box.zw - q) * inv;
        float2 lo  = min(a, b), hi = max(a, b);
        float  in_ = max(lo.x, lo.y), out_ = min(hi.x, hi.y);
        float  hit = smoothstep(0, 60 * user[0].x, out_ - max(in_, 0));
        lit *= 1 - c.z * hit * saturate(1 - in_ / (420 * user[0].x)) * 0.9;
    }
    return lit;
}

float3 hazeAt(Ray r, float off)
{
    const int kSteps = 5;
    float  near = rayTo(r, -0.40 * view.y), far = rayTo(r, user[0].y);
    float  dt = (far - near) / kSteps, trans = 1;
    float3 c = 0;
    // One push for the whole ray: the haze is thin.
    float3 mid  = rayAt(r, (near + far) / 2);
    float3 push = shockSource(mid) - mid;
    for (int s = 0; s < kSteps; s++) {
        float  t0 = near + s * dt;
        float3 w  = (rayAt(r, t0 + off * dt) + push) / view.y;
        // Two banks that drift past each other.
        float3 a  = w * float3(2.6, 3.4, 1.6) + float3(time * 0.085, -time * 0.020, time * 0.02);
        float3 b  = w * float3(6.5, 8.0, 3.0) + float3(time * 0.12, time * 0.09, 4);
        float  n  = n3(a + 1.1 * n3(a * 0.7 + 3));
        // Half of the room has no haze.
        [branch] if (n <= 0.385)
            continue;
        float  fine = n3(b);
        float  d = smoothstep(0.38, 0.85, n) * (0.35 + 1.3 * fine);
        c += trans * d * ((haze0.rgb + haze1.rgb * fine) * (1.7 / kSteps) + 0.85 * lightsAlong(r, t0, t0 + dt));
        trans *= exp(-d * dt / (1.6 * view.y));
    }
    return c;
}

float4 psBackground(Full i) : SV_Target
{
    const float U = user[0].x;
    Ray    r = eyeRay(i.uv);
    float3 at = rayAt(r, (user[0].y - r.o.z) / r.d.z);
    at        = shockSource(at);
    float2 p  = at.xy;

    // What each chip gives to the copper around it, and the warm air above it.
    float3 fed = 0;
    float  scorch = 0, heat = 0;
    float  uneven = n3(float3(p / (210 * U), 1.7));
    for (int k = 0; k < (int)user[0].z; k++) {
        float4 a = user[kChips + 3 * k], b = user[kChips + 3 * k + 1], c = user[kChips + 3 * k + 2];
        float  d = wayFrom(p, a) / U;
        if (d > 900)
            continue;
        // Surges of current, close together or far apart.
        float  x     = d / 190 + 1.9 * uneven + c.w * 7 - time * 0.55;
        float  surge = pow(0.5 + 0.5 * sin(x * kTau), 14) * (0.35 + 0.65 * sin(x * 1.7 + c.w * 9));
        float  near_ = exp(-d / 170);
        fed += b.rgb * (near_ * 0.32 + max(surge, 0) * exp(-d / 260) * b.w * 1.5);
        scorch = max(scorch, c.x * exp(-sq(d / 130)));
        heat += exp(-d / 60) * b.w;
    }
    p += U * 2.2 * min(heat, 1) * sin(p.yx / (17 * U) + float2(time * 5.1, -time * 6.3));

    // Fronts run along the copper, further on some ways than on others.
    float3 run = 0;
    for (int j = 0; j < (int)user[0].w; j++) {
        float4 a = user[kFronts + 3 * j], b = user[kFronts + 3 * j + 1];
        float  x = b.x - wayFrom(p, a);
        float  tail = abs(b.y);
        // Neither its head nor what is left of its tail gets here, whatever the ways are.
        float  most = 85 * U, ahead = b.y < 0 ? -x : x;
        [branch] if (ahead < -most - 45 * U || ahead > most + 7 * tail)
            continue;
        float  ways = n3(float3(p / (150 * U), b.w * 31));
        x += (ways - 0.5) * 170 * U;
        x = b.y < 0 ? -x : x;
        float  l = x < 0 ? exp(-sq(x / (16 * U))) : exp(-x / tail);
        l *= lerp(smoothstep(0.30, 0.66, ways), 1, b.z);
        // Hot at its head, and it cools to amber behind it.
        run += user[kFronts + 3 * j + 2].rgb * float3(1, lerp(0.60, 1, l), lerp(0.25, 1, l)) * l;
    }

    float2 q  = p / (kCell * U);
    float4 cu = copper(q, max(length(fwidth(p)) * 0.7071 / (kCell * U), 1e-4));

    // Broad beams of low light that turn slowly.
    float2 to    = float2(cos(user[1].x), sin(user[1].x));
    float  aside = dot(p, float2(-to.y, to.x)) / (430 * U);
    float  beam  = smoothstep(0.35, 0.85, n3(float3(aside + 40, time * 0.05, 2)));
    [branch] if (beam > 0)
        beam *= shadowAt(p, to) * user[1].y;

    const float3 amber = float3(1, 0.40, 0.07);
    float  side  = 0.5 + 0.9 * saturate(cu.y * dot(cu.zw, to));
    float  plate = 0.75 + 0.5 * n3(float3(p / (7 * U), 3)) * n3(float3(p / (90 * U), 8));
    float3 lamp  = lightAt(at) * 1.1;
    float3 col   = amber * (0.0004 + 0.0035 * beam * plate) + lamp * (0.03 * plate);
    col += cu.x * (amber * (0.0022 * user[1].y + 0.024 * beam * side) + lamp * (0.20 * side) + fed + run);
    col += run * 0.028 * plate;
    col *= 1 - 0.85 * scorch;
    // Darker below the stream at the top, or it could not be read.
    col *= 1 - 0.75 * smoothstep(0.17, 0.09, i.uv.y) * smoothstep(0.66, 0.50, i.uv.x);

    col += hazeAt(r, jitter(i.pos.xy)) * user[1].z;
    return float4(min(col, 1000), 1);
}
