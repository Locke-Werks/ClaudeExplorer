// Kinds: 1 pot, 2 bench, 3 plaster, 4 wheel, 5 slate, 6 cup, 7 tile, 8 wood trim.
#define WET_BENDS

// A pot has numbers in `data`, from s.prm.x on. Has to match pushPot in look_kiln.cpp:
//   [0]        context, place of the running ring, its strength, part of the minute
//   [1]        push of the thumb, turn, how raw, how hot
//   [2..33]    radius of the wall every half minute, newest first
//   [34..49]   how strongly the ridge of each minute stands out
static const float kPotH = 336;

float wallAt(uint base, float v)
{
    float x = saturate(v) * 120;
    uint  k = (uint)x, k1 = k + 1;
    return lerp(data[base + 2 + k / 4][k % 4], data[base + 2 + k1 / 4][k1 % 4], x - k);
}
float ridgeAt(uint base, float v)
{
    float x = saturate(v) * 60;
    uint  k = (uint)x, k1 = k + 1;
    return lerp(data[base + 34 + k / 4][k % 4], data[base + 34 + k1 / 4][k1 % 4], x - k);
}

// The mesh is a tube of radius 1: uv.x runs around, uv.y from the rim to the foot, and
// from 1.001 on down the inside. One mesh serves all pots.
void bend(inout float3 p, inout float3 n, float2 uv, SolidInst s)
{
    uint   base = (uint)(s.prm.x + 0.5);
    float4 a = data[base], b = data[base + 1];
    bool   in_ = uv.y > 1.0005;
    float  v = in_ ? uv.y - 1.001 : uv.y, w = uv.x * kTau;

    float bulge = (v - a.y) / 0.028;
    float r     = wallAt(base, v) + 7 * a.z * exp(-bulge * bulge);
    float e     = 2.0 / 184, v0 = max(v - e, 0), v1 = min(v + e, 1);
    float slope = (wallAt(base, v1) - wallAt(base, v0)) / (kPotH * (v1 - v0));
    if (in_)
        r -= 7;
    else
        r += (1 + 2.6 * ridgeAt(base, v)) * cos((v * 60 - a.w) * kTau + w);

    // The thumb stands still while the pot turns under it.
    float d = max(cos(w + b.y + 0.9), 0);
    r -= b.x * d * d * 30 * exp(-v / 0.10);
    float torn = (22 * sin(w) + 15 * sin(2 * w + 1.3) + 7 * sin(5 * w)) * b.z * exp(-v / 0.22);

    float2 way = float2(cos(w), sin(w));
    float  l   = rsqrt(1 + slope * slope);
    p = float3(way.x * r, -kPotH * (1 - v) + torn, way.y * r);
    n = float3(way.x, -slope, way.y) * (in_ ? -l : l);
}

float3 upAlong(float3 N)
{
    float3 t = float3(0, -1, 0) - N * -N.y;
    return t / max(length(t), 1e-3);
}

float3 clayColor(float3 q, float grain)
{
    float  m = fbm2(q * 0.012 + 4);
    float3 c = lerp(float3(0.30, 0.245, 0.185), float3(0.44, 0.365, 0.28), m);
    // Iron specks burnt into the stoneware.
    c *= lerp(1, 0.35, smoothstep(0.80, 0.90, n3(q * grain)));
    return c;
}

