// The tile of small structure for baked0. It is drawn once, so it may cost what it wants.
// p runs from 0 to 1 over the tile, and everything repeats after that.
#ifndef WET_TISSUE_TILE_HLSLI
#define WET_TISSUE_TILE_HLSLI

float4 tileHash(int2 c, int n, uint seed)
{
    uint3 v = uint3((uint2)(c + n * 4) % (uint)n, seed)* 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return float4(v & 0xffffu, (v.x >> 16) ^ (v.y >> 16)) / 65535.0;
}

// Gradient noise, about -1 to 1.
float tileNoise(float2 p, int n, uint seed)
{
    p *= n;
    float2 i = floor(p), f = p - i, w = f * f * f * (f * (f * 6 - 15) + 10);
    float  v[4];
    [unroll] for (int k = 0; k < 4; k++) {
        int2   o = int2(k & 1, k >> 1);
        float  a = tileHash((int2)i + o, n, seed).x * 6.2831853;
        v[k] = dot(float2(cos(a), sin(a)), f - o);
    }
    return lerp(lerp(v[0], v[1], w.x), lerp(v[2], v[3], w.x), w.y) * 1.5;
}

float tileFbm(float2 p, int n, uint seed)
{
    float a = 0.5, s = 0;
    [unroll] for (int k = 0; k < 5; k++, a *= 0.5, n *= 2)
        s += a * tileNoise(p, n, seed + k);
    return s;
}

// Sharp ridges with fine ones between them.
float tileRidges(float2 p, int n, uint seed)
{
    float a = 0.5, s = 0, was = 1;
    [unroll] for (int k = 0; k < 5; k++, a *= 0.52, n *= 2) {
        float r = 1 - abs(tileNoise(p, n, seed + k));
        r *= r;
        s += a * r * was;
        was = saturate(r * 1.4);
    }
    return s;
}

// Distance to the border between two cells, to the middle of the cell, and a number of the
// cell. Both distances are in cells.
float3 tileCells(float2 p, int n, uint seed, float loose)
{
    p *= n;
    float2 i = floor(p), f = p - i, mr = 0, mg = 0;
    float  best = 8, id = 0;
    [loop] for (int y = -1; y <= 1; y++)
        [loop] for (int x = -1; x <= 1; x++) {
            float4 h = tileHash((int2)i + int2(x, y), n, seed);
            float2 r = float2(x, y) + 0.5 + (h.xy - 0.5) * loose - f;
            float  d = dot(r, r);
            if (d < best) {
                best = d;
                mr   = r;
                mg   = float2(x, y);
                id   = h.w;
            }
        }
    // Smooth where three borders meet, so that strands get webs between them.
    float e = 0;
    [loop] for (int y2 = -2; y2 <= 2; y2++)
        [loop] for (int x2 = -2; x2 <= 2; x2++) {
            float2 g = mg + float2(x2, y2);
            float4 h = tileHash((int2)i + (int2)g, n, seed);
            float2 r = g + 0.5 + (h.xy - 0.5) * loose - f;
            float2 w = r - mr;
            if (dot(w, w) > 1e-5)
                e += exp(-16 * dot(0.5 * (mr + r), normalize(w)));
        }
    return float3(max(-log(max(e, 1e-9)) / 16, 0), sqrt(best), id);
}

float4 drawTile(float2 p)
{
    float2 w1 = float2(tileFbm(p, 4, 11), tileFbm(p, 4, 23));
    float2 w2 = float2(tileFbm(p, 9, 37), tileFbm(p, 9, 41));

    float foam = tileCells(p + w1 * 0.050 + w2 * 0.012, 8, 3, 0.86).x;

    // Wrinkles that follow each other around, because the warp is itself warped.
    float2 q       = p + w1 * 0.16 + w2 * 0.05;
    float  wrinkle = tileRidges(q, 6, 71) * 0.75 + 0.25 * tileRidges(p + w2 * 0.09, 17, 79);

    // Capillaries: borders of cells at three sizes, thinner and paler with each, and gone in
    // places.
    float2 c  = p + w1 * 0.075 + w2 * 0.040;
    float  a  = tileCells(c, 5, 101, 0.95).x, b = tileCells(c + w2 * 0.02, 13, 103, 0.95).x;
    float  d  = tileCells(c + w2 * 0.03, 31, 107, 0.95).x;
    float  g1 = smoothstep(-0.30, 0.25, tileFbm(p, 5, 113)), g2 = smoothstep(-0.12, 0.30, tileFbm(p, 7, 127));
    float  cap = max(max(exp(-pow(a / 0.030, 2)), 0.75 * g1 * exp(-pow(b / 0.055, 2))),
                     0.50 * g2 * exp(-pow(d / 0.10, 2)));

    // Bumps of unlike size, close together in some places and flat in others.
    float3 k = tileCells(p + w2 * 0.010, 46, 131, 0.80);
    float3 l = tileCells(p + w2 * 0.014, 23, 137, 0.90);
    float  bump = sqrt(saturate(1 - pow(k.y / (0.32 + 0.26 * k.z), 2))) * (0.5 + 0.5 * k.z);
    bump = max(bump * smoothstep(-0.15, 0.30, tileFbm(p, 6, 139)),
               1.2 * sqrt(saturate(1 - pow(l.y / 0.42, 2))) * step(0.80, l.z));
    return float4(foam, wrinkle, cap, bump);
}

#endif
