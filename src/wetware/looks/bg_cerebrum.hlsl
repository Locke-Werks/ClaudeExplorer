// The brain, its projector and the room. look_cerebrum.cpp has the same shape in C++
// for everything that sits on it, and fills `user`:
//
//   0       the brain: place, size, in pixels
//   1       its yaw and pitch, how torn the picture is, seed of the tear
//   2       height of the floor, light of the projection, regions, ripples
//   3       place of the slice, its strength, unit (1 for a picture 2940 wide), cone
//   4, 5    bolts inside: place in the brain, power
//   6, 7    landings: place in the brain, age in seconds, below 0 for none
//   8+4i    a region: seed x and y, radius, share of its context in use
//   9+4i      color, energy
//   10+4i     how far light from the seed has come, light on that front, border drawn,
//             border crumbled
//   11+4i     red from the border inward (above 1.2 a swell runs on it), green sweeping
//             back, charge, flash
//   72+i/4  the light that each call of region i may add
//   76+i/4  1 when the border of region i is dashed
//   80+j    light in the folds: x, y, region + 32 * kind + 0.9 * strength, age. Kind 0 is
//           a call, 2 a subagent that sinks in, 3 a call of a subagent, 4 light that
//           gathers for a subagent that leaves
//   120     how strong the two landings are, level of what messages light
//   121+i/4  the level of region i
//
// The levels are for "dim what is quiet": how much brighter light has to be here, to
// come out right when the whole picture is dimmed after this. 1 without dimming.
// Ceilings know nothing of them: beside the light of the brain goes `more`, what the
// levels add to it, and takes part in all that is done to it. It is 0 without dimming.
#include "common.hlsli"

static const float3 kGreen    = float3(0.05, 1.0, 0.30);
static const float3 kRed      = float3(1, 0.035, 0.03);
static const int    kRegions  = 8;
static const int    kShares   = 72;
static const int    kDashes   = 76;
static const int    kRipples  = 80;
static const int    kStrength = 120;
static const int    kLevels   = 121;

float sq(float x) { return x * x; }
float h1(float n) { return frac(sin(n * 12.9898 + 4.1) * 43758.5453); }

// ---------------------------------------------------------------- the shape

float smin(float a, float b, float k)
{
    float h = saturate(0.5 + 0.5 * (b - a) / k);
    return lerp(b, a, h) - k * h * (1 - h);
}

float ellipsoid(float3 p, float3 r)
{
    float a = length(p / r), b = length(p / (r * r));
    return a * (a - 1) / max(b, 1e-4);
}

// x is the distance, y is 0 for the cortex, 1 for the cerebellum and 2 for the stem.
float2 shape(float3 p)
{
    float3 q = float3(p.xy, abs(p.z));
    float  c = ellipsoid(q - float3(-0.42, -0.13, 0.19), float3(0.54, 0.50, 0.29));
    c        = smin(c, ellipsoid(q - float3(0.10, -0.20, 0.20), float3(0.63, 0.51, 0.32)), 0.20);
    c        = smin(c, ellipsoid(q - float3(0.58, 0.02, 0.17), float3(0.39, 0.37, 0.26)), 0.20);
    float3 m = q - float3(-0.07, 0.31, 0.27);
    m.y += 0.20 * m.x;
    c = smin(c, ellipsoid(m, float3(0.52, 0.195, 0.23)), 0.022);

    float b = ellipsoid(q - float3(0.56, 0.47, 0.15), float3(0.31, 0.19, 0.25));

    float3 s0 = float3(0.16, 0.30, 0), s1 = float3(0.36, 0.90, 0) - s0;
    float  h  = saturate(dot(p - s0, s1) / dot(s1, s1));
    float  s  = length(p - s0 - s1 * h) - (lerp(0.125, 0.058, h) + 0.035 * exp(-sq((h - 0.24) * 7)));

    float2 r = float2(c, 0);
    if (b < r.x)
        r = float2(b, 1);
    if (s < r.x)
        r = float2(s, 2);
    return r;
}

// One of the waves that make the folds: they have one length and run in every
// direction. The zero line of their sum wanders like a sulcus.
float3 waveOf(int i)
{
    float z = 1 - 2 * (i + 0.5) / 16, a = i * 2.39996, r = sqrt(1 - z * z);
    return float3(r * cos(a), r * sin(a), z) * (31 * (0.88 + 0.24 * frac(i * 0.618)));
}

// 1 in the depth of a fold, 0 on its crest.
float groove(float3 p, float part)
{
    if (part > 1.5)
        return 0;
    if (part > 0.5)
        return 0.55 * sq(0.5 + 0.5 * cos((p.y + 1.05 * sq(p.x - 0.56)) * 150));
    p.z = abs(p.z);
    p += 0.035 * sin(p.yzx * 8 + 1);
    float s = 0;
    [unroll] for (int i = 0; i < 16; i++)
        s += cos(dot(p, waveOf(i)) + i * i * 1.7);
    s *= 0.3536;
    return exp(-s * s * 9);
}

