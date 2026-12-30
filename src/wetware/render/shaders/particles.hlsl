// Particles without a state: where one is follows from its emitter, its number and
// the clock. The fields are those of struct Emitter in draw/canvas.h.
//
// `spreadX`, `spreadY` and `depth` are half the box, so it reaches from at - spread to
// at + spread. `size` is about how wide the light looks: the sprite is soft and its
// quad twice as wide.
#include "common.hlsli"

// Has to match struct EmitterData in renderer.cpp.
struct Emitter {
    float3 at;
    float  depth;
    float3 spreadX;
    float  ball;
    float3 spreadY;
    float  width;
    float3 a;
    float  from;
    float3 b;
    float  to;
    float3 c;
    float  along;
    float3 d;
    float  pull;
    float3 velocity;
    float  outward;
    float3 gravity;
    float  swirl;
    float3 target;
    float  wander;
    float  drag;
    float  life;
    float  vary;
    float  age;
    float  stagger;
    float  size;
    float  sizeEnd;
    float  stretch;
    float4 color;
    float4 colorEnd;
    float  twinkle;
    uint   seed0;
    uint   seed1;
    float  lit;
};
StructuredBuffer<Emitter> emitters : register(t4);

struct Vary {
    float4                 pos  : SV_Position;
    float2                 at   : TEXCOORD0;   // along and across the path, in pixels
    nointerpolation float2 size : TEXCOORD1;   // length, radius
    nointerpolation float3 col  : COLOR0;
};

// Jarzynski and Olano 2020.
uint3 scramble(uint3 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return v;
}

float3 random(uint3 v) { return (scramble(v) >> 8) * (1.0 / 16777216.0); }

float3 direction(float2 r)
{
    float z = r.x * 2 - 1, s = sqrt(saturate(1 - z * z));
    return float3(s * cos(r.y * kTau), s * sin(r.y * kTau), z);
}

// A flow without sources or drains, so that wandering particles never bunch up.
float3 flow(float3 p)
{
    return float3(sin(p.z) + cos(p.y), sin(p.x) + cos(p.z), sin(p.y) + cos(p.x));
}

float3 curveAt(Emitter e, float t)
{
    float u = 1 - t;
    return e.a * (u * u * u) + e.b * (3 * u * u * t) + e.c * (3 * u * t * t) + e.d * (t * t * t);
}

float3 placeAt(Emitter e, float age, float life, float3 r0, float3 r1)
{
    float  u     = saturate(age / life);
    float3 any_  = direction(r1.xy);
    float3 base  = e.at;
    float3 start;
    if (e.along > 0) {
        base  = curveAt(e, lerp(e.from, e.to, u));
        start = base + any_ * (e.width * sqrt(r0.x));
    } else {
        float3 r = r0 * 2 - 1;
        start    = base + e.spreadX * r.x + e.spreadY * r.y + float3(0, 0, e.depth * r.z) +
                any_ * e.ball;
    }

    float3 away = start - base;
    float  l    = length(away);
    away        = l > 1e-3 ? away / l : any_;

    float  run = e.drag > 1e-4 ? (1 - exp(-e.drag * age)) / e.drag : age;
    float3 p   = start + (e.velocity + away * e.outward) * run + e.gravity * (0.5 * age * age);

    if (e.swirl != 0) {
        float s, c;
        sincos(e.swirl * kTau * age, s, c);
        float2 q = p.xy - base.xy;
        p.xy     = base.xy + float2(q.x * c - q.y * s, q.x * s + q.y * c);
    }
    if (e.wander > 0) {
        // Neighbours share the flow, and it starts from nothing.
        float3 w = p / (e.wander * 3 + 40) + float3(0.31, 0.23, 0.17) * age + r1.z * 0.8;
        float3 f = flow(w) + 0.5 * flow(w * 2.3 + 1.7);
        p += f * (e.wander * 0.5 * (1 - exp(-1.5 * age)));
    }
    if (e.pull > 0)
        p = lerp(p, e.target, pow(u, 2 / e.pull));
    return p;
}

