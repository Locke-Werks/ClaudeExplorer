// Black ferrofluid on a pale plate, ray marched over the heights that bake.hlsl drew. Up is
// -y in the scene; from the first lines of psBackground on, y is up.
//
// 6 numbers of four for each message in the air:
//   0 - 3   its drops, one behind the other: x, height, z, radius
//   4       the way they are stretched: x, height, z, and how much
//   5       a ball around all of them: x, height, z, radius
#include "drops.hlsli"

static const float3 kSun = normalize(float3(0.62, 0.72, 0.42));   // x, up, z: from the right and behind
static const float  kPitch = 0.985;                               // of the still camera, as in the C++
static const float  kDist  = 2600;

// ---------------------------------------------------------------- the drops

// Height, distance to the edge, slope along x and z.
float4 field(Drop d, uint s, float2 p)
{
    float2 t = (p - d.lo) / d.size;
    if (any(t < 0) || any(t > 1))
        return float4(kDry, 1e3, 0, 0);
    uint  tiles = (uint)(data[0].y + 0.5);
    float pad   = 0.5 / data[0].z;
    return baked0.SampleLevel(smpClamp, (float2(s % tiles, s / tiles) + clamp(t, pad, 1 - pad)) / tiles, 0);
}

// Whether the stretch from a to b passes over the tile of a drop.
bool passes(Drop d, float2 a, float2 b)
{
    return all(max(a, b) > d.lo) && all(min(a, b) < d.lo + d.size);
}

// ---------------------------------------------------------------- light

float box2(float2 p, float2 h, float e)
{
    float2 q = smoothstep(h + e, h - e, abs(p));
    return q.x * q.y;
}

// The ceiling: large softboxes that swing slowly.
float3 ceiling(float2 p, float e)
{
    float a = 0.42 + 0.10 * sin(time * 0.21), s, c;
    sincos(a, s, c);
    p -= float2(260 + 160 * sin(time * 0.19), 260);
    float2 q = float2(p.x * c + p.y * s, -p.x * s + p.y * c);
    // The large one is brighter at one side, as cloth before a lamp is.
    float3 l = float3(1.0, 0.985, 0.95) * 7.5 * box2(q - float2(560, 420), float2(620, 230), e)
             * (0.22 + 0.78 * smoothstep(-100, 1200, q.x));
    l += float3(0.70, 0.86, 1.0) * 6.0 * box2(q - float2(-900, 260), float2(120, 620), e);
    l += float3(1.0, 0.90, 0.78) * 5.0 * box2(q - float2(250, -620), float2(900, 60), e);
    return l;
}

// A big flat plate with round corners. It ends at the left and behind, the rest is out of
// the picture.
float plateEdge(float2 p)
{
    const float2 half2 = float2(4000, 2000);
    float2 q = abs(p - float2(data[1].x + half2.x, data[1].y - half2.y)) - half2 + 300;
    return length(max(q, 0)) + min(max(q.x, q.y), 0) - 300;
}

// The glow under a drop that waits for the user, in the plate itself.
float3 redIn(Drop d, float e)
{
    float x = max(e, 0) / d.wide, end = saturate(1 - x / 66);
    return float3(1.0, 0.030, 0.018) * d.red * (0.95 * exp(-x / 24) + 0.26 * exp(-x / 85)) * end * end;
}

float3 plateBase(float2 p)
{
    float2 q = p - float2(500, 150);
    return float3(0.268, 0.256, 0.236) * (0.92 + 0.18 * exp(-dot(q, q) / (1500.0 * 1500.0)));
}

// What the liquid mirrors.
float3 seen(Drop d, uint s, float3 p, float3 r)
{
    float3 up = 0;
    if (r.y > 0.02)
        up = ceiling(p.xz + r.xz / r.y * 1500, 60) * smoothstep(0.02, 0.2, r.y) + float3(0.020, 0.024, 0.030);
    if (r.y > 0.25)
        return up;
    float  t = p.y / max(-r.y, 0.05);
    float2 g = p.xz + r.xz * min(t, 700);
    float  e = field(d, s, g).y;
    float  shade = lerp(0.22, 1, smoothstep(-6, 95, e));
    float3 c = plateBase(g) * shade * 0.62 * smoothstep(8, -30, plateEdge(g));
    c += redIn(d, e) * 1.6 * step(-8, e);
    // The horizon of the room is soft: plate and ceiling run into each other.
    return lerp(c, up, smoothstep(-0.12, 0.25, r.y));
}

