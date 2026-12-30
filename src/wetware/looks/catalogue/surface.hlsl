// Kinds: 1 polished wood, 2 paper, 3 brass, 4 the front of the cabinet, 5 painted card.

float3 walnut(float along, float across, float depth, float seed, out float fine)
{
    float bend  = fbm2(float3(along * 0.0020, across * 0.007 + seed * 13, seed * 31)) * 6;
    float rings = 0.5 + 0.5 * sin((across * 0.040 + depth * 0.03 + bend) * 4.2);
    fine        = fbm(float3(along * 0.006, across * 0.14, depth * 0.14 + seed * 57));
    float pores = smoothstep(0.60, 0.80, n3(float3(along * 0.035, across * 0.75, depth * 0.75 + seed * 5)));
    float3 c    = lerp(float3(0.040, 0.026, 0.019), float3(0.142, 0.092, 0.058), rings * 0.42 + fine * 0.60);
    return c * (1 - 0.45 * pores);
}

// How much of the lamp reaches the cabinet behind the stream of calls. The stream stands
// still on the screen while the camera swings, so this does too.
float besideStream(float2 px)
{
    float  high = studio[0].z;   // of the stream, in pixels
    float2 far  = max(float2(px.x - 0.60 * view.x, px.y - 0.92 * high) / float2(0.50 * view.x, 1.35 * high), 0);
    return lerp(0.30, 1, smoothstep(0, 1, length(far)));
}

void surface(inout Surf s, In i)
{
    int k = (int)(s.kind + 0.5);
    [branch] if (k == 1 || k == 4) {
        float  fine;
        float3 q = k == 4 ? i.P : i.L;
        // The grain runs along x, along y where prm.y is 1, along z where it is 2.
        float3 a = s.prm.y > 1.5 ? q.zyx : s.prm.y > 0.5 ? q.yxz : q;
        float3 c = walnut(a.x, a.y, a.z, s.prm.x, fine);
        s.N      = bumped(s.N, i.P, fine * 1.6, 0.5);
        s.color  = c * (0.55 + 0.9 * s.color.r);
        s.rough  = 0.30 + 0.22 * fine;
        if (k == 4) {
            // The lamp does not reach the top and the left of the room.
            float2 v = i.P.xy + studio[0].xy;
            s.color *= 0.16 + 0.84 * smoothstep(0, 900, v.x) * smoothstep(0, 800, v.y);
            s.rough = lerp(0.75, s.rough, smoothstep(300, 1100, v.y));
        }
    } else if (k == 2 || k == 5) {
        float n = fbm(float3(i.L.xy * 0.055, s.prm.z * 91)), f = n3(float3(i.L.xy * float2(0.9, 0.35), s.prm.z * 17));
        s.color *= 0.93 + 0.11 * n + 0.03 * f;
        // Worn and a little darker at the rim, so that one card stands off from the next.
        float2 d = s.prm.xy - abs(i.L.xy);
        float  e = min(d.x, d.y);
        s.color *= lerp(k == 5 ? 0.72 : 0.60, 1, smoothstep(0, 5 * s.scale, e));
        if (abs(i.L.z) < 0.7 * s.scale && s.prm.w > 0)
            s.color *= 0.8;
        s.N = bumped(s.N, i.P, n * 1.5, 0.25);
    } else if (k == 3) {
        float g = n3(float3(i.L.x * 0.05, i.L.y * 1.6, i.L.z * 1.6)), t = fbm(i.L * 0.05 + s.prm.x * 40);
        s.color = lerp(s.color, float3(0.24, 0.155, 0.07), smoothstep(0.45, 0.8, t) * 0.7);
        s.rough = 0.22 + 0.14 * g + 0.25 * smoothstep(0.5, 0.8, t);
    }
    // Wood and brass of the cabinet itself, not of the open drawers.
    [branch] if (k != 2 && k != 5 && s.prm.w > 0.5) {
        float on = besideStream(i.pos.xy);
        // As a dark metal it has no gloss either: joints and edges go down with the rest.
        s.color *= on;
        s.metal = lerp(1, s.metal, on);
        s.rough = lerp(1, s.rough, on);
        s.ao *= on;
    }
}