// The same with its slope in xyz, from one pass over the waves.
float4 grooveSlope(float3 p, float part)
{
    if (part > 1.5)
        return 0;
    if (part > 0.5) {
        float a = (p.y + 1.05 * sq(p.x - 0.56)) * 150, c = 0.5 + 0.5 * cos(a);
        return float4(float3(2.1 * (p.x - 0.56), 1, 0) * (-0.55 * c * sin(a) * 150), 0.55 * c * c);
    }
    float  side = p.z < 0 ? -1 : 1;
    p.z         = abs(p.z);
    float3 b = p.yzx * 8 + 1, q = p + 0.035 * sin(b), slope = 0;
    float  s = 0;
    [unroll] for (int i = 0; i < 16; i++) {
        float sn, cs;
        sincos(dot(q, waveOf(i)) + i * i * 1.7, sn, cs);
        s += cs;
        slope -= sn * waveOf(i);
    }
    s *= 0.3536;
    slope *= 0.3536;
    slope += (slope * 0.28 * cos(b)).zxy;
    slope.z *= side;
    float g = exp(-s * s * 9);
    return float4(slope * (-18 * s * g), g);
}

// Steady light bends towards a ceiling below white. Only impacts may pass it.
float3 calm(float3 c, float top)
{
    float m = max(c.r, max(c.g, c.b));
    return c / sqrt(1 + sq(m / top));
}
float3 calm(float3 c, float top, inout float3 more)
{
    float m = max(c.r, max(c.g, c.b)), by = sqrt(1 + sq(m / top));
    more /= by;
    return c / by;
}

// From the room into the brain and back.
float3 intoBrain(float3 v)
{
    float cy = cos(user[1].x), sy = sin(user[1].x), cp = cos(user[1].y), sp = sin(user[1].y);
    v        = float3(v.x, v.y * cp + v.z * sp, v.z * cp - v.y * sp);
    return float3(v.x * cy - v.z * sy, v.y, v.x * sy + v.z * cy);
}
float3 outOfBrain(float3 v)
{
    float cy = cos(user[1].x), sy = sin(user[1].x), cp = cos(user[1].y), sp = sin(user[1].y);
    v        = float3(v.x * cy + v.z * sy, v.y, v.z * cy - v.x * sy);
    return float3(v.x, v.y * cp - v.z * sp, v.y * sp + v.z * cp);
}

// From green to red through dark: halfway between the two would read as amber.
float3 colorOf(int k, float red)
{
    return red > 0.5 ? kRed * (0.12 + 0.88 * (2 * red - 1)) : user[kRegions + 4 * k + 1].rgb * (1 - 1.76 * red);
}
float redOf(int k) { return saturate(user[kRegions + 4 * k + 3].x) * saturate(1 - user[kRegions + 4 * k + 3].y); }
float levelOf(uint k) { return user[kLevels + k / 4][k % 4]; }

// ----------------------------------------------------------------- the room

// The light on the floor is the brain's and turns with it: every region throws its
// color to its side.
float3 floorAt(Ray r)
{
    if (r.d.y <= 1e-3)
        return 0;
    float  glow = user[2].y, S = user[0].w;
    float  t    = (user[2].x - r.o.y) / r.d.y;
    float3 p    = rayAt(r, t);
    float2 v    = (p.xz - user[0].xz) / S;
    float  d    = length(v);
    if (d >= 9)
        return 0;

    float  far = exp(-t / (5200 * user[3].z)) * exp(-d * 0.55);
    float  ang = atan2(v.y, v.x) * 24 / kTau, ring = d * 2.4;
    float  l1  = saturate(1.3 - abs(frac(ring + 0.5) - 0.5) / max(fwidth(ring), 1e-4));
    float  l2  = saturate(1.3 - abs(frac(ang + 0.5) - 0.5) / max(min(fwidth(ang), 0.5), 1e-4));
    float3 col = kGreen * ((l1 + 0.5 * l2 * smoothstep(0.35, 0.8, d)) * 0.05 * far * (0.5 + 0.5 * glow));

    // No pool of light reaches further than this.
    [branch] if (d < 3.4) {
        float  cy = cos(user[1].x), sy = sin(user[1].x);
        float3 pool = kGreen * (0.05 * exp(-d * d * 1.1) * glow);
        [loop] for (int k = 0; k < (int)user[2].z; k++) {
            float4 a = user[kRegions + 4 * k], s = user[kRegions + 4 * k + 3];
            float2 c = float2(a.x * cy - 0.35 * sy, -a.x * sy - 0.35 * cy) * 1.25;
            pool += colorOf(k, redOf(k)) * (user[kRegions + 4 * k + 1].w *
                    saturate(user[kRegions + 4 * k + 2].x) * 0.075 * (s.x > 0 ? 0.45 : 1) *
                    exp(-dot(v - c, v - c) * 3.2) * (1 + 0.8 * s.w) * levelOf(k));
        }
        col += pool * (0.45 + 0.9 * n3(float3(p.xz / (210 * user[3].z), 2)));
    }

    // The projector.
    return col + kGreen * (glow * (0.36 * exp(-sq((d - 0.17) * 60)) + 0.18 * exp(-sq((d - 0.27) * 80)) +
                                   0.28 * exp(-d * d * 46)));
}