float3 liquidColor(Drop d, uint s, float3 p, float3 rd)
{
    float4 w  = field(d, s, p.xz);
    float3 N  = normalize(float3(-w.z, 1, -w.w));
    float  nv = saturate(-dot(N, rd));
    float3 r  = reflect(rd, N);
    // A second look: what stands in the way of the mirrored ray.
    float open = 1;
    [unroll] for (int k = 1; k <= 4; k++) {
        float  t = k * k * 3.2;
        float3 q = p + N * 1.5 + r * t;
        open = min(open, saturate(1 + (q.y - field(d, s, q.xz).x) / (2 + t * 0.35)));
    }
    float  f = 0.075 + 0.925 * pow(1 - nv, 5);
    float3 c = seen(d, s, p, r) * f * lerp(0.10, 1, open);
    // Two narrow lamps low at the sides draw a line along the flank of every spike.
    float2 az    = N.xz / max(length(N.xz), 1e-3);
    float  flank = smoothstep(0.96, 0.62, N.y) * smoothstep(0.08, 0.24, N.y) * smoothstep(2, 40, p.y);
    c += float3(1.0, 0.94, 0.84) * 0.62 * smoothstep(0.955, 0.995, dot(az, float2(0.80, -0.60))) * flank;
    c += float3(0.45, 0.66, 0.90) * 0.24 * smoothstep(0.90, 0.99, dot(az, float2(-0.95, -0.31))) * flank;
    // A breath of an oil film, only where it mirrors something.
    c *= 1 + 0.16 * cos(6.283 * (nv * 1.7 + float3(0.0, 0.33, 0.67)) + p.y * 0.03);
    c += float3(0.0035, 0.004, 0.005);
    // Nearly full: the edge that bulges over the mould catches an amber lamp.
    [branch] if (d.over > 0) {
        float2 q = normalize(p.xz - d.c);
        float  x = (w.y + 13) / 3.2;
        c += float3(1.0, 0.42, 0.05) * d.over * 0.85 * exp(-x * x)
           * (0.12 + 0.88 * smoothstep(-0.1, 0.7, dot(q, float2(0.5, -0.866))));
    }
    // Red light creeps up the flanks from below.
    c += float3(0.55, 0.012, 0.007) * d.red * exp(-p.y / 17) * (0.25 + 0.75 * saturate(1 - N.y));
    return c;
}

// Where the ray o + v * t meets a drop, very far away when it does not.
float march(Drop d, uint s, float3 o, float3 v, float t0, float t1)
{
    const int kSteps = 26;
    float dt = (t1 - t0) / kSteps, x = t0;
    [loop] for (int k = 0; k <= kSteps; k++, x += dt) {
        float3 p = o + v * x;
        if (p.y < field(d, s, p.xz).x) {
            float lo = x - dt, hi = x;
            [loop] for (int j = 0; j < 6; j++) {
                float  m = (lo + hi) * 0.5;
                float3 q = o + v * m;
                if (q.y < field(d, s, q.xz).x) hi = m; else lo = m;
            }
            return hi;
        }
    }
    return 1e9;
}

// ---------------------------------------------------------------- plate

// The light on the plate while something is dimmed: two lamps over every lit session, for its
// words and its drop, and a shade over every quiet one that keeps the lamps of its neighbours
// off its words. Where nothing reaches the plate is nearly dark. lightAt() in
// look_meniscus.cpp is the same for the ink of the words, so change both.
float pools(float2 g, uint count)
{
    if (data[2].x < 0.5)
        return 1;
    float  k    = kDist / (kDist + g.y * cos(kPitch));
    float2 at   = float2(g.x, -g.y * sin(kPitch)) * k;
    float  dark = 1, open = 1;
    [loop] for (uint s = 0; s < count; s++) {
        uint   j    = 3 + s * 8;
        float4 much = data[j + 4], pool = data[j + 5], cap = data[j + 6], body = data[j + 7];
        float2 q = (at - pool.xy) / pool.zw, b = (at - body.xy) / body.zw, c = (at - cap.xy) / cap.zw;
        float  a = dot(q, q), e = dot(b, b);
        // Where lamps overlap they fill up what is missing, so it never gets too bright.
        dark *= (1 - much.y * exp(-0.2 * a * a)) * (1 - much.y * exp(-0.2 * e * e));
        // Even over the words, and gone at the next ones.
        open *= 1 - (much.w - much.y) * exp(-pow(dot(c, c), 2.5));
    }
    return lerp(1 - data[2].w, data[2].y, (1 - dark) * open);
}

