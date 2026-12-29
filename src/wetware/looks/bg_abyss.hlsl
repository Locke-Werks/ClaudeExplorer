// Deep water, and the translucent flesh of every bell. The fine lines of the
// animals are shapes that look_abyss.cpp draws on top.
//
// A light is one animal: lpos is the middle of its rim and its radius, lcol.rgb
// its glow, and lcol.a holds how it leans and how far it is contracted, packed by
// packed() in look_abyss.cpp.
#include "common.hlsli"

// The dome curls in below its widest place, to 105 degrees. The same numbers are in
// struct Bell.
static const float kCurl    = 1.8326;
static const float kCosCurl = -0.2588;

// Colors of a thin film, for the sheen towards the edge of a bell.
float3 film(float t) { return 0.5 + 0.5 * cos(kTau * (t + float3(0.02, 0.36, 0.55))); }

// q is in heights of the picture from its middle, down is 0 at the surface and 1 at
// the lower edge.
float3 water(float2 q, float down, out float body)
{
    // Slow currents.
    float n  = fbm(float3(q.x * 1.6 + time * 0.010, q.y * 2.4 - time * 0.006, time * 0.022));
    float n2 = n3(float3(q * 4.5 + n * 2.0, time * 0.05));
    body     = smoothstep(0.25, 0.80, n);

    float3 c = lerp(float3(0.0022, 0.0100, 0.0210), float3(0.0004, 0.0012, 0.0042),
                    smoothstep(0.0, 0.85, down)) * (0.35 + 0.95 * body);
    c += haze0.rgb * body * n2;

    // Light from far above: shafts that fan out, and the shimmer of the surface
    // moves through them.
    float2 s     = q - float2(0.24, -1.25);
    float  a     = atan2(s.x, s.y);
    float  beams = n3(float3(a * 15.0, time * 0.05, 2.0)) * 0.65 +
                  n3(float3(a * 41.0, time * 0.09, 7.0)) * 0.35;
    float shaftLight = pow(saturate(beams * 1.55 - 0.42), 2.2) * exp(-down * 2.3) *
                       exp(-a * a * 2.0);
    c += haze1.rgb * shaftLight * (0.6 + 0.8 * n2);

    // The surface from below, foreshortened, only in the top strip.
    float  depth = down + 0.045;
    float2 k     = float2((q.x - 0.24) / depth * 0.55, 1.1 / depth);
    k += 0.5 * n3(float3(k * 0.7, time * 0.1));
    float w0 = abs(n3(float3(k, time * 0.22)) - 0.5);
    float w1 = abs(n3(float3(k * 1.7 + 5.0, time * 0.27)) - 0.5);
    c += haze1.rgb * 1.3 *
         (pow(saturate(1 - w0 * 3.4), 6) + 0.6 * pow(saturate(1 - w1 * 3.4), 6)) *
         exp(-down * 16.0);

    // Plankton: wide, dim discs out of focus. Never sharp, so never a bead.
    [unroll] for (int l = 0; l < 2; l++) {
        float2 g  = q * (l == 0 ? 3.1 : 5.3) +
                   float2(sin(time * 0.05 + l) * 0.25, -time * (0.012 + 0.008 * l));
        float2 id = floor(g), f = frac(g);
        float  r0 = h3(float3(id, 11 + l)), r1 = h3(float3(id, 23 + l)), r2 = h3(float3(id, 37 + l));
        float  d  = length(f - (0.32 + 0.36 * float2(r1, r2)));
        float  R  = 0.07 + 0.11 * r0;
        c += float3(0.0035, 0.0100, 0.0125) * step(0.55, r0) * smoothstep(R, R * 0.25, d) * 0.5;
    }
    return c;
}

float4 psBackground(Full i) : SV_Target
{
    // The water lies far behind the animals, so it moves with the camera as far
    // things do. At rest this is the place on the screen.
    float  back = 1.2 * view.y;
    Ray    r    = eyeRay(i.uv);
    float2 q    = rayAt(r, rayTo(r, back)).xy * (dist / (dist + back)) / view.y;
    float  down = max(q.y + 0.5, -0.025);

    float  body;
    float3 c = water(q, down, body);

    float2 p = shockSourceFlat((i.uv - 0.5) * view, 1);
    for (int k = 0; k < nLights; k++) {
        float  R  = max(lpos[k].z, 1);
        float2 d  = (p - lpos[k].xy) / R;
        float  r2 = dot(d, d);
        if (r2 > 60)
            continue;
        float3 col = lcol[k].rgb;

        // The water around the animal takes its light.
        c += col * (0.050 * body + 0.012) / (1 + r2 * 1.1) * saturate(1 - r2 / 60);
        if (r2 > 4)
            continue;

        float  pack = lcol[k].a;
        float  lean = (floor(pack) - 2000) / 8000, con = frac(pack) / 0.9;
        float2 up = float2(sin(lean), -cos(lean)), side = float2(cos(lean), sin(lean));
        float  h = dot(d, side), v = dot(d, up);

        // The outline, as in Bell::ring.
        float tall = 1.02 * (1 + 0.22 * con), rim = 1 - 0.22 * con;
        float hh   = v / tall;
        float th   = acos(clamp(lerp(kCosCurl, 1, saturate(hh)), -1, 1));
        float sn   = th / kCurl;
        float rad  = pow(max(sin(th), 1e-4), 0.9) * (1 - 0.22 * con * sn * sn);
        float nx   = h / max(rad, 1e-3);
        float lip  = -0.20 * sqrt(saturate(1 - h * h / (rim * rim)));
        float in_  = smoothstep(1.03, 0.95, abs(nx)) * smoothstep(1.02, 0.97, hh) *
                    smoothstep(lip - 0.02, lip + 0.02, v);
        // One that comes or goes covers as little as it shines.
        in_ *= saturate(max(col.r, max(col.g, col.b)) * 12);
        if (in_ <= 0)
            continue;

        float edge = saturate(abs(nx)), cap = smoothstep(0.45, 1.0, hh);
        float fr   = saturate(max(1 - sqrt(saturate(1 - edge * edge)), cap * cap * 0.75));
        // Red stays red: no other colors play over it.
        float  red = smoothstep(3.5, 9, col.r / max(col.g, 1e-4));
        float  lum = dot(col, 0.3333);
        float3 ir  = lerp(film(fr * 0.95 + h * 0.22 + v * 0.30 + time * 0.02) * lum * 1.5, col,
                         0.40 + 0.60 * red);
        float  tex = 0.75 + 0.5 * n3(float3(h * 5, v * 7 - time * 0.12, k * 3.7));
        float3 m   = col * 0.055 * tex + ir * (0.55 * pow(fr, 1.6) + 0.06);

        // Light pooled under the crown.
        float2 o = float2(h * 1.25, v - 0.50);
        m += col * 0.42 * exp(-dot(o, o) * 9.0);
        // The open underside is darker than the dome.
        m *= lerp(0.55, 1, smoothstep(lip, 0.10, v));
        c = c * (1 - 0.55 * in_) + m * in_;
    }
    return float4(c, 1);
}
