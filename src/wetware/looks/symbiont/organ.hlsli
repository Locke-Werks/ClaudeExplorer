// The skin of organs, buds and stalks: Skin::Organ, Skin::Bud, Skin::Stalk. Their bodies
// are made in organs_mesh.cpp. All that is drawn on them is a function of the place on the
// body at rest, so that it moves with the flesh.

// Parts of a body: uv.x without what the vertex says about its place. See organs_mesh.h.
static const float kOrgSkin = 0, kOrgVessel = 2, kOrgTentacle = 4, kOrgHair = 6, kOrgHusk = 8, kOrgPea = 10;

static const float3 kOrgRed  = float3(1.0, 0.055, 0.045);
static const float3 kOrgAcid = float3(0.30, 1.00, 0.13);
static const float3 kOrgGold = float3(1.00, 0.72, 0.09);
static const float3 kOrgCalm = float3(0.07, 0.62, 0.74);
static const float3 kOrgDusk = float3(0.40, 0.30, 1.00);

// Has to match state() in organs.cpp.
struct OrgState {
    float  beat, work, red, calm, glow, seed, shrivel, t;
    float4 dome;
    float4 valve[3];
    float4 ribs, flank;   // flank.w is 1 for a small body
};
OrgState orgState(float where)
{
    int      k = (int)(where + 0.5);
    float4   a = data[k], b = data[k + 1];
    OrgState o;
    o.beat     = a.x;
    o.work     = a.y;
    o.red      = a.z;
    o.calm     = a.w;
    o.glow     = b.x;
    o.seed     = b.y;
    o.shrivel  = b.z;
    o.t        = b.w;
    o.dome     = data[k + 2];
    o.valve[0] = data[k + 3];
    o.valve[1] = data[k + 4];
    o.valve[2] = data[k + 5];
    o.ribs     = data[k + 6];
    o.flank    = data[k + 7];
    return o;
}

// ---------------------------------------------------------------- movement

// Where the flesh at p is now. A soft field over the whole body, so vessels and tentacles
// go along with the place that they grow from.
float3 orgMoved(float3 p, OrgState o)
{
    float inner = 1 - smoothstep(0.70, 1.25, length(p));
    float up    = saturate(0.5 - 0.5 * p.y);

    // The contraction runs from the root to the crown while the beat dies away.
    float b     = saturate(o.beat);
    float front = (up - (1.15 - 1.3 * b)) / 0.22;
    float wave  = exp(-front * front) * b * (1 - b) * 4;
    float air   = 0.022 * sin(o.t * 0.8 + o.seed * 6) + 0.015 * sin(o.t * 1.17 + p.x * 2.1 + p.y * 1.3 + o.seed * 11);
    float tight = (0.060 * o.beat + 0.075 * wave + 0.07 * o.red - air) * inner;
    p.xz *= 1 - tight;
    p.y  *= 1 - 0.5 * tight;

    // It wrings itself out when it ends, and stands a little twisted while it waits.
    float a = (0.22 * o.red + 1.1 * o.shrivel) * p.y * inner;
    float c = cos(a), s = sin(a);
    p       = float3(p.x * c - p.z * s, p.y, p.x * s + p.z * c);
    p *= 1 - 0.62 * o.shrivel;
    p.y += 0.25 * o.shrivel * p.y * p.y;
    return p;
}

// The same backwards, near enough for a pattern.
float3 orgRest(float3 p, OrgState o)
{
    float3 q = p;
    q += p - orgMoved(q, o);
    q += p - orgMoved(q, o);
    return q;
}

void orgStalk(inout float3 p, inout float3 n, float2 uv, SolidInst s)
{
    int    k = (int)(s.prm.x + 0.5);
    float4 A = data[k], B = data[k + 1], C = data[k + 2], D = data[k + 3];
    float  t = saturate(uv.y) * s.prm.y, m = 1 - t;
    float  size = length(D.xyz - A.xyz);

    float3 at = A.xyz * (m * m * m) + B.xyz * (3 * m * m * t) + C.xyz * (3 * m * t * t) + D.xyz * (t * t * t);
    float3 d  = (B.xyz - A.xyz) * (m * m) + (C.xyz - B.xyz) * (2 * m * t) + (D.xyz - C.xyz) * (t * t);
    d         = dot(d, d) > 1e-6 ? normalize(d) : float3(0, 1, 0);
    float3 x  = normalize(cross(d, float3(0.02, 0.01, 1)));
    float3 z  = cross(x, d);

    // It hangs in fluid. Both ends stay where they are.
    float phase = A.x * 0.013 + D.y * 0.017;
    float free  = 4 * t * m;
    at += (x * sin(time * 0.62 + phase + t * 4) + z * sin(time * 0.47 + phase * 2 + t * 3)) * (free * min(0.012 * size, 5));

    float r = lerp(A.w, B.w, t);
    r *= 1 + 0.45 * exp(-t * t * 160) + 0.35 * exp(-m * m * 220);               // roots at both ends
    r *= 1 + 0.10 * sin(t * size * 0.085 + phase) + 0.05 * sin(t * size * 0.21); // never of one thickness
    r *= 1 + 0.12 * s.prm.w * sin(t * size * 0.05 - time * 3.2);                 // it swallows
    if (s.prm.z >= 0) {
        float q = (t - s.prm.z) * size / max(2.6 * lerp(A.w, B.w, t) + 5, 1);
        r += min(0.9 * r, 5) * exp(-q * q);
    }
    r *= lerp(1, saturate((1 - uv.y) * 18), s.prm.y < 0.999);   // a closed tip while it grows
    float3 side = x * n.x + z * n.z;
    p = at + side * r;
    n = side;
}

