// Deep water, and the translucent flesh of every bell. The fine lines of the
// animals are shapes that look_abyss.cpp draws on top.
//
// The first lights are the animals: lpos is the middle of the rim and its radius,
// lcol.rgb the glow. The others only light the water. flesh() in look_abyss.cpp fills
// `user`:
//
//   0       bells, how much the water holds its breath for a message
//   1+3k    a bell: its lean, how far it is contracted, how far red has come from the
//           rim, how far its color has come back from the crown
//   2+3k      what struck it: place in radii from the middle of the rim, age, power
//   3+3k      light of a message that fills it, share that has come apart, how far it
//             is closed, a number of its own below 1 plus 128 times what its light has
//             above 1, where the rest of the picture is dimmed. lcol has that already.
#include "common.hlsli"

// The dome curls in below its widest place, to 105 degrees. The same numbers are in
// struct Bell.
static const float kCurl    = 1.8326;
static const float kCosCurl = -0.2588;
static const float kSqueeze = 0.30;

// Colors of a thin film, for the sheen towards the edge of a bell.
float3 film(float t) { return 0.5 + 0.5 * cos(kTau * (t + float3(0.02, 0.36, 0.55))); }

// q is in heights of the picture from its middle, down is 0 at the surface and 1 at
// the lower edge.
float3 water(float2 q, float down, out float body)
{
    // Slow currents.
    float n  = fbm(float3(q.x * 1.6 - time * 0.045, q.y * 2.4 - time * 0.016, time * 0.040));
    float n2 = n3(float3(q.x * 4.5 - time * 0.15 + n * 2.0, q.y * 4.5 - time * 0.04 + n * 2.0, time * 0.09));
    body     = smoothstep(0.25, 0.80, n) * (0.70 + 0.60 * n2);

    float3 c = lerp(float3(0.0022, 0.0100, 0.0210), float3(0.0004, 0.0012, 0.0042),
                    smoothstep(0.0, 0.85, down)) * (0.35 + 0.95 * body);
    c += haze0.rgb * body * n2;

    // Light from far above: shafts that fan out, and the shimmer of the surface
    // moves through them.
    float2 s     = q - float2(0.24, -1.25);
    float  a     = atan2(s.x, s.y);
    // They turn by 3 to 4 degrees a second, the narrow ones against the wide ones.
    float  beams = n3(float3((a - time * 0.055) * 15.0, time * 0.10, 2.0)) * 0.65 +
                  n3(float3((a + time * 0.065) * 41.0, time * 0.16, 7.0)) * 0.35;
    float shaftLight = pow(saturate(beams * 1.55 - 0.42), 2.2) * exp(-down * 2.3) *
                       exp(-a * a * 2.0);
    c += haze1.rgb * shaftLight * (0.6 + 0.8 * n2) * (1 - 0.35 * user[0].y);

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
                   float2(-time * (0.10 + 0.12 * l), -time * (0.030 + 0.020 * l));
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
    float2 flat = (i.uv - 0.5) * view;
    float2 p    = shockSourceFlat(flat, 1);
    // A front pushes the haze further than the things in it.
    q += (p - flat) * (3.5 / view.y);
    float  down = max(q.y + 0.5, -0.025);

    float  body;
    float3 c = water(q, down, body);

    int bells = (int)user[0].x;
    for (int k = 0; k < nLights; k++) {
        float  R  = max(lpos[k].z, 1);
        float2 d  = (p - lpos[k].xy) / R;
        float  r2 = dot(d, d);
        if (r2 > 60)
            continue;
        float3 col = lcol[k].rgb;
        bool   bell = k < bells;
        float4 pose = bell ? user[1 + 3 * k] : 0, hit = bell ? user[2 + 3 * k] : 0;
        float4 own  = bell ? user[3 + 3 * k] : 0;

        // The water around the animal takes its light.
        float  bright = max(col.r, max(col.g, col.b));
        float3 alarm  = float3(1, 0.06, 0.05) * bright;
        float  tinted = saturate(pose.z - 0.4) * (1 - saturate(pose.w - 0.6));
        float  after  = hit.w * exp(-hit.z * 2.6);
        c += lerp(col, alarm, tinted) * (1 + 0.8 * after) * (0.055 * body + 0.010) / (1 + r2 * 1.1) *
             saturate(1 - r2 / 60);
        if (!bell || r2 > 4)
            continue;

        float  lean = pose.x, con = pose.y;
        float2 up = float2(sin(lean), -cos(lean)), side = float2(cos(lean), sin(lean));
        float  h = dot(d, side), v = dot(d, up);

        // The outline, as in Bell::ring.
        float tall = 1.02 * (1 + 0.22 * con), rim = 1 - kSqueeze * con;
        float hh   = v / tall;
        float th   = acos(clamp(lerp(kCosCurl, 1, saturate(hh)), -1, 1));
        float sn   = th / kCurl;
        float rad  = pow(max(sin(th), 1e-4), 0.9) * (1 - kSqueeze * con * sn * sn);
        float nx   = h / max(rad, 1e-3);
        float lip  = -0.20 * sqrt(saturate(1 - h * h / (rim * rim)));
        float in_  = smoothstep(1.03, 0.95, abs(nx)) * smoothstep(1.02, 0.97, hh) *
                    smoothstep(lip - 0.02, lip + 0.02, v);
        // One that comes or goes covers as little as it shines, dimmed or not.
        float lit = 1 + floor(own.w) / 128;
        in_ *= saturate(bright / lit * 12);
        // Holes eat into one that comes apart.
        float holes = n3(float3(h * 6, v * 6, frac(own.w) * 40));
        in_ *= smoothstep(own.y * 1.25 - 0.22, own.y * 1.25, holes + 0.001);
        if (in_ <= 0)
            continue;

        // Red from the rim upward, its own color back from the crown downward.
        float isRed = saturate((pose.z - (1 - sn)) / 0.18) * (1 - saturate((pose.w - sn) / 0.18));
        col         = lerp(col, alarm, isRed);

        float edge = saturate(abs(nx)), cap = smoothstep(0.45, 1.0, hh);
        float fr   = saturate(max(1 - sqrt(saturate(1 - edge * edge)), cap * cap * 0.75));
        // Red stays red: no other colors play over it.
        float  red = smoothstep(3.5, 9, col.r / max(col.g, 1e-4));
        float  lum = dot(col, 0.3333);
        float3 ir  = lerp(film(fr * 0.95 + h * 0.22 + v * 0.30 + time * 0.02) * lum * 1.5, col,
                         0.40 + 0.60 * red);
        float  tex = 0.75 + 0.5 * n3(float3(h * 5, v * 7 - time * 0.12, k * 3.7));
        float3 m   = col * 0.055 * tex + ir * (0.55 * pow(fr, 1.6) + 0.06);

        // What lights up in the flesh: canals along the ribs and rings of muscle.
        float  turn   = asin(clamp(nx, -1, 1));
        float  canal  = pow(abs(sin(turn * 13)), 7);
        float  muscle = 0.5 + 0.5 * cos(sn * 38);
        float  grain  = (0.12 + 0.75 * canal + 0.35 * muscle * muscle) * tex;
        float3 pure   = col / max(bright, 1e-3) * lit;
        // The blow runs on from where it struck.
        float reach = length(float2(h, v) - hit.xy);
        float ring  = (reach - 3.4 * hit.z) / 0.42;
        m += pure * grain * hit.w *
             (0.60 * exp(-ring * ring - 1.9 * hit.z) + 0.35 * exp(-hit.z * 5 - reach * 1.2));
        // The light of a message rises in it like water, and one that is closed glows.
        float level = smoothstep(own.x * 1.25, own.x * 1.25 - 0.30, hh + 0.05 * sin(h * 9 + time * 7));
        m += pure * grain * (0.50 * own.x * level + 0.42 * saturate(own.z));

        // Light pooled under the crown.
        float2 o = float2(h * 1.25, v - 0.50);
        m += col * 0.42 * exp(-dot(o, o) * 9.0);
        // The open underside is darker than the dome.
        m *= lerp(0.55, 1, smoothstep(lip, 0.10, v));
        c = c * (1 - 0.55 * in_) + m * in_;
    }
    return float4(c, 1);
}
