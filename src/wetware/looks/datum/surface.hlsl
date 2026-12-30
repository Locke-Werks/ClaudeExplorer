// kind 1: a plate, 2: the sheet, 3: a line of dashes, `scale` units from one to the next.
void surface(inout Surf s, In i)
{
    if (s.kind > 2.5) {
        // Dashes that would be finer than the pixels become an even line.
        float at   = abs(frac(i.L.x / s.scale) - 0.5) * 2;
        float soft = pixelSize(i) * 2 / s.scale;
        s.color *= lerp(0.55, 1.9, lerp(smoothstep(0.5 - soft, 0.5 + soft, at), 0.5, saturate(soft * 2 - 0.6)));
    } else if (s.kind > 0.5) {
        // Bead-blasted metal: a very fine grain that only the light shows.
        float  fine = saturate(1.6 - pixelSize(i) * 0.9);
        float  g    = lerp(0.5, n3(i.L * 0.9), fine) * 0.6 + n3(i.L * 0.31) * 0.4;
        s.color *= 0.965 + 0.07 * g;
        s.rough = saturate(s.rough + 0.10 * (g - 0.5));
        if (s.kind > 1.5) {
            // The sheet was milled in passes: arcs of a wide cutter, which only show where
            // the light falls.
            float2 d    = (i.L.xy - studio[0].xy) / studio[0].z;
            float  pool = exp(-dot(d, d));
            float  y    = frac(i.L.y / 310) - 0.5;
            float  arcs = sin((i.L.x + sqrt(1.2 - y * y * 4) * 170) * (6.28318 / 15));
            s.color *= 0.88 + studio[0].w * pool;
            s.color *= 1 + 0.032 * arcs * (0.25 + pool) * saturate(2 - pixelSize(i) * 0.5);
        }
    }
}
