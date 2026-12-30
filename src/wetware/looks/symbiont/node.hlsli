// The skin of nodes and spores: Skin::Node. What a vertex says in uv is in forms_grow.h,
// s.prm is glow, scar, open, seed, and s.scale is how it moves.

// Has to match enum Motion in forms.cpp.
#define MOVE_STILL   0
#define MOVE_EYE     1
#define MOVE_RING    2
#define MOVE_BELL    3
#define MOVE_HELIX   4
#define MOVE_FEELERS 5
#define MOVE_TAIL    6
#define MOVE_NET     7
#define MOVE_BEAD    8
#define MOVE_VALVES  9
#define MOVE_LEAVES  10
#define MOVE_MOUTH   11
#define MOVE_CLAW    12
#define MOVE_PRESS   13
#define MOVE_EMBRYO  14

// Has to match enum Part in forms_grow.h.
#define PART_FLESH  0
#define PART_LAMP   1
#define PART_BONE   2
#define PART_THROAT 3

// `turns` full waves in 1024 seconds, so that nothing jumps when the clock starts over.
float waveOf(float turns, float phase) { return sin(kTau * frac(clock * (turns / kClockPeriod)) + phase); }

float2 spun(float2 p, float a)
{
    float s, c;
    sincos(a, s, c);
    return float2(p.x * c - p.y * s, p.x * s + p.y * c);
}

// Where the eye looks: it rests, then turns to another place within half a second.
float2 gaze(float seed)
{
    float t = clock * (400 / kClockPeriod) + seed;
    float i = floor(t), k = smoothstep(0.0, 0.2, t - i);
    float2 a = float2(h3(float3(i, seed * 7, 1)), h3(float3(i, seed * 7, 2)));
    float2 b = float2(h3(float3(i + 1, seed * 7, 1)), h3(float3(i + 1, seed * 7, 2)));
    return (lerp(a, b, k) - 0.5) * float2(1.5, 0.9);
}

