// Wool, plaster, paper, oak and brass, and how cords hang.
//
// The kinds are those of `enum Kind` in look_quipu.cpp. All that hangs is made straight,
// once, and moved here. s.prm.x is where the numbers of its cord start in `data`:
//
//   0   how far it sways, how far it is plucked, phases of the two sways to the side
//   1   phase of the sway in depth, how far behind the beam it hangs, how far it is drawn up over the beam, its length
//   2   how far the red dye has run, how far its end has come untwisted, seed, -
//   3   two pulls that run down it: age, power, age, power
//   4   two more
//   5   its knots, two in each: place, size, place, size; seven of these
//
// A place on a cord is the way down from the middle of the beam, in units.
#define WET_BENDS
#include "wall.hlsli"

static const int kStrand = 1, kPlaster = 2, kPaper = 3, kOak = 4, kThin = 5, kWound = 6, kBead = 7, kKnot = 8,
                 kCoil = 9, kFibre = 10, kTassel = 11, kThread = 12, kWhip = 13;

static const float kR = 25;   // of a cord in its own axes

// ---------------------------------------------------------------- how it hangs

// The same as Cord::sway in look_quipu.cpp.
float2 sway(int c, float d)
{
    float4 a = data[c], b = data[c + 1];
    float  u = d / 1400;
    float  k = a.x * pow(max(u, 0), 1.35);
    float2 o = float2(k * sin(a.z - u * 1.5) + k * 0.35 * sin(a.w - u * 3),
                      k * 1.5 * sin(b.x - u) + b.y * smoothstep(0, 260, d));
    for (int i = 0; i < 4; i++) {
        float4 row = data[c + 3 + i / 2u];
        float2 q   = i % 2u ? row.zw : row.xy;
        float  tau = q.x - d / 1500;
        if (q.y != 0 && tau > 0) {
            float grip = min(d / 160, 1);
            o += q.y * grip *
                 float2(sin(tau * kTau * 1.9) * exp(-tau * 2.3), -0.8 * sin(tau * kTau * 1.5) * exp(-tau * 2));
        }
    }
    float s = min(d / 1700, 1);
    o.x += a.y * (sin(s * kTau * 0.5) + 0.4 * sin(s * kTau));
    return o;
}

// The thin cord of a subagent: prm.y is where its two rows start: where it is tied, how far
// it stands off, its length, its phase; a pull on it, how far in front it hangs.
float3 thinAt(int c, float4 a, float4 b, float R, float u)
{
    float  side = sign(a.y), away = 1 - exp(-u * 7);
    float2 root = sway(c, a.x), drift = sway(c, a.x + a.z * u) - root;
    return float3(root.x + side * (R * 0.6 + (abs(a.y) - R * 0.6) * away) + drift.x * 0.8 +
                      u * (9 * sin(a.w) + 26 * b.x),
                  a.x + a.z * u - 14 * sin(min(u * 6, 1) * kTau * 0.5) * saturate(a.z / 100),
                  root.y - R * 0.6 - b.y + drift.y);
}

// Turns a cross section in x and z so that it stands across the way from a to b.
void across(float3 a, float3 b, inout float3 q, inout float3 n)
{
    float3 t = normalize(b - a), x = normalize(cross(t, float3(0, 0, 1))), z = cross(x, t);
    q        = x * q.x + t * q.y + z * q.z;
    n        = x * n.x + t * n.y + z * n.z;
}

