// The tile of small structure (baked0, once) and the heights of the tissue (baked1, in every
// frame). The slope is worked out from three heights here and not from neighbours in bg.hlsl,
// because steps between texels would show in the wet lights.
#include "tissue_common.hlsli"
#include "tissue_tile.hlsli"

// What does not change over the three heights of one texel.
struct Spot {
    float2 warp;     // how far the chambers are bent out of shape here
    float2 bend;     // the same for vessels, finer
    float  lodFoam;
    int    own;      // the organ whose chamber this is, -1 for none
    int    in1, in2; // the two chambers that p is deepest in, -1 for none
    uint   cords;    // which cords are near, a bit for each
    uint2  buds;     // the same for buds
    float  thick;    // of the walls, 1 around large chambers
    float  alive;    // whether there are organs at all, 0 to 1
};

// How deep p is inside the chamber of an organ, in units, below 0 outside.
float inside(Organ o, float2 p)
{
    // A chamber that is not there yet is shut by the wall around it.
    float2 h = o.h * lerp(0.45, 1, o.here);
    float2 q = (p - o.c - (o.at - o.c) * (1 - o.here)) / h, q3 = q * q * abs(q);
    float  f = sqrt(sqrt(dot(q * q, q * q))) + 1e-3;
    float2 g = q3 / (f * f * f * h);
    return (1 - f) / max(length(g), 1e-5) - (1 - o.here) * 160;
}

// The vessels of an organ: a tree that splits in two again and again on its way out.
// Returns the height that they add and how much they shine.
float2 vessels(Organ o, float2 p)
{
    float2 q = p - o.at;
    float  r = max(length(q), 1), start = o.R * 0.92;
    float  a = atan2(q.y, q.x) / kTau + 0.5 + o.seed;
    a += 0.030 * sin(kTau * 2 * a + o.seed * 30) + 0.014 * sin(kTau * 5 * a + o.seed * 77);
    float level = max(log(r / start) / log(1.85), 0);
    float k = min(floor(level), 5), s = saturate(level - k);
    float n = 7 * exp2(k);
    float u = a * n, id = floor(u), x = frac(u) - 0.5;
    float side = x < 0 ? 0 : 1;
    id = fmod(id + n * 4, n);
    float grown  = smoothstep(0, 0.75, s);
    float across = abs(abs(x) - 0.25 * grown) / n * kTau * r;
    float fat = lerp(0.35 + 0.65 * hash1(float2(id, k + o.seed * 50)),
                     0.35 + 0.65 * hash1(float2(fmod(id * 2 + side, n * 2), k + 1 + o.seed * 50)), s);
    // Fluid is pushed along in swellings.
    float push = 1 + 0.16 * sin(r * 0.045 - data[1].z * kTau * 290 / 1024 + id * 1.7);
    float wide = clamp(o.R * 0.075, 3.5, 8) * exp2(-0.42 * (k + s)) * fat * push + 0.9;
    float d    = across / wide;
    float v    = exp(-d * d) * smoothstep(start * 0.95, start * 1.1, r);
    return float2(v * wide * 1.15, v * saturate(0.35 + fat * 0.75));
}

// A thick cord from organ to organ, through the wall.
void cords(float2 p, uint near1, inout float h, inout float shine)
{
    uint first = (uint)(data[2].z + 0.5);
    [loop] for (; near1 != 0; near1 &= near1 - 1) {
        uint   i = firstbitlow(near1);
        float4 e = data[first + i * 2], m = data[first + i * 2 + 1];
        float2 way = e.zw - e.xy;
        float  l = max(length(way), 1);
        way /= l;
        float2 q = p - e.xy;
        float  t = dot(q, way) / l;
        [branch] if (t > 0 && t < 1) {
            float  off  = (sin(t * kTau * 0.5) * m.x + sin(t * kTau * 1.5 + m.y) * m.x * 0.28 * sin(t * kTau * 0.5)) * l;
            float  c    = q.y * way.x - q.x * way.y - off;
            float  wide = m.z * (1 + 0.20 * sin(t * l * 0.030 - data[1].z * kTau * 170 / 1024 + m.y))
                        * (0.75 + 0.5 * pow(abs(t * 2 - 1), 2));
            float  d = c / wide;
            [branch] if (abs(d) < 3) {
                float v = sqrt(max(1 - d * d * 0.62, 0));
                h     = lerp(h, max(h, h * 0.72 + 12) + wide * 1.1 * v, smoothstep(1.55, 1.05, abs(d)));
                // It lies in a groove.
                h    -= 5 * exp(-pow((abs(d) - 1.5) / 0.35, 2));
                shine = max(shine, 0.55 * exp(-d * d * 3.5));
            }
        }
    }
}