void bendNode(inout float3 p, inout float3 n, float2 uv, SolidInst s)
{
    float glow = s.prm.x, scar = s.prm.y, open = s.prm.z, seed = s.prm.w;
    int   part = (int)uv.y, move = (int)(s.scale + 0.5);
    float v    = saturate((uv.y - part - 0.1) / 0.8);
    float ph   = seed * 47;
    float life = 1 - scar;
    // One that runs works harder.
    float work = (0.55 + 0.75 * saturate(glow * 1.6 - 0.35)) * life;
    float up   = saturate(0.5 - 0.5 * p.y);

    [branch] switch (move) {
    case MOVE_EYE: {
        float2 g = part == PART_LAMP ? gaze(seed) * life + float2(0, 0.5 * scar) : 0;
        p.y += 0.40;
        p.xz = spun(p.xz, g.x);
        n.xz = spun(n.xz, g.x);
        p.yz = spun(p.yz, g.y);
        n.yz = spun(n.yz, g.y);
        p.y -= 0.40;
        break;
    }
    case MOVE_RING: {
        float a = part == PART_BONE ? kTau * frac(clock * (128 / kClockPeriod)) * life + ph : 0.10 * waveOf(310, ph) * work;
        p.xy    = spun(p.xy, a);
        n.xy    = spun(n.xy, a);
        break;
    }
    case MOVE_BELL: {
        float a = work * (part == PART_LAMP ? 0.26 * waveOf(620, ph - 1.1) : 0.15 * waveOf(620, ph));
        p.y += 0.85;
        p.xy = spun(p.xy, a);
        n.xy = spun(n.xy, a);
        p.y -= 0.85;
        break;
    }
    case MOVE_HELIX: {
        float a = kTau * frac(clock * (72 / kClockPeriod)) * life + ph;
        p.xz    = spun(p.xz, a);
        n.xz    = spun(n.xz, a);
        break;
    }
    case MOVE_FEELERS:
        if (part == PART_BONE) {
            float  a    = atan2(p.y, p.x);
            float2 side = float2(-p.y, p.x) / max(length(p.xy), 0.2);
            float  k    = v * v * work;
            p.xy += side * (k * (0.10 * waveOf(330, ph + 3 * a - 1.5 * v) + 0.05 * waveOf(710, ph + 7 * a)));
            p.xyz *= 1 + 0.05 * k * waveOf(270, ph + 2 * a);
        }
        break;
    case MOVE_TAIL:
        if (part == PART_BONE) {
            float a = kTau * frac(clock * (900 / kClockPeriod)) + ph - 7 * v;
            p.xy += float2(0.70, 0.72) * (0.11 * v * work * sin(a));
        } else
            p.xy += float2(-0.70, -0.72) * (0.02 * work * waveOf(900, ph));
        break;
    case MOVE_NET: {
        float r2 = dot(p.xy, p.xy);
        p.z += (0.16 * waveOf(260, ph + 2 * p.x) + 0.08 * waveOf(430, ph + 3 * p.y)) * (1 - 0.6 * r2) * work;
        p.xy = spun(p.xy, 0.10 * waveOf(120, ph));
        break;
    }
    case MOVE_BEAD:
        if (part == PART_LAMP)
            p.xy += float2(0.09 * waveOf(420, ph), -0.05 * abs(waveOf(420, ph + 0.8))) * work;
        break;
    case MOVE_VALVES:
        if (part == PART_FLESH) {
            float a = sign(p.x) * (0.10 * waveOf(240, ph) * work - 0.20 * scar);
            p.y -= 0.9;
            p.xy = spun(p.xy, a);
            n.xy = spun(n.xy, a);
            p.y += 0.9;
        }
        break;
    case MOVE_LEAVES:
        p.y += p.x * p.x * (0.13 * waveOf(300, ph + sign(p.x) * 0.5) * work + 0.55 * scar);
        break;
    case MOVE_MOUTH:
        p.xy *= 1 + (part == PART_BONE ? 0.20 : 0.035) * waveOf(380, ph) * work;
        break;
    case MOVE_CLAW: {
        float a = up * up * (0.16 * waveOf(330, ph) * work + 0.2 * scar);
        p.xy    = spun(p.xy, a);
        n.xy    = spun(n.xy, a);
        break;
    }
    case MOVE_PRESS: {
        float k = 0.10 * (0.5 + 0.5 * waveOf(300, ph)) * work;
        p *= float3(1 + 0.4 * k, 1 - k, 1 + 0.4 * k);
        break;
    }
    case MOVE_EMBRYO:
        if (part != PART_FLESH) {
            float a = 0.35 * waveOf(210, ph) + 0.10 * waveOf(690, ph) * work;
            p.xy    = spun(p.xy, a * life);
            n.xy    = spun(n.xy, a * life);
        }
        break;
    }

    // Everything breathes and leans in a slow current.
    p *= 1 + 0.022 * waveOf(290, ph) * life;
    p.x += 0.055 * up * up * waveOf(150, ph * 1.7) * life;

    // A failed one is shrunken and crooked.
    [branch] if (scar > 0) {
        float3 q = p;
        q *= 0.86;
        q.x += 0.26 * (up * up - 0.35) * (seed > 0.5 ? 1 : -1);
        // Not along n: facets would come apart.
        q *= 1 + 0.55 * (n3(p * 3.4 + seed * 31) - 0.55);
        p = lerp(p, q, scar);
    }

    // Closed: a smooth bud. Above 1 it is opened too far.
    [branch] if (abs(open - 1) > 0.002) {
        float3 d   = normalize(p + float3(0, 0, 1e-3));
        float3 bud = d * float3(0.46, 0.62, 0.46);
        p          = lerp(bud, p, min(open, 1.25));
        n          = normalize(lerp(d, n, saturate(open)) + d * 1e-3);
    }
}

