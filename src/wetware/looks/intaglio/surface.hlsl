// Kinds: 1 the clay, 2 a polished seal, 3 a red-hot seal, 4 dull steel, 5 the message's ball,
//        6 the furrow of a message: prm = half width, how open, length ploughed so far,
//        7 wire, 8 the groove of a subagent: prm = half length, half width, strength
//
// The furrow and the grooves are thin sheets on the slab with the same clay on them, so
// that only their own pixels pay for them.
#include "clay.hlsli"

float poolAt(float2 p)
{
    float2 q = (p - data[8].xy) / data[8].zw;
    float  r = dot(q, q);
    float  c = smoothstep(0.0, 1.0, (p.x - data[9].x) / data[9].y + max(data[9].z - p.y, 0) / data[9].w);
    return (exp(-r * r * 0.75) * 0.97 + 0.03) * lerp(0.16, 1, c);
}

int laneOf(float z)
{
    int n = lanes();
    for (int i = 0; i < n; i++)
        if (z > data[kLanesAt + i * kLaneSize + 3].y)
            return i;
    return n - 1;
}

// The light that dimming leaves here, soft from lane to lane.
float levelAt(int lane, float z)
{
    static const float kSoft = 14;
    float outside = data[0].z;
    if (lane < 0)
        return outside;
    Lane  l    = laneAt(lane);
    float up   = lane > 0 ? data[kLanesAt + (lane - 1) * kLaneSize + 1].z : outside;
    float down = lane + 1 < lanes() ? data[kLanesAt + (lane + 1) * kLaneSize + 1].z : outside;
    float v    = lerp(l.b.z, up, 0.5 * saturate(1 - (l.d.x - z) / kSoft));
    v          = lerp(v, down, 0.5 * saturate(1 - (z - l.d.y) / kSoft));
    // Above the first and below the last it goes on into the dark.
    if (lane == 0 && z > l.d.x)
        v = lerp(v, outside, saturate((z - l.d.x) / 60));
    if (lane + 1 == lanes() && z < l.d.y)
        v = lerp(v, outside, saturate((l.d.y - z) / 60));
    return v;
}

// Height, slope along x, slope along z of the grains, from 0 to 1.
float3 grainsAt(int lane, Lane l, float2 p)
{
    float age = (l.a.z - p.x) / l.a.w, span = l.a.x - l.a.y, v = (p.y - l.a.y) / span;
    float q   = age - l.b.x + 1;
    if (age < 0 || q >= kFields || v <= 0.01 || v >= 0.99)
        return 0;
    float3 g = baked1.SampleLevel(smpClamp, float2(q / kFields, (lane + v) * data[0].y), 0).xyz;
    return float3(g.x, -g.y / l.a.w, g.z / span);
}
float grainHeight(int lane, Lane l, float2 p)
{
    float age = (l.a.z - p.x) / l.a.w, v = (p.y - l.a.y) / (l.a.x - l.a.y);
    float q   = age - l.b.x + 1;
    if (age < 0 || q >= kFields || v <= 0.01 || v >= 0.99)
        return 0;
    return baked1.SampleLevel(smpClamp, float2(q / kFields, (lane + v) * data[0].y), 0).x;
}

// Furrow: 0 to 1 across it, and the ridges beside it.
float2 furrow(float d, float wide, float open)
{
    float x   = abs(d), k = wide / 40;
    float in_ = smoothstep(wide + 5 * k, wide - 5 * k, x);
    float rim = (x - wide - 11 * k) / (8 * k);
    return float2(in_, exp(-rim * rim)) * open;
}
float ploughed(float h, float d, float wide, float open)
{
    float2 f = furrow(d, wide, open);
    return lerp(h, -10, f.x) + 7 * f.y;
}

float groove(float2 q, float4 prm)
{
    float z  = abs(q.y), k = prm.y / 6.2;
    float on = smoothstep(-prm.x - 3, -prm.x + 3, q.x) * smoothstep(prm.x + 4, prm.x - 4, q.x) * prm.z;
    float r  = (z - prm.y - 2 * k) / (2.2 * k);
    return (2 * exp(-r * r) - 4.5 * smoothstep(prm.y + 1.5, prm.y - 1.5, z)) * on;
}