void bendOrgan(inout float3 p, inout float3 n, float2 uv, SolidInst s)
{
    if (s.kind > 3.5) {
        orgStalk(p, n, uv, s);
        return;
    }
    if (uv.x > kOrgPea - 0.5)
        return;
    OrgState o = orgState(s.prm.x);
    if (uv.x > kOrgHusk - 0.5) {
        // The husk opens and closes a little. It keeps its peas.
        float breath = 0.02 * sin(o.t * 0.9 + o.seed * 6);
        p.z *= 1 + 2 * breath;
        return;
    }

    float part = 2 * floor(uv.x * 0.5), along = saturate(uv.x - part);
    if (part > kOrgTentacle - 0.5) {
        // Tentacles search, hairs beat one after the other.
        bool   hair = part > kOrgHair - 0.5;
        float  k    = uv.y;
        float3 way  = normalize(p + 1e-4);
        float3 a    = normalize(cross(way, float3(0.1, 0.2, 1))), b = cross(way, a);
        float  slow = hair ? 1.9 : 0.9 + 0.35 * frac(k * 0.618);
        float  ph   = hair ? k * 0.55 : k * 2.4;
        float  far  = along * along * (hair ? 0.035 : 0.13) * (1 - 0.6 * o.red) * (1 + 0.5 * o.work);
        p += (a * sin(o.t * slow + ph - along * 2.6) + b * cos(o.t * slow * 0.73 + ph * 1.7 - along * 2.2)) * far;
        // They fold in when it clenches and hang when it dies.
        p -= way * (along * along * (hair ? 0.03 : 0.12) * o.red);
        p.y += along * along * 0.45 * o.shrivel * (hair ? 0.1 : 1);
    }

    // The normal goes with the field: two short steps along the surface.
    const float e  = 0.01;
    float3      t1 = normalize(cross(n, abs(n.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0))), t2 = cross(n, t1);
    float3      q  = orgMoved(p, o);
    float3      m  = cross(orgMoved(p + t1 * e, o) - q, orgMoved(p + t2 * e, o) - q);
    n              = normalize(dot(m, n) < 0 ? -m : m);
    if (part < 0.5) {
        // Skin that has lost its content falls into folds.
        float w = o.shrivel * 0.75 + o.red * 0.16;
        if (w > 0) {
            float f = sin(p.x * 23 + 4 * sin(p.y * 7)) * sin(p.y * 17 + 3 * sin(p.x * 9 + o.seed * 9));
            q -= n * (w * 0.055 * (0.5 + 0.5 * f));
        }
    }
    p = q;
}

// ---------------------------------------------------------------- noise

float4 orgHash4(float4 a)
{
    a = frac(a * 0.1031);
    a *= a + 33.33;
    return frac(a * (a + a));
}

// 0 to 1 in x, and its slope in yzw.
float4 orgNoise(float3 x)
{
    float3 i = floor(x), f = x - i;
    float3 u = f * f * (3 - 2 * f), d = 6 * f * (1 - f);
    float  k = dot(i, float3(1, 57, 113)) + 4096;
    float4 a = orgHash4(k + float4(0, 1, 57, 58)), b = orgHash4(k + float4(113, 114, 170, 171));
    float  k0 = a.x, k1 = a.y - a.x, k2 = a.z - a.x, k3 = b.x - a.x;
    float  k4 = a.x - a.y - a.z + a.w, k5 = a.x - a.z - b.x + b.z, k6 = a.x - a.y - b.x + b.y;
    float  k7 = -a.x + a.y + a.z - a.w + b.x - b.y - b.z + b.w;
    return float4(k0 + k1 * u.x + k2 * u.y + k3 * u.z + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x + k7 * u.x * u.y * u.z,
                  d * float3(k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z, k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x,
                             k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y));
}

float3 orgHash3(int3 c)
{
    uint3 v = uint3(c + 512) * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return float3(v & 0xffff) / 65535.0;
}