// n3 of common.hlsli, with its slope in yzw.
float4 n3Slope(float3 x)
{
    float3 i = floor(x), f = frac(x);
    float3 u = f * f * (3 - 2 * f), du = 6 * f * (1 - f);
    float  a = h3(i), b = h3(i + float3(1, 0, 0)), c = h3(i + float3(0, 1, 0)), d = h3(i + float3(1, 1, 0));
    float  e = h3(i + float3(0, 0, 1)), g = h3(i + float3(1, 0, 1)), h = h3(i + float3(0, 1, 1)), k = h3(i + float3(1, 1, 1));
    float  k1 = b - a, k2 = c - a, k3 = e - a, k4 = a - b - c + d, k5 = a - c - e + h, k6 = a - b - e + g;
    float  k7 = b + c + e + k - a - d - g - h;
    return float4(a + k1 * u.x + k2 * u.y + k3 * u.z + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x + k7 * u.x * u.y * u.z,
                  du * float3(k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z,
                              k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x,
                              k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y));
}

static const float3 kSulfurLight = float3(0.86, 0.95, 0.08);

void nodeSurface(inout Surf s, In i)
{
    float  glow = s.prm.x, scar = s.prm.y, seed = s.prm.w;
    bool   spore = i.uv.x > 1.5;
    float  g     = saturate(i.uv.x - (spore ? 2 : 0));
    int    part  = (int)i.uv.y;
    float3 hue   = s.color;
    float3 V     = normalize(eyePlace() - i.P);
    bool   eye   = part == PART_LAMP && (int)(s.scale + 0.5) == MOVE_EYE;
    // Dried flesh has edges, and its normals from before it shrank are no longer right.
    float3 facet = cross(ddx(i.P), ddy(i.P));
    facet *= dot(facet, V) < 0 ? -1 : 1;
    if (scar > 0 && dot(facet, facet) > 0)
        s.N = normalize(lerp(s.N, normalize(facet), 0.75 * scar));
    float edge = 1 - saturate(dot(s.N, V));

    // The dark of amber and gold is brown to olive: with plum in it, or squared, they would
    // be read as red, which is only for a session that needs the user.
    float  warm = saturate(1.6 * (hue.r - hue.b));
    float3 dark = lerp(float3(0.12, 0.022, 0.13), float3(0.085, 0.052, 0.020), warm);

    // Hundreds of these, a few pixels each: form and light, no pattern.
    [branch] if (spore) {
        float3 c = lerp(dark * 1.7, hue, 0.50) * (part == PART_THROAT ? 0.1 : 0.55);
        if (eye) {
            float pupil = smoothstep(0.17, 0.24, frac(i.uv.y));
            c *= pupil;
            g = pupil - 0.6;
        }
        s.color  = lerp(c, float3(0.34, 0.32, 0.27), scar);
        s.rough  = 0.42 + 0.4 * scar;
        s.light  = hue * ((g + 0.6 * (part == PART_LAMP)) * glow * 1.5 + edge * edge * (0.08 + 0.6 * glow)) * (1 - scar) +
                  kSulfurLight * (scar * edge * edge * 0.45);
        return;
    }

    float  size = solids[i.id].hx;
    float3 p    = i.L / size;
    float  px   = pixelSize(i) / size;             // one pixel as a part of the body
    float  mid  = saturate(1.6 - px * 14);         // how much of the pattern can be seen
    float  tiny = saturate(1.4 - px * 45);
    float3 q    = p + seed * 13;

    // Dents come from the slope of the noise itself. Differences between pixels would show
    // as blocks on bodies this small.
    float4 na   = n3Slope(q * 3.3), nb = n3Slope(q * 7.1 + 5);
    float  a    = na.x, b = nb.x;
    float  w    = 0.68 * a + 0.32 * b;
    float  vein = smoothstep(0.075, 0.0, abs(w - 0.47)) * mid;
    float3 dent = (na.yzw * 0.13 + nb.yzw * 0.34) * mid;
    [branch] if (tiny > 0)
        dent += n3Slope(q * 23).yzw * (0.28 * tiny);

    // It grows out of the tissue: plum at the root, its own hue from there on.
    float  grown = smoothstep(0.0, 0.75, frac(i.uv.y) + 0.5 * (a - 0.5));
    float  spot  = smoothstep(0.56, 0.68, b) * mid;            // where its skin is dark
    float3 deep  = lerp(hue * hue, hue * 0.7, warm);
    float3 flesh = lerp(deep, hue, a) * (0.26 + 0.30 * a);
    flesh        = lerp(dark, flesh, 0.25 + 0.75 * grown);
    flesh        = lerp(flesh, dark * 0.7 + flesh * 0.15, max(vein * 0.85, spot * 0.55));
    float  thin  = 1;                              // how much light comes through
    if (part == PART_BONE) {
        flesh = lerp(hue, 1, 0.22) * (0.30 + 0.36 * a) * (1 - 0.35 * spot);
        vein *= 0.3;
    } else if (part == PART_LAMP) {
        flesh = lerp(hue, 1, 0.25) * 0.45;
        vein *= 0.4;
        dent *= 0.25;
    } else if (part == PART_THROAT) {
        flesh = float3(0.020, 0.008, 0.024);
        thin  = 0.1;
    }
    // Where the pattern is too fine to be seen, the hue has to do its work.
    float far = 1 - mid;
    flesh *= 1 + 0.75 * far;
    s.rough = clamp(0.17 + 0.32 * b + 0.12 * a, 0.12, 0.6) + 0.35 * (part == PART_THROAT);
    s.soft  = 0.85 * thin;

    float lamp = g;
    // The eyeball: rows of its mesh run from the pupil to the back.
    if (eye) {
        float r    = frac(i.uv.y) * 1.25 - 0.125;
        float iris = smoothstep(0.085, 0.10, r) * smoothstep(0.235, 0.215, r);
        float rays = 0.65 + 0.35 * n3(float3(atan2(p.y + 0.4, p.x) * 5, r * 9, seed));
        flesh      = lerp(float3(0.62, 0.66, 0.58), hue * 0.5, iris);
        flesh *= smoothstep(0.07, 0.095, r) * (1 - 0.5 * smoothstep(0.2, 0.24, r) * smoothstep(0.29, 0.25, r));
        lamp    = iris * rays * 1.1 + 0.03;
        s.rough = 0.12;
        dent    = 0;
    }

    // Light of its own: from the lit places, from deep inside, through what is thin at the
    // rim, and along the veins.
    float  power = 0.20 + 1.35 * glow;
    float3 hot   = lerp(hue, 1, saturate(0.16 * lamp * glow));
    // A lit ball gathers the light on the side away from the sun, as a drop does.
    float  drop  = part == PART_LAMP ? 0.42 + 0.95 * pow(saturate(0.5 - 0.5 * dot(s.N, sunDir.xyz)), 1.5) + 0.35 * (a - 0.5) : 0.75 + 0.5 * a;
    float3 light = hot * (lamp * lamp * power * drop);
    light += hue * (thin * edge * edge * (0.14 + 0.16 * far + 0.48 * glow) * (0.7 + 0.6 * a));
    light += lerp(deep, hue, 0.3) * (thin * (1 - edge) * smoothstep(0.45, 0.85, a) * (0.03 + 0.55 * glow) * grown * (1 - 0.8 * max(vein, spot)));
    light += hue * (vein * thin * glow * 0.15);
    // A film on the wet skin.
    float3 film = 0.5 + 0.5 * cos(kTau * (edge * 1.1 + 0.4 * b + float3(0.55, 0.0, 0.2)));
    light += film * (edge * edge * 0.05 * thin);

    [branch] if (scar > 0) {
        float  crack = smoothstep(0.055, 0.0, abs(n3(q * 4.6 + 9) - 0.5)) * mid;
        float3 dry   = float3(0.36, 0.34, 0.29) * (0.55 + 0.6 * b) * (1 - 0.88 * crack) * (part == PART_THROAT ? 0.15 : 1);
        flesh        = lerp(flesh, dry, scar);
        light        = lerp(light, kSulfurLight * (pow(edge, 4 - 2.2 * far) +0.25 * lamp * glow), scar);
        s.rough      = lerp(s.rough, 0.88, scar);
        s.soft *= 1 - 0.7 * scar;
        dent *= 1 + 0.8 * scar;
    }

    SolidInst t = solids[i.id];
    dent        = t.ux * dent.x + t.uy * dent.y + t.uz * dent.z;
    s.N         = normalize(s.N - dent + s.N * dot(s.N, dent));
    s.color = flesh;
    s.light = light;
}