// alpha is the seed. The numbers are those of bend().
void pot(inout Surf s, In i)
{
    uint   base = (uint)(s.prm.x + 0.5);
    float4 more = data[base + 1];
    s.prm       = data[base];
    float  a    = i.uv.x * kTau, v = i.uv.y;
    float3 q    = float3(cos(a) * 110, v * 330, sin(a) * 110) + s.alpha * 531;
    float  heat = more.w, raw = more.z;
    bool   in_  = v > 1.0;
    float  px   = max(fwidth(v) * 60, 1e-4);
    float  show = saturate(1.6 - px * 2.2);

    // One ridge for each minute, wound like the potter's fingers left it.
    float phase = (v * 60 - s.prm.w + i.uv.x) * kTau;
    float ridge = in_ ? 0 : cos(phase);
    float slope = in_ ? 0 : sin(phase) * show;

    float3 clay  = clayColor(q, 0.55);
    float  rough = 0.78, bump = 0.42;
    float3 color = clay * (0.86 + 0.14 * ridge);

    [branch] if (raw < 1 && s.prm.x > 0) {
        // The glaze runs down with long tears. Their mean is the share.
        float n    = n3(float3(cos(a), sin(a), s.alpha * 9) * 2.6);
        float tear = pow(n3(float3(cos(a), sin(a), s.alpha * 5 + 3) * 6.5), 3);
        float end  = s.prm.x + (n - 0.5) * 0.07 + (tear - 0.18) * 0.16;
        float d    = end - v;
        float on   = in_ ? 1 : smoothstep(-0.003, 0.003, d);
        float edge = in_ ? 0 : exp(-pow((d - 0.012) / 0.014, 2));
        float3 g   = s.color * (0.78 + 0.5 * fbm2(q * float3(0.03, 0.012, 0.03)));
        // Thin on the ridges, where the clay breaks through, thick in the valleys.
        g = lerp(g, lerp(clay, s.color, 0.35) * 1.05, saturate(ridge * 0.5 + 0.12) * 0.42 * show);
        g *= lerp(1, 0.6, edge);
        color = lerp(color, g, on);
        rough = lerp(rough, 0.13, on);
        bump  = lerp(bump, 0.25, on);
        slope += on * edge * -1.8;
    }
    [branch] if (raw > 0) {
        float3 wetClay = lerp(float3(0.17, 0.155, 0.135), float3(0.24, 0.22, 0.19), n3(q * float3(0.02, 0.15, 0.02)));
        // What of the context is used is dark with water.
        float w = smoothstep(0.012, -0.012, v - s.prm.x - 0.012 * (n3(q * 0.06) - 0.5));
        color   = lerp(color, wetClay * lerp(1.35, 0.72, w), raw);
        rough   = lerp(rough, lerp(0.62, 0.2, w), raw);
        bump    = lerp(bump, 0.62, raw);
    }

    // The ring that a call sends down the wall: wet, raised, catching the light.
    float r    = (v - s.prm.y) / 0.022;
    float ring = in_ ? 0 : exp(-r * r) * s.prm.z;
    float wet  = in_ ? 0 : s.prm.z * smoothstep(0, 0.02, s.prm.y - v) * smoothstep(0.34, 0, s.prm.y - v);
    slope += r * ring * 1.3;
    rough = lerp(rough, 0.08, saturate(wet * 0.8 + ring));
    color = lerp(color, float3(0.62, 0.53, 0.40), saturate(ring * 0.85));
    s.light = float3(1.0, 0.66, 0.30) * ring * 0.62;

    // Fired from inside: the thin valleys let the most through.
    if (heat > 0) {
        float crust = fbm(q * 0.035 + float3(0, time * 0.05, 0));
        float thin  = saturate(0.55 - ridge * 0.5) * show + 0.3 * (1 - show);
        float k     = in_ ? lerp(0.55, 2.0, saturate((v - 1) * 2.2)) * (0.75 + 0.5 * crust) : (0.05 + 1.15 * thin * thin) * smoothstep(0.33, 0.70, crust + 0.05) * lerp(1.35, 0.30, smoothstep(0, 0.9, v));
        // Deep light: seen along the wall, the crust hides most of it.
        if (!in_)
            k *= lerp(0.30, 1.05, saturate(dot(s.N, normalize(eyePlace() - i.P))));
        color *= 1 - 0.75 * saturate(heat);
        s.light += float3(1.5, 0.026, 0.012) * (heat * k);
        rough = lerp(rough, 0.6, heat);
    }
    s.N     = normalize(s.N + upAlong(s.N) * slope * bump);
    s.color = color;
    s.rough = rough;
    if (in_)
        s.ao *= lerp(0.75, 0.2, saturate(v - 1));
}