// Ribs that catch the light of the brain.
float3 wallAt(Ray r)
{
    float unit = user[3].z;
    if (r.d.z <= 0.05)
        return 0;
    float3 p = rayAt(r, (3000 * unit - r.o.z) / r.d.z);
    if (p.y >= user[2].x)
        return 0;
    float  c    = abs(frac(p.x / (620 * unit)) - 0.5) * 2;
    float  side = smoothstep(0.80, 0.90, c) * (1 - 0.8 * smoothstep(0.93, 0.99, c));
    float2 v    = (p.xy - user[0].xy * 1.5) / (1900 * unit);
    return kGreen * float3(1.6, 1, 1.15) * (exp(-dot(v, v)) * (0.0035 + 0.017 * side) *
           (0.6 + 0.6 * n3(float3(p.xy / (300 * unit), 7))) * user[2].y);
}

// Long wisps folded over each other, with dark lanes between them, lit by the
// sessions. A landing pushes them aside. `thick` is how much of it there is.
float3 airAt(Ray r, float off, out float thick)
{
    float  unit = user[3].z;
    float3 h    = 0, at[2];
    at[0] = user[0].xyz + outOfBrain(user[6].xyz) * user[0].w;
    at[1] = user[0].xyz + outOfBrain(user[7].xyz) * user[0].w;
    thick = 0;
    [loop] for (int s = 0; s < 3; s++) {
        float  z    = (-900 + 1050 * (s + 0.4 * off)) * unit, push = 0;
        float3 q    = rayAt(r, (z - r.o.z) / r.d.z);
        [unroll] for (int y = 0; y < 2; y++) {
            float age = user[6 + y].w;
            [branch] if (age >= 0) {
                float2 u = q.xy - at[y].xy;
                float  l = max(length(u), 1), x = (l / unit - 2700 * (1 - exp(-age * 0.8))) / 300;
                float  k = user[kStrength][y] * exp(-x * x - age * 0.9);
                q.xy -= u / l * (330 * unit * k);
                push += k;
            }
        }
        // Where there is nothing, the finer noise is not looked at: about half of it.
        float3 m = q / (float3(980, 430, 800) * unit) + float3(0.140, -0.040, 0.05) * time + s * 3.7;
        float  a = n3(m);
        [branch] if (a <= 0.28)
            continue;
        float lane = n3(m * 1.7 + float3(9, 2, 5) - time * 0.05);
        [branch] if (lane <= 0.30)
            continue;
        float3 w = m * 2.4 + float3(1.9 * a, 2.6 * lane, 0) + float3(0.03, -0.13, 0.07) * time;
        float  ridge = 1 - abs(2 * n3(w) - 1), fine = n3(w * 3.1 + ridge);
        float  d     = (a * 1.5 - 0.42) *
                  (ridge * ridge * ridge * (0.35 + 1.1 * fine) + 0.10 * fine) *
                  smoothstep(0.30, 0.62, lane) * 4.2 * (1 + 1.6 * push);
        thick += d * 0.33;

        float3 l = 0;
        [loop] for (int k = 0; k < min(nLights, 9); k++) {
            float3 v = q - lat[k].xyz;
            l += lcol[k].rgb / (1 + 6 * dot(v, v) / sq(max(lat[k].w, 1)));
        }
        h += l * d;
    }
    return h * 1.03;
}

// Each shaft has the color of the region it comes from, and they turn with it.
float3 shaftsAt(float2 px, float thick)
{
    float2 v = (px - user[0].xy) / user[0].w;
    float  d = length(v);
    if (d <= 0.55 || d >= 4)
        return 0;
    float2 a  = v / d;
    float  cy = cos(user[1].x), sy = sin(user[1].x);

    float2 t1, t2;
    sincos(time * 0.066, t1.x, t1.y);
    sincos(time * 0.082 + 1, t2.x, t2.y);
    float b1   = n3(float3(float2(a.x * t1.y + a.y * t1.x, a.y * t1.y - a.x * t1.x) * 4.2, time * 0.05));
    float b2   = n3(float3(float2(a.x * t2.y + a.y * t2.x, a.y * t2.y - a.x * t2.x) * 13, time * 0.08 + 5));
    float beam = pow(saturate(b1 * 1.25 - 0.18), 4) * 1.6 +
                 pow(saturate(b1 * 0.5 + b2 * 0.85 - 0.30), 4) * 2.2;
    [branch] if (beam < 0.002)
        return 0;

    float3 c   = kGreen * 0.02;
    float  sum = 0.05;
    [loop] for (int k = 0; k < (int)user[2].z; k++) {
        float4 seed = user[kRegions + 4 * k];
        float2 w    = float2(seed.x * cy - 0.35 * sy, seed.y);
        float  red  = redOf(k), l = length(w);
        float  near = exp(9 * (dot(a, w / max(l, 0.05)) - 1)) * saturate(l * 3) * (1 + 5 * red);
        sum += near;
        c += colorOf(k, red) * (user[kRegions + 4 * k + 1].w *
             saturate(user[kRegions + 4 * k + 2].x) * (0.75 + 0.45 * user[kRegions + 4 * k + 3].w) * near *
             levelOf(k));
    }
    return c * (user[2].y / sum * beam * smoothstep(0.55, 0.95, d) * exp(-max(d - 0.85, 0) * 1.5) *
                (0.35 + 2.6 * thick) * 0.15);
}

