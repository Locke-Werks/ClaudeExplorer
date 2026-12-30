// 1 painted sheet (uv.x around, uv.y from the middle to the rim), 2 wall, 3 bare wire,
// 4 paper
//
// Paint: prm.x = how far the red has spread from the top, -1 for none to 1 for all,
// prm.y = half the height of the plate, prm.z = seed, prm.w = the plate's middle in y.

// The light comes through a tall window with two bars.
float window(float3 P)
{
    float3 l = sunDir.xyz;
    float2 q = P.xy - l.xy / l.z * P.z;
    q += float2(14 * sin(clock * 0.19), 9 * cos(clock * 0.23));
    q = float2(q.x + q.y * 0.10, q.y);
    float2 h = float2(1290, 900), c = float2(150, 40);
    float2 e = smoothstep(h + 150, h - 150, abs(q - c));
    float  m = 1 - 0.55 * smoothstep(70, 10, abs(q.x - c.x - 330)) - 0.45 * smoothstep(60, 8, abs(q.y - c.y + 250));
    return e.x * e.y * max(m, 0.35);
}

void surface(inout Surf s, In i)
{
    int k = (int)(s.kind + 0.5);
    if (k == 1) {
        float y    = (i.P.y - s.prm.w) / max(s.prm.y, 1);
        float edge = n3(float3(i.P.xy * 0.035, s.prm.z)) * 0.35;
        float red  = s.prm.x < -0.99 ? 0 : smoothstep(0.05, -0.05, y * 0.8 + edge - s.prm.x * 1.3);
        s.color    = lerp(s.color, float3(0.44, 0.008, 0.010), red);
        // Paint put on by hand: long strokes, a little orange peel, thin at the rim.
        float2 q = float2(dot(i.P.xy, float2(0.93, 0.36)), dot(i.P.xy, float2(-0.36, 0.93)));
        float  b = n3(float3(q * float2(0.006, 0.16), s.prm.z * 7));
        float  g = n3(i.P * 0.11);
        s.color *= 0.90 + 0.15 * b + 0.05 * (g - 0.5);
        // Dark paint is matt: the window mirrored in it would take the contrast from its light words.
        float matt = smoothstep(0.25, 0.17, dot(s.color, float3(0.21, 0.72, 0.07)));
        s.rough = saturate(s.rough + 0.10 * (b - 0.5) + 0.30 * matt);
        s.ao    = lerp(1, 0.50, matt);
        float worn = smoothstep(0.984, 0.998, i.uv.y + 0.012 * n3(float3(i.uv.x * 60, 1, s.prm.z)));
        if (i.uv.y <= 1.0001) {
            s.color = lerp(s.color, float3(0.35, 0.34, 0.32), worn * 0.22);
        }
        // Words stand on it: a shadow that falls on a plate stays soft and light.
        float sh = shadowAt(i.P, normalize(i.N), i.pos.xy);
        s.light += s.color * sunColor.rgb * (saturate(dot(s.N, sunDir.xyz)) * (1 - sh) * 0.72 / 3.0);
    } else if (k == 2) {
        float t = fbm(float3(i.P.xy * float2(0.0022, 0.0031), 2));
        float g = n3(i.P * 0.12) * 0.6 + n3(i.P * 0.37) * 0.4;
        s.color *= 0.90 + 0.16 * t + 0.035 * (g - 0.5);
        s.N = bumped(s.N, i.P, g * 0.55 + t * 9, 1);
        // Dark where the icons of the desktop and the stream of calls are. studio[0] is how
        // much lower and further to the left these end than in a picture of 2940 x 1848.
        float left = smoothstep(-1450, 500, i.P.x - studio[0].y);
        float top  = smoothstep(-1050, -420, i.P.y - studio[0].x * 1.2);
        s.color *= lerp(0.15, 1, left) * lerp(0.13, 1, top) * (0.30 + 0.70 * window(i.P));
        s.rough = 0.92;
    } else if (k == 4) {
        float g = n3(i.P * float3(0.5, 0.07, 0.3));
        s.color *= 0.93 + 0.1 * g;
        s.rough = 0.9;
        float sh = shadowAt(i.P, normalize(i.N), i.pos.xy);
        s.light += s.color * sunColor.rgb * (saturate(dot(s.N, sunDir.xyz)) * (1 - sh) * 0.72 / 3.0);
    }
}