void bend(inout float3 p, inout float3 n, float2 uv, SolidInst s)
{
    int   k = (int)(s.kind + 0.5), c = (int)(s.prm.x + 0.5);
    float S = s.hx;

    if (k == kThread) {
        // Between two points: prm.x is where they are, with how far it hangs through.
        float4 a = data[c], b = data[c + 1];
        float  u = p.y;
        float3 m = lerp(a.xyz, b.xyz, u) + float3(0, a.w * 4 * u * (1 - u), 0);
        float3 w = lerp(a.xyz, b.xyz, u + 0.01) + float3(0, a.w * 4 * (u + 0.01) * (0.99 - u), 0);
        float3 q = float3(p.x, 0, p.z);
        across(m, w, q, n);
        p = m + q;
        return;
    }

    float4 how = data[c + 1], more = data[c + 2];
    float  slide = how.z, end = how.w;

    if (k == kThin) {
        int    r = (int)(s.prm.y + 0.5);
        float4 a = data[r], b = data[r + 1];
        if (a.x < slide || b.z <= 0) {
            p = 0;
            return;
        }
        if (uv.x > 7.5) {
            // What ties it to its cord.
            float2 o = sway(c, a.x);
            p        = float3(p.x + o.x / S, p.y + a.x / S, p.z + o.y / S);
        } else {
            bool   bead = uv.x > 3.5;
            float  u    = bead ? 1 : p.y;
            float3 at   = thinAt(c, a, b, kR * S, u), q = float3(p.x, bead ? p.y : 0, p.z) * b.z;
            across(at, thinAt(c, a, b, kR * S, u + 0.01), q, n);
            p = at / S + q;
        }
        p.y -= slide / S;
        return;
    }

    float d = s.prm.y + p.y * S;
    if (k == kStrand) {
        // Three yarns that let go of each other towards the end.
        float f = saturate((d - end) / (250 * S) + 1);
        if (f * more.y > 0) {
            float  a = d / S / (kR * 7.2) * kTau + floor(uv.x / 4) * kTau / 3;
            float2 m = float2(cos(a), sin(a)) * (kR * 0.47), q = p.xz - m;
            p.xz     = m * (1 + 3.2 * f * f * more.y) + q * (1 - 0.55 * more.y * saturate(f * 5.5 - 4.5));
        }
    } else if (k == kKnot) {
        // Loose before it is pulled tight.
        float r = length(p.xz);
        p.xz *= 1 + s.prm.w * smoothstep(kR * 0.6, kR * 1.1, r) / max(r, 1);
    } else if (k == kWound) {
        if (d < s.prm.z) {
            d    = s.prm.z;
            p.xz = 0;
        } else {
            // Over the knots.
            float base = kR * 1.02 + 2, o = base;
            for (int i = 0; i < 14; i++) {
                float4 row = data[c + 5 + i / 2u];
                float2 q   = i % 2u ? row.zw : row.xy;
                float  x   = (d - q.x) / (S * (9 + 20 * q.y));
                if (q.y > 0)
                    o = max(o, kR + (6 + 24 * q.y) * s.prm.w * exp(-x * x));
            }
            p.xz *= 1 + (o - base) / max(length(p.xz), 1);
        }
    }
    if (d > end && (k == kStrand || k == kFibre)) {
        d    = end;
        p.xz = 0;
    }
    d -= slide;
    if (d < 0) {
        d    = 0;
        p.xz = 0;
    }
    float2 o = sway(c, d);
    p        = float3(p.x + o.x / S, d / S, p.z + o.y / S);
}

// ---------------------------------------------------------------- what it is made of

// Light that falls through leaves in front of the window: soft patches that drift.
float dapple(float3 P)
{
    float2 q = P.xy + P.z * float2(-0.75, -0.5);
    float2 w = float2(sin(clock * kTau / kClockPeriod * 37) * 40, cos(clock * kTau / kClockPeriod * 51) * 26);
    float  a = n3(float3((q + w) * 0.0034, 40 + 3 * sin(clock * kTau / kClockPeriod * 5)));
    float  b = n3(float3((q - w * 1.4) * 0.0085, 47 + 3 * sin(clock * kTau / kClockPeriod * 9)));
    return smoothstep(0.25, 0.75, a * 0.68 + b * 0.32);
}

// Fibres that run slanted around a yarn.
void wool(inout Surf s, In i, float around, float along_, float slant, float seed)
{
    float  a   = i.uv.x * around + i.uv.y * slant;
    float  ply = 0.5 + 0.5 * cos(a * kTau);
    float  far = saturate(pixelSize(i) * 0.45 - 0.3);   // the finest ones go before they flicker
    float  f1  = n3(float3(cos(i.uv.x * kTau) * 7 + seed, sin(i.uv.x * kTau) * 7, i.uv.y * along_) + a * 0.7);
    float  f2  = n3(float3(a * 4.2, i.uv.y * 0.10, seed * 3.1));
    float  f3  = lerp(n3(float3(a * 9.5, i.uv.y * 0.21, seed)), 0.5, far);
    float  h   = ply + f1 * 0.35;
    float3 V   = normalize(eyePlace() - i.P);

    s.color *= 0.60 + 0.28 * f1 + 0.52 * (f2 - 0.3) + 0.42 * (f3 - 0.45);
    s.ao *= 0.5 + 0.5 * smoothstep(0.0, 0.75, ply + (f2 + f3 - 0.8) * 0.5);
    s.N = bumped(s.N, i.P, h, 1.9);
    // The down around the yarn catches light at the edge.
    float3 N  = normalize(i.N);
    float  m  = 1 - saturate(dot(N, V));
    float  up = 0.45 + 0.55 * saturate(dot(N, sunDir.xyz) + 0.35);
    s.light += (s.color * 0.75 + 0.03) * (m * m * sqrt(m) * up * 0.25) * sunColor.rgb;
    s.rough = 0.95;
}