void clay(inout Surf s, In i, int kind)
{
    // The sheets lie a little above the slab. What they show lies in it.
    float3 E = eyePlace(), way = i.P - E;
    float2 p    = E.xz - way.xz * (E.y / way.y);
    float  pool = poolAt(p);
    int    lane = lanes() > 0 ? laneOf(p.y) : -1;
    Lane   l    = laneAt(max(lane, 0));
    float  lv   = levelAt(lane, p.y);

    float2 uv   = bakedAt(p);
    float4 b    = baked0.SampleLevel(smpClamp, uv, 0);
    float  dry  = saturate(b.w), crack = saturate(b.w - 1);
    float  h0   = b.z, grain = 0, strong = 0;
    float2 sl   = b.xy;
    bool   work = lane >= 0 && p.x < l.c.z + 60;   // where anything stands up
    if (work) {
        strong   = l.b.w * (1 - 0.35 * dry);
        float3 g = grainsAt(lane, l, p);
        grain    = g.x;
        h0 += g.x * strong;
        sl += g.yz * strong * 0.95;
        // The blow of a call runs along the lane as a ridge. Only through what has been
        // pressed, never under the words.
        for (int k = 0; k < 2; k++) {
            float4 r = data[kLanesAt + lane * kLaneSize + 4 + k];
            [branch] if (r.z > 0.05) {
                float x = (l.c.z - p.x - r.x) / r.y;
                float h = r.z * exp(-x * x) * smoothstep(l.a.y - 20, l.a.y + 10, p.y) *
                          smoothstep(l.a.x + 20, l.a.x - 10, p.y) * smoothstep(20, -40, p.x - l.c.z);
                h0 += h;
                sl.x += h * 2 * x / r.y;
            }
        }
    }

    float  open = 0, d = 0, wide = 1;
    float2 across = 0;
    if (kind == 8) {
        float2 q = i.L.xz;
        float  e = 0.8;
        h0 += groove(q, s.prm);
        sl += float2(groove(q + float2(e, 0), s.prm) - groove(q - float2(e, 0), s.prm),
                     groove(q + float2(0, e), s.prm) - groove(q - float2(0, e), s.prm)) / (2 * e);
    } else if (kind == 6) {
        wide = s.prm.x;
        d    = (i.uv.x * 2 - 1) * wide * 1.62;
        // Which way is across, from how the distance changes over the pixels.
        float2 px = ddx(p), py = ddy(p);
        float  dx = ddx(d), dy = ddy(d), det = px.x * py.y - px.y * py.x;
        across    = float2(dx * py.y - dy * px.y, dy * px.x - dx * py.x) / (abs(det) < 1e-6 ? 1e-6 : det);
        across   /= max(length(across), 1e-4);
        float at  = i.uv.y * s.prm.w;
        open      = s.prm.y * smoothstep(s.prm.z + 6, s.prm.z - 26, at) * smoothstep(0, 40, at);
        float  e  = 0.8;
        float2 f  = furrow(d, wide, open);
        sl        = sl * (1 - f.x) + across * ((ploughed(h0, d + e, wide, open) - ploughed(h0, d - e, wide, open)) / (2 * e));
        h0        = ploughed(h0, d, wide, open);
    }
    float3 N = normalize(float3(-sl.x, -1, -sl.y));

    // The low light: what stands towards it throws a shadow.
    float shade = 1;
    [branch] if (work) {
        static const int   kSteps = 11;
        static const float kStep  = 2.8;
        float2 to = data[7].xy;
        float2 du = (bakedAt(p + to * (kSteps * kStep)) - uv) / kSteps;
        [loop] for (int k = 1; k <= kSteps; k++) {
            float  t = (k - 0.15) * kStep;
            float2 q = p + to * t;
            float  o = baked0.SampleLevel(smpClamp, uv + du * (k - 0.15), 0).z + grainHeight(lane, l, q) * strong;
            if (open > 0)
                o = ploughed(o, d + dot(across, to) * t, wide, open);
            shade = min(shade, saturate(1 - (o - h0 - t * data[7].z) * 0.6));
        }
    }

    // The same line for all lanes, or the clay would have a step where two of them meet.
    float  words = lane >= 0 ? smoothstep(data[7].w - 270, data[7].w - 50, p.x) : 0;
    float  damp  = n3(float3(p * 0.006, 2 + time * 0.02));
    float3 wet   = lerp(float3(0.040, 0.030, 0.023), float3(0.066, 0.050, 0.038), damp);
    float3 col   = lerp(wet, float3(0.082, 0.077, 0.073), dry);
    // Fresh clay under the words is much darker still, or the smallest of them drown in it.
    col *= lerp(1, 0.17, words);
    // Pressed clay is wetter and darker in its depth, pale on what stands up.
    float raised = saturate((h0 + 7) / 15);
    col *= lerp(0.45, 5.0, raised * raised * raised);
    // The grains have been polished by the steel and dry first.
    col = lerp(col, float3(0.36, 0.265, 0.185), smoothstep(0.25, 0.95, grain) * lerp(0.85, 0.35, dry) * saturate(strong));
    float rough = lerp(0.30 + 0.16 * damp, 0.95, dry);
    col *= 1 - 0.72 * crack * lerp(1, 0.25, words);
    col *= lerp(1, 0.74, dry);
    if (open > 0) {
        float in_ = furrow(d, wide, open).x;
        col   = lerp(col, float3(0.012, 0.010, 0.009), in_);
        rough = lerp(rough, 0.80, in_);  // flat, so a wet shine would lie on all of it at once
        shade = lerp(shade, 1, in_ * 0.5);
    }
    float lit_ = pool * lv;
    s.N     = N;
    s.color = col * lit_ * lerp(0.34, 1, shade);
    s.metal = 0;
    s.rough = lerp(0.85, rough, saturate(lit_ * 1.3));
    s.ao    = lerp(0.35, 1, pool) * lerp(0.5, 1, shade) * lv * lerp(1, 0.28, words);
    if (open > 0)
        s.ao *= lerp(1, 0.4, furrow(d, wide, open).x);   // deep, and it has words on it
    // Clay under a red-hot seal glows a little by itself, also beyond the lane.
    for (int j = max(lane - 1, 0); j <= min(lane + 1, lanes() - 1); j++) {
        float4 a = data[kLanesAt + j * kLaneSize], c = data[kLanesAt + j * kLaneSize + 2];
        [branch] if (c.w > 0) {
            float2 off = abs(p - float2(c.z, (a.x + a.y) * 0.5)) - float2(c.y * 0.5, (a.x - a.y) * 0.5 - 6);
            s.light += float3(0.8, 0.012, 0.003) * (c.w * (1 - 0.9 * words) * exp(-length(max(off, 0)) / (c.y * 0.45)));
        }
    }
}

