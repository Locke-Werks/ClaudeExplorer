// Ice, marched inside each core. What a session is made of is in `data`, eight vectors for
// each: 0-4 the sixty minutes, three to a number, newest first; 5 crack: seconds since a
// call, its strength, red, hollow; 6 frosted over, seed, light, seconds since a message
// came in; 7 context, over 80 percent, seconds since a message left, unused.
#define WET_BENDS
#include "room.hlsli"

static const float  kIor  = 1.31;
static const float3 kCold = float3(0.62, 0.86, 1.0);

// Needles of frost: those past the end of the ridge shrink to nothing.
void bend(inout float3 p, inout float3 n, float2 uv, SolidInst s)
{
    if (uv.x > s.prm.y)
        p = 0;
}

float minuteAt(int first, int b)
{
    uint  k = (uint)clamp(b, 0, 59);
    float v = data[first + k / 12][(k / 3) & 3];
    uint  q = (uint)(v + 0.5);
    return ((q >> (8 * (k % 3))) & 255) / 255.0;
}

// Density at a depth of `u` minutes, with the soft but clear edge that a layer has.
float layerAt(int first, float u)
{
    float a = floor(u), f = u - a;
    float here = minuteAt(first, (int)a);
    float next = minuteAt(first, (int)a + 1);
    return lerp(here, next, smoothstep(0.72, 1.0, f));
}

// Through mist and air in front of a thing. `room` is how much of its light the room has,
// against that of the thing.
float3 aired(float3 c, float3 P, float room)
{
    P *= unit * toRoom();
    float  m = smoothstep(0.42, 0.85, mistNoise(P * 0.9 + float3(0, 0, -500)));
    float  k = saturate(m * (0.10 + 0.24 * smoothstep(-200, 1000, P.y)) + 0.16 * smoothstep(-100, 1200, P.z));
    return lerp(c, float3(0.050, 0.098, 0.140) * backAt(P) * room, k);
}

// Takes the light into its own hands: nothing of lit() is left but a trace.
void only(inout Surf s, float3 c)
{
    s.color = 0;
    s.metal = 1;
    s.rough = 1;
    s.soft  = 0;
    s.ao    = 0;
    s.light = c;
}

float dentsAt(float3 p, float seed)
{
    return noise(p * float3(0.045, 0.020, 0.045) + seed) + 0.22 * noise(p * float3(0.13, 0.10, 0.13) + seed * 5);
}

// Cracks between plates of ice: 0 on a crack, and how far it is to the next one.
float plates(float2 p, float seed)
{
    float2 c = floor(p);
    float  a = 9, b = 9;
    [unroll] for (int y = -1; y <= 1; y++)
        [unroll] for (int x = -1; x <= 1; x++) {
            float2 g = c + float2(x, y);
            float2 o = g + 0.12 + 0.76 * float2(h3(float3(g, seed)), h3(float3(g, seed + 7.3)));
            float  l = length(p - o);
            if (l < a) { b = a; a = l; } else b = min(b, l);
        }
    return b - a;
}

float ridged(float3 p) { return 1 - abs(2 * noise(p) - 1); }