float3 plateColor(float2 g, float pe, float3 v, uint count, uint messages)
{
    float  down = -v.y;
    float3 c    = plateBase(g);
    // Light that comes through something slow, like clouds before a window.
    float3 cloud = float3(g * 0.00105 + float2(time * 0.042, time * 0.013), time * 0.03);
    c *= 0.88 + 0.44 * smoothstep(0.25, 0.75, fbm(cloud));

    float  shade = 1, white = 1;
    float3 red   = 0;
    [loop] for (uint s = 0; s < count; s++) {
        Drop   d    = dropAt(s);
        float2 away = g - d.c;
        float  l    = length(away);
        // The mould: a shallow hollow with a soft lip.
        float  q  = l - d.R;
        [branch] if (abs(q) < 40) {
            float lip = (exp(-(q + 5) * (q + 5) / 49) - exp(-(q - 6) * (q - 6) / 64)) * d.mould;
            c *= 1 + lip * dot(away / max(l, 1), kSun.xz) * 0.42;
        }
        c *= 1 - 0.10 * d.mould * smoothstep(4, -10, q);

        // Shadows: the whole body, then each spike.
        float2 reach = kSun.xz / kSun.y * d.top;
        [branch] if (passes(d, g, g + reach)) {
            // Longer steps would miss the tips of the spikes here and there. What stands high
            // throws a paler shadow, because the lamp is wide.
            int   steps = (int)clamp(d.top / 3, 16, 64);
            float block = 0;
            [loop] for (int k = 1; k <= steps; k++) {
                float u = k / (float)steps, h = u * d.top;
                block = max(block, saturate((field(d, s, g + reach * u).x - h) / (4 + h * 0.30) + 0.35)
                                   * (1 - smoothstep(0.1, 0.8, u)));
            }
            shade *= 1 - 0.60 * block;
            float x = max(field(d, s, g).y, 0) / d.wide, end = saturate(1 - x / 66);
            shade *= 1 - 0.55 * exp(-x / 13) * saturate(end * 4) - 0.18 * exp(-x / 60) * end;
            // Where the plate glows red it takes the white light away, or red would turn into
            // pink.
            white *= 1 - 0.75 * saturate(d.red) * exp(-x / 45) * end;
            red   += redIn(d, field(d, s, g).y) * 0.75;
        }
    }
    // Drops in the air throw theirs too.
    uint first = (uint)(data[1].w + 0.5);
    [loop] for (uint j = 0; j < messages; j++) {
        float4 all = data[first + j * 6 + 5];
        [branch] if (length(g - all.xz + kSun.xz / kSun.y * all.y) < all.w * 2 + 30) {
            [loop] for (uint k = 0; k < 4; k++) {
                float4 b = data[first + j * 6 + k];
                if (b.w > 0.1) {
                    float soft = 1 + b.y * 0.010;
                    shade *= 1 - 0.55 / soft * smoothstep(b.w * (0.6 + soft * 0.55), b.w * 0.3 / soft,
                                                          length(g - b.xz + kSun.xz / kSun.y * b.y));
                }
            }
        }
    }
    c = c * shade * white + red;

    // Glaze.
    float3 at    = float3(g * 0.012, 2);
    float2 slope = float2(n3(at + float3(0.02, 0, 0)), n3(at + float3(0, 0.02, 0))) - n3(at);
    float3 r     = reflect(v, normalize(float3(slope.x * 1.6, 1, slope.y * 1.6)));
    float  fr    = 0.022 + 0.7 * pow(saturate(1 - down), 5);
    c += ceiling(g + r.xz / max(r.y, 0.1) * 1500, 420) * fr * 0.55 * lerp(0.35, 1, shade);

    // The rolled rim.
    float  roll = saturate((pe + 46) / 46), tilt = roll * roll * roll;
    float2 en   = float2(plateEdge(g + float2(2, 0)) - pe, plateEdge(g + float2(0, 2)) - pe) * 0.5;
    c *= 1 + tilt * dot(en, kSun.xz) * 0.9 - 0.45 * tilt;
    float fold = (pe + 58) / 14;
    c *= 1 + 0.10 * exp(-fold * fold) * -dot(en, kSun.xz) * 3;
    return c;
}

float3 tableColor(float2 g, float pe, float3 v)
{
    float  under = exp(-max(pe, 0) / 120) * 0.8;
    float  gr    = fbm(float3(g.x * 0.0022, g.y * 0.012, 5));
    float3 c     = float3(0.0105, 0.0115, 0.0135) * (0.6 + 0.9 * gr) * (1 - under);
    return c + ceiling(g + v.xz / -v.y * 1500, 700) * 0.0011 * (0.5 + gr);
}