// Cells: the way to the nearest middle in r1, to the next one in r2, and a number for it.
struct OrgCell {
    float3 r1, r2;
    float  d1, d2, id;
};
OrgCell orgCells(float3 x)
{
    float3  c = floor(x), f = x - c;
    OrgCell o;
    o.r1 = o.r2 = 0;
    o.d1 = o.d2 = 9;
    o.id        = 0;
    [loop] for (uint k = 0; k < 27; k++) {
        int3   g = int3(k % 3, (k / 3) % 3, k / 9) - 1;
        float3 h = orgHash3((int3)c + g);
        float3 r = g + 0.1 + 0.8 * h - f;
        float  d = dot(r, r);
        if (d < o.d1) {
            o.d2 = o.d1;
            o.r2 = o.r1;
            o.d1 = d;
            o.r1 = r;
            o.id = h.x;
        } else if (d < o.d2) {
            o.d2 = d;
            o.r2 = r;
        }
    }
    o.d1 = sqrt(o.d1);
    o.d2 = sqrt(o.d2);
    return o;
}

// ---------------------------------------------------------------- color

struct OrgHue {
    float3 pale, deep, fold;   // crests, body, seams
};
// Each session has flesh of its own: bone, ochre, teal or olive. None of them is pink, so
// that red stays what it is.
OrgHue orgHue(float seed)
{
    // The light of the picture is violet, so these are more yellow than what is seen.
    static const float3 pale[5] = { float3(0.80, 0.68, 0.38), float3(0.74, 0.42, 0.07), float3(0.16, 0.60, 0.46),
                                    float3(0.66, 0.50, 0.26), float3(0.46, 0.58, 0.13) };
    static const float3 deep[5] = { float3(0.27, 0.165, 0.055), float3(0.25, 0.095, 0.010), float3(0.012, 0.135, 0.135),
                                    float3(0.085, 0.13, 0.13), float3(0.085, 0.135, 0.030) };
    static const float3 fold[5] = { float3(0.020, 0.050, 0.055), float3(0.030, 0.012, 0.035), float3(0.022, 0.014, 0.070),
                                    float3(0.045, 0.022, 0.010), float3(0.012, 0.022, 0.045) };
    // Not the digits that choose the form.
    int    k = min((int)(frac(seed * 37.7) * 5), 4);
    OrgHue h;
    h.pale = pale[k];
    h.deep = deep[k];
    h.fold = fold[k];
    return h;
}

// The living light, with its strength in it. gold goes from acid green to gold.
float3 orgLight(OrgState o, float gold)
{
    float  rest = saturate(1 - o.work - o.calm - o.red);
    float3 c    = kOrgDusk * (0.34 * rest) + kOrgCalm * (0.62 * o.calm) + lerp(kOrgAcid, kOrgGold, saturate(gold)) * o.work;
    // What is alive in it goes out before red has taken over.
    c *= 1 + 0.9 * o.glow + 0.22 * saturate(o.beat);
    return c * (1 - o.shrivel) * (1 - o.shrivel);
}

// How far red has come to a place, d away from the core. 0 everywhere without red.
float orgRedAt(OrgState o, float d, float rough)
{
    if (o.red <= 0)
        return 0;
    float front = 0.30 + o.red * 1.75;   // the core is the first to turn
    return smoothstep(front, front - 0.35, d + 0.35 * (rough - 0.5)) * saturate(o.red * 6);
}

// A bright packet of light that runs outward: u is the way, in packets.
float orgPulse(float u)
{
    float x = frac(u);
    return smoothstep(0, 0.12, x) * exp(-5 * x) * 1.6;
}

// ---------------------------------------------------------------- the clear bulge

