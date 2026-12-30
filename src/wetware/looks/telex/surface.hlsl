// Kinds: 1 the tape of a session, 2 its roll, 3 steel, 4 a subagent's tape, 5 a message.
//
// Tapes are one flat grid that bend() lays along a line of points. look_telex.cpp pushes
// into `data`, for each point k of a line that starts at `a`:
//   a + 2k      place, and how far along the tape it is
//   a + 2k + 1  the direction across the tape there
// Mat::p of a tape: its numbers below, `a`, how many points, how deep the tear at its end
// goes. Mat::scale: half width.
//
// The numbers of a session's tape, at n:
//   n + 0   part of the running minute, how far the newest hole is through, red, amber
//   n + 1   where the print starts, the length of the tape, how dark the paper is, where
//           the print ends
//   n + 2   the hour on the print: where its oldest and its newest minute end, its height
//           on the tape, the space from minute to minute
//   n + 3   calls of 60 minutes, three in each float, newest first
#define WET_BENDS

static const float kFields = 60;

void bend(inout float3 p, inout float3 n, float2 uv, SolidInst s)
{
    int    a     = (int)(s.prm.y + 0.5);
    int    count = (int)(s.prm.z + 0.5);
    float  at    = uv.x * (count - 1);
    int    k     = clamp((int)(at + 1e-3), 0, count - 2);
    float  t     = saturate(at - k);
    float4 p0 = data[a + 2 * max(k - 1, 0)], p1 = data[a + 2 * k];
    float4 p2 = data[a + 2 * k + 2], p3 = data[a + 2 * min(k + 2, count - 1)];
    // By distance, so that points close together do not make the line swing out.
    float  ds = max(p2.w - p1.w, 1e-3);
    float3 m1 = (p2.xyz - p0.xyz) / max(p2.w - p0.w, 1e-3) * ds;
    float3 m2 = (p3.xyz - p1.xyz) / max(p3.w - p1.w, 1e-3) * ds;
    float  t2 = t * t, t3 = t2 * t;
    float3 c  = p1.xyz * (2 * t3 - 3 * t2 + 1) + m1 * (t3 - 2 * t2 + t) + p2.xyz * (3 * t2 - 2 * t3) + m2 * (t3 - t2);
    float3 d  = p1.xyz * (6 * t2 - 6 * t) + m1 * (3 * t2 - 4 * t + 1) + p2.xyz * (6 * t - 6 * t2) +
                m2 * (3 * t2 - 2 * t);
    d         = normalize(d + float3(1e-5, 0, 0));
    float3 w  = lerp(data[a + 2 * k + 1].xyz, data[a + 2 * k + 3].xyz, t);
    w         = normalize(w - d * dot(w, d));
    p         = c + w * ((uv.y * 2 - 1) * s.scale);
    n         = cross(d, w);
}

float alongTape(float4 prm, float u)
{
    int   a = (int)(prm.y + 0.5), count = (int)(prm.z + 0.5);
    float at = u * (count - 1);
    int   k  = clamp((int)at, 0, count - 2);
    return lerp(data[a + 2 * k].w, data[a + 2 * k + 2].w, saturate(at - k));
}

float callsAt(int tape, int k)
{
    uint  n = (uint)k / 3;
    float v = data[tape + 3 + (n >> 2)][n & 3];
    uint  m = (uint)k - n * 3;
    if (m == 1) v = floor(v / 256);
    if (m == 2) v = floor(v / 65536);
    return fmod(v, 256);
}

// How far p lies outside of the nearest hole, in units; below 0 it is in one. A minute is
// up to three columns of seven, each filled from the middle outwards.
float holes(int tape, float s, float y, float from, float to, float half_)
{
    float pitch = (to - from) / kFields;
    float q     = (s - from) / pitch - data[tape].x + 1;
    if (s < from || q < 0 || q >= kFields)
        return 99;
    int   k = (int)floor(q);
    float n = min(callsAt(tape, k), 21);
    if (n < 0.5)
        return 99;
    float columns = ceil(n / 7);
    float cell    = pitch / 3.35;
    float x       = (frac(q) - 0.5) * pitch / cell + columns * 0.5;
    float col     = floor(x);
    if (col < 0 || col >= columns)
        return 99;
    float step_ = half_ * 2 * 0.88 / 7;
    float r     = round(y / step_);
    if (abs(r) > 3)
        return 99;
    float nth = r == 0 ? 0 : abs(r) * 2 - (r > 0 ? 1 : 0);
    float idx = col * 7 + nth;
    if (idx >= n)
        return 99;
    float radius = min(cell, step_) * 0.37;
    if (k == 0 && idx > n - 1.5)
        radius *= saturate(data[tape].y);
    return length(float2((x - col - 0.5) * cell, y - r * step_)) - radius;
}