// The cone of the projector, marched through its own depth. The dust in it is uneven
// around the axis, so rays stand in it.
float3 coneAt(Ray r, float off)
{
    const int steps = 5;
    float3 at    = user[0].xyz;
    float  S     = user[0].w, floorY = user[2].x;
    float3 mid   = rayAt(r, (at.z - r.o.z) / r.d.z);
    float  up0   = (floorY - mid.y) / S;
    float  w0    = 0.12 + max(up0, 0) * 0.62;
    float  ax    = (mid.x - at.x) / S;
    if (up0 <= -0.05 || up0 >= 1.75 || abs(ax) >= w0 * 1.1)
        return 0;

    float sum = 0;
    [loop] for (int s = 0; s < steps; s++) {
        float  z  = ((s + off) / steps * 2 - 1) * w0;
        float3 q  = (rayAt(r, (at.z + z * S - r.o.z) / r.d.z) - float3(at.x, floorY, at.z)) / S;
        float  up = -q.y, w = 0.12 + up * 0.62, d = length(q.xz) / w;
        [branch] if (up < 0 || d > 1)
            continue;
        // Around the axis without an angle: the same turn as a rotation.
        float2 sc;
        sincos(time * 0.22, sc.x, sc.y);
        float2 an    = q.xz / max(length(q.xz), 1e-4);
        an           = float2(an.x * sc.y - an.y * sc.x, an.y * sc.y + an.x * sc.x);
        float  ray   = n3(float3(an * 5, d * 2.2 + time * 0.11));
        float  smoke = n3(float3(q.x * 5, q.y * 4 - time * 0.45, q.z * 5));
        sum += (0.12 + 2.6 * ray * ray * ray) * (0.35 + 1.1 * smoke) *
               (smoothstep(1, 0.72, d) * 0.6 + 1.5 * exp(-sq((d - 0.93) * 16))) * exp(-up * 1.25) *
               (0.16 / w + 0.35) * w0 * 5 / steps;
    }
    return kGreen * (sum * 0.15 * user[3].w * smoothstep(1.75, 1.0, up0) *
                     smoothstep(1.1, 0.95, abs(ax) / w0));
}

// --------------------------------------------------------------- the cortex

struct Surface {
    float3 p;
    float2 w;          // where it belongs, for the borders
    float  g, crest;   // depth of a fold, and the opposite
    float  light;      // how the relief takes light
    float  scan;
};

// Nothing of a ripple lies further out than this.
float farthest(float4 q)
{
    uint kind = (uint)q.z / 32;
    if (kind == 4)
        return 0.62;
    if (kind == 2)
        return min(0.62, 0.93 - 0.90 * exp(-q.w * 2.1));
    return max(0.13, (kind == 3 ? 0.404 : 0.77) * (1 - exp(-q.w * 5.5)) + 0.02);
}