void ice(inout Surf s, In i, bool thin)
{
    SolidInst q     = solids[i.id];
    int       first = (int)(s.prm.x + 0.5);
    float     R = q.hx, H = q.hy;
    float4    A, B, C;
    if (thin) {
        A = float4(s.prm.y, s.prm.z, 0, 0);
        B = float4(0, s.prm.w, s.scale, 99);
        C = float4(-1, 0, 99, 0);
    } else {
        A = data[first + 5];
        B = data[first + 6];
        C = data[first + 7];
    }
    float seed = B.y, idle = B.x, hollow = A.w, red = A.z, power = B.z;
    // Light of the room does not belong to the core, so it is dimmed with the room.
    float room = ambient / max(q.level, 1e-3);

    float3 V   = normalize(eyePlace() - i.P);
    float3 N   = normalize(i.N);
    float3 La  = i.L;
    bool   cap = abs(La.y) > H - 3.0;
    float3 Pr  = i.P * (unit * toRoom());

    // The skin: drilled, so it carries fine grooves around, and it has melted a little.
    float    skin = noise(La * 0.05 + seed * 7);
    float3x3 M  = float3x3(q.ux, q.uy, q.uz);
    float3   lv = mul(M, -V), ln = mul(M, N);
    // Its dents, as a slope and not from neighbouring pixels, so that nothing inside breaks up.
    float  h0  = dentsAt(La, seed);
    float3 gr0 = float3(dentsAt(La + float3(2, 0, 0), seed), dentsAt(La + float3(0, 2, 0), seed), dentsAt(La + float3(0, 0, 2), seed)) - h0;
    gr0 -= ln * dot(gr0, ln);
    ln = normalize(ln - gr0 * (cap ? 0.45 : 0.85));
    float3 Nb = mul(ln, M);
    float3 d  = refract(normalize(lv), normalize(ln), 1 / kIor);
    float3 o  = La;

    // The way out.
    float a = dot(d.xz, d.xz), b = dot(o.xz, d.xz), cc = dot(o.xz, o.xz) - R * R;
    float tSide = (-b + sqrt(max(b * b - a * cc, 0))) / max(a, 1e-5);
    float tCap  = ((d.y > 0 ? H : -H) - o.y) / (abs(d.y) < 1e-4 ? 1e-4 : d.y);
    float tEnd  = max(min(tSide, tCap), 0.5);

    // The bore of a hollow core, which opens and closes with the state.
    float rb = R * 0.62 * hollow, b0 = 1e6, b1 = 1e6;
    if (hollow > 0.02) {
        float k = b * b - a * (dot(o.xz, o.xz) - rb * rb);
        if (k > 0) {
            b0 = (-b - sqrt(k)) / max(a, 1e-5);
            b1 = (-b + sqrt(k)) / max(a, 1e-5);
            b0 = max(b0, 0);
        }
    }

    float3 toBack = mul(M, normalize(float3(0.22, -0.30, 1)));
    float  back   = backAt(Pr) * power;
    float3 trans  = 1, c = 0;
    float  age = A.x, hitP = A.y;
    float  run   = -H + age * 3000;                               // the front of the crack
    float  ring  = hitP * exp(-age * 1.5) * (0.75 + 0.25 * cos(age * 24));
    float  crack = hitP * exp(-age * 1.1) * 2.6;
    float  runM  = H - B.w * 1700, runL = -H + C.z * 1500;       // light of a message
    float  inM   = 6 * exp(-B.w), outL = 3 * exp(-C.z * 1.3);
    float  yRed  = -H * 0.12;

    // Cell by cell, so that no bubble is cut or missed.
    float  g    = thin ? max(R * 0.7, 8) : clamp(R * 0.140, 8, 27);
    float3 dd   = sign(d) * max(abs(d), 1e-4);
    float3 cell = floor(o / g), stepC = sign(dd);
    float3 tm   = ((cell + saturate(stepC)) * g - o) / dd, td = abs(g / dd);
    float  t = 0;
    int    n = 0;
    // How far the layers wave, where the ray comes in and where it leaves.
    float  wave0 = (noise(o * float3(0.028, 0.016, 0.028) + seed * 3) - 0.5) * 7;
    float  wave1 = (noise((o + d * tEnd) * float3(0.028, 0.016, 0.028) + seed * 3) - 0.5) * 7;
    [loop] for (; n < 32 && t < tEnd && trans.g > 0.04; n++) {
        float  t1 = min(min(tm.x, min(tm.y, tm.z)), tEnd);
        float  tmid = (t + t1) * 0.5;
        float3 p  = o + d * tmid;
        float  dt = max(t1 - t, 0);
        bool   empty = tmid > b0 && tmid < b1;
        if (!empty) {
            float wavy = lerp(wave0, wave1, tmid / tEnd);
            float u    = (p.y + wavy + H) / (2 * H) * 60;
            float m    = thin ? 0.22 + 0.5 * smoothstep(0.45, 0.7, noise(float3(seed * 9, p.y * 0.035, 1))) : layerAt(first, u);
            float grain = m > 0.02 ? 0.25 + 1.6 * noise(p * float3(0.12, 0.17, 0.12) + seed) : 1;
            float dens = 0.014 + (0.35 * m + 0.95 * m * m) * grain + idle * 0.10;
            float dep  = dot(p, toBack) / R;                      // -1 at the front, 1 at the back
            float lit_ = back * (0.34 + 0.66 * smoothstep(-1.1, 1.0, dep));
            float fr   = (p.y - run) / 90;
            float glow = crack * exp(-fr * fr);
            float after = ring * exp(-max(p.y + H, 0) / (H * 0.55)) * step(p.y, run) * 0.9;
            float fm = (p.y - runM) / 110, fl = (p.y - runL) / 110;
            glow += inM * exp(-fm * fm) + outL * exp(-fl * fl);
            float3 l = kCold * (lit_ * (1 - 0.35 * idle) + glow + after) * 0.62;
            // Red light frozen inside.
            float3 rd = p - float3(0, yRed, 0);
            float  r2 = dot(rd * float3(1, 0.62, 1), rd * float3(1, 0.62, 1));
            float  rk = red * (R * R * 0.62) / (R * R * 0.09 + r2 * 0.6) * exp(-abs(rd.y) / (R * 2.7));
            l *= 1 - 0.88 * saturate(red) * exp(-abs(rd.y) / (R * 1.9));
            float  sigma = dens * dt / R * 1.35;
            float  op    = 1 - exp(-sigma);
            float  opR   = 1 - exp(-(sigma + 0.13 * dt / R));
            c += trans * (l * op + float3(1.0, 0.030, 0.016) * rk * opR * 1.15);
            // Clear ice swallows red light first.
            trans *= (1 - op * 0.90) * exp(-float3(0.42, 0.115, 0.055) * dt / R * 0.80);

            // One bubble in this cell, or none.
            float3 h3v = float3(h3(cell + 0.13), h3(cell + 17.7), h3(cell + 41.3));
            float  want = saturate(m * 1.3) * 0.86 + 0.02;
            if (h3v.x < want) {
                float  br  = g * lerp(0.06, 0.25, h3v.y * h3v.y);
                float3 at  = (cell + 0.5) * g + (float3(h3v.y, h3v.z, frac(h3v.x * 57.3)) - 0.5) * (g - 2 * br);
                float3 w   = at - o;
                float  tc  = dot(w, d);
                float  off = length(w - d * tc) / br;
                if (off < 1 && tc < tEnd) {
                    float rim = off * off * off;
                    float up  = saturate(0.5 + 0.5 * dot(normalize(w - d * tc + 1e-4), toBack));
                    c += trans * kCold * (0.16 + 2.1 * rim * up + 0.9 * smoothstep(0.35, 0.05, length((w - d * tc) / br - toBack * 0.55))) *
                         (lit_ * 1.0 + glow + after) * saturate((1 - off) * 3);
                    trans *= 1 - 0.45 * rim;
                }
            }
        }
        // Next cell.
        if (tm.x <= tm.y && tm.x <= tm.z) { cell.x += stepC.x; tm.x += td.x; }
        else if (tm.y <= tm.z)            { cell.y += stepC.y; tm.y += td.y; }
        else                              { cell.z += stepC.z; tm.z += td.z; }
        t = t1;
    }

    // Wall of the bore.
    if (b0 < tEnd && b0 > 0) {
        float3 p  = o + d * b0;
        float  gr = 1 - abs(dot(normalize(p.xz + 1e-4), normalize(d.xz + 1e-4)));
        c += trans * kCold * back * (0.05 + 0.75 * pow(abs(gr), 5)) * hollow;
        trans *= 1 - 0.45 * hollow;
    }

    // Old fractures: flat planes in the ice that catch the light as the core turns.
    if (!thin) {
        [loop] for (int k = 0; k < 4; k++) {
            float3 hh = float3(h3(float3(k, seed * 31, 1.7)), h3(float3(k, seed * 31, 5.1)), h3(float3(k, seed * 31, 9.3)));
            float3 fn = normalize(float3(cos(hh.x * 6.28), (hh.y - 0.5) * 1.3, sin(hh.x * 6.28)));
            float  y0 = lerp(-0.8, 0.8, (k + hh.z) / 4) * H;
            float  dn = dot(d, fn);
            float  tp = dot(float3(0, y0, 0) + fn * R * 0.25 * (hh.y - 0.5) - o, fn) / (abs(dn) < 1e-3 ? 1e-3 : dn);
            float3 p  = o + d * tp;
            float  far = length((p - float3(0, y0, 0)) * float3(1, 0.62, 1)) / (R * 0.95);
            if (tp > 0 && tp < tEnd && far < 1.3) {
                float  e = far + 0.55 * (noise2(p * 0.02 + hh * 9) - 0.5);
                float  m = smoothstep(1.0, 0.82, e);
                float  sh = pow(saturate(1 - abs(dn)), 3) * 0.55 + pow(saturate(dot(reflect(d, fn), toBack)), 14) * 1.3;
                float  veins = smoothstep(0.72, 0.98, ridged(p * 0.035 + hh * 5));
                float  edge = smoothstep(0.80, 0.97, e) * m;
                c += exp(-tp / R * 0.7) * m * kCold * back * (0.12 + sh) * (0.25 + 0.9 * veins + 1.2 * edge) * 0.62;
            }
        }
    }

    // The crack of a tool call: one jagged plane along the axis, in a new place each time.
    if (ring > 0.004) {
        float  th = frac(seed * 13.7) * 6.28;
        float3 fn = normalize(mul(M, normalize(float3(0.15, 0.55, -0.85))));
        fn.y = 0; fn = normalize(fn);
        float dn = dot(d, fn), tp = 0;
        tp = -dot(o, fn) / (abs(dn) < 1e-3 ? 1e-3 : dn);
        [unroll] for (int j = 0; j < 2; j++) {
            float3 p = o + d * tp;
            tp += ((noise(float3(p.y * 0.018, th, 2)) - 0.5) * R * 0.9) / (abs(dn) < 0.2 ? 0.2 : dn);
        }
        float3 p    = o + d * tp;
        float  open = smoothstep(run + 8, run - 60, p.y) * exp(-max(p.y + H, 0) / (H * 0.62));
        if (tp > 0 && tp < tEnd && open * ring > 0.004) {
            // Plates that break apart: long ones first, finer ones between them.
            float2 w  = float2(dot(p, cross(fn, float3(0, 1, 0))), p.y) / R;
            w += (float2(noise(float3(w * 3, seed)), noise(float3(w * 3, seed + 4))) - 0.5) * 0.35;
            float  c1 = plates(w * float2(1.5, 0.75), seed * 31), c2 = plates(w * float2(4.2, 2.6), seed * 57);
            float  tree = exp(-c1 * 26) * 1.5 + exp(-c1 * 5) * 0.16 + exp(-c2 * 16) * 0.34;
            float  sheen = 0.10 * noise(float3(w * 2, 4));
            c += exp(-tp / R * 0.35) * (tree + sheen) * open * ring * 2.3 * float3(0.62, 0.90, 1);
        }
    }

    // What is left leaves through the back.
    float3 e  = o + d * tEnd;
    float3 en = tSide < tCap ? float3(e.x, 0, e.z) / R : float3(0, sign(d.y), 0);
    float3 od = refract(d, -en, kIor);
    float  inside = 1;
    if (dot(od, od) < 0.1) { od = reflect(d, -en); inside = 0.35; }
    float3 wd = q.ux * od.x + q.uy * od.y + q.uz * od.z;
    c += trans * roomSeen(Pr, normalize(wd), 0.05) * inside * lerp(1.0, 0.5, idle) * saturate(0.35 + power * 0.65) * room;

    // Mirror on the skin.
    float  nv = saturate(dot(Nb, V));
    float  fr = 0.02 + 0.98 * pow(1 - nv, 5);
    float3 Rf = reflect(-V, Nb);
    c = c * (1 - fr * 0.8) + studioAt(Rf, 0.05 + 0.10 * skin) * (fr * 0.9 + 0.015) * (1 - 0.7 * idle);

    // Rime. `up` is the upper side of the core in the scene, which does not turn with it.
    float3 ax  = q.uy;
    float3 upv = normalize(float3(0, -1, 0.10) - ax * dot(float3(0, -1, 0.10), ax));
    float  up  = dot(N, upv);
    float3 Pw  = i.P;
    [branch] if (cap || idle > 0.002 || (!thin && up > 0.1)) {
        float  fern  = noise4(Pw * 0.028 + seed * 3) + 0.35 * ridged(Pw * 0.05);
        float  cover = 0;
        float  s01   = 0.5 - 0.5 * La.y / H;                         // 0 at the lower end
        float3 rime  = float3(0.60, 0.74, 0.86);
        if (!thin && C.x >= 0) {
            // The ridge gets narrower on thin cores, where the needles are short too.
            float front = C.x + (fern - 0.55) * 0.012;
            cover = smoothstep(front + 0.004, front - 0.004, s01) * smoothstep(0.52, 0.86, up + (fern - 0.6) * 0.55);
            float warm = C.y * smoothstep(0.79, 0.81, s01);
            rime = lerp(rime, float3(1.0, 0.47, 0.06), warm * cover);
            c += rime * warm * cover * 0.30;
        }
        if (cap) cover = max(cover, 0.30 * smoothstep(0.35, 0.8, fern) * (hollow > 0.02 && length(La.xz) < rb ? 0 : 1));
        rime = lerp(rime, float3(0.40, 0.68, 0.92), idle * (1 - cover));
        if (idle > 0.002)
            cover = max(cover, idle * (0.16 + 0.45 * smoothstep(0.30, 1.0, noise4(Pw * float3(0.006, 0.012, 0.006) + 3) + 0.22 * ridged(Pw * 0.03)) + 0.12 * fern));
        float rl = back * (0.22 + 0.50 * saturate(up * 0.5 + 0.5)) * lerp(1, 0.52, idle) + 0.03;
        float sparkle = pow(h3(floor(Pw * 0.55) + floor(dot(V, N) * 9)), 60) * 1.6;
        c = lerp(c, rime * rl * (0.55 + 0.7 * fern) + sparkle * rl, saturate(cover) * 0.93);
    }

    // An open end of a hollow core is dark inside.
    if (cap && hollow > 0.02) {
        float r = length(La.xz) / max(rb, 1);
        c = lerp(float3(0.004, 0.010, 0.016), c, smoothstep(0.97, 1.03, r));
        c += kCold * back * 0.5 * exp(-abs(r - 1.03) * 26) * hollow;
    }
    c *= 0.72 + 0.28 * shadowAt(i.P, N, i.pos.xy);
    only(s, aired(c, i.P, room));
}

