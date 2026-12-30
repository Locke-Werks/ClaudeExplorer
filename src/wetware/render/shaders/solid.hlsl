// Solid, lit matter. psSolid and psGlass are compiled once for each look, because the
// look's looks/<id>/surface.hlsl is a part of them:
//
//     void surface(inout Surf s, In i)
//
// may change everything about the material of a pixel. What it gets is described at
// Surf and In. With `#define WET_BENDS` in it, it also has
//
//     void bend(inout float3 p, inout float3 n, float2 uv, SolidInst s)
//
// which moves the vertices of Solids::mesh(..., bent) in their own axes, before size and
// place, and vsSolid and vsShadow are compiled for the look as well.
//
// The surface.hlsl for all others is in the folder plain, and changes nothing.
#include "matter.hlsli"

StructuredBuffer<SolidInst> solids : register(t5);

Texture2D shadowMap : register(t6);
Texture2D aoMap     : register(t7);
Texture2D behind    : register(t8);   // the picture without glass

struct VsIn {
    float3 p    : POSITION;
    float3 n    : NORMAL;
    float2 uv   : TEXCOORD0;
    uint   inst : INST;
};
struct In {
    float4               pos : SV_Position;
    float3               P   : TEXCOORD0;   // in the scene
    float3               N   : NORMAL;
    float3               L   : TEXCOORD1;   // in the thing's own axes, in units, from its middle
    float2               uv  : TEXCOORD2;   // free forms and meshes only
    float                w   : TEXCOORD3;   // depth from the eye in pixels
    nointerpolation uint id  : TEXCOORD4;
    bool                 front : SV_IsFrontFace;
};
struct Vs {
    float4               pos : SV_Position;
    float3               P   : TEXCOORD0;
    float3               N   : NORMAL;
    float3               L   : TEXCOORD1;
    float2               uv  : TEXCOORD2;
    float                w   : TEXCOORD3;
    nointerpolation uint id  : TEXCOORD4;
};

struct Surf {
    float3 color;    // albedo, linear
    float  rough, metal;
    float3 light;    // light of its own
    float  soft;     // light that comes through from behind
    float3 N;        // in the scene, length 1
    float  ao;       // multiply it to darken cracks
    float  alpha;    // glass: how much it hides
    // read only
    float  kind, scale;
    float4 prm;      // Mat::p
};

// ---------------------------------------------------------------- helpers for looks

// Dents and grain: turns the normal by the slope of h around the pixel.
float3 bumped(float3 N, float3 P, float h, float strength)
{
    float3 px = ddx(P), py = ddy(P);
    float3 r1 = cross(py, N), r2 = cross(N, px);
    float  d  = dot(px, r1);
    float3 g  = (ddx(h) * r1 + ddy(h) * r2) * sign(d);
    return normalize(abs(d) * N - g * strength);
}

// How many units one pixel covers there, seen from the front. A pattern finer than about
// two of them flickers, so fade it out.
float pixelSize(In i) { return i.w / (dist * unit); }

// How much of the sun reaches P, 0 to 1. N is the normal of the form, px the pixel.
float shadowAt(float3 P, float3 N, float2 px);

#include "surface.hlsl"

// ---------------------------------------------------------------- vertices

// The meshes: a box has the sign of its corner in p and the direction of its rounded
// edge in n. See makeMeshes in renderer.cpp.
void place(VsIn v, SolidInst s, out float3 P, out float3 N, out float3 L)
{
    int    mesh = (int)(s.mesh + 0.5);
    float3 l, n = v.n;
    if (mesh >= 3) {
        float3 size = float3(s.hx, s.hy, s.hz);
        l           = v.p;
#ifdef WET_BENDS
        if (mesh == 4)
            bend(l, n, v.uv, s);
#endif
        l *= size;
        n = normalize(n / size);
    } else if (mesh == 0) {
        l = v.p * (float3(s.hx, s.hy, s.hz) - s.round) + n * s.round;
    } else if (mesh == 1) {
        // p.xz is the direction around, p.y the end, n the rounded edge.
        l        = float3(v.p.x * (s.hx - s.round), v.p.y * (s.hy - s.round), v.p.z * (s.hx - s.round)) + n * s.round;
        float up = 0.5 - 0.5 * l.y / max(s.hy, 1e-3);
        float k  = 1 + s.taper * up;
        l.xz *= k;
        n.y -= length(n.xz) * (-s.taper * s.hx / max(2 * s.hy, 1e-3));
        n    = normalize(n);
    } else {
        l = float3(v.p.x * s.hx, 0, v.p.z * s.hx) + n * s.hy;
    }
    L = l;
    P = s.o + s.ux * l.x + s.uy * l.y + s.uz * l.z;
    N = s.ux * n.x + s.uy * n.y + s.uz * n.z;
}