// Light that runs in the folds from one place: far in a few directions, short in the
// others, never as a ring. It bleeds into the neighbors. `spark` may pass every ceiling.
float3 rippleAt(Surface s, float4 q, int own, inout float3 spark)
{
    float2 u    = s.w - q.xy;
    float  x0   = length(u), age = q.w;
    uint   code = (uint)q.z, kind = code / 32, home = code % 32;
    bool   call = kind == 0 || kind == 3;
    float3 light = 0;

    float grown = 1 - exp(-age * (call ? 5.5 : 2.1));

    float amp   = frac(q.z) / 0.9 * (home == (uint)own ? 1 : 0.55);
    float share = user[kShares + home / 4][home % 4];
    float x     = x0 + 0.05 * s.crest, vein = s.g * s.g;
    float an = atan2(u.y, u.x), k = q.x * 91 + q.y * 57;
    float br = pow(0.5 + 0.5 * sin(an * 3 + k + 1.6 * sin(x0 * 17 + k)), 3) +
               0.7 * pow(0.5 + 0.5 * sin(an * 5 + k * 2.3 - 1.3 * sin(x0 * 23)), 4);
    float reach = 0.22 + 0.95 * br;

    if (call) {
        float at   = (kind == 3 ? 0.22 : 0.42) * reach * grown;
        float fill = smoothstep(at + 0.012, at - 0.03, x), cool = exp(-age * 2.3);
        float hot  = exp(-sq((x - at) * 26)) * exp(-age * 3.2);
        spark += float3(1, 0.86, 0.55) * (amp * (exp(-x0 * x0 * 9000) * 1.4 + 1.3 * vein * vein * exp(-x0 * x0 * 240)) *
                                          (kind == 3 ? 0.6 : 1) * exp(-age * 18));
        light = lerp(float3(0.85, 0.20, 0.02), float3(1, 0.62, 0.16), cool) *
                (amp * (kind == 3 ? 0.65 : 1.25) * lerp(share, 1, 0.3) *
                 (fill * vein * (0.95 * cool + 0.7 * hot) + 0.05 * fill * cool));
    } else if (kind == 2) {
        float at = 0.52 * (0.35 + 0.75 * reach) * grown;
        light = float3(0.38, 1, 0.55) *
                (amp * smoothstep(at + 0.02, at - 0.16, x) * (0.05 + 1.5 * vein) * exp(-age * 1.5) * 1.1);
    } else {
        float at = 0.36 * (0.4 + 0.7 * reach) * (1 - smoothstep(0, 0.34, age));
        light = float3(0.38, 1, 0.55) *
                (amp * vein * 1.3 * (exp(-sq((x - at) * 12)) + 0.3 * smoothstep(at + 0.1, at, x)) *
                 smoothstep(0, 0.10, age) * saturate((0.42 - age) * 12));
    }
    return light;
}