void seal(inout Surf s, In i)
{
    int    lane = (int)(s.prm.x + 0.5);
    float  r = s.prm.y, hy = s.prm.z;
    Lane   l = laneAt(lane);
    float  pool = lerp(0.35, 1, poolAt(i.P.xz));
    float3 axis = float3(0, 0, 1);
    float  rad  = length(i.L.xz);
    bool   side = abs(i.L.y) < hy - 6 && rad > r * 0.9;
    float  g    = 0;
    if (side) {
        // The same field as in the clay, cut into the steel: what the seal prints.
        float a = (atan2(i.L.z, i.L.x) / kTau + 0.5) * kTau * r / l.a.w;
        float v = 0.5 + i.L.y / (2 * (hy - 9)), q = a - l.b.x + 1;
        if (v > 0.02 && v < 0.98 && q < kFields) {
            float3 e = baked1.SampleLevel(smpClamp, float2(q / kFields, (lane + v) * data[0].y), 0).xyz;
            g        = e.x;
            // Fades where a field is only a few pixels wide.
            float  k = saturate(l.a.w / pixelSize(i) / 10 - 0.3);
            float3 tangent = normalize(cross(axis, s.N) + 1e-5);
            s.N = normalize(s.N - tangent * (e.y * 0.033 * k) + axis * (e.z * 0.0054 * k));
        }
        s.ao    *= lerp(1, 0.45, saturate(g));
        s.rough += 0.10 * saturate(g);
    }
    // Fine lines of the lathe on the caps.
    if (!side)
        s.N = normalize(s.N + 0.05 * sin(rad * 2.2) * saturate(1.6 / pixelSize(i) - 0.6) * normalize(i.P - eyePlace()));
    // The glow comes and goes a little, and never lets the bare steel through.
    float hot_ = s.kind > 2.5 && s.kind < 3.5 ? s.prm.w : 0, hotness = saturate(hot_ * 1.6);
    // The clay mirrored in the lower half.
    float3 V = normalize(eyePlace() - i.P);
    float3 R = reflect(-V, s.N);
    float  down = smoothstep(-0.05, 0.6, R.y);
    s.light += s.color * float3(0.13, 0.095, 0.068) * (down * pool * 0.8 * s.ao * (1 - hotness));
    if (hotness > 0) {
        float n = n3(i.L * 0.045 + float3(0, time * 0.25, 0));
        // Hottest where it lies on the clay, darker along the ridge that has cooled.
        float low = saturate(0.5 + 0.5 * s.N.y);
        float hot = lerp(0.60, 1.30, n) * lerp(1, 0.06, saturate(g * 1.5)) * lerp(0.30, 1.6, low * low);
        // Cooler where the surface turns away, so that it stays round.
        hot *= lerp(0.18, 1, pow(saturate(dot(s.N, V)), 1.3));
        s.metal = lerp(s.metal, 0.3, hotness);
        // Dull while it glows, or the sun would bleach the red.
        s.rough = lerp(s.rough, 0.6, hotness);
        s.ao   *= lerp(1, 0.6, hotness);
        s.light += float3(1.0, 0.016, 0.004) * (hot * hot_);
    }
    s.color = lerp(s.color * pool, float3(0.10, 0.008, 0.005), hotness);
}

void surface(inout Surf s, In i)
{
    int kind = (int)(s.kind + 0.5);
    if (kind == 1 || kind == 6 || kind == 8) {
        clay(s, i, kind);
    } else if (kind == 2 || kind == 3) {
        seal(s, i);
    } else if (kind == 4 || kind == 5 || kind == 7) {
        float k = lerp(0.12, 1, poolAt(i.P.xz));
        if (kind == 7) {
            // A thin wire: the sun's shadow map is too coarse for it and would dash it.
            s.light += s.color * (0.10 + 0.30 * saturate(-s.N.y));
            s.color *= 0.12;
            s.rough  = 0.7;
        }
        s.color *= k;
        s.light *= k;
        s.ao *= k;
    }
}