// Height of the tissue, and what bg.hlsl gets in alpha.
float2 tissueAt(float2 p, Spot s)
{
    float2 pw = p + s.warp;
    // Large bodies of flesh that are there without any organ.
    float big   = tile(pw / kTile * 0.145 + 0.31, 0).r * 440;            // units to the nearest seam
    float mid   = tile((p + s.warp * 0.55) / kTile * 0.52 + 0.17, 0).r;  // 0 on a strand
    float4 fine = tile((p + s.bend * 0.6) / kTile * 1.15, s.lodFoam);

    // The chambers.
    float deep = -200;
    [branch] if (s.in1 >= 0)
        deep = inside(organAt((uint)s.in1), pw);
    [branch] if (s.in2 >= 0)
        deep = max(deep, inside(organAt((uint)s.in2), pw));
    // With the last organ gone the flesh goes back to its own hollows.
    deep = lerp(big - 62, deep, s.alive);

    float breath = 0.5 + 0.5 * slow(13, s.warp.x * 0.05) * 0.6 + 0.2 * slow(7.3, s.warp.y * 0.06);
    // Small chambers have thin walls, or no floor would be left for what hangs in them.
    float wall = saturate(((46 + 8 * breath) * s.thick - deep) / (58 * s.thick));
    float body = sqrt(saturate(1 - (1 - wall) * (1 - wall)));

    // The floor: low swells, and seams where the bodies below it meet.
    float seam  = exp(-big / 26);
    float floor0 = 26 + 9 * breath + 15 * s.warp.y / 60 + 22 * sqrt(saturate(big / 150)) * 0.6 + 26 * seam;
    // Long folds and pale vessels run over it, as in a stretched skin.
    float4 broad = tile((p + s.warp * 0.45) / kTile * 0.36 + 0.63, 0);
    float  h     = floor0 + 5 * sqrt(saturate(mid * 3)) + 15 * broad.g + 4.5 * broad.b;
    float  shine = 0.22 * broad.b;
    // Cysts, in groups, more of them toward the wall.
    float cyst = tile((p + s.bend * 0.3) / kTile * 0.34 + 0.11, 0).a
               * smoothstep(0.25, 0.55, s.warp.x / 60 + 0.45 * smoothstep(120, 10, deep));
    h     += 15 * cyst;
    shine  = max(shine, 0.30 * saturate(cyst - 0.5));

    // The wall swells in lobes, with a fold between them.
    float lobes = sqrt(saturate(mid * 2.6));
    float top   = 78 + 40 * lobes + 12 * breath + 9 * sqrt(saturate(fine.r * 2.4));
    h = lerp(h, top, body);

    // Holes with strands between them, in the flank of the wall and where it is thick.
    // Where they are, and how thick the strands, changes from place to place, and with it
    // whether it looks like sponge, like sinew or like plain flesh.
    float where = smoothstep(0.10, 0.50, wall) * smoothstep(-0.05, 0.30, s.bend.x / 26 + 0.4 * s.warp.y / 60);
    float thin  = 0.115 + 0.13 * s.bend.y / 26;
    float open  = smoothstep(thin, thin + 0.15, fine.r) * where;
    open = max(open, smoothstep(0.17, 0.32, mid) * smoothstep(0.35, 0.9, wall) * smoothstep(0.02, 0.25, -s.bend.x / 26));
    h -= open * (58 + 50 * body);

    [branch] if (s.own >= 0) {
        Organ  o = organAt((uint)s.own);
        float2 q = p - o.at;
        float  r = length(q), a = atan2(q.y, q.x) / kTau + 0.5;
        float2 v = vessels(o, p + s.bend * smoothstep(o.R, o.R * 2.2, r));
        float  low = (1 - 0.75 * body) * o.here;
        h     += v.x * low;
        shine  = max(shine, v.y * low);

        // The mantle lies over the floor, with folds that grow toward its frilled rim.
        float rim = rimOf(o, a), x = r / rim;
        [branch] if (x < 1.12) {
            float on    = smoothstep(1.0, 0.975, x);
            float folds = sin(kTau * 19 * a + s.bend.x * 0.10 + 2 * o.seed) * 0.6
                        + sin(kTau * 43 * a - s.bend.y * 0.16) * 0.4;
            float up    = x * x * x;
            float skin  = floor0 * 0.35 + 24 + 20 * up * up + folds * (1.2 + 5.5 * up * (1 + 1.6 * o.squeeze))
                        + v.x * 0.45;
            // The rim curls down again.
            skin -= 11 * smoothstep(0.93, 1.0, x);
            h     = lerp(h - 9 * exp(-pow((x - 1.03) / 0.045, 2)), max(skin, h * 0.4), on);
            shine = lerp(shine, v.y * 0.55, on);
            open *= 1 - on;
        }
        // The front of a message, and the bulge of a call on its way out.
        float f1 = (r - o.R - o.struck * 420) / 60, f2 = (r - o.R - o.since * 520) / 40;
        h += 16 * o.blow * exp(-f1 * f1) * exp(-o.struck * 1.3) + 5 * o.power * exp(-f2 * f2) * exp(-o.since * 1.6);
    }
    cords(p, s.cords, h, shine);

    uint firstBud = (uint)(data[0].w + 0.5);
    [loop] while (any(s.buds != 0)) {
        uint b;
        if (s.buds.x != 0) {
            b        = firstbitlow(s.buds.x);
            s.buds.x &= s.buds.x - 1;
        } else {
            b        = 32 + firstbitlow(s.buds.y);
            s.buds.y &= s.buds.y - 1;
        }
        float4 u = data[firstBud + b * 2];
        float  r = length(p - u.xy) / max(u.z, 1);
        [branch] if (r < 2.4) {
            float on = smoothstep(1.9, 1.7, r) * u.w;
            h = lerp(h, h * 0.45 + 24 + 10 * smoothstep(1.0, 1.7, r) + 1.5 * sin(r * 22), on);
            open *= 1 - on;
        }
    }
    return float2(h, open > 0.02 ? -open : shine);
}