// What the session that owns this place adds. `bleed` is what its neighbors throw over
// the border, `redNear` how red they are, `waits` how much of the place is red. `next` is
// the region on the other side of the nearest seam.
float3 regionAt(Surface s, int own, int next, float e1, float e2, float3 base, float3 bleed,
                float3 bleedMore, float redNear, inout float3 spark, inout float3 sparkMore,
                out float3 more, out float waits)
{
    float4 a = user[kRegions + 4 * own], b = user[kRegions + 4 * own + 1];
    float4 f = user[kRegions + 4 * own + 2], c = user[kRegions + 4 * own + 3];
    uint   row = (uint)own / 4, col = (uint)own % 4;
    float  share = user[kShares + row][col], dashed = user[kDashes + row][col];
    float3 p     = s.p;
    float2 v     = s.w - a.xy;
    float  R = max(a.z, 0.01), ds = length(v) / R, vein = s.g * s.g;

    float inside = smoothstep(0.004, -0.012, e1);
    float edge   = min(-e1, e2 - e1) / (2 * R), deep = saturate(edge / R * 2);
    // On a seam the levels of both sides meet halfway.
    float up = lerp(levelOf(own) - 1, levelOf(next) - 1, 0.5 * smoothstep(0.006, 0, (e2 - e1) / (2 * R)));

    // When light from the seed gets here: first along the depth of the folds, the
    // crests catch fire later.
    float wob  = sin(p.x * 11 + p.y * 7 + own * 2) * 0.5 + sin(p.y * 17 - p.x * 9) * 0.5;
    float when = ds * (1 + 0.22 * wob) + 0.42 * s.crest;
    float lit  = smoothstep(0, 0.10, f.x - when);

    float  creep = c.x * 1.25 - deep - 0.10 * s.crest;
    float  red   = c.x > 0 ? smoothstep(0.0, 0.14, creep) * smoothstep(0, 0.12, when - c.y) : 0;
    float3 rc    = colorOf(own, red);
    waits        = max(red * inside, redNear * 0.9 * (1 - inside * step(1e-4, c.x)) * vein);

    // The border: drawn from the top to both sides, crumbled grain by grain, dashed
    // while the session only waits for its background work.
    float side  = atan2(v.x, -v.y), drawn = smoothstep(0, 0.03, f.z - abs(side) / 3.14159265);
    float line_ = exp(-edge * edge * 26000) * step(-0.004, -e1) * drawn;
    [branch] if (f.w > 0)
        line_ *= step(f.w, n3(p * 60) * 0.98 + 0.01);
    line_ *= lerp(1, step(0.45, frac(side / kTau * 22 + time * 0.10)), dashed);

    // Filled from below as far as its context is in use.
    float level = a.y + R * (1 - 2 * a.w) + 0.012 * sin(s.w.x * 24 + time * 1.3);
    float full_ = smoothstep(-0.006, 0.006, s.w.y - level), top = exp(-sq((s.w.y - level) * 150));

    base *= 1 - 0.92 * max(inside * lit, line_);
    float3 others = base * (1 - inside);   // tissue that is not the region's
    float power = b.w * (1 + 0.40 * c.w) *
                  lerp(1, 0.20 + 1.05 * exp(-deep * 5.5) + 0.85 * exp(-ds * ds * 22), red);
    base += rc * (inside * lit * power * (s.light * lerp(0.20, 0.62, full_) + top * 0.35));
    base += rc * (line_ * (0.55 + c.w) * (0.45 + 0.55 * b.w));

    // Work: packets of light that run in the folds, in uneven bursts.
    float folds = vein * (0.60 + 0.55 * s.scan), works = inside * lit * folds * saturate(b.w * 1.5 - 0.55);
    [branch] if (works > 0.002) {
        float phi   = ds * 2.4 + 0.9 * sin(p.x * 9 + own * 2.1) + 0.9 * sin(p.y * 11 + p.x * 5);
        float run   = 0.5 + 0.5 * sin(phi * 3.6 - time * 4.6 + own);
        float run2  = 0.5 + 0.5 * sin(phi * 2.3 - time * 3.1 + own * 3 + 2);
        float burst = 0.25 + 1.5 * sq(n3(float3(phi * 0.7 - time * 0.9, own * 7.3, time * 0.35)));
        base += (rc * 1.1 + 0.07) * (works * (pow(run, 9) * 1.5 + pow(run2, 14)) * burst * 1.5 * lerp(share, 1, 0.35));
    }
    // Waiting: red in the folds, and a swell that runs from the border inward.
    if (red > 0) {
        base += float3(1, 0.05, 0.04) * (inside * red * folds * (0.16 + 0.30 * exp(-ds * ds * 9)));
        if (c.x > 1.2)
            base += float3(1, 0.07, 0.05) * (inside * red * (0.10 + 1.5 * folds) * saturate((2.2 - c.x) * 4) *
                                             exp(-sq(((c.x - 1.2) * 1.15 - deep - 0.06 * s.crest) * 6.5)));
    }
    more = (base - others) * up;
    base = calm(base, 0.44, more) + bleed * (folds * 0.75);
    more += bleedMore * (folds * 0.75);
    float3 before = base;

    // Charge: the same folds, drawn inward and brighter towards the middle.
    if (c.z > 0)
        base += float3(0.35, 1, 0.5) * (inside * (0.06 + 1.5 * folds) * c.z * (0.35 + 0.8 * exp(-ds * ds * 5)) *
                                        pow(0.5 + 0.5 * sin(when * 10 + time * 11), 3));
    base += (rc * 1.2 + 0.12) * (inside * exp(-sq((f.x - when) * 7)) * f.y * (0.04 + 1.6 * folds));
    // The front lies where the red is complete: on what is still green it would be orange.
    if (c.x > 0 && c.x < 1)
        base += float3(1, 0.07, 0.05) * (inside * red * exp(-sq((creep - 0.19) * 12)) * (0.6 + 1.4 * folds));
    // The green that comes back lies behind the red, never on it.
    if (c.y > 0)
        base += float3(0.35, 1, 0.5) * (inside * exp(-sq((when - c.y) * 7)) * saturate(2.1 - c.y) *
                                        (0.18 + 1.5 * folds) * sq(1 - red));
    more += (base - before) * up;

    float3 lights = 0, sparks = 0, lightsMore = 0, sparksMore = 0;
    [loop] for (int n = 0; n < (int)user[2].w; n++) {
        float4 q = user[kRipples + n];
        [branch] if (length(s.w - q.xy) < farthest(q)) {
            float3 l0 = lights, s0 = sparks;
            float  its = levelOf((uint)q.z % 32) - 1;   // also where it runs into a neighbor
            lights += rippleAt(s, q, own, sparks);
            lightsMore += (lights - l0) * its;
            sparksMore += (sparks - s0) * its;
        }
    }
    // Many calls at once stay gold instead of adding up to white.
    spark += calm(sparks, 1.5, sparksMore) * inside;
    sparkMore += sparksMore * inside;
    base += calm(lights, 1.3, lightsMore) * inside;
    more += lightsMore * inside;
    return base;
}

// Which session owns a place: the smallest distance to a seed, less its radius. And what
// the light of all of them does to the folds around them.
int ownerOf(float2 w, out int next, out float e1, out float e2, out float3 bleed, out float3 bleedMore,
            out float redNear)
{
    int own = -1;
    next    = 0;
    e1 = e2 = 1e3;
    bleed = bleedMore = 0;
    redNear = 0;
    [loop] for (int m = 0; m < (int)user[2].z; m++) {
        float4 a = user[kRegions + 4 * m];
        float2 v = w - a.xy;
        float  e = dot(v, v) - a.z * a.z;
        [branch] if (e < 0.25) {
            float red = redOf(m), near = exp(-max(e, 0) * 26);
            float3 before = bleed;
            bleed += (colorOf(m, red) * (user[kRegions + 4 * m + 3].w * 0.9) + kRed * (red * 0.40)) * near;
            bleedMore += (bleed - before) * (levelOf(m) - 1);
            redNear = max(redNear, red * near);
        }
        if (e < e1) {
            e2   = e1;
            e1   = e;
            next = max(own, 0);
            own  = m;
        } else if (e < e2) {
            e2   = e;
            next = m;
        }
    }
    return own;
}