// Depth runs from 1 near the eye to 0 far away.
float4 clip3(float3 view_)
{
    float w = dist + view_.z;
    return float4((view_.x * dist + rot.z * w) / view.x * 2, -(view_.y * dist + rot.w * w) / view.y * 2, dist * 0.08, w);
}

Vs vsSolid(VsIn v, uint iid : SV_InstanceID)
{
    Vs        o;
    uint      id = firstSolid + iid + v.inst;
    SolidInst s  = solids[id];
    place(v, s, o.P, o.N, o.L);
    float3 e = toView(o.P * unit);
    o.pos    = clip3(e);
    o.w      = dist + e.z;
    o.uv     = v.uv;
    o.id     = id;
    return o;
}

float3 inShadowMap(float3 P)
{
    float4 q = float4(P, 1);
    return float3(dot(shadowX, q), dot(shadowY, q), dot(shadowZ, q));
}

float4 vsShadow(VsIn v, uint iid : SV_InstanceID) : SV_Position
{
    float3 P, N, L;
    place(v, solids[firstSolid + iid + v.inst], P, N, L);
    float3 q = inShadowMap(P);
    return float4(q.x * 2 - 1, 1 - q.y * 2, saturate(q.z), 1);
}

// ------------------------------------------------- normals and depth, for occlusion

float4 psPrepass(In i) : SV_Target
{
    float3 n = normalize(i.N);
    if (dot(n, i.P - eyePlace()) > 0)
        n = -n;
    return float4(n, i.w);
}

Texture2D nd : register(t2);

float3 eyePoint(float2 uv, float w)
{
    float2 s = (uv - 0.5) * view - rot.zw;
    return float3(s * (w / dist), w);
}

float4 psAo(Full i) : SV_Target
{
    static const int kTaps = 14;
    float4 c = nd.SampleLevel(smpClamp, i.uv, 0);
    if (c.w <= 0)
        return 1;
    float3 at = eyePoint(i.uv, c.w);
    // The normal in the camera's axes.
    float3 n      = turned(c.xyz);
    float  cr     = cos(eye.w), sr = sin(eye.w);
    n             = float3(n.x * cr - n.y * sr, n.x * sr + n.y * cr, n.z);
    float  reach  = groundColor.w * unit;
    float  radius = min(reach * dist / c.w, 220 * max(unit, 1));   // in pixels
    float  a = jitter(i.pos.xy) * kTau, sum = 0;
    for (int k = 0; k < kTaps; k++) {
        float  r  = sqrt((k + 0.5) / kTaps);
        float  t  = a + k * 2.39996;
        float2 uv = i.uv + float2(cos(t), sin(t)) * r * radius / view;
        float  w  = nd.SampleLevel(smpClamp, uv, 0).w;
        if (w <= 0)
            continue;
        float3 d = eyePoint(uv, w) - at;
        float  l = length(d);
        sum += saturate(dot(d, n) / max(l, 1e-3) - 0.08) * saturate(1.4 - l / reach);
    }
    return saturate(1 - sum / kTaps * 2.1);
}

Texture2D aoRaw : register(t3);

float4 psAoBlur(Full i) : SV_Target
{
    float2 size;
    aoRaw.GetDimensions(size.x, size.y);
    float w0 = nd.SampleLevel(smpClamp, i.uv, 0).w, sum = 0, all = 0;
    for (int y = -2; y <= 1; y++)
        for (int x = -2; x <= 1; x++) {
            float2 uv = i.uv + (float2(x, y) + 0.5) / size;
            float  w  = nd.SampleLevel(smpClamp, uv, 0).w;
            float  k  = abs(w - w0) < 0.02 * w0 + 4 ? 1 : 0.02;
            sum += aoRaw.SampleLevel(smpClamp, uv, 0).r * k;
            all += k;
        }
    return sum / all;
}