float4 psBake(Full i) : SV_Target
{
    [branch] if (which == 0)
        return drawTile((i.uv - kGutter) / (1 - 2 * kGutter));

    float2 p = (i.uv * 2 - 1) * bakeHalf();
    Spot   s;
    float2 w1 = soft2(p / 330 + 3.7), w2 = soft2(p / 118 + 9.1);
    // The flesh works slowly, each place in its own time.
    w1 += 0.10 * float2(slow(19, w2.x * 3), slow(23, w2.y * 3));
    w2 += 0.10 * float2(slow(14, w1.y * 5), slow(16, w1.x * 5));
    s.warp    = w1 * 54 + w2 * 24;
    s.bend    = w2 * 26;
    s.lodFoam = 0;
    s.own     = -1;
    s.in1     = s.in2 = -1;
    s.cords   = 0;
    s.buds    = 0;
    s.alive   = 0;
    float best = -1e6, first = -1e6, second = -1e6;
    uint  n    = organCount();
    [loop] for (uint k = 0; k < n; k++) {
        Organ o  = organAt(k);
        float in0 = inside(o, p + s.warp);
        s.alive = max(s.alive, saturate(o.here * 2));
        if (in0 > first) {
            second = first;
            s.in2  = s.in1;
            first  = in0;
            s.in1  = (int)k;
        } else if (in0 > second) {
            second = in0;
            s.in2  = (int)k;
        }
        // The mantle is always that of its own organ, whatever the wall does.
        float d = max(in0, (o.M * 1.12 * o.here - length(p - o.at)) * 4);
        if (d > best) {
            best  = d;
            s.own = (int)k;
        }
    }
    // From all chambers around, by how near they are, so that it changes without a step.
    float2 sum = float2(1e-6, 1e-6);
    [loop] for (uint j = 0; j < n; j++) {
        Organ o = organAt(j);
        float away = length(max(abs(p - o.c) - o.h, 0));
        sum += float2(lerp(0.62, 1, smoothstep(110, 330, min(o.h.x, o.h.y))), 1) * exp(-away / 45);
    }
    s.thick = sum.x / sum.y;
    // What is near is looked up once and not for each of the three heights.
    uint firstCord = (uint)(data[2].z + 0.5), cordCount = min((uint)(data[2].w + 0.5), 32);
    [loop] for (uint c = 0; c < cordCount; c++) {
        float4 to = data[firstCord + c * 2], m = data[firstCord + c * 2 + 1];
        float2 way = to.zw - to.xy, q = p - to.xy;
        float  l = max(length(way), 1), t = dot(q, way) / l, off = abs(q.y * way.x - q.x * way.y) / l;
        if (t > -2 && t < l + 2 && off < abs(m.x) * 1.3 * l + m.z * 4.6)
            s.cords |= 1u << c;
    }
    uint firstBud = (uint)(data[0].w + 0.5), buds = min(budCount(), 64);
    [loop] for (uint b = 0; b < buds; b++) {
        float3 u = data[firstBud + b * 2].xyz;
        if (length(p - u.xy) < max(u.z, 1) * 2.4 + 2) {
            if (b < 32) s.buds.x |= 1u << b;
            else        s.buds.y |= 1u << (b - 32);
        }
    }
    float  e  = 0.9;
    // The warp is smooth, so its slope is not needed here.
    float2 h0 = tissueAt(p, s);
    float  hx = tissueAt(p + float2(e, 0), s).x, hy = tissueAt(p + float2(0, e), s).x;
    return float4(h0.x, (hx - h0.x) / e, (hy - h0.x) / e, h0.y);
}