// The brain where a ray meets it: `d` runs through it from t to t1.
float3 cortexAt(float3 o, float3 d, float t, float t1, float2 onBrain, out float part)
{
    Surface s;
    s.p       = o + d * t;
    part      = shape(s.p).y;
    float4 gs = grooveSlope(s.p, part);
    s.g       = gs.w;
    s.crest   = 1 - s.g;
    s.w       = s.p.xy + 0.028 * sin(s.p.yx * 13 + float2(0, 2)) + 0.012 * sin(s.p.yx * 31);

    float3 p = s.p, n = 0;
    [unroll] for (int j = 0; j < 4; j++) {
        float3 e = 0.5773 * (2 * float3(((j + 3) >> 1) & 1, (j >> 1) & 1, j & 1) - 1);
        n += e * shape(p + e * 0.004).x;
    }
    n = normalize(n / (0.004 * 1.33333) + 0.028 * gs.xyz);

    // How far a landing has come here, and the swell of the surface under it.
    float ragged = 0.05 * sin(p.x * 13 + p.y * 9) + 0.04 * sin(p.y * 23 - p.x * 15);
    [unroll] for (int y0 = 0; y0 < 2; y0++) {
        float4 l = user[6 + y0];
        [branch] if (l.w >= 0) {
            float3 u = p - l.xyz;
            float  x = length(u), k = x - 2.3 * (1 - exp(-l.w * 1.25)) + ragged;
            n = normalize(n - u / max(x, 0.02) * (k * 26 * exp(-k * k * 130 - l.w * 1.1) * user[kStrength][y0]));
        }
    }

    float rim   = pow(1 - saturate(-dot(n, d)), 2.6);
    float dif   = saturate(dot(n, intoBrain(normalize(float3(-0.45, -0.75, -0.55)))));
    float lines = (p.y + 0.10 * p.z - 0.030 * s.g) * 84 - time * 0.55, lw = fwidth(lines);
    s.scan      = saturate(1.2 - abs(frac(lines) - 0.5) / max(lw, 1e-3)) * saturate(1.6 - lw * 2);
    s.light     = 0.025 + dif * s.crest * (0.34 + 0.75 * s.scan) + rim * 0.35 + s.scan * 0.14 * s.crest;

    float3 base = kGreen * (0.004 + dif * s.crest * (0.018 + 0.085 * s.scan) +
                            0.20 * rim * (0.25 + 0.75 * s.crest) + 0.022 * s.scan * s.crest);

    float  e1, e2, redNear, waits = 0;
    float3 bleed, bleedMore, more = 0, spark = 0, sparkMore = 0;
    int    next, own = ownerOf(s.w, next, e1, e2, bleed, bleedMore, redNear);
    if (own >= 0 && part < 1.5) {
        base = regionAt(s, own, next, e1, e2, base, bleed, bleedMore, redNear, spark, sparkMore, more, waits);
    } else {
        base = calm(base, 0.44) + bleed * (s.g * s.g * 0.5);
        more = bleedMore * (s.g * s.g * 0.5);
    }

    // The slice that travels through: its trace on the surface, and the cut inside.
    const float3 sn  = float3(0.76, 0.12, 0.64);
    float        cut = dot(p, sn) - user[3].x;
    base += kGreen * (user[3].y * (0.42 * exp(-sq(cut * 130)) + 0.16 * exp(-abs(cut) * 16) * (0.4 + s.crest)));
    float tc = (user[3].x - dot(o, sn)) / dot(d, sn);
    [branch] if (tc > t && tc < t1) {
        float in2 = shape(o + d * tc).x;
        if (in2 < 0)
            base += kGreen * (user[3].y * (0.08 * exp(-sq((in2 + 0.045) * 60)) + 0.22 * exp(-sq(in2 * 90)) + 0.03));
    }

    // Bolts light the tissue they pass.
    float3 before = base;
    [unroll] for (int z = 4; z < 6; z++) {
        [branch] if (user[z].w > 0) {
            float3 c = user[z].xyz - o, x = c - d * dot(c, d), y = p - user[z].xyz;
            float  q = dot(x, x);
            base += float3(0.28, 1, 0.45) *
                    (user[z].w * ((0.02 + 1.25 * s.g * s.g + 0.3 * rim) * (exp(-q * 34) * 0.95 + exp(-q * 7) * 0.26) +
                                  exp(-dot(y, y) * 12) * dif * s.crest * 0.35));
        }
    }

    // A landing runs over the whole brain, steep in front and long behind.
    float open = 0;
    [unroll] for (int y2 = 0; y2 < 2; y2++) {
        float4 l = user[6 + y2];
        [branch] if (l.w >= 0) {
            float3 u = p - l.xyz;
            float  k = length(u) + 0.10 * s.crest + ragged - 2.3 * (1 - exp(-l.w * 1.25));
            float  front = exp(-sq(k * (k > 0 ? 22 : 8))) * 1.05 +
                          0.32 * smoothstep(0, -0.45, k) * smoothstep(-1.1, -0.3, k);
            base += float3(0.26, 1, 0.45) * (user[kStrength][y2] * front * (0.05 + 1.5 * s.g * s.g + 0.5 * rim) *
                                             exp(-l.w * 1.25) * smoothstep(0, 0.22, l.w));
            open += user[kStrength][y2] * exp(-sq(l.w * 7) - dot(u, u) * 9);
        }
    }
    more += (base - before) * (user[kStrength].z - 1);

    // Green light that falls on a waiting region turns red, or it would read as amber.
    // On the way it goes through dark.
    if (waits > 0) {
        base *= 1 - 2.6 * waits * (1 - waits);
        more *= 1 - 2.6 * waits * (1 - waits);
        float m1 = max(base.r, base.g * 0.55), by = sqrt(1 + sq(m1 / 0.62));
        float m2 = max(more.r, more.g * 0.55) / by;
        m1 /= by;
        base = lerp(base, float3(m1, m1 * 0.06 + base.b * 0.05, m1 * 0.05), waits);
        more = lerp(more, float3(m2, m2 * 0.06 + more.b * 0.05, m2 * 0.05), waits);
    }
    // The ceiling opens around a landing for a blink and closes again.
    base = calm(base, 0.53 + 0.25 * open, more) + spark;
    more += sparkMore;

    float roll = exp(-sq((frac(time * 0.085) * 2.8 - 1.3 - onBrain.y) * 7));
    return (base + more) * (user[2].y * (1 + 0.55 * roll));
}

