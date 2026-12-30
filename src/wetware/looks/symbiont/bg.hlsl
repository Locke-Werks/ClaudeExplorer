// The tissue behind everything: the heights of bake.hlsl, with small structure on them, lit
// at full size. Up is toward the viewer here, x and y are those of the scene.
//
// The core dims the whole of it for quiet hours. The light of organs comes dimmed already, so
// it is divided by `ambient` first.
#include "tissue_common.hlsli"

static const float3 kSun     = normalize(float3(-0.45, -0.75, 0.62));
static const float3 kSunLit  = float3(1.06, 0.97, 1.02);
static const float  kDeepZ   = 470;   // the second layer, seen through holes

float4 heights(float2 p, float lod) { return baked1.SampleLevel(smpClamp, p / bakeHalf() * 0.5 + 0.5, lod); }

// Small structure as a height, from one look into the tile.
float grain(float4 t, float bumps, float veins) { return t.g * 5.5 + t.a * bumps + t.b * veins + min(t.r * 5, 1) * 2.0; }

float ggx(float nh, float a)
{
    float a2 = a * a, d = nh * nh * (a2 - 1) + 1;
    return a2 / (kTau * 0.5 * d * d);
}

float3 deepLayer(float3 o, float3 v, float upp, float3 glow)
{
    float  t = (kDeepZ - o.z) / v.z;
    float2 p = o.xy + v.xy * t;
    float2 u = p / kTile * 0.62 + 0.4;
    float  e = 2.5, lod = lodOf(upp, 0.62) + 0.5;
    float4 a = tile(u, lod), b = tile(u + float2(e / kTile, 0), lod), c = tile(u + float2(0, e / kTile), lod);
    float  h = sqrt(saturate(a.r * 2.6)) * 60 + a.g * 9;
    float2 s = float2(sqrt(saturate(b.r * 2.6)) * 60 + b.g * 9 - h, sqrt(saturate(c.r * 2.6)) * 60 + c.g * 9 - h) / (e / 0.62);
    float3 N = normalize(float3(-s, 1));
    float  k = saturate(dot(N, kSun));
    float3 albedo = lerp(float3(0.010, 0.060, 0.075), float3(0.045, 0.070, 0.030), saturate(a.g * 1.4 - 0.2));
    float3 lit = albedo * (k * 0.55 + 0.10) * saturate(h / 50);
    lit += pow(saturate(dot(N, normalize(kSun + float3(0, 0, 1)))), 40) * float3(0.03, 0.07, 0.07);
    return lit + glow * (0.08 + 0.35 * a.b) * albedo * 6;
}