Vary vsParticle(uint which : FIRST, uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    static const float2 kCorner[6] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};

    Vary o = (Vary)0;
    o.pos  = float4(2, 2, 2, 1);   // nothing, unless it turns out to be alive

    Emitter e     = emitters[which];
    uint    index = iid * particleStep;
    uint3   key   = uint3(index, e.seed0, e.seed1);
    float   life  = e.life * (1 - e.vary * random(key).x);
    float   age, round_ = 0;

    if (e.age < 0) {
        // Whole numbers of lives fit into the period of the clock, so nothing jumps
        // when that starts over, and the clock never gets too large for a float.
        float lives = max(round(kClockPeriod / life), 1);
        life        = kClockPeriod / lives;
        float at    = clock / life + frac(index * 0.61803399 + (e.seed0 & 0xffff) / 65536.0);
        round_      = floor(at);
        age         = (at - round_) * life;
        round_      = round_ >= lives ? round_ - lives : round_;
    } else {
        age = e.age - e.stagger * random(key + 7u).y;
    }
    if (age < 0 || age >= life)
        return o;

    uint3  k  = key + uint3(0, (uint)round_ * 7919u, 0);
    float3 r0 = random(k + 101u), r1 = random(k + 211u);
    float  u  = age / life;

    float3 scene = placeAt(e, age, life, r0, r1);
    float3 push  = shockPush(scene);
    float3 head  = toView(scene + push);
    float  depth = dist + head.z;
    float  z     = head.z + eye.z;
    float  light = exp(-max(z - fog.y, 0) / fog.x) * saturate(depth / (dist * 0.35));
    if (!(light > 0.001))   // also when it is not a number
        return o;

    // Nobody sees one begin or end, except that a burst begins at once.
    light *= smoothstep(0, 0.12, 1 - u);
    if (e.age < 0)
        light *= smoothstep(0, 0.10, u);
    light *= 1 - e.twinkle * (0.5 + 0.5 * sin(age * (5 + 9 * r1.x) + r1.y * kTau));

    float2 sh = onScreen(head), st = sh;
    if (e.stretch > 0)
        st = onScreen(toView(placeAt(e, max(age - e.stretch, 0), life, r0, r1) + push));

    // Smaller than a pixel, or out of focus: larger and dimmer, with the same light.
    float radius = max(lerp(e.size, e.sizeEnd, u) * sizeAt(head.z), 0);
    float shown  = max(radius, 1.1 * pixel) + min(fog.w * abs(z - fog.y), dofMost);
    light *= (radius * radius) / (shown * shown);

    float2 d   = sh - st;
    float  len = length(d);
    d          = len > 0.01 ? d / len : float2(1, 0);

    float2 c  = kCorner[vid];
    float2 at = float2(lerp(-shown, len + shown, c.x), lerp(-shown, shown, c.y));
    float2 s  = st + d * at.x + float2(-d.y, d.x) * at.y;
    float3 col = lerp(e.color.rgb, e.colorEnd.rgb, u) * light;
    if (e.lit > 0)
        col *= lightAt(scene);
    if (any((asuint(float4(s, len, shown)) & 0x7f800000) == 0x7f800000) ||
        any((asuint(col) & 0x7f800000) == 0x7f800000))
        return o;

#ifdef WET_SOLID
    o.pos  = clipPos(s, depth);
#else
    o.pos  = clipPos(s);
#endif
    o.at   = at;
    o.size = float2(len, shown);
    o.col  = col;
    return o;
}

float4 psParticle(Vary i) : SV_Target
{
    float len = i.size.x, radius = i.size.y;
    float x   = max(max(-i.at.x, i.at.x - len), 0);
    float r2  = saturate(1 - (x * x + i.at.y * i.at.y) / (radius * radius));
    // A long one fades towards its tail.
    float tail = lerp(1, saturate(i.at.x / max(len, 1e-3)), saturate(len / radius * 0.5));
    return float4(min(i.col * (r2 * r2 * tail), 1000), 0);
}
