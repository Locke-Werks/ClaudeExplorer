// The background of a look without its own: drifting haze with depth, lit by the
// sessions that are really there. Where there is no haze it is black.
#include "common.hlsli"

static const int kSteps = 16;

Full vsFull(uint v : SV_VertexID)
{
    Full o;
    o.uv  = float2((v << 1) & 2, v & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

// x is how thick it is, y how much of the second color is in it.
float2 hazeAt(float3 p)
{
    float  t = time * drift;
    float3 w = p / view.y * float3(2.8, 2.8, 1.3) + float3(t * 0.012, -t * 0.005, t * 0.018);
    // Folded once by itself, for wisps instead of blobs.
    float fold = n3(w * 1.3 + 3.1);
    float n    = fbm2(w + 1.5 * fold);
    float fine = fbm2(w * 3.4 + float3(0, t * 0.02, 9));
    float d    = smoothstep(0.40, 0.80, n) * (0.25 + 1.5 * fine);
    return float2(d, smoothstep(0.45, 0.85, fine));
}

float4 psHaze(Full i) : SV_Target
{
    Ray   r    = eyeRay(i.uv);
    float near = rayTo(r, -0.45 * view.y);
    float far  = rayTo(r, 1.50 * view.y);
    float dt   = (far - near) / kSteps;
    float off  = jitter(i.pos.xy);

    float3 c     = 0;
    float  trans = 1;
    for (int s = 0; s < kSteps; s++) {
        float  t0 = near + s * dt;
        float2 h  = hazeAt(shockSource(rayAt(r, t0 + off * dt)));
        float  d  = h.x * density;

        float3 own = (haze0.rgb + haze1.rgb * h.y) * (2.2 / kSteps);
        c += trans * d * (own + 1.5 * lightsAlong(r, t0, t0 + dt));
        trans *= exp(-d * dt / (1.6 * view.y));
    }
    return float4(min(c, 1000), 1);
}
