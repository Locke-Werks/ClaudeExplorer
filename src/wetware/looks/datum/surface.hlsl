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
            // A wide pool of light wanders over the sheet.
            float2 d = (i.L.xy - studio[0].xy) / studio[0].z;
            s.color *= 0.88 + studio[0].w * exp(-dot(d, d));
        }
        // Solids are drawn into 11, 11 and 10 bits, whose steps show as bands in light this
        // even. This spreads each step over the pixels, by less than one step of the screen.
        float3 p = frac(i.pos.xyx * 0.1031);
        p += dot(p, p.yzx + 33.33);
        s.color *= 1 + (frac((p.x + p.y) * p.z) - 0.5) * float3(0.020, 0.020, 0.040);
    }
}