// Liquid in the air, over what is there already.
void inTheAir(uint first, float3 o, float3 v, float px, inout float3 col)
{
    float4 all = data[first + 5];
    float3 to  = all.xyz - o;
    [branch] if (length(to - v * dot(to, v)) < all.w + 2) {
        float3 sd = data[first + 4].xyz;
        float  st = max(data[first + 4].w, 1);
        [loop] for (uint k = 0; k < 4; k++) {
            float4 b = data[first + k];
            // In a space where it is a ball.
            float3 lo = o - b.xyz;
            float3 oo = lo - sd * dot(lo, sd) * (1 - 1 / st), vv = v - sd * dot(v, sd) * (1 - 1 / st);
            float  A = dot(vv, vv), B = dot(oo, vv), C = dot(oo, oo) - b.w * b.w;
            float  close = sqrt(max(dot(oo, oo) - B * B / A, 0));
            float  al    = saturate((b.w - close) / (px * 0.8) + 0.5) * step(0.1, b.w);
            [branch] if (al > 0) {
                float  t  = (-B - sqrt(max(B * B - A * C, 0))) / A;
                float3 p  = o + v * t;
                float3 nb = oo + vv * t;
                float3 N  = normalize(nb - sd * dot(nb, sd) * (1 - 1 / st));
                float3 R  = reflect(v, N);
                float  f  = 0.075 + 0.925 * pow(1 - saturate(-dot(N, v)), 5);
                float3 w  = lerp(plateBase(p.xz + R.xz * min(p.y / max(-R.y, 0.05), 900)) * 0.75,
                                 ceiling(p.xz + R.xz / max(R.y, 0.02) * 1500, 60) + 0.03, smoothstep(-0.3, 0.3, R.y));
                col = lerp(col, (w * f + 0.004) * data[2].y, al);
            }
        }
    }
}

float4 psBackground(Full i) : SV_Target
{
    Ray    r = eyeRay(i.uv);
    float3 o = float3(r.o.x, -r.o.y, r.o.z) / unit, v = float3(r.d.x, -r.d.y, r.d.z);
    float  down = max(-v.y, 1e-3), t1 = o.y / down;
    float2 g    = o.xz + v.xz * t1;
    float  px   = t1 / dist;   // one pixel on the plate, in units
    uint   count = (uint)(data[0].x + 0.5), messages = (uint)(data[0].w + 0.5);

    // Which drops the pixel can meet. Hardly ever more than one, and mostly none.
    uint reached = 0;
    [loop] for (uint s = 0; s < min(count, 32); s++) {
        Drop d = dropAt(s);
        if (passes(d, o.xz + v.xz * ((o.y - d.top) / down), g))
            reached |= 1u << s;
    }
    // Four rays for each pixel there: the lights on the spikes are finer than a pixel.
    float  cover = 0, lamps = pools(g, count);
    float3 wet   = 0;
    [branch] if (reached != 0) {
        static const float2 kAt[4] = {{-0.125, -0.375}, {0.375, -0.125}, {-0.375, 0.125}, {0.125, 0.375}};
        [loop] for (uint k = 0; k < 4; k++) {
            float3 q = eyeRay(i.uv + kAt[k] / view * pixel).d, w = float3(q.x, -q.y, q.z);
            float  to = o.y / max(-w.y, 1e-3), best = 1e8;
            uint   hit = 0;
            [loop] for (uint left = reached; left != 0; left &= left - 1) {
                uint  j = firstbitlow(left);
                Drop  d = dropAt(j);
                float t = march(d, j, o, w, to * (1 - d.top / o.y), to);
                if (t < best) {
                    best = t;
                    hit  = j;
                }
            }
            [branch] if (best < 1e8) {
                // A tiny light must not outweigh the other three rays.
                wet   += min(liquidColor(dropAt(hit), hit, o + w * best, w), 3);
                cover += 1;
            }
        }
        wet   /= max(cover, 1);
        cover *= 0.25;
    }

    float3 col = 0;
    [branch] if (cover < 1) {
        float pe = plateEdge(g), out1 = smoothstep(-px, px, pe);
        [branch] if (out1 < 1)
            col = plateColor(g, pe, v, count, messages);
        [branch] if (out1 > 0)
            col = lerp(col, tableColor(g, pe, v), out1);
    }
    col = lerp(col, wet, cover) * lamps;

    uint first = (uint)(data[1].w + 0.5);
    [loop] for (uint j = 0; j < messages; j++)
        inTheAir(first + j * 6, o, v, px, col);

    // The room gets darker to the left and to the far side.
    float2 at = (i.uv - 0.5) * view / unit;
    float  left = at.x + data[1].z;   // from the left edge of the picture
    // Thin haze in the light of the ceiling, behind the plate more than above it.
    float  haze = fbm(float3(at.x * 0.0011 - time * 0.05, at.y * 0.0021 + time * 0.02, time * 0.05));
    col += float3(0.050, 0.056, 0.066) * smoothstep(0.32, 0.85, haze) * smoothstep(-900, 1300, at.x)
         * lerp(1, 0.18, smoothstep(-140, 320, at.y - data[2].z));
    col *= lerp(0.06, 1, smoothstep(-10, 810, left));
    return float4(col, 1);
}