// What is seen through it: a chamber with a burning nucleus, threads that hold it, and
// small bodies that float around it. q on the skin, v the way in, n outward.
float3 orgInside(float3 q, float3 v, float3 n, OrgState o, OrgHue hue, float3 light, float3 hot)
{
    float  R = o.dome.w;
    float3 p = (q - o.dome.xyz) / R;
    float3 d = refract(v, n, 1 / 1.36);
    float  b = dot(p, d), cc = dot(p, p) - 1;
    float  end = -b + sqrt(max(b * b - cc, 0.02));

    // The back wall.
    float3 w    = p + d * end;
    float4 wn   = orgNoise(w * 3.1 + o.seed * 31);
    float  vein = 1 - abs(2 * orgNoise(w * 4.3 + wn.yzw * 0.10 + 9).x - 1);
    vein        = smoothstep(0.80, 0.98, vein);
    float  near = 1 / (1 + 2.0 * dot(w, w));
    float3 c    = hue.deep * light * (0.35 + 0.5 * wn.x) * near + light * (vein * 0.42 * near);

    // The nucleus. Its middle wanders.
    float3 at  = float3(0.10 * sin(o.t * 0.37 + o.seed * 9), 0.10 * sin(o.t * 0.29 + 2), 0.10);
    float3 m   = at - p;
    float  tm  = dot(m, d);
    float3 l   = p + d * max(tm, 0) - at;
    float  far = length(l);
    float  r   = 0.40 * (1 + 0.07 * o.beat + 0.05 * sin(o.t * 0.9));
    float  halo = 1 / (1 + 9 * far * far);
    float  tNuc = 99;
    c += light * (halo * halo * 0.85);
    if (far < r) {
        tNuc        = tm - sqrt(r * r - far * far);
        float3 s    = (p + d * tNuc - at) / r;
        float4 a    = orgNoise(s * 2.6 + float3(0, o.t * 0.22, o.seed * 7));
        float  net  = 1 - abs(2 * orgNoise(s * 4.2 + a.yzw * 0.25 - float3(o.t * 0.15, 0, 0)).x - 1);
        float  face = saturate(-dot(s, d));
        float  edge = smoothstep(r, r * 0.93, far);
        float3 fire = lerp(light, hot, smoothstep(0.35, 0.8, a.x)) * (0.55 + 1.3 * net * net * net);
        c = lerp(c, fire * (0.55 + 0.9 * face), edge * 0.9);
    }
    // Threads from the nucleus to the wall.
    [unroll] for (int k = 0; k < 5; k++) {
        float  a  = k * 2.399 + o.seed * 20 + 0.12 * sin(o.t * 0.5 + k);
        float  z  = -0.35 + 0.28 * k;
        float3 to = normalize(float3(cos(a), sin(a), z));
        float3 nn = cross(d, to);
        float3 w0 = p - at;
        float  dn = max(dot(nn, nn), 1e-4);
        float  gap = abs(dot(w0, nn)) / sqrt(dn);
        float  s  = dot(cross(w0, d), nn) / dn;     // place along the thread
        float  t  = dot(cross(w0, to), nn) / dn;    // along the ray
        float  on = smoothstep(0.30, 0.45, s) * smoothstep(1.02, 0.85, s) * step(0, t) * step(t, min(tNuc, end));
        float  run = orgPulse(s * 0.9 - o.t * 0.33 + k * 0.37);
        c += light * (on * exp(-gap * gap * 1500) * (0.45 + 1.6 * run));
    }
    // What floats there.
    [unroll] for (int j = 0; j < 7; j++) {
        float  h  = frac(j * 0.618 + o.seed * 3.7);
        float  a  = j * 0.9 + o.t * (0.10 + 0.11 * h) * (j & 1 ? 1 : -1);
        float  e  = 0.55 + 0.22 * frac(h * 5.3);
        float3 f  = float3(cos(a) * e, sin(a * 0.83 + h * 6) * e, sin(a + h * 4) * 0.42 - 0.12);
        float  tt = dot(f - p, d), br = 0.055 + 0.085 * frac(h * 9.1);
        float3 g  = p + d * tt - f;
        float  gd = length(g);
        if (tt > 0 && tt < tNuc && gd < br) {
            float3 s   = (g - d * sqrt(br * br - gd * gd)) / br;
            float  lit = saturate(dot(s, normalize(at - f)) * 0.6 + 0.4);
            float  rim = gd / br;
            float3 own = hue.pale * light * (0.25 + 1.2 * lit) + light * (0.75 * rim * rim * rim * rim);
            c = lerp(c, own + light * (0.9 * smoothstep(0.45, 0.1, length(g / br - 0.12))), smoothstep(br, br * 0.85, gd) * 0.92);
        }
    }
    return c;
}

// ---------------------------------------------------------------- the skin