// ---------------------------------------------------------------- light

float shadowAt(float3 P, float3 N, float2 px)
{
    if (sunColor.w <= 0)
        return 1;
    // Away from the surface, so that it does not shade itself.
    float3 q = inShadowMap(P + N * shadowLift);
    if (any(q.xy < 0.002) || any(q.xy > 0.998) || q.z > 1)
        return 1;
    float a = jitter(px) * kTau, sum = 0;
    [loop] for (int k = 0; k < (int)shadowTaps; k++) {
        float r = sqrt((k + 0.5) / shadowTaps), t = a + k * 2.39996;
        sum += shadowMap.SampleCmpLevelZero(smpShadow, q.xy + float2(cos(t), sin(t)) * r * sunDir.w, q.z - 0.0008);
    }
    return lerp(1, sum / shadowTaps, sunColor.w);
}

// `level` is that of the thing. Lamps have one of their own.
float3 lit(Surf s, float3 P, float3 V, float shade, float ao, float level)
{
    float3 N  = s.N;
    float  nv = saturate(dot(N, V)) + 1e-4;
    float3 f0 = lerp(0.04, s.color, s.metal);
    float3 kd = s.color * (1 - s.metal);

    float3 L    = sunDir.xyz;
    float  nl   = dot(N, L);
    float3 c    = 0;
    float  wrap = saturate((nl + s.soft * 0.6) / (1 + s.soft * 0.6));
    // Diffuse light without the pi, so that a white wall in full light is as bright as the light.
    c += kd * sunColor.rgb * (lerp(saturate(nl), wrap, s.soft) * shade / 3.0);
    c += kd * sunColor.rgb * (saturate(-nl) * s.soft * 0.35 / 3.0) * lerp(shade, 1, 0.5);
    if (nl > 0) {
        float3 H  = normalize(L + V);
        float  a  = max(s.rough * s.rough, 0.02), a2 = a * a;
        float  nh = saturate(dot(N, H)), vh = saturate(dot(V, H));
        float  d  = nh * nh * (a2 - 1) + 1;
        float  D  = a2 / (3.14159 * d * d);
        float  k  = a * 0.5;
        float  G  = 0.25 / max((nl * (1 - k) + k) * (nv * (1 - k) + k), 1e-3);
        float  m  = 1 - vh;
        float3 F  = f0 + (1 - f0) * (m * m * m * m * m);
        c += min(D * G, 60) * F * sunColor.rgb * (nl * shade * 0.8);
    }

    ao *= s.ao;
    float3 amb = lerp(groundColor.rgb, skyColor.rgb, 0.5 - 0.5 * N.y);
    c += kd * amb * ao;
    float2 e = envBrdf(s.rough, nv);
    c += studioAt(reflect(-V, N), s.rough) * (f0 * e.x + e.y) * lerp(1, ao, 0.8);
    c = (c + s.light) * level;

    // Lamps of the look, without shadows.
    if (fogAt.y > 0) {
        for (int i = 0; i < nLights; i++) {
            float3 to = lat[i].xyz - P * unit;
            float  d2 = dot(to, to), r = lat[i].w;
            float  m  = 1 + 3 * d2 / (r * r);
            float3 l  = to * rsqrt(max(d2, 1));
            float  k  = saturate((dot(N, l) + 0.25 + s.soft * 0.5) / (1.25 + s.soft * 0.5));
            float3 h  = normalize(l + V);
            float  sp = pow(max(dot(N, h), 1e-4), lerp(120, 6, s.rough)) * lerp(1.4, 0.12, s.rough);
            c += lampColor(i) * (kd * k + f0 * sp * k) * (fogAt.y * ao / (m * sqrt(m)));
        }
    }
    return c;
}

float3 fogged(float3 c, float w)
{
    float f = 1 - exp(-max((w - dist) / unit - fogAt.x, 0) * fogColor.w);
    return lerp(c, fogColor.rgb * ambient, f);
}

