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
//   11+4i     red from the border inward, green sweeping back, charge, flash
//   72+i/4  the light that each call of region i may add
//   76+i/4  1 when the border of region i is dashed
//   80+j    a ripple: x, y, region + 32 * kind, age. Kind 0 is a call, 1 its result,
//           2 a subagent that sinks in, 3 a call of a subagent
#include "common.hlsli"

static const float3 kGreen    = float3(0.05, 1.0, 0.30);
static const float3 kRed      = float3(1, 0.035, 0.03);
static const int    kRegions  = 8;
static const int    kShares   = 72;
static const int    kDashes   = 76;
static const int    kRipples  = 80;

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

// Waves of one length in every direction. The zero line of their sum wanders like a
// sulcus.
float fold(float3 p)
{
    p.z = abs(p.z);
    p += 0.035 * sin(p.yzx * 8 + 1);
    float s = 0;
    [unroll] for (int i = 0; i < 16; i++) {
        float z = 1 - 2 * (i + 0.5) / 16, a = i * 2.39996, r = sqrt(1 - z * z);
        float k = 31 * (0.88 + 0.24 * frac(i * 0.618));
        s += cos(dot(p, float3(r * cos(a), r * sin(a), z)) * k + i * i * 1.7);
    }
    return s * 0.3536;
}

// 1 in the depth of a fold, 0 on its crest.
float groove(float3 p, float part)
{
    if (part > 1.5)
        return 0;
    if (part > 0.5)
        return 0.55 * sq(0.5 + 0.5 * cos((p.y + 1.05 * sq(p.x - 0.56)) * 150));
    float f = fold(p);
    return exp(-f * f * 9);
}

// Steady light bends towards a ceiling below white. Only impacts may pass it.
float3 calm(float3 c, float top)
{
    float m = max(c.r, max(c.g, c.b));
    return c / sqrt(1 + sq(m / top));
}

// From the room into the brain.
float3 intoBrain(float3 v)
{
    float cy = cos(user[1].x), sy = sin(user[1].x), cp = cos(user[1].y), sp = sin(user[1].y);
    v        = float3(v.x, v.y * cp + v.z * sp, v.z * cp - v.y * sp);
    return float3(v.x * cy - v.z * sy, v.y, v.x * sy + v.z * cy);
}