void orgSkin(inout Surf s, In i, SolidInst k, OrgState o)
{
    float3x3 M     = float3x3(k.ux, k.uy, k.uz);
    float3   q     = orgRest(i.L / k.hx, o);
    float3   n     = normalize(mul(M, s.N));
    float3   v     = normalize(mul(M, i.P - eyePlace()));   // into it
    float    nv    = saturate(-dot(n, v));
    float    open  = saturate(i.uv.x / 0.98), thin = saturate(i.uv.y);
    float    pix   = pixelSize(i) / k.hx;                   // a pixel, in radii
    float    big   = o.flank.w > 0.5 ? 0.62 : 1;            // a small body has coarser cells
    float    fine  = saturate(1.7 - pix * 60);
    OrgHue   hue   = orgHue(o.seed);

    float4 low   = orgNoise(q * 2.1 + o.seed * 57);
    float4 mid   = orgNoise(q * 5.7 * big + 11 + o.seed * 31);
    float  fromCore = length(q - o.dome.xyz * 0.8);
    float  red   = orgRedAt(o, fromCore, mid.x);
    float  lean  = 1.1 * frac(o.seed * 7.3) - 0.65;         // some burn green, some gold
    float3 light = lerp(orgLight(o, low.x * 1.7 - 0.45 + lean),kOrgRed * (1.15 + 0.35 * saturate(o.beat)), red);
    float3 hot   = lerp(orgLight(o, 0.75) * 1.7, float3(1.0, 0.16, 0.06) * 2.0, red);
    float3 bump  = 0;

    // ---- the clear bulge
    float dome = length(q - o.dome.xyz) - o.dome.w;
    [branch] if (dome < 0.010 && dot(q, o.dome.xyz) > 0) {
        float3 nn = normalize(lerp(n, (q - o.dome.xyz) / o.dome.w, 0.85));
        float  e  = saturate(-dot(nn, v));
        s.light   = orgInside(q, v, nn, o, hue, light, hot);
        // A jelly edge, where the way through it is longest.
        s.light = s.light * smoothstep(0.012, -0.008, dome) + light * (0.45 * pow(1 - e, 3));
        s.color = hue.fold * 0.35;
        s.rough = 0.07;
        s.soft  = 0;
        s.ao    = lerp(0.6, 1, open);
        s.N     = normalize(mul(nn, M));
        return;
    }

    // ---- veins: the edges of large cells, bent by noise, some of them left out
    float3  bow  = float3(low.x + 0.55 * mid.x, mid.x - low.x, 0.8 * orgNoise(q * 4.4 * big + 70).x);
    float3  wq   = q * 3.3 * big + 1.05 * bow + 0.045 * mid.yzw + o.seed * 13;
    OrgCell net  = orgCells(wq);
    float   edge = net.d2 - net.d1;
    float   wide = lerp(0.035, 0.20, smoothstep(0.25, 0.80, low.x));
    float   vt   = saturate(1 - edge / wide);
    float   vein = vt * vt * (3 - 2 * vt);
    bump += (net.r1 / max(net.d1, 1e-3) - net.r2 / max(net.d2, 1e-3)) * (-6 * vt * (1 - vt) / wide * 0.0105 * 3.3 * big);
    float hair = 1 - abs(2 * mid.x - 1);
    hair       = smoothstep(0.90, 0.985, hair) * fine;

    // ---- beads of gland, with a pore in some and a light in others
    OrgCell cell  = orgCells(q * 12.5 * big + mid.yzw * 0.05);
    float   patch = smoothstep(0.42, 0.62, orgNoise(q * 2.7 + 40 + o.seed * 23).x);
    float   bead  = saturate(1 - cell.d1 * cell.d1 * 1.7);
    bump += cell.r1 * (0.0040 * 12.5 * big * (0.25 + 0.75 * patch) * fine * (1 - vein));
    float   pore  = smoothstep(0.20, 0.10, cell.d1) * step(0.72, frac(cell.id * 7.7)) * (1 - patch) * fine;
    float   spot  = smoothstep(0.30, 0.08, cell.d1) * step(0.70, frac(cell.id * 13.3)) * patch;
    float   shine = exp(-cell.d1 * cell.d1 * 7) * step(0.70, frac(cell.id * 13.3)) * patch;
    float   blink = 0.55 + 0.45 * sin(o.t * (0.7 + 1.1 * cell.id) + cell.id * 40);

    // ---- muscle: long fibers that lie around the body
    float  ca = cos(o.seed * 5), sa = sin(o.seed * 5);
    float3 fs = float3(5, 34, 9) * big;
    float3 fq = float3(q.x * ca - q.y * sa, q.x * sa + q.y * ca, q.z);
    float4 fib = orgNoise(fq * fs + low.yzw * 0.5);
    float3 fg  = fib.yzw * fs;
    bump += float3(fg.x * ca + fg.y * sa, -fg.x * sa + fg.y * ca, fg.z) * (0.0062 * fine * (1 - vein) * (1 - 0.7 * patch));
    bump += mid.yzw * (5.7 * big * 0.017) + low.yzw * (2.1 * 0.012);

    // ---- ribs of cartilage, the same formula as in organs_mesh.cpp
    float rib = 0;
    if (o.ribs.w > 0) {
        float c = cos(kTau * 0.5 * dot(q, o.ribs.xyz) / o.ribs.w);
        rib     = smoothstep(0.45, 0.85, dot(normalize(q), o.flank.xyz)) * c * c * smoothstep(0.25, 0.75, dome / o.dome.w);
    }

    // ---- color
    float crest = saturate(open * 1.25 - 0.2);
    s.color = lerp(hue.deep, hue.pale, smoothstep(0.42, 0.98, low.x * 0.55 + mid.x * 0.25 + crest * 0.38));
    s.color = lerp(hue.fold, s.color, smoothstep(0.15, 0.80, open));
    s.color *= 0.50 + 0.85 * lerp(0.5, fib.x, fine);
    // Dark blots, as on something that hides at the bottom of the sea.
    s.color = lerp(s.color, hue.fold * 1.5, 0.75 * smoothstep(0.60, 0.72, orgNoise(q * 4.1 * big + bow * 0.8 + 90).x));
    // Around the clear bulge the skin is dark and drawn together.
    float drawn = exp(-max(dome, 0) / (0.13 * o.dome.w));
    s.color     = lerp(s.color, hue.fold * 0.7, drawn * 0.9);
    s.color = lerp(s.color, hue.pale * 1.08, bead * patch * 0.45);
    s.color = lerp(s.color, float3(0.78, 0.80, 0.66), rib * 0.70);
    s.color = lerp(s.color, hue.fold * 1.1, vein * 0.72);
    s.color = lerp(s.color, hue.fold, hair * 0.45);
    s.color *= 1 - 0.75 * pore;
    s.color = lerp(s.color, float3(0.30, 0.020, 0.018), red * 0.72);
    s.color = lerp(s.color, dot(s.color, 0.33) * float3(0.55, 0.50, 0.62), 0.8 * o.shrivel);

    // ---- light from within
    // Through the flesh: strong where it is thin, in the seams and at the edge of the body.
    float3 deep  = q + refract(v, n, 0.72) * 0.17;
    float  cloud = orgNoise(deep * 3.6 + float3(0, o.t * 0.10, o.seed * 19)).x;
    float  core  = exp(-1.5 * fromCore * fromCore);
    float  slack = pow(1 - nv, 2.2);
    float  busy  = 0.35 + 0.65 * max(o.work, red);
    float  glowing = (0.05 + 0.40 * core) * smoothstep(0.40, 0.90, cloud) + 0.26 * thin * thin + 0.20 * slack +
                     0.46 * (1 - smoothstep(0.05, 0.60, open)) * (0.3 + 0.7 * cloud);
    glowing *= 1 - 0.7 * drawn;
    float3 through = lerp(normalize(hue.pale + 0.12) * 1.5, 1, 0.55);
    float3 own     = light * through * (glowing * (1 - 0.55 * rib) * (1 - 0.45 * vein));

    // Light runs through the veins away from the root.
    float way   = length(q - float3(0, 0.75, 0.1)) * 1.15 + 0.10 * mid.x;
    float run   = orgPulse(way - o.t * lerp(0.13, 0.52, busy) + low.x * 0.35);
    float line_ = smoothstep(0.35, 1.0, vt);
    own += lerp(light, hot, 0.35 * run) * (line_ * (0.16 + 1.15 * run * busy) + hair * (0.06 + 0.30 * run * busy));
    // The lights in the skin.
    own += hot * ((spot * 0.95 + shine * 0.32) * blink * (0.25 + 0.75 * busy));

    // ---- valves
    [unroll] for (int j = 0; j < 3; j++) {
        float R = o.valve[j].w;
        if (R <= 0)
            continue;
        float3 to = q - o.valve[j].xyz;
        float  x  = length(to) / R;
        if (x > 2.2)
            continue;
        float3 out_ = normalize(o.valve[j].xyz);
        float3 ax   = normalize(cross(out_, float3(0.1, 1, 0.2))), ay = cross(out_, ax);
        float  an   = atan2(dot(to, ay), dot(to, ax));
        // Pleats run into it, and three leaves leave a slit that opens with the beat.
        float  pl   = 0.5 + 0.5 * cos(an * 17 + 2 * mid.x);
        float  lip  = smoothstep(2.1, 1.3, x) * smoothstep(0.55, 0.95, x);
        s.color     = lerp(s.color, lerp(hue.fold, hue.pale, 0.35 + 0.65 * pl), lip * 0.75 * (1 - red * 0.8));
        bump += (ay * dot(to, ax) - ax * dot(to, ay)) / max(dot(to, to), 1e-4) * (-sin(an * 17 + 2 * mid.x) * 17 * 0.0011 * lip);
        float  third = abs(frac((an + j) / kTau * 3) - 0.5) * 2;      // 1 on a slit
        float  gape  = 0.16 + 0.30 * saturate(o.beat) + 0.10 * sin(o.t * 0.7 + j * 2) + 0.15 * o.glow;
        float  slit  = smoothstep(gape, gape * 0.25, (1 - third) * x * 1.05) * smoothstep(1.02, 0.80, x);
        float  pit   = smoothstep(1.05, 0.55, x);
        s.color      = lerp(s.color, hue.fold * 0.6, pit * 0.8);
        s.rough      = lerp(s.rough, 0.12, pit);
        own = lerp(own, light * (0.10 + 0.25 * (1 - x)), pit);
        own += lerp(light, hot, 0.6) * (slit * 1.7) + light * (0.55 * exp(-2.2 * max(x - 0.4, 0)) * smoothstep(2.2, 1.0, x));
    }

    // ---- a ring of dashes around the bulge says that it waits for its own work
    if (o.calm > 0) {
        float3 out_ = normalize(o.dome.xyz), to = q - o.dome.xyz;
        float3 ax   = normalize(cross(out_, float3(0, 1, 0.1))), ay = cross(out_, ax);
        float  a    = atan2(dot(to, ay), dot(to, ax)) / kTau * 14 + o.t * 0.22;
        float  x    = length(to - out_ * dot(to, out_)) / o.dome.w - 1.52;
        float  dash = smoothstep(0.30, 0.24, abs(frac(a) - 0.5)) * step(0, dot(q, out_));
        float  ring = exp(-x * x * 420), wash = exp(-x * x * 40);
        own += kOrgCalm * float3(1.3, 1.25, 1.3) * (o.calm * dash * (1.9 * ring + 0.28 * wash));
    }

    s.light = own;
    s.rough = lerp(lerp(0.20, 0.30, mid.x), 0.16, rib) + 0.35 * o.shrivel;
    s.soft  = 0.75;
    s.ao *= lerp(0.30, 1, open);
    bump = bump - n * dot(bump, n);
    float steep = length(bump);
    bump *= 1 / (1 + 0.45 * steep);
    s.N = normalize(mul(normalize(n - bump), M));
}