float4 psBackground(Full i) : SV_Target
{
    Ray    ray = eyeRay(i.uv);
    float3 o = ray.o / unit, v = ray.d;
    float  upp = (dist / unit + kFloorZ) / dist;   // units on the flesh for one pixel

    // Down to the flesh.
    float2 along = v.xy / v.z, at0 = o.xy - along * o.z;
    // In steps of even height, and between the last two on a straight line. Shorter ways to the
    // answer jump over strands at the edges of the picture, where the look is slanted.
    int    down = 5 + (int)(length(along) * 26);
    float  top = 158, dh = (top + 14) / down, h = top, was = 1;
    [loop] for (int k = 0; k < down; k++) {
        float over = h - heights(at0 + along * (kFloorZ - h), 0).r;
        if (over <= 0) {
            // Twice, or the flank of a hole would show the steps.
            float above = h + dh;
            h += dh * over / min(over - was, -1e-3);
            float again = h - heights(at0 + along * (kFloorZ - h), 0).r;
            h += again > 0 ? (above - dh - h) * again / max(again - over, 1e-3)
                           : (above - h) * again / min(again - was, -1e-3);
            break;
        }
        was = over;
        h  -= dh;
    }
    float2 p = at0 + along * (kFloorZ - h);

    float4 m    = heights(p, 0);
    float  wide = heights(p, 3.2).r, wider = heights(p, 5.2).r;
    h = m.r;
    float hole = saturate(-m.a), vein = saturate(m.a);

    // ---- organs: where the pixel is in the mantle, and what light comes from them
    float3 glow = 0, pulse = 0;        // light on the flesh around it, and inside its vessels
    float3 lamp = 0, lampWay = 0;
    float  mantle = 0, shade = 1, red = 0;
    float2 ringSlope = 0;
    float  ring = 0;
    uint   n = organCount();
    [loop] for (uint j = 0; j < n; j++) {
        Organ  g = organAt(j);
        float2 q = p - g.at;
        float  r = max(length(q), 1);
        float  cut = max(g.M * 4, g.R * 9);
        if (r > cut)
            continue;
        float2 d = q / r;
        float  end = 1 - r * r / (cut * cut);
        float3 light = g.light / ambient * (g.here * end * end);
        // Red stays at the organ, all other light goes far.
        float  reach = lerp(g.R * 2.1, g.R * 0.80, g.red);
        float  x = r / reach, fall = 1 / (1 + x * x * (0.7 + 0.6 * x));
        float3 got = light * fall * (1 + 0.8 * g.leaves);
        lamp += got;
        lampWay += float3(-q, kFloorZ - h + 20) / sqrt(r * r + 180 * 180.0) * dot(got, 0.333);
        red = max(red, g.red * g.here * smoothstep(g.R * 1.9, g.R * 0.9, r));

        // What runs in the vessels: a slow pulse at all times, and one for each call.
        float turn = data[1].z * kTau / 1024, from = r * 0.021 + g.seed * 6;
        float beat = 0.5 + 0.5 * lerp(sin(from - turn * 120), sin(from - turn * 340), saturate(g.work));
        float far  = 1 / (1 + pow(r / (g.M * 1.1), 3));
        float f1 = (r - g.R - g.since * 520) / 55, f2 = (r - g.R - g.struck * 420) / 85;
        float run = 1.6 * g.power * exp(-f1 * f1) * exp(-g.since * 1.3) + 1.8 * g.blow * exp(-f2 * f2) * exp(-g.struck * 1.1);
        pulse += light * (far * (0.10 + 0.55 * beat * beat * beat * (0.4 + 0.6 * g.work)) + run);
        glow  += light * 1.2 * g.blow * exp(-f2 * f2) * exp(-g.struck * 1.3) * 0.25;

        // The organ stands in the light of the lamp above.
        float2 sq = q + kSun.xy / kSun.z * (kFloorZ - h);
        shade *= 1 - 0.62 * g.here * smoothstep(1.35, 0.55, length(sq) / g.R);
        shade *= 1 - 0.45 * g.here * smoothstep(1.7, 0.7, r / g.R);

        [branch] if (r < g.M * 1.2) {
            float a = atan2(q.y, q.x) / kTau + 0.5, on = smoothstep(1.0, 0.985, r / rimOf(g, a));
            mantle  = max(mantle, on * g.here);
            // Growth: a line for every ten minutes, and fine ones between. As sporeAt().
            float in1 = 1.12 * g.R, age = (r * r - in1 * in1) / max(g.M * g.M - in1 * in1, 1) * 6;
            float per = 12 * r / max(g.M * g.M - in1 * in1, 1);        // of that, for one unit
            float ten = (frac(age + 0.5) - 0.5) / per, one = frac(age * 6 + 0.5) - 0.5;
            float fine = saturate(1.4 - per * 6 * 5);
            on *= step(0, age) ;
            ring      = on * exp(-ten * ten / 5);
            ringSlope = d * on * (0.42 * ten * exp(-ten * ten / 7) + 0.16 * fine * sin(one * kTau));
        }
    }
    uint buds = budCount(), firstBud = (uint)(data[0].w + 0.5);
    [loop] for (uint b = 0; b < buds; b++) {
        float4 u = data[firstBud + b * 2];
        float2 q = p - u.xy;
        float  r2 = dot(q, q), x = r2 / (u.z * u.z);
        [branch] if (x < 60) {
            float3 got = data[firstBud + b * 2 + 1].rgb / ambient * u.w / (1 + x * 0.5) * saturate(1 - x / 60);
            lamp += got;
            lampWay += float3(-q, kFloorZ - h) / sqrt(r2 + 180 * 180.0) * dot(got, 0.333);
            pulse += got * 0.4;
            float2 sq = q + kSun.xy / kSun.z * (kFloorZ - h);
            shade *= 1 - 0.5 * u.w * smoothstep(1.4, 0.5, length(sq) / u.z);
        }
    }
    float calm = 1 - 0.55 * mantle;

    // ---- small structure
    float  wall = smoothstep(50, 100, h);
    float  s1 = 1.9, s2 = 5.3, e1 = max(upp, 0.7), e2 = max(upp, 0.5);
    float2 u1 = p / kTile * s1, u2 = float2(p.y, -p.x) / kTile * s2 + 0.3;
    float  l1 = lodOf(upp, s1), l2 = lodOf(upp, s2);
    float  bumps = lerp(1.6, 4.0, wall), hair = 1.5;
    float4 a0 = tile(u1, l1), ax = tile(u1 + float2(e1 * s1 / kTile, 0), l1), ay = tile(u1 + float2(0, e1 * s1 / kTile), l1);
    float4 b0 = tile(u2, l2), bx = tile(u2 + float2(0, -e2 * s2 / kTile), l2), by = tile(u2 + float2(e2 * s2 / kTile, 0), l2);
    float  ga = grain(a0, bumps, hair), gb = grain(b0, 0.8, 0.4);
    float2 small = float2(grain(ax, bumps, hair) - ga, grain(ay, bumps, hair) - ga) / e1 * 0.62
                 + float2(grain(bx, 0.8, 0.4) - gb, grain(by, 0.8, 0.4) - gb) / e2 * 0.16;
    // Words hang over the floor, so it is a smooth skin, and the walls are rough.
    small *= calm * lerp(0.30, 1, wall);
    float2 slope = m.gb + small + ringSlope;

    float3 N    = normalize(float3(-slope, 1));
    float3 soft = normalize(float3(-m.gb * 0.75 - small * 0.25, 1));   // what light that wandered through sees
    float3 V    = normalize(float3(-v.xy, v.z));

    // ---- light
    // Shadow: along the way to the lamp, against heights that get softer with the distance.
    float2 step2 = kSun.xy / kSun.z;
    float  open = 1;
    [unroll] for (int t = 0; t < 8; t++) {
        float x = 4 + t * 7 + t * t * 0.9, up = h + 2 + x;
        open = min(open, 1 - saturate((heights(p + step2 * x, 0.8 + t * 0.35).r - up) / (6 + x * 0.40)));
    }
    open = open * open * (3 - 2 * open);
    shade *= open;
    // What stands lower than its surroundings gets less light from the sky.
    float ao = saturate(0.80 + (h - wide) / 34) * saturate(0.78 + (h - wider) / 95) ;
    ao = min(ao, 1) * saturate(0.55 + 0.45 * (a0.g * 1.3 + 0.35));
    float thin = saturate((h - wide) / 16) * (0.5 + 0.5 * wall);

    // The colors of a bruise: blue and violet low down, and toward the light plum, ochre and
    // a pale flesh, with teal where it is cold. Two large, slow patterns mix them.
    float2 where = soft2(p / 390 + 5.3) * 0.65 + soft2(p / 137 + 1.9) * 0.35;
    float3 low  = lerp(float3(0.034, 0.030, 0.092), float3(0.012, 0.050, 0.066), smoothstep(-0.10, 0.55, where.x));
    low         = lerp(low, float3(0.062, 0.026, 0.080), smoothstep(0.05, 0.60, where.y));
    float3 high = lerp(float3(0.098, 0.054, 0.148), float3(0.040, 0.105, 0.105), smoothstep(0.10, 0.60, where.x));
    high        = lerp(high, float3(0.165, 0.108, 0.060), smoothstep(0.02, 0.70, where.y));
    float3 pale = lerp(float3(0.245, 0.165, 0.155), float3(0.270, 0.200, 0.105), smoothstep(-0.2, 0.5, where.y));
    pale        = lerp(pale, float3(0.120, 0.200, 0.165), smoothstep(0.10, 0.55, where.x));
    float3 albedo = lerp(low, high, wall);
    albedo = lerp(albedo, pale, saturate(thin * 0.75 + (a0.g - 0.62) * 1.2) * wall);
    albedo = lerp(albedo, float3(0.010, 0.012, 0.040), saturate(0.8 - h / 40) * 0.8);
    albedo = lerp(albedo, float3(0.050, 0.030, 0.082), mantle * 0.8);
    albedo *= 0.60 + 0.75 * a0.g;
    // Blood of the thing, just under the skin.
    float hairs = max(a0.b, 0.6 * b0.b) * (1 - 0.6 * mantle);
    albedo = lerp(albedo, float3(0.022, 0.050, 0.095), hairs * 0.55);
    albedo = lerp(albedo, albedo * 0.45, ring * 0.6);

    float  nl = dot(N, kSun), sl = dot(soft, kSun);
    float3 c = albedo * kSunLit * saturate(nl) * shade * lerp(0.36, 0.66, wall);
    // Light that went in elsewhere: it wraps around, and is deeper in color.
    c += albedo * albedo * float3(2.6, 1.7, 2.8) * saturate(sl * 0.6 + 0.4) * lerp(0.35, 1, shade) * 0.9;
    c += lerp(float3(0.060, 0.016, 0.070), pale * float3(0.55, 0.30, 0.16), 0.65) * thin * lerp(0.4, 1, shade)
       * saturate(0.6 + sl) * 0.8;
    float3 sky = lerp(float3(0.05, 0.13, 0.11), float3(0.17, 0.13, 0.27), saturate(0.5 - N.y * 0.8));
    c += albedo * sky * ao;
    c *= lerp(0.35, 1, ao);

    // Organs shine on what is around them, from a little above it.
    float3 L  = lampWay / max(length(lampWay), 1e-4);
    float  ln = saturate(dot(N, L) * 0.85 + 0.15);
    float3 skin = lerp(albedo, float3(0.13, 0.12, 0.14), 0.5);
    skin = lerp(skin, float3(0.30, 0.012, 0.010), red);
    c += lamp * skin * ln * lerp(0.4, 1, ao) * lerp(0.62, 1.05, max(wall, red));

    // ---- wet
    float  f    = 0.03 + 0.97 * pow(1 - saturate(dot(N, V)), 5);
    float  film = saturate(0.35 + (a0.a - 0.2) * 0.4 + (0.6 - a0.g) * 0.8);
    float  rough = lerp(0.42, 0.17, film) + 0.18 * mantle;
    float3 H = normalize(kSun + V);
    float3 wetN = normalize(float3(-slope * 0.85, 1));
    float  spec = ggx(saturate(dot(wetN, H)), rough * rough) * 0.030 * saturate(nl * 4) * shade;
    // A large soft window, mirrored: it gives the wet its shapes.
    float3 R = reflect(-V, wetN);
    float  win = smoothstep(0.80, 0.97, dot(R, normalize(float3(-0.35, -0.62, 0.70))));
    float  side = smoothstep(0.60, 0.98, dot(R, normalize(float3(0.80, 0.30, 0.45))));
    float3 tint = 1 + 0.14 * cos(kTau * (dot(N, V) * 1.6 + h * 0.012 + float3(0, 0.33, 0.67)));
    float3 shine = spec * kSunLit + (win * 0.10 * shade * float3(1.0, 0.92, 1.12) + side * 0.030 * float3(0.25, 1.0, 0.85)) * (0.35 + film);
    shine += lamp * pow(saturate(dot(wetN, normalize(L + V))), 28) * 0.10;
    // Wet above all where it is high, and near the organs. Glints behind words would be noise.
    float near1 = saturate(dot(lamp, 0.8));
    c += shine * tint * ao * lerp(0.09 + 0.35 * near1, 1, wall) * lerp(1, 0.6, mantle) * (0.6 + 6 * f);

    // ---- its own light
    c += pulse * (vein * 0.20 + hairs * 0.035 * lerp(1, 0.4, mantle)) * lerp(0.6, 1, N.z);
    // The body itself is alive where no organ is: a faint light that wanders in its vessels.
    float wander = 0.5 + 0.5 * sin(dot(where, float2(9, 7)) + p.x * 0.006 - data[1].z * kTau * 73 / 1024);
    c += lerp(float3(0.10, 0.42, 0.36), float3(0.30, 0.34, 0.10), saturate(where.y + 0.5)) * vein
       * (0.03 + 0.30 * wander * wander * wander) * (1 - mantle) / (1 + 6 * dot(lamp, 1));
    c += glow * skin;
    c = lerp(c, c * float3(1.5, 0.35, 0.25), red * 0.7);

    // ---- through the holes
    [branch] if (hole > 0.01) {
        float3 deep = deepLayer(o, v, upp, lamp);
        // What is left of the skin around the hole is thin, and light comes through it.
        c = lerp(c, deep, smoothstep(0.25, 0.85, hole));
    }

    // ---- depth
    float2 e = p / data[1].xy;
    float2 drift = soft2(p / 420 + float2(slow(170, 0), slow(210, 1)) * 0.9);
    float3 haze = lerp(float3(0.0045, 0.0030, 0.0095), float3(0.0015, 0.0065, 0.0070), saturate(0.5 + 0.5 * drift.x));
    c += (haze * 0.7 + lamp * 0.004) * (0.6 + 0.6 * drift.y) * saturate(1.3 - h / 130);
    c *= 1 - 0.50 * smoothstep(0.55, 1.45, length(e));
    return float4(max(c, 0), 1);
}