float3 colorOf(int k, float red) { return lerp(user[kRegions + 4 * k + 1].rgb, kRed, red); }
float  redOf(int k) { return user[kRegions + 4 * k + 3].x * saturate(1 - user[kRegions + 4 * k + 3].y); }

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

    float  cy = cos(user[1].x), sy = sin(user[1].x);
    float3 pool = kGreen * (0.05 * exp(-d * d * 1.1) * glow);
    for (int k = 0; k < (int)user[2].z; k++) {
        float4 a = user[kRegions + 4 * k], s = user[kRegions + 4 * k + 3];
        float2 c = float2(a.x * cy - 0.35 * sy, -a.x * sy - 0.35 * cy) * 1.25;
        pool += colorOf(k, redOf(k)) * (user[kRegions + 4 * k + 1].w *
                saturate(user[kRegions + 4 * k + 2].x) * 0.075 * (s.x > 0 ? 0.45 : 1) *
                exp(-dot(v - c, v - c) * 3.2) * (1 + 2 * s.w));
    }
    float3 col = pool * (0.45 + 0.9 * n3(float3(p.xz / (210 * user[3].z), 2)));

    float far = exp(-t / (5200 * user[3].z)) * exp(-d * 0.55);
    float ang = atan2(v.y, v.x) * 24 / kTau, ring = d * 2.4;
    float l1  = saturate(1.3 - abs(frac(ring + 0.5) - 0.5) / max(fwidth(ring), 1e-4));
    float l2  = saturate(1.3 - abs(frac(ang + 0.5) - 0.5) / max(min(fwidth(ang), 0.5), 1e-4));
    col += kGreen * ((l1 + 0.5 * l2 * smoothstep(0.35, 0.8, d)) * 0.05 * far * (0.5 + 0.5 * glow));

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
// sessions. `thick` is how much of it there is.
float3 airAt(Ray r, float off, out float thick)
{
    float  unit = user[3].z;
    float3 h    = 0;
    thick       = 0;
    for (int s = 0; s < 3; s++) {
        float  z = (-900 + 1050 * (s + 0.4 * off)) * unit;
        float3 q = rayAt(r, (z - r.o.z) / r.d.z);
        q        = shockSource(q);
        float3 m = q / (float3(980, 430, 800) * unit) + float3(0.035, -0.018, 0.03) * time + s * 3.7;
        float  a = n3(m), lane = n3(m * 1.7 + float3(9, 2, 5) - time * 0.02);
        float3 w = m * 2.4 + float3(1.9 * a, 2.6 * lane, 0) + float3(0, -0.05, 0.02) * time;
        float  ridge = 1 - abs(2 * n3(w) - 1), fine = n3(w * 3.1 + ridge);
        float  d     = saturate(a * 1.5 - 0.42) *
                  (ridge * ridge * ridge * (0.35 + 1.1 * fine) + 0.10 * fine) *
                  smoothstep(0.30, 0.62, lane) * 4.2;
        thick += d * 0.33;

        float3 l = 0;
        for (int k = 0; k < min(nLights, 9); k++) {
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
    float2 a = v / max(d, 1e-3);
    float  cy = cos(user[1].x), sy = sin(user[1].x);

    float3 c   = kGreen * 0.02;
    float  sum = 0.05;
    for (int k = 0; k < (int)user[2].z; k++) {
        float4 seed = user[kRegions + 4 * k];
        float2 w    = float2(seed.x * cy - 0.35 * sy, seed.y);
        float  red  = redOf(k), l = length(w);
        float  near = exp(9 * (dot(a, w / max(l, 0.05)) - 1)) * saturate(l * 3) * (1 + 5 * red);
        sum += near;
        c += colorOf(k, saturate(red)) * (user[kRegions + 4 * k + 1].w *
             saturate(user[kRegions + 4 * k + 2].x) * (0.75 + 1.1 * user[kRegions + 4 * k + 3].w) * near);
    }
    c *= user[2].y / sum;

    float turn = user[1].x * 1.5;
    float b1   = n3(float3(a * 4.2 + turn, time * 0.07));
    float b2   = n3(float3(a * 13 + turn * 2, time * 0.12 + 5));
    float beam = pow(saturate(b1 * 1.25 - 0.18), 4) * 1.6 +
                 pow(saturate(b1 * 0.5 + b2 * 0.85 - 0.30), 4) * 2.2;
    return c * (beam * smoothstep(0.55, 0.95, d) * exp(-max(d - 0.85, 0) * 1.5) *
                (0.35 + 2.6 * thick) * 0.15);
}

// The cone of the projector, marched through its own depth. The dust in it is uneven
// around the axis, so rays stand in it.
float3 coneAt(Ray r, float off)
{
    static const int kSteps = 5;

    float3 at    = user[0].xyz;
    float  S     = user[0].w, floorY = user[2].x;
    float3 mid   = rayAt(r, (at.z - r.o.z) / r.d.z);
    float  up0   = (floorY - mid.y) / S;
    float  w0    = 0.12 + max(up0, 0) * 0.62;
    float  ax    = (mid.x - at.x) / S;
    if (up0 <= -0.05 || up0 >= 1.75 || abs(ax) >= w0 * 1.1)
        return 0;

    float sum = 0;
    for (int s = 0; s < kSteps; s++) {
        float  z  = ((s + off) / kSteps * 2 - 1) * w0;
        float3 q  = (rayAt(r, (at.z + z * S - r.o.z) / r.d.z) - float3(at.x, floorY, at.z)) / S;
        float  up = -q.y, w = 0.12 + up * 0.62, d = length(q.xz) / w;
        if (up < 0 || d > 1)
            continue;
        float an    = atan2(q.z, q.x);
        float ray   = n3(float3(cos(an) * 5, sin(an) * 5, d * 2.2 + time * 0.11));
        float smoke = n3(float3(q.x * 5, q.y * 4 + time * 0.22, q.z * 5));
        sum += (0.12 + 2.6 * ray * ray * ray) * (0.35 + 1.1 * smoke) *
               (smoothstep(1, 0.72, d) * 0.6 + 1.5 * exp(-sq((d - 0.93) * 16))) * exp(-up * 1.25) *
               (0.16 / w + 0.35) * w0;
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
};

// The light of one ripple that runs in the folds. `spark` may pass every ceiling.
float3 rippleAt(Surface s, float4 q, float3 color, float share, inout float3 spark)
{
    int   kind = (int)(q.z / 32 + 0.01);
    float vein = s.g * s.g, age = q.w;
    float x    = length(s.w - q.xy) + 0.085 * s.crest * (kind == 1 ? 0.5 : 1);
    if (kind == 1) {
        float at = 0.20 * saturate(1 - age * 2.4);
        return float3(0.45, 1, 0.6) *
               (exp(-sq((x - at) * 46)) * (0.3 + vein) * 0.9 * saturate(1.3 - age * 2));
    }
    if (kind == 2) {
        float at = 0.62 * (1 - exp(-age * 1.7));
        return float3(0.35, 1, 0.5) * (exp(-sq((x - at) * 36)) * (0.04 + 1.5 * vein) * exp(-age * 1.3));
    }
    float at = (kind == 3 ? 0.26 : 0.42) * (1 - exp(-age * 2.6)), x0 = length(s.w - q.xy);
    spark += float3(1, 0.86, 0.55) * ((exp(-x0 * x0 * 9000) * 1.6 + 1.5 * vein * vein * exp(-x0 * x0 * 260)) *
                                      (kind == 3 ? 0.6 : 1) * exp(-age * 20));
    return float3(1.0, 0.60, 0.15) *
           ((kind == 3 ? 0.55 : 1.15) * lerp(share, 1, 0.3) *
            (exp(-sq((x - at) * 34)) * (0.04 + 1.5 * vein) * 0.95 * exp(-age * 2.8) +
             0.12 * vein * smoothstep(at, at - 0.16, x) * exp(-age * 3.5)));
}

// What the session that owns this place adds. `waits` is how much of it is red.
float3 regionAt(Surface s, int own, float e1, float e2, float3 base, inout float3 spark, out float waits)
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

    // When light from the seed gets here: first along the depth of the folds, the
    // crests catch fire later.
    float wob  = sin(p.x * 11 + p.y * 7 + own * 2) * 0.5 + sin(p.y * 17 - p.x * 9) * 0.5;
    float when = ds * (1 + 0.22 * wob) + 0.42 * s.crest;
    float lit  = smoothstep(0, 0.10, f.x - when);

    float creep = c.x * 1.25 - deep - 0.10 * s.crest;
    float red   = c.x > 0 ? smoothstep(0.0, 0.14, creep) * smoothstep(0, 0.12, when - c.y) : 0;
    float3 rc   = colorOf(own, red);
    waits       = red * inside;

    // The border: drawn from the top to both sides, crumbled grain by grain, dashed
    // while the session only waits for its background work.
    float side  = atan2(v.x, -v.y), drawn = smoothstep(0, 0.03, f.z - abs(side) / 3.14159265);
    float line_ = exp(-edge * edge * 26000) * step(-0.004, -e1) * drawn * step(f.w, n3(p * 60) * 0.98 + 0.01);
    line_ *= lerp(1, step(0.45, frac(side / kTau * 22 + time * 0.10)), dashed);

    // Filled from below as far as its context is in use.
    float level = a.y + R * (1 - 2 * a.w) + 0.012 * sin(s.w.x * 24 + time * 1.3);
    float full_ = smoothstep(-0.006, 0.006, s.w.y - level), top = exp(-sq((s.w.y - level) * 150));

    base *= 1 - 0.92 * max(inside * lit, line_);
    float power = b.w * (1 + 0.9 * c.w) *
                  lerp(1, 0.20 + 1.05 * exp(-deep * 5.5) + 0.85 * exp(-ds * ds * 22), red);
    base += rc * (inside * lit * power * (s.light * lerp(0.20, 0.62, full_) + top * 0.35));
    base += rc * (line_ * (0.55 + c.w) * (0.45 + 0.55 * b.w));

    // Work: packets of light that run in the folds, in uneven bursts.
    float phi   = ds * 2.4 + 0.9 * sin(p.x * 9 + own * 2.1) + 0.9 * sin(p.y * 11 + p.x * 5);
    float run   = 0.5 + 0.5 * sin(phi * 3.6 - time * 4.6 + own);
    float run2  = 0.5 + 0.5 * sin(phi * 2.3 - time * 3.1 + own * 3 + 2);
    float burst = 0.25 + 1.5 * sq(n3(float3(phi * 0.7 - time * 0.9, own * 7.3, time * 0.35)));
    base += (rc * 1.1 + 0.07) * (inside * lit * vein * (pow(run, 9) * 1.5 + pow(run2, 14)) * burst *
                                 saturate(b.w * 1.5 - 0.55) * 1.5 * lerp(share, 1, 0.35));
    base += float3(1, 0.05, 0.04) * (waits * vein * (0.16 + 0.30 * exp(-ds * ds * 9)));
    base = calm(base, 0.44);

    // Charge: the same folds, drawn inward and brighter towards the middle.
    if (c.z > 0)
        base += float3(0.35, 1, 0.5) * (inside * (0.06 + 1.5 * vein) * c.z * (0.35 + 0.8 * exp(-ds * ds * 5)) *
                                        pow(0.5 + 0.5 * sin(when * 17 + time * 30), 3));
    base += (rc * 1.2 + 0.12) * (inside * exp(-sq((f.x - when) * 7)) * f.y * (0.12 + 1.6 * vein));
    if (c.x > 0 && c.x < 1)
        base += float3(1, 0.10, 0.06) * (inside * exp(-sq(creep * 9)) * (0.6 + 1.4 * vein));
    if (c.y > 0)
        base += float3(0.35, 1, 0.5) * (inside * exp(-sq((when - c.y) * 7)) * saturate(2.1 - c.y) * (0.5 + 2 * vein));

    float3 lights = 0, sparks = 0;
    for (int n = 0; n < (int)user[2].w; n++) {
        float4 q = user[kRipples + n];
        if ((uint)(q.z + 0.5) % 32 == (uint)own)
            lights += rippleAt(s, q, rc, share, sparks);
    }
    spark += sparks * inside;
    return base + lights * inside;
}

// Which session owns a place: the smallest distance to a seed, less its radius.
int ownerOf(float2 w, out float e1, out float e2)
{
    int own = -1;
    e1 = e2 = 1e3;
    for (int m = 0; m < (int)user[2].z; m++) {
        float4 a = user[kRegions + 4 * m];
        float2 v = w - a.xy;
        float  e = dot(v, v) - a.z * a.z;
        if (e < e1) {
            e2  = e1;
            e1  = e;
            own = m;
        } else {
            e2 = min(e2, e);
        }
    }
    return own;
}

float3 normalAt(float3 p, float part)
{
    float3 n = 0;
    [unroll] for (int j = 0; j < 4; j++) {
        float3 e = 0.5773 * (2 * float3(((j + 3) >> 1) & 1, (j >> 1) & 1, j & 1) - 1);
        float3 a = p + e * 0.004;
        n += e * (shape(a).x + 0.028 * groove(a, part));
    }
    return normalize(n);
}

float4 psBackground(Full i) : SV_Target
{
    Ray          r    = eyeRay(i.uv);
    const float2 px   = (i.uv - 0.5) * view;
    const float2 flat = px - rot.zw;
    const float  off  = jitter(i.pos.xy);
    const float  S = user[0].w, glow = user[2].y;

    // ---- the room
    float  thick;
    float3 col = floorAt(r) + wallAt(r);
    float3 air = airAt(r, off, thick) + shaftsAt(flat, thick);
    // Behind the panels the air has a ceiling, so that a busy moment does not outshine
    // them.
    col += lerp(air, calm(air, 0.055), smoothstep(0.20, 0.42, abs(i.uv.x - 0.5)));
    col += coneAt(r, off);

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
    if (disc <= 0)
        return float4(col, 1);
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
    if (t >= t1) {
        float below = (o + d * dot(-o, d)).y;
        col += kGreen * (0.06 * exp(-max(near, 0) * 22) * smoothstep(0.86, 0.52, below) * glow *
                         smoothstep(0, 0.45, disc));
        return float4(col, 1);
    }

    Surface s;
    s.p      = o + d * t;
    m        = shape(s.p);
    s.g      = groove(s.p, m.y);
    s.crest  = 1 - s.g;
    s.w      = s.p.xy + 0.028 * sin(s.p.yx * 13 + float2(0, 2)) + 0.012 * sin(s.p.yx * 31);
    float3 p = s.p, n = normalAt(p, m.y);

    float rim   = pow(1 - saturate(-dot(n, d)), 2.6);
    float dif   = saturate(dot(n, intoBrain(normalize(float3(-0.45, -0.75, -0.55)))));
    float lines = (p.y + 0.10 * p.z - 0.030 * s.g) * 84 - time * 0.55, lw = fwidth(lines);
    float scan  = saturate(1.2 - abs(frac(lines) - 0.5) / max(lw, 1e-3)) * saturate(1.6 - lw * 2);
    s.light     = 0.025 + dif * s.crest * (0.34 + 0.75 * scan) + rim * 0.35 + scan * 0.14 * s.crest;

    float3 base = kGreen * (0.004 + dif * s.crest * (0.018 + 0.085 * scan) +
                            0.20 * rim * (0.25 + 0.75 * s.crest) + 0.022 * scan * s.crest);

    float  e1, e2, waits = 0;
    float3 spark = 0;
    int    own   = ownerOf(s.w, e1, e2);
    if (own >= 0 && m.y < 1.5)
        base = regionAt(s, own, e1, e2, base, spark, waits);
    else
        base = calm(base, 0.44);

    // The slice that travels through: its trace on the surface, and the cut inside.
    const float3 sn  = float3(0.76, 0.12, 0.64);
    float        cut = dot(p, sn) - user[3].x;
    base += kGreen * (user[3].y * (0.42 * exp(-sq(cut * 130)) + 0.16 * exp(-abs(cut) * 16) * (0.4 + s.crest)));
    float tc = (user[3].x - dot(o, sn)) / dot(d, sn);
    if (tc > t && tc < t1) {
        float in2 = shape(o + d * tc).x;
        if (in2 < 0)
            base += kGreen * (user[3].y * (0.08 * exp(-sq((in2 + 0.045) * 60)) + 0.22 * exp(-sq(in2 * 90)) + 0.03));
    }

    // Bolts light the tissue they pass.
    [unroll] for (int z = 4; z < 6; z++) {
        if (user[z].w <= 0)
            continue;
        float3 c = user[z].xyz - o, x = c - d * dot(c, d), y = p - user[z].xyz;
        float  q = dot(x, x);
        base += float3(0.28, 1, 0.45) *
                (user[z].w * ((0.07 + 1.1 * s.g + 0.5 * rim) * (exp(-q * 34) * 0.85 + exp(-q * 6) * 0.30) +
                              exp(-dot(y, y) * 12) * dif * s.crest * 0.35));
    }

    // A landing runs over the whole brain.
    float open = 0;
    [unroll] for (int y2 = 6; y2 < 8; y2++) {
        float age = user[y2].w;
        if (age < 0)
            continue;
        float x = length(p - user[y2].xyz) + 0.10 * s.crest, at = 2.3 * (1 - exp(-age * 1.25));
        base += float3(0.26, 1, 0.45) *
                ((exp(-sq((x - at) * 13)) * 1.15 +
                  0.30 * smoothstep(at, at - 0.55, x) * smoothstep(at - 1.1, at - 0.4, x)) *
                 (0.03 + 1.4 * s.g + 0.7 * rim) * exp(-age * 1.5));
        open += exp(-sq(age * 9));
    }

    // Green light that falls on a waiting region turns red, or it would read as amber.
    float m1 = max(base.r, base.g * 0.55);
    base     = lerp(base, float3(m1, m1 * 0.06 + base.b * 0.05, m1 * 0.05), waits);
    // The ceiling opens for the blink of a landing and closes again.
    base = calm(base, 0.53 + 0.45 * open) + spark;

    float solid = m.y > 1.5 ? smoothstep(0.86, 0.52, p.y) : 1;   // the stem ends in the beam
    if (tear > 0)
        base *= 1 + 0.8 * tear * (h1(floor(px.y / (6 * user[3].z)) + user[1].w) - 0.3);
    float roll = exp(-sq((frac(time * 0.085) * 2.8 - 1.3 - (flat.y - user[0].y) / S) * 7));
    col        = col * lerp(1, 0.30, solid) + base * (glow * (1 + 0.55 * roll) * solid);
    return float4(col, 1);
}