// ---------------------------------------------------------------- what grows out of it

void orgLimb(inout Surf s, In i, SolidInst k, OrgState o, float part)
{
    float3 V     = normalize(eyePlace() - i.P);
    float  nv    = saturate(dot(s.N, V)), edge = 1 - nv;
    float  along = saturate((i.uv.x - part) / 0.98), number = i.uv.y;
    float3 q     = i.L / k.hx;
    float  fine  = saturate(1.7 - pixelSize(i) / k.hx * 60);
    OrgHue hue   = orgHue(o.seed);
    float  red   = orgRedAt(o, 0.55 + along * 0.8, 0.5);
    float3 light = lerp(orgLight(o, 0.45 * frac(number * 0.37) + 1.1 * frac(o.seed * 7.3) - 0.15), kOrgRed * 1.1, red);
    float3 hot   = lerp(light * 1.6, float3(1, 0.16, 0.06) * 1.6, red);
    float  busy  = 0.35 + 0.65 * max(o.work, red);

    if (part < kOrgVessel + 0.5) {
        float4 w   = orgNoise(q * float3(9, 9, 9) + number * 3);
        float  tw  = orgNoise(q * 24 + w.yzw * 0.4).x;
        float  run = orgPulse(number * 0.31 + along * 2.1 - o.t * lerp(0.16, 0.55, busy));
        s.color = lerp(hue.deep, hue.pale, 0.55 * w.x + 0.25 * tw) * (0.65 + 0.6 * tw);
        // It takes the color of the tissue that it grows into.
        s.color = lerp(s.color, float3(0.10, 0.055, 0.15), smoothstep(0.35, 1, along));
        s.color = lerp(s.color, float3(0.24, 0.02, 0.02), red * 0.6 * (1 - along));
        // Seen through a wet wall: brightest in the middle, where the fluid is deepest.
        s.light = lerp(light, hot, run * 0.4) * ((0.05 + 0.9 * run * busy) * pow(nv, 3) * (0.5 + tw) + 0.20 * edge * edge) *
                  (1 - 0.55 * along);
        s.rough = 0.22;
        s.N     = normalize(s.N + (mul(w.yzw, float3x3(k.ux, k.uy, k.uz)) * 0.10));
    } else {
        bool  hair = part > kOrgHair - 0.5;
        float ring = 0.5 + 0.5 * sin(along * 46);
        float tip  = smoothstep(0.78, 0.92, along);
        float run  = orgPulse(along * 0.9 - o.t * lerp(0.18, 0.42, busy) + number * 0.23);
        s.color    = lerp(hue.deep, hue.pale, 0.25 + 0.75 * along) * lerp(1, 0.70 + 0.5 * ring, hair ? 0 : fine);
        s.color    = lerp(s.color, float3(0.28, 0.02, 0.02), red * 0.7);
        s.light    = light * (0.04 + 0.22 * edge + 0.45 * run * busy) + hot * (tip * (hair ? 0.55 : 0.95) * (0.35 + 0.65 * nv));
        s.rough    = 0.20;
        s.ao *= smoothstep(-0.25, 0.25, along);
    }
    s.color = lerp(s.color, dot(s.color, 0.33) * float3(0.55, 0.50, 0.62), 0.8 * o.shrivel);
    s.soft  = 0.8;
}

