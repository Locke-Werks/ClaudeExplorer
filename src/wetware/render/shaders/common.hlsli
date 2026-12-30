// What all shaders share. A look's background shader includes this, and nothing
// else, and has one entry point:
//
//     #include "common.hlsli"
//     float4 psBackground(Full i) : SV_Target { ... return float4(color, 1); }
//
// It returns linear light, runs at a quarter of the picture's size and is smoothed
// on the way up, unless Style::fullBackground is on.
//
// To march through a density of its own, a look does what haze.hlsl does:
//
//     Ray   r  = eyeRay(i.uv);
//     float dt = (far - near) / STEPS, t = near + dt * jitter(i.pos.xy);
//     for (int s = 0; s < STEPS; s++, t += dt) {
//         float d = myDensity(shockSource(rayAt(r, t)));
//         c += trans * d * lightsAlong(r, t, t + dt);
//         trans *= exp(-d * dt / thickness);
//     }
//
// ---------------------------------------------------------------- instances
//
// What the fields of Inst mean, by type. The quad is o, o+u, o+v, o+u+v, and `uv`
// runs from uv.xy at o to uv.zw at o+u+v. All lengths are already multiplied by the
// canvas scale. `col` is linear light.
//
//   0 glyph   uv = box in the atlas. col.a = how much it hides of what is below.
//             p1 = 1 when no shock moves it
//   1 rect    uv = distance from the centre, prm = half width, half height,
//             radius, border. p0 = occ, p1 = fill. The quad and uv reach 2 pixels
//             further out than the box, for smooth edges.
//             Dashed border: prm.z of -1 or less. The corners are square then, the
//             phase is -1 - prm.z in periods, and col.a is the period in the unit
//             of prm.x, half of it lit. The dashes run clockwise from the top left
//             corner. The period is stretched a little so that a whole number of
//             them fits around the outline.
//   2 arc     uv = -1 to 1 over the quad. prm = radius and half width as a part
//             of half the quad, start and end angle, clockwise from the top.
//             p0 = dashes on a full turn or 0, p1 = lit part of each
//   3 glow    uv = -1 to 1. prm.x = power of the falloff
//   4 line    o and u are the ends, v.xy the half widths there. prm = light at
//             the start, light at the end, number of dash periods over the length
//             or 0, phase in periods
//   5 pinned  a glyph that ignores the camera: o, u, v in pixels on the screen
//   6 quad    uv = 0 to 1. prm = light at o, o+u, o+v, o+u+v. p0 = occ
//
// ---------------------------------------------------------------- camera
//
// The camera's place is taken off a point, then it is turned by yaw and by pitch.
// The picture is rolled clockwise, and x and y are multiplied by dist / (dist + z).
// See toView and onScreen, and project in draw/check_claims.cpp, which does the same.
#ifndef WET_COMMON_HLSLI
#define WET_COMMON_HLSLI

// Has to match struct Constants in renderer.cpp.
cbuffer Constants : register(b0)
{
    float2 view;      // the picture in pixels
    float  dist;      // from the eye to the picture plane
    float  time;      // seconds
    float4 rot;       // pitch, yaw, offset x, offset y
    float4 eye;       // camX, camY, camZ, roll
    float4 fog;       // fog length, z in focus, blur of text per unit, dof
    float  dofMost;
    float  density;   // Style::density
    float  drift;     // Style::drift
    float  clock;     // seconds, starts over every kClockPeriod
    float4 haze0;
    float4 haze1;
    float4 post;      // bloom, aberration, vignette, scan lines
    int    nLights;
    int    outMode;   // see final.hlsl
    float  outWhite;  // SDR white in the unit of the target
    float  outPeak;   // highlights, as a multiple of that
    float  outFade;
    float  shafts;
    float  shaftLength;
    uint   particleStep;   // 2 leaves out every other one
    float  trailKeep;      // what is left of the trails since the last frame
    float  trailLoss;      // taken off after that, so that they end in black
    float  trailScale;
    int    nShafts;
    float2 trailShift;     // in uv
    int    nShocks;
    float  ambient;        // Style::ambient; lcol has it taken out already
    float4 shockAt[16];    // place in the scene, how far it pushes now
    float4 shockRing[16];  // radius and 1 / width in the scene, then in pixels
    float4 shockEye[16];   // place on the screen in pixels from the middle, push in pixels
    float4 lpos[48];  // lights on the screen: x, y in pixels from the middle, z = radius
    float4 lcol[48];
    float4 lat[48];   // the same lights in the scene: x, y, z, radius
    float4 shaft[4];  // the brightest lights: uv, radius in uv of the height, light
    float4 user[128]; // Style::user
};