void bench(inout Surf s, In i)
{
    float3 p     = i.P;
    float  board = floor(p.z / 430), f = frac(p.z / 430);
    float  seed  = h3(float3(board, 3, 7));
    float3 q     = float3(p.x * 0.0022 + seed * 60, seed * 9, p.z * 0.03);
    float  bend  = fbm2(float3(p.x * 0.0014 + seed * 31, 1, p.z * 0.005)) * 7;
    float  rings = 0.5 + 0.5 * sin((p.z * 0.035 + bend) * 4.5);
    float  fine  = fbm(q * float3(4, 1, 6));
    float3 c     = lerp(float3(0.070, 0.050, 0.034), float3(0.155, 0.112, 0.072), rings * 0.45 + fine * 0.55);
    c *= 0.75 + 0.5 * seed;
    // Dry slip on the boards, wiped thin.
    float dust = smoothstep(0.46, 0.80, fbm(float3(p.x * 0.0030, 5, p.z * 0.0042)));
    c          = lerp(c, float3(0.34, 0.29, 0.22), dust * 0.42 * (0.5 + 0.5 * fine));
    float gap  = smoothstep(0.012, 0.004, min(f, 1 - f));
    c *= 1 - 0.85 * gap;
    s.color = c;
    s.rough = lerp(0.36, 0.72, saturate(dust + fine * 0.4));
    s.N     = bumped(s.N, p, fine * 2.2 + rings * 0.5 - gap * 3, 0.8);
}

void surface(inout Surf s, In i)
{
    int k = (int)(s.kind + 0.5);
    [branch] if (k == 1) {
        pot(s, i);
    } else if (k == 2) {
        bench(s, i);
    } else if (k == 3) {
        float n = fbm(i.P * float3(0.0021, 0.0030, 0.002)), m = fbm(i.P * 0.017);
        s.color *= 0.62 + 0.55 * n + 0.18 * m;
        s.N = bumped(s.N, i.P, m * 12 + n * 26, 0.6);
    } else if (k == 4) {
        // Turned metal, with slip thrown on it that shows how it spins.
        float r = length(i.L.xz), a = atan2(i.L.z, i.L.x);
        // The grooves are 6 of the wheel's own units apart, less where it is seen from the side.
        float g = sin(r * s.prm.y * 1.1) * saturate(2.2 - pixelSize(i) * s.prm.y * 0.9);
        float3 q = float3(i.L.xz * 0.035, s.prm.x);
        float w = smoothstep(0.42, 0.80, fbm(q + 0.8 * n3(q))) * 0.55 * (0.6 + 0.4 * g);
        s.color = lerp(s.color, float3(0.40, 0.34, 0.255), w);
        s.metal = lerp(s.metal, 0, w);
        s.rough = lerp(0.34 + 0.08 * g, 0.42, w);
    } else if (k == 5) {
        float n = fbm(float3(i.L.x * 0.012, i.L.y * 0.05, 3 + s.prm.x));
        s.color *= 0.75 + 0.5 * n;
        s.N = bumped(s.N, i.P, n * 3, 0.5);
    } else if (k == 6) {
        float a = i.uv.x * kTau;
        float3 q = float3(cos(a) * 24, i.uv.y * 44, sin(a) * 24) + s.prm.x * 97;
        float3 c = clayColor(q * 3, 0.5);
        float on = step(i.uv.y, 0.55 + 0.12 * n3(float3(cos(a), sin(a), s.prm.x) * 3)) * s.prm.y;
        s.color = lerp(c, s.color, on);
        s.rough = lerp(0.7, 0.16, on);
        s.N = normalize(s.N + upAlong(s.N) * sin((i.uv.y * 9 + i.uv.x) * kTau) * 0.16);
    } else if (k == 7) {
        float n = fbm(i.L * 0.03 + 8);
        s.color *= 0.90 + 0.2 * n;
        s.N = bumped(s.N, i.P, n * 4, 0.35);
    } else if (k == 8) {
        float n = fbm(float3(i.L.x * 0.01, i.L.y * 0.11, i.L.z * 0.11) + s.prm.x);
        s.color *= 0.6 + 0.8 * n;
    }
}
