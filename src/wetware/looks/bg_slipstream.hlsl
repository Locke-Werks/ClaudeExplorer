// The wall of the tunnel and the fog in it. The wall is an octagon that runs along z
// without an end, so each pixel is met with it and moves with the camera like the
// lanes do. The tunnel bends, by the same rule as Tunnel::bend in look_slipstream.cpp.
//
//   user[0]    half width and half height of the mouth in pixels, height of the stream
//              at the top as a part of the picture, how much the air holds its breath
//   user[1]    the bend: where the far end goes, and the sway halfway, in pixels
//   user[2]    1 for a picture 2940 wide, number of fronts, number of bolts, what the
//              light of a front is multiplied by, 1 unless the background is dimmed
//   user[3+i]  a front on the wall: its angle, its depth as -log(s), how far it has
//              come, its strength
//   user[7+i]  a bolt: its place in the scene, how hard it twists the air
#include "common.hlsli"

float sq(float x) { return x * x; }

// How far out a point is: 1 on the wall. x by the straight faces, y by the slanted ones.
float2 outward(float2 v, float2 mouth)
{
    v = abs(v) / mouth;
    return float2(max(v.x, v.y), (v.x + v.y) / 1.5);
}

// The point of a ray at a depth, seen from the bent middle of the tunnel there.
float3 inTunnel(Ray r, float s)
{
    float  z = dist / s - dist, u = 1 - min(s, 1);
    float3 q = r.o + r.d * ((z - r.o.z) / max(r.d.z, 1e-3));
    q.xy -= u * u * (user[1].xy + 2.5 * s * user[1].zw) / s;
    return q;
}

float scaleOf(float3 q) { return max(dist / max(dist + q.z, 1), 1e-4); }

float2 rotated(float2 v, float a)
{
    float s, c;
    sincos(a, s, c);
    return float2(v.x * c - v.y * s, v.x * s + v.y * c);
}

float4 psBackground(Full i) : SV_Target
{
    float2 mouth = max(user[0].xy, 1);
    float2 p     = (i.uv - 0.5) * view;

    // A bolt drags the air around it.
    float2 seen = p;
    for (int b = 0; b < (int)user[2].z; b++) {
        float4 u = user[7 + b];
        float2 v = p - onScreen(toView(u.xyz));
        seen += rotated(v, u.w * exp(-dot(v, v) / sq(230 * user[2].x))) - v;
    }

    // The bend at a depth needs the depth. The bend is small against the mouth, so each
    // round at least halves what is missing, down to the far end.
    Ray   r = eyeRay(seen / view + 0.5);
    float s = 0.5;
    [unroll] for (int n = 0; n < 9; n++) {
        float2 far_ = outward(inTunnel(r, s).xy, mouth);
        s = clamp(s * max(far_.x, far_.y), 0.004, 8);
    }
    float3 q      = inTunnel(r, s);
    float2 face   = outward(q.xy, mouth);
    float  corner = smoothstep(-0.004, 0.004, face.y - face.x);
    q = shockSource(q);
    s = scaleOf(q);

    // 1 at the mouth, 0 at the far end. The logarithm is even in what one sees.
    float  lz  = log(s);
    float2 dir = normalize(q.xy / mouth);

    // Fronts run on along the wall and push the fog ahead of them.
    float front = 0;
    if (user[2].y > 0) {
        float turn = atan2(dir.y, dir.x);
        for (int k = 0; k < (int)user[2].y; k++) {
            float4 w = user[3 + k];
            float  a = abs(frac((turn - w.x) / kTau + 0.5) - 0.5) * kTau;
            float  d = length(float2(a * 1.1, -lz - w.y)) - w.z;
            front += w.w * (exp(-sq(d / 0.24)) + (d < 0 ? 0.25 * exp(d * 2.2) : 0));
        }
    }
    lz += 0.16 * front;

    // Everything is torn from the viewer into the depth, near and far shreds at speeds
    // of their own. The layers turn against each other.
    float  t    = time * drift;
    float2 one  = rotated(dir, t * 0.055), two = rotated(dir, -t * 0.040);
    float  haze = 0.62 * n3(float3(one * 3.1, lz * 1.3 + t * 0.30)) +
                 0.38 * n3(float3(two * 8.0, lz * 2.1 + t * 0.75));
    float shred = n3(float3(two * 5.5 + 3, lz * 2.6 + t * 1.9 + 1.5 * haze));
    float lane_ = n3(float3(one * 34.0, lz * 0.9 + t * 1.3));
    float rush  = n3(float3(two * 71.0, lz * 0.8 + t * 2.6 + 5));
    lane_       = pow(saturate(lane_ * 1.25 - 0.25), 5);
    rush        = pow(saturate(rush * 1.3 - 0.3), 7);
    shred       = pow(saturate(shred * 1.35 - 0.35), 2) * smoothstep(0.35, 0.65, haze);
    float deep  = exp(-s * 2.6), calm = 1 - 0.30 * user[0].w;

    const float3 kViolet = float3(0.105, 0.022, 0.36), kPlum = float3(0.16, 0.018, 0.17);

    float3 c = lerp(kViolet, kPlum, smoothstep(0.35, 0.7, haze)) *
               ((smoothstep(0.25, 0.85, haze) * 0.75 + 0.95 * shred) * (0.05 + 0.95 * deep) * 0.44);
    c += kViolet * ((lane_ + 0.9 * rush) * (0.18 + 0.82 * deep) * smoothstep(0.03, 0.2, s) * 0.55);
    // Apart, so that nothing is rounded another way when it is not dimmed.
    float3 more = (c * calm * 2.6 + float3(0.12, 0.04, 0.26) * (0.04 + 0.5 * shred + 0.5 * lane_)) *
                  (front * (user[2].w - 1));
    c *= calm * (1 + 2.6 * front);
    c += float3(0.12, 0.04, 0.26) * (front * (0.04 + 0.5 * shred + 0.5 * lane_));
    c += more;
    // The slanted faces catch a little less light.
    c *= 1 - 0.38 * corner;
    c += float3(0.20, 0.05, 0.62) * (exp(-s * 9.0) * 0.55);

    for (int j = 0; j < nLights; j++) {
        float2 d  = p - lpos[j].xy;
        float  r2 = dot(d, d) / max(lpos[j].z * lpos[j].z, 1);
        c += lcol[j].rgb * ((0.3 + haze + 0.7 * shred) / (1 + r2 * 3.5));
    }

    // Dark behind the stream, so that it can be read.
    c *= 1 - 0.75 * (1 - smoothstep(0.68, 0.86, i.uv.x)) *
                 (1 - smoothstep(user[0].z * 0.8, user[0].z * 1.35, i.uv.y));
    return float4(c, 1);
}