float4 psBackground(Full i) : SV_Target
{
    Ray          r    = eyeRay(i.uv);
    const Ray    room = r;
    const float2 px   = (i.uv - 0.5) * view;
    const float  off  = jitter(i.pos.xy);
    const float  S    = user[0].w;

    // ---- the brain. A torn projection shifts whole bands of it.
    float tear = user[1].z;
    if (tear > 0) {
        float band = floor(px.y / (22 * user[3].z)), k = h1(band + user[1].w);
        if (k > 0.45)
            r = eyeRay(i.uv + float2((h1(band * 3.1 + user[1].w) - 0.5) * 300 * user[3].z * tear / view.x, 0));
    }
    float3 o = intoBrain((r.o - user[0].xyz) / S), d = intoBrain(r.d);

    // Nothing of it lies outside this ellipsoid.
    float3 er = float3(1.16, 0.95, 0.66), eo = (o - float3(0.02, 0.10, 0)) / er, ed = d / er;
    float  qa = dot(ed, ed), qb = dot(eo, ed), disc = qb * qb - qa * (dot(eo, eo) - 1);
    float3 brain = 0;
    float  solid = 0;   // how much of the room it hides
    [branch] if (disc > 0) {
        disc     = sqrt(disc);
        float t  = max((-qb - disc) / qa, 0), t1 = (-qb + disc) / qa, near = 1;
        float2 m = 0;
        [loop] for (int k = 0; k < 30; k++) {
            m    = shape(o + d * t);
            near = min(near, m.x);
            if (m.x < 0.002 || t > t1)
                break;
            t += m.x * 0.9;
        }
        [loop] for (int k2 = 0; k2 < 4 && t < t1; k2++) {
            float3 a = o + d * t;
            m        = shape(a);
            t += (m.x + 0.024 * groove(a, m.y)) * 0.8;
        }
        if (t < t1) {
            float part;
            brain = cortexAt(o, d, t, t1, (px - user[0].xy) / S, part);
            solid = part > 1.5 ? smoothstep(0.86, 0.52, (o + d * t).y) : 1;   // the stem ends in the beam
            if (tear > 0)
                brain *= 1 + 0.8 * tear * (h1(floor(px.y / (6 * user[3].z)) + user[1].w) - 0.6);
        } else {
            float below = (o + d * dot(-o, d)).y;
            brain = kGreen * (0.06 * exp(-max(near, 0) * 22) * smoothstep(0.86, 0.52, below) * user[2].y *
                              smoothstep(0, 0.45, disc));
        }
    }

    // ---- the room. A third of it is seen through the brain.
    float  thick;
    float3 col = floorAt(room) + wallAt(room);
    float3 air = airAt(room, off, thick);
    air += shaftsAt(px, thick);
    // Behind the panels the air has a ceiling, so that a busy moment does not outshine
    // them. It is meant for the picture after dimming.
    col += lerp(air, calm(air, 0.040 / ambient), smoothstep(0.20, 0.42, abs(i.uv.x - 0.5)));
    col += coneAt(room, off);

    return float4(col * lerp(1, 0.30, solid) + (solid > 0 ? brain * solid : brain), 1);
}