// The husk of a task list and the peas in it: p[1] how done a pea is, p[2] whether it is
// the one that is worked on, p[3] its number.
void orgPod(inout Surf s, In i, SolidInst k, OrgState o)
{
    float3 V    = normalize(eyePlace() - i.P);
    float  nv   = saturate(dot(s.N, V)), edge = 1 - nv;
    float3 gold = float3(1.0, 0.66, 0.10);
    if (i.uv.x > kOrgPea - 0.5) {
        float done  = s.prm.y, next = s.prm.z * (0.5 + 0.5 * sin(o.t * 2.6));
        float3 l    = i.L / k.hx;
        float  skin = orgNoise(l * 2.4 + s.prm.w * 7).x;
        float  seed = smoothstep(0.62, 0.10, length(l.xy + 0.12));       // the germ in it
        s.color = lerp(float3(0.30, 0.33, 0.22), float3(0.75, 0.50, 0.12), done) * (0.7 + 0.6 * skin);
        s.light = gold * (done * (0.55 + 0.75 * seed + 0.5 * edge * edge)) +
                  kOrgAcid * (next * (0.25 + 1.0 * seed)) + kOrgDusk * ((1 - done) * (1 - s.prm.z) * 0.10 * edge);
        s.rough = 0.12;
        s.soft  = 0.8;
        return;
    }
    float  across = saturate((i.uv.x - kOrgHusk) / 0.98), lip = pow(abs(across * 2 - 1), 5), along = i.uv.y;
    float4 w      = orgNoise(float3(along * 90, across * 7, o.seed * 9));
    float  vein   = smoothstep(0.75, 1, 1 - abs(2 * orgNoise(float3(along * 26, across * 5, 3)).x - 1));
    OrgHue hue    = orgHue(o.seed + 0.08);
    s.color = lerp(hue.deep, hue.pale, 0.25 + 0.6 * lip) * (0.65 + 0.6 * w.x);
    s.color = lerp(s.color, hue.fold, 0.5 * vein);
    s.light = (gold * 0.6 + kOrgAcid * 0.4) * (0.10 + 0.30 * lip + 0.22 * vein + 0.20 * edge * edge) * (0.5 + 0.5 * o.work + o.glow);
    s.rough = 0.22;
    s.soft  = 0.9;
}