// The hour once more on the print, where it can be read: one hole a minute, the larger the
// more calls it had.
float hourHoles(int tape, float s, float y)
{
    float4 h = data[tape + 2];
    if (h.w <= 0 || abs(y - h.z) > h.w)
        return 99;
    float way = h.y > h.x ? 1 : -1;
    float q   = (h.y - s) * way / h.w - data[tape].x + 1;
    if (q < 0 || q >= kFields || (s - h.x) * way < 0 || (h.y - s) * way < 0)
        return 99;
    float n = callsAt(tape, (int)floor(q));
    if (n < 0.5)
        return 99;
    float radius = h.w * (0.17 + 0.27 * sqrt(saturate((n - 1) / 11)));
    return length(float2((frac(q) - 0.5) * h.w, y - h.z)) - radius;
}

// Fibres and a slight cockle. No signs, no ticks.
float3 paperOf(float3 col, float2 p)
{
    float f = n3(float3(p.x * 0.35, p.y * 0.09, 1)) * 0.5 + n3(float3(p.x * 0.08, p.y * 0.42, 4)) * 0.5;
    return col * (0.93 + 0.12 * f) * (0.95 + 0.08 * n3(float3(p * 0.012, 7)));
}

// Light that shines through from the far side.
void through(inout Surf s, float k)
{
    float back = saturate(-dot(s.N, sunDir.xyz));
    s.light += s.color * float3(1.0, 0.72, 0.44) * (back * 0.34 * k);
}

void surface(inout Surf s, In i)
{
    int kind = (int)(s.kind + 0.5);
    if (kind == 1) {
        int    tape  = (int)(s.prm.x + 0.5);
        float4 now   = data[tape];
        float4 form  = data[tape + 1];
        float  half_ = s.scale;
        float2 p     = float2(alongTape(s.prm, i.uv.x), (i.uv.y * 2 - 1) * half_);
        s.color      = paperOf(s.color, p);
        float px     = max(fwidth(p.x), fwidth(p.y));

        // The end is torn.
        float left = form.y - p.x;
        float torn = 10 + 20 * n3(float3(p.y * 0.11, 3, tape)) + 9 * n3(float3(p.y * 0.42, 8, tape));
        float rag  = now.z * s.prm.w * torn;
        clip(left - rag);

        float h = min(holes(tape, p.x, p.y, 24, form.x - 70, half_), hourHoles(tape, p.x, p.y));
        clip(h + px * 0.5);
        // The rim of a hole: a thin dark line that also smooths the step. On the dark paper
        // of an idle tape it is light, or nobody would see the hole.
        float rim = 1 - smoothstep(-0.5, lerp(1.2, 2.0, form.z) * max(px, 0.8), h);
        s.color *= lerp(1, 0.12, rim * (1 - form.z));
        s.light += form.z * (s.color * 0.22 + 0.16 * rim);

        // Near the end of a roll the paper carries a colored edge.
        float edge = smoothstep(half_ * 0.90 - px, half_ * 0.90 + px, abs(p.y));
        s.color    = lerp(s.color, float3(0.95, 0.40, 0.03), edge * now.w);
        s.light   += float3(0.50, 0.19, 0.012) * (edge * now.w * 0.6);

        // Waiting for the user: soaked red from the torn end up to the last words.
        float soak = now.z * smoothstep(-0.62 * half_, 0.55 * half_, p.x - form.w - 40 * n3(float3(p * 0.02, 5)) + 14);
        s.color    = lerp(s.color, float3(0.50, 0.006, 0.004), soak);
        s.light   += float3(0.85, 0.012, 0.006) * (soak * (0.75 + 0.25 * sin(time * 2.618)));

        through(s, (1 - form.z) * (1 - soak));
    } else if (kind == 2) {
        float r = length(i.L.xz);
        // Wound layers on the face, one line for a few of them, gone where a pixel is wider.
        float px = max(fwidth(r), 0.01);
        float w  = 0.5 + 0.5 * sin(r * 1.9 + 0.6 * n3(float3(r * 0.5, 1, 1)));
        float v  = 0.5 + 0.5 * sin(r * 0.43 + 2 * n3(float3(r * 0.11, 2, 5)));
        s.color *= lerp(1, 0.62 + 0.38 * w, saturate(1.2 - px * 0.9)) * (0.82 + 0.18 * v);
        s.color = lerp(s.color, s.color * float3(1.5, 0.72, 0.12), s.prm.x);
    } else if (kind == 4 || kind == 5) {
        s.color = paperOf(s.color, i.uv * float2(900, 40));
        through(s, s.soft);
    }
}