Surf surfOf(In i, SolidInst s)
{
    Surf u;
    u.color = s.color.rgb;
    u.alpha = s.color.a;
    u.rough = s.rough;
    u.metal = s.metal;
    u.light = s.color.rgb * s.emit;
    u.soft  = s.soft;
    u.N     = normalize(i.N);
    u.ao    = 1;
    u.kind  = s.kind;
    u.scale = s.scale;
    u.prm   = s.prm;
    return u;
}

float4 psSolid(In i) : SV_Target
{
    SolidInst s = solids[i.id];
    float3    V = normalize(eyePlace() - i.P);
    if (dot(i.N, V) < 0)
        i.N = -i.N;
    Surf u = surfOf(i, s);
    surface(u, i);
    float  shade = shadowAt(i.P, normalize(i.N), i.pos.xy);
    float  ao    = lerp(1, aoMap.SampleLevel(smpClamp, i.pos.xy / view, 0).r, skyColor.w);
    float3 c     = lit(u, i.P, V, shade, ao, s.level);
    return float4(clamp(fogged(c, i.w), 0, 200), 1);
}

// Glass: bends what is behind it, colors it by the way through, and mirrors the studio.
float4 psGlass(In i) : SV_Target
{
    SolidInst s = solids[i.id];
    float3    V = normalize(eyePlace() - i.P);
    if (dot(i.N, V) < 0)
        i.N = -i.N;
    Surf u  = surfOf(i, s);
    u.light = 0;
    surface(u, i);
    float nv = saturate(dot(u.N, V));

    float3 n     = turned(u.N);
    float  thick = s.mesh > 2.5 ? 60 : min(min(s.hx, s.hy), s.hz) * 2;
    float  way   = thick * max(nv, 0.12);
    float  size  = dist / i.w * unit;
    float2 uv    = i.pos.xy / view - n.xy * ((1 - nv * 0.55) * thick * 0.45 * size) / view;
    float3 through = 0;
    float  spread  = (1 + u.rough * 60) * size;
    float  a       = jitter(i.pos.xy) * kTau;
    [unroll] for (int k = 0; k < 6; k++) {
        float t = a + k * 1.0472 * 2.4;
        through += behind.SampleLevel(smpClamp, uv + float2(cos(t), sin(t)) * (spread * sqrt((k + 0.5) / 6)) / view, 0).rgb;
    }
    through /= 6;
    through *= pow(max(s.color.rgb, 1e-3), way / 100);

    float  m     = 1 - nv;
    float  fr    = 0.04 + 0.96 * (m * m * m * m * m);
    float  shade = shadowAt(i.P, normalize(i.N), i.pos.xy);
    float3 body  = lerp(groundColor.rgb, skyColor.rgb, 0.5 - 0.5 * u.N.y) +
                  sunColor.rgb * (saturate(dot(u.N, sunDir.xyz) * 0.5 + 0.5) * shade / 3.0);
    float3 own   = u.color * body * u.alpha + studioAt(reflect(-V, u.N), u.rough * 0.5) * fr + u.light;
    float3 H     = normalize(sunDir.xyz + V);
    own += sunColor.rgb * (pow(max(dot(u.N, H), 1e-4), lerp(900, 60, u.rough)) * lerp(6, 0.6, u.rough) * shade);
    float3 c = through * (1 - fr) * (1 - u.alpha) + own * s.level;
    if (fogAt.y > 0)
        c += u.color * lightAt(i.P * unit) * (0.25 * fogAt.y * ambient);
    return float4(clamp(fogged(c, i.w), 0, 200), 1);
}

// ---------------------------------------------------------------- resolve

Texture2DMS<float4, 4> many : register(t2);

float4 psResolve(Full i) : SV_Target
{
    float3 sum = 0;
    float  all = 0;
    [unroll] for (int k = 0; k < 4; k++) {
        float3 c = many.Load((int2)i.pos.xy, k).rgb;
        float  w = 1 / (1 + max(c.r, max(c.g, c.b)));
        sum += c * w;
        all += w;
    }
    return float4(sum / all, 1);
}