void orgCord(inout Surf s, In i, SolidInst k)
{
    int    at    = (int)(s.prm.x + 0.5);
    float4 A     = data[at], B = data[at + 1], C = data[at + 2], D = data[at + 3];
    float3 light = data[at + 4].rgb;
    float3 V     = normalize(eyePlace() - i.P);
    float  nv    = saturate(dot(s.N, V)), edge = 1 - nv;
    float  t     = saturate(i.uv.y) * s.prm.y, size = length(D.xyz - A.xyz), u = t * size;
    float  r     = lerp(A.w, B.w, t), power = C.w, flow = s.prm.w;
    float  fine  = saturate(r / pixelSize(i) * 0.35 - 0.5);

    // Fibers that are twisted around each other. Whole numbers around, or a seam shows.
    float twist = cos((i.uv.x * 3 + u * 0.016) * kTau), thin = cos((i.uv.x * 9 - u * 0.035) * kTau);
    float knot  = orgNoise(float3(u * 0.045, A.x * 0.1, D.y * 0.1)).x;
    float strand = 0.5 + 0.5 * twist * fine;
    s.color = lerp(float3(0.045, 0.030, 0.050), float3(0.42, 0.33, 0.20), strand * (0.45 + 0.6 * knot));
    s.color = lerp(s.color, s.color * light * 1.5, 0.55) * (1 + 0.35 * thin * fine);
    s.ao *= 0.55 + 0.45 * strand;

    // A duct in the middle, seen through the wall, and light between the strands. Drops of
    // it are on their way out to the node.
    float run    = orgPulse(u * 0.0085 - time * 0.62 + D.x * 0.01);
    float duct   = lerp(0.40, pow(nv, 5), fine), gap = pow(1 - strand, 3) * fine;
    float steady = 0.05 + 0.22 * power + 0.10 * flow;
    float glow   = steady * (0.9 * duct + 1.1 * gap * nv + 0.30 * edge * edge) * (0.6 + 0.8 * knot) +
                   flow * run * (0.95 * duct + 0.45 * gap + 0.15);
    if (s.prm.z >= 0) {
        float q = (t - s.prm.z) * size / max(2.6 * r + 5, 1);
        glow += 1.5 * exp(-q * q) * (0.25 + 0.75 * nv);
    }
    s.light = light * glow;
    s.rough = 0.20;
    s.soft  = 0.8;
    s.N     = normalize(s.N + normalize(cross(s.N, V) + 1e-4) * (-0.42 * sin((i.uv.x * 3 + u * 0.016) * kTau) * fine));
}

void organSurface(inout Surf s, In i)
{
    SolidInst k = solids[i.id];
    [branch] if (s.kind > 3.5) {
        orgCord(s, i, k);
        return;
    }
    OrgState o    = orgState(s.prm.x);
    float    part = 2 * floor(i.uv.x * 0.5);
    [branch] if (part < 0.5)
        orgSkin(s, i, k, o);
    else [branch] if (part < kOrgHair + 0.5)
        orgLimb(s, i, k, o, part);
    else
        orgPod(s, i, k, o);
}
