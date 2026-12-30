// The fluid the cells float in: banks of haze with wisps in them and dark lanes between,
// lit from inside by the cells. look_cortex.cpp fills `user`:
//
//   k         k < 14, for cell k, which is light k: its beams, radius of the front that
//             runs outward from it in pixels, strength of that, its width
//   16        cells with beams, panels, unit (1 for a picture 2940 wide)
//   17 + j    panel j on the screen: middle and half size in pixels. They cut the beams.
//   100 + k   the way the front of cell k goes, 0 for all around
#include "common.hlsli"

static const int kCells  = 14;
static const int kInfo   = 16;
static const int kPanels = 17;
static const int kWays   = 100;
static const int kSteps  = 18;

// How much of the way from a to b runs inside a box.
float inside(float2 a, float2 b, float4 box)
{
    float2 d  = b - a;
    d         = abs(d) < 1e-3 ? 1e-3 : d;
    float2 t0 = (box.xy - box.zw - a) / d, t1 = (box.xy + box.zw - a) / d;
    float2 lo = min(t0, t1), hi = max(t0, t1);
    return max(min(min(hi.x, hi.y), 1) - max(max(lo.x, lo.y), 0), 0) * length(d);
}

float ridge(float x)
{
    x = 1 - abs(2 * x - 1);
    return x * x;
}

float bankAt(float3 m) { return n3(m / 860 + float3(0.105, -0.040, 0.05) * time); }

float4 psBackground(Full i) : SV_Target
{
    const float2 p    = (i.uv - 0.5) * view;
    const float  unit = user[kInfo].z;
    const int    cells = min((int)user[kInfo].x, kCells), panels = (int)user[kInfo].y;

    // Beams and the shadows of the panels, once for each cell and on the screen.
    float shade[kCells], beam[kCells], torn[kCells];
    [loop] for (int k = 0; k < cells; k++) {
        float2 v = p - lpos[k].xy;
        float  r = max(length(v), 1);
        float2 u = v / r;
        shade[k] = 1;
        beam[k]  = 0;
        torn[k]  = 0;
        [branch] if (r < lpos[k].z * 3.5) {
            // A front is torn, and may go one way only.
            float2 way = user[kWays + k].xy;
            float  one = dot(way, way) > 0.1
                             ? 0.10 + 2.0 * smoothstep(-0.1, 0.95, dot(u, normalize(way))) : 1;
            if (user[k].z > 0)
                torn[k] = one * (0.12 + 1.5 * smoothstep(0.34, 0.70,
                          n3(float3(u * 3.1 + k * 3.7, r / (260 * unit) - time * 0.5)) * 0.62 +
                          n3(float3(u * 11 + k, r / (90 * unit))) * 0.38));
            float s = 1;
            [loop] for (int j = 0; j < panels; j++)
                s *= 1 - 0.80 * smoothstep(0, 46 * unit, inside(lpos[k].xy, p, user[kPanels + j]));
            shade[k] = s;
            if (user[k].x > 0) {
                // 4.9 degrees in a second, every other one against the clock.
                float w = ((uint)k & 1 ? -0.085 : 0.085) * time + k, c = cos(w), q = sin(w);
                u       = float2(u.x * c - u.y * q, u.x * q + u.y * c);
                float a = n3(float3(u * 2.6 + k * 9.1, time * 0.06));
                float b = n3(float3(u * 8.5 + k * 5.3, time * 0.11 + 7));
                float f = n3(float3(u * 26, time * 0.16 + 3));
                beam[k] = user[k].x * smoothstep(0.42, 0.78, a * 0.55 + b * 0.45) *
                          (0.45 + 0.9 * f) * saturate(r / (90 * unit));
            }
        }
    }

    // The haze is thicker in a front that runs through it.
    float ring = 0;
    for (int e = 0; e < nShocks; e++) {
        float x = (length(p - shockEye[e].xy) - shockRing[e].z) * shockRing[e].w / 1.7;
        ring += shockEye[e].z / unit * 0.13 * exp(-x * x);
    }

    const Ray   ray = eyeRay(i.uv);
    const float dz  = 3000.0 / kSteps, off = jitter(i.pos.xy);
    float3      sum  = 0;
    float       thru = 1;
    [loop] for (int s = 0; s < kSteps; s++) {
        float  z = -1250 + (s + off) * dz;
        float3 q = rayAt(ray, rayTo(ray, z * unit)), m = q / unit * float3(1, 1, 0.24);

        // Three scales, each with a drift of its own.
        float  big  = bankAt(m);
        float  bank = smoothstep(0.42, 0.64, big);
        float3 warp = float3(big, n3(m / 540 + 11 + float3(-0.05, 0.06, 0.05) * time), big * 0.5) * 1.5;
        float  mid  = ridge(n3(m * float3(1, 1.5, 1) / 390 + warp + float3(-0.30, 0.10, 0.09) * time));
        float  fine = ridge(n3(m * float3(1, 1.4, 1) / 128 + warp * 2.4 + float3(-0.55, 0.42, -0.16) * time));
        float  dens = (0.006 + bank * (0.05 + 1.35 * mid * (0.16 + 1.45 * fine)) + 0.16 * mid * fine) *
                     (1 + ring) * density * lerp(1.15, 0.45, saturate(z / 1700 + 0.2));

        float3 l = haze0.rgb + haze1.rgb * mid, to = 0;
        float  most = 0;
        [loop] for (int n = 0; n < nLights; n++) {
            float3 v  = q - lat[n].xyz;
            float  r  = max(lat[n].w, 1), dd = dot(v, v) / (r * r);
            float3 a  = lcol[n].rgb / (1 + 9 * dd + 9 * dd * dd);
            if (n < cells) {
                float x = (sqrt(dd) * r - user[n].y) / max(user[n].w, 1);
                a = shade[n] * (a + lcol[n].rgb * (beam[n] / (1 + 3.2 * dd) +
                                                   user[n].z * torn[n] * exp(-x * x)));
            }
            l += a;
            float w = dot(a, 1);
            if (w > most) {
                most = w;
                to   = -v / unit;
            }
        }
        // The side of a wisp that looks at its light is bright, the other one dark.
        float dl = length(to);
        if (dl > 1) {
            float o = smoothstep(0.34, 0.74, bankAt(m + to / dl * min(dl, 240)));
            l *= 0.35 + 1.25 * exp(-2.3 * o * saturate(dl / 300));
        }
        sum += l * dens * thru * (dz / 260);
        thru *= exp(-dens * dz / 1100);
    }

    // Steady light bends towards a ceiling far below white. When the picture is dimmed
    // after this, the ceiling is for what will be left, or a working cell would lose light.
    float lum = dot(sum, 0.34);
    return float4(sum * (lum / (lum + 0.014)) / (1 + 5.0 * lum * ambient), 1);
}