// Different for a target that is not of the picture's size.
cbuffer PerPass : register(b1)
{
    float  pixel;     // the size of the target's pixels in pixels of the picture
    float3 unused1;
};

SamplerState smpText : register(s0);
SamplerState smpLin  : register(s1);

static const float kTau         = 6.2831853;
static const float kClockPeriod = 1024;

// A triangle over the whole target. uv is 0 to 1 from the top left.
struct Full {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

// ---------------------------------------------------------------- noise

float h3(float3 p)
{
    p = frac(p * 0.3183099 + 0.1);
    p *= 17;
    return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float n3(float3 x)
{
    float3 i = floor(x), f = frac(x);
    f        = f * f * (3 - 2 * f);
    return lerp(lerp(lerp(h3(i), h3(i + float3(1, 0, 0)), f.x),
                     lerp(h3(i + float3(0, 1, 0)), h3(i + float3(1, 1, 0)), f.x), f.y),
                lerp(lerp(h3(i + float3(0, 0, 1)), h3(i + float3(1, 0, 1)), f.x),
                     lerp(h3(i + float3(0, 1, 1)), h3(i + float3(1, 1, 1)), f.x), f.y),
                f.z);
}

float fbm(float3 p)
{
    float a = 0.5, s = 0;
    for (int i = 0; i < 5; i++) {
        s += a * n3(p);
        p = p * 2.03 + 7.1;
        a *= 0.5;
    }
    return s;
}

// The same with two octaves, about as bright, for use inside a march.
float fbm2(float3 p)
{
    return 0.64 * n3(p) + 0.33 * n3(p * 2.03 + 7.1);
}

// 0 to 1 for each pixel, without clumps, always the same (Jimenez 2014). Moves the
// steps of a march, so that they do not show as bands.
float jitter(float2 px)
{
    return frac(52.9829189 * frac(dot(floor(px), float2(0.06711056, 0.00583715))));
}

// ---------------------------------------------------------------- camera

// From the scene to the camera's axes. Fog and focus use z in the view plus eye.z,
// so that they stay with things while the camera moves.
float3 turned(float3 p)
{
    float cp = cos(rot.x), sp = sin(rot.x), cy = cos(rot.y), sy = sin(rot.y);
    p        = float3(p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy);
    return float3(p.x, p.y * cp - p.z * sp, p.y * sp + p.z * cp);
}

float3 turnedBack(float3 p)
{
    float cp = cos(rot.x), sp = sin(rot.x), cy = cos(rot.y), sy = sin(rot.y);
    p        = float3(p.x, p.y * cp + p.z * sp, -p.y * sp + p.z * cp);
    return float3(p.x * cy - p.z * sy, p.y, p.x * sy + p.z * cy);
}

float3 toView(float3 p)
{
    p        = turned(p - eye.xyz);
    float cr = cos(eye.w), sr = sin(eye.w);
    return float3(p.x * cr - p.y * sr, p.x * sr + p.y * cr, p.z);
}

// How large one unit is on the screen at z in the view.
float sizeAt(float z) { return dist / max(dist + z, 60); }

// In pixels from the middle of the picture.
float2 onScreen(float3 v) { return v.xy * sizeAt(v.z) + rot.zw; }

float4 clipPos(float2 s) { return float4(s.x / view.x * 2, -s.y / view.y * 2, 0.5, 1); }

// The same with a place in the depth buffer of the solids, a little nearer than the
// surface it lies on. Nothing nearer to the eye than the solids can be is drawn.
float4 clipPos(float2 s, float depth)
{
    return float4(s.x / view.x * 2, -s.y / view.y * 2, saturate(dist * 0.08 / max(depth, 1) * 1.0012),
                  depth > dist * 0.08 ? 1 : -1);
}
// In front of all solids.
float4 clipPosAbove(float2 s) { return float4(s.x / view.x * 2, -s.y / view.y * 2, 1, 1); }

// ---------------------------------------------------------------- shocks

// How far the fronts of Canvas::shocks push what is at q in the scene.
float3 shockPush(float3 q)
{
    float3 sum = 0;
    for (int i = 0; i < nShocks; i++) {
        float3 way = q - shockAt[i].xyz;
        float  d   = length(way);
        float  x   = (d - shockRing[i].x) * shockRing[i].y;
        sum += way / max(d, 1e-3) * (shockAt[i].w * exp(-x * x));
    }
    return sum;
}

// For a background: where to look up what is seen at p. What is there now came from
// closer to the middle of the shock.
float3 shockSource(float3 p) { return p - shockPush(p); }

// The same on the screen, in pixels from the middle, for a flat background.
float2 shockSourceFlat(float2 s, float strength)
{
    float2 sum = 0;
    for (int i = 0; i < nShocks; i++) {
        float2 way = s - shockEye[i].xy;
        float  d   = length(way);
        float  x   = (d - shockRing[i].z) * shockRing[i].w;
        sum += way / max(d, 1e-3) * (shockEye[i].z * exp(-x * x));
    }
    return s - sum * strength;
}

// ---------------------------------------------------------------- volumes

// What a pixel looks along, in the scene.
struct Ray {
    float3 o;
    float3 d;          // length 1
    float  perDepth;   // length of the ray for one unit of depth
};

Ray eyeRay(float2 uv)
{
    float2 s  = (uv - 0.5) * view - rot.zw;
    float  cr = cos(eye.w), sr = sin(eye.w);
    s         = float2(s.x * cr + s.y * sr, -s.x * sr + s.y * cr);
    float3 v  = float3(s / dist, 1);

    Ray r;
    r.perDepth = length(v);
    r.d        = turnedBack(v / r.perDepth);
    r.o        = turnedBack(float3(0, 0, -dist)) + eye.xyz;
    return r;
}

float3 rayAt(Ray r, float t) { return r.o + r.d * t; }

// Where the ray is at depth z behind the picture plane, for the limits of a march.
float rayTo(Ray r, float z) { return max(dist + z, 1) * r.perDepth; }

// The light that all sessions throw on the stretch from t0 to t1. It is the exact
// integral, so a small light between two steps is not missed. Over the whole ray one
// light gives lcol / (1 + 3 b*b / (r*r)) at distance b from its middle.
float3 lightsAlong(Ray r, float t0, float t1)
{
    float3 sum = 0;
    for (int i = 0; i < nLights; i++) {
        float3 to = lat[i].xyz - r.o;
        float  tc = dot(to, r.d);
        float  k  = 3 / (lat[i].w * lat[i].w);
        float  m  = 1 + k * max(dot(to, to) - tc * tc, 0);
        float2 a  = float2(t0, t1) - tc;
        float2 f  = a * rsqrt(m + k * a * a);
        sum += lcol[i].rgb * ((f.y - f.x) / m * sqrt(k) * 0.5);
    }
    return sum;
}

// The light that reaches one point, lcol in the middle of a light.
float3 lightAt(float3 p)
{
    float3 sum = 0;
    for (int i = 0; i < nLights; i++) {
        float3 to = lat[i].xyz - p;
        float  m  = 1 + 3 * dot(to, to) / (lat[i].w * lat[i].w);
        sum += lcol[i].rgb / (m * sqrt(m));
    }
    return sum;
}

#endif