void surface(inout Surf s, In i)
{
    if (s.kind < 0.5) return;
    if (s.kind < 1.5) { ice(s, i, false); return; }
    if (s.kind < 2.5) { ice(s, i, true); return; }
    SolidInst q    = solids[i.id];
    float     room = ambient / max(q.level, 1e-3);
    if (s.kind < 3.5) {
        // Needles of hoar frost, amber where the context gets short.
        float3 N = normalize(i.N);
        float  k = backAt(i.P * (unit * toRoom())) * (0.30 + 0.5 * saturate(0.5 - 0.5 * N.y) + 0.35 * saturate(N.z));
        float3 c = lerp(s.color, float3(1.7, 0.72, 0.10), s.prm.z * step(0.8, i.uv.x));
        only(s, aired(c * k * s.prm.x, i.P, room));
        return;
    }
    if (s.kind < 4.5) {
        // The scale lath: dark metal, brushed along. One notch for each minute of the core.
        float  brush = noise(float3(i.L.x * 0.012, i.L.y * 0.9, i.L.z)) * 0.6 + noise(float3(i.L.x * 0.05, i.L.y * 2.3, 4)) * 0.4;
        brush   = lerp(brush, 0.5, saturate(pixelSize(i) * 0.9 - 0.4));
        s.rough = 0.36 + 0.22 * brush;
        s.color *= 0.8 + 0.4 * brush;
        s.N = bumped(s.N, i.P, brush, 0.25);
        float rime = noise4(i.P * 0.022);
        if (i.L.z < -q.hz + 1.5) {
            float u    = (q.hx - i.L.x) / (2 * q.hx) * 60;
            float at   = abs(frac(u + 0.5) - 0.5) / 60 * 2 * q.hx;
            float big  = fmod(floor(u + 0.5) + 0.01, 10) < 0.5 ? 1 : 0;
            float y    = i.L.y + q.hy;
            float px   = max(fwidth(i.L.x), 0.5);
            float mark = saturate((1.3 - at) / px + 0.5) * step(y, big > 0.5 ? 15 : 8) * step(3, y);
            s.light += float3(0.32, 0.44, 0.52) * mark * (0.45 + 0.55 * big) * s.prm.x;
            // Red light from its own core, at the edge under it.
            s.light += float3(0.55, 0.008, 0.005) * s.prm.y * exp(-abs(i.L.x - s.prm.z) / (q.hx * 0.16) - y / 9);
            // Amber along the lower edge, where another session changed the same file.
            float low = q.hy - i.L.y;
            s.light += float3(0.90, 0.33, 0.04) * s.prm.w * (exp(-low / 1.6) + 0.12 * exp(-low / 9)) *
                       smoothstep(0.1, 0.6, i.L.x / q.hx);
        }
        // Frost creeps in from the edges.
        float edge = min(q.hx - abs(i.L.x), q.hy - abs(i.L.y));
        float f = smoothstep(9, 0, edge + (rime - 0.5) * 16);
        s.color = lerp(s.color, float3(0.30, 0.38, 0.44), f * 0.8);
        s.rough = lerp(s.rough, 0.9, f);
        s.metal *= 1 - f;
        return;
    }
}