void surface(inout Surf s, In i)
{
    int   k      = (int)(s.kind + 0.5);
    float leaves = dapple(i.P);

    if (k == kStrand || k == kKnot || k == kCoil || k == kFibre || k == kTassel) {
        float4 more = data[(int)(s.prm.x + 0.5) + 2];
        float  at   = k == kCoil ? 0 : i.L.y;
        if (more.x > 0) {
            float wet = n3(float3(i.uv.x * 6, at * 0.05, more.z)) * 60;
            s.color   = lerp(s.color, float3(0.37, 0.006, 0.010), smoothstep(0, 26, more.x - at - wet));
        }
        if (k == kFibre) {
            // Light goes around so thin a hair.
            s.rough = 0.95;
            s.color *= 1.25;
            s.N = normalize(s.N + sunDir.xyz * 1.2);
            s.light += s.color * 0.16;
        } else if (k == kTassel) {
            wool(s, i, 2, 0.12, 0.06, more.z);
        } else {
            wool(s, i, 3, 0.055, 0.021, more.z);
        }
        s.color *= 0.74 + 0.4 * leaves;
    } else if (k == kThin || k == kThread) {
        wool(s, i, 2, 0.12, 0.06, s.prm.z);
        s.color *= 0.74 + 0.4 * leaves;
    } else if (k == kWound) {
        wool(s, i, 2, 0.16, 0.10, 3);
        s.color *= 0.74 + 0.4 * leaves;
    } else if (k == kPlaster) {
        float4 b = baked0.SampleLevel(smpClamp, wallUv(i.P.xy), 0);
        float  g = n3(i.P * 0.09) * 0.5 + n3(i.P * 0.31) * 0.5;
        s.color *= b.x + 0.1 * (g - 0.5);
        s.N = bumped(normalize(s.N - float3(b.yz, 0)), i.P, g * 0.9, 1.0);
        // The window only reaches a part of the wall.
        float  wide = studio[1].x;
        float2 c    = (i.P.xy - float2(420 * wide, 60)) / float2(1750 * wide, 1050);
        float  pool = exp(-dot(c, c) * 1.35);
        float  left = smoothstep(-1750 * wide, -350 * wide, i.P.x);
        s.color *= (0.035 + 1.0 * pool * left) * (0.36 + 0.84 * leaves);
        s.rough = 0.95;
    } else if (k == kPaper) {
        // Rag paper with a weave pressed into it.
        float2 p     = i.L.xy;
        float  weave = 0.5 + (0.25 * sin(p.x * 1.9) + 0.25 * sin(p.y * 1.9)) * saturate(1.6 - pixelSize(i));
        float  f = n3(float3(p * 0.05, s.prm.z)), g = n3(float3(p.x * 0.6, p.y * 0.06, s.prm.z + 4));
        s.color *= 0.86 + 0.18 * f + 0.07 * (g - 0.5) + 0.035 * (weave - 0.5);
        float2 e = s.prm.xy - abs(p);
        s.color *= 0.8 + 0.2 * smoothstep(0, 12, min(e.x, e.y) + f * 7);
        s.color *= 0.86 + 0.2 * leaves;
        s.rough = 0.9;
    } else if (k == kOak) {
        float3 p = i.L;
        float  a = atan2(p.z, p.x);
        float  g = fbm(float3(cos(a) * 3.0, sin(a) * 3.0, p.y * 0.0035));
        float  r = n3(float3(cos(a) * 26, sin(a) * 26, p.y * 0.012));
        s.color *= 0.45 + 0.75 * g + 0.45 * (r - 0.5);
        s.N     = bumped(s.N, i.P, g * 9 + r * 2.2, 1.2);
        s.rough = 0.62 + 0.25 * r;
        s.color *= 0.5 + 0.5 * smoothstep(-1500 * studio[1].x, -500 * studio[1].x, i.P.x);
    } else if (k == kBead) {
        s.color *= 0.75 + 0.5 * fbm(i.L * float3(0.03, 0.3, 0.03));
    }
}
