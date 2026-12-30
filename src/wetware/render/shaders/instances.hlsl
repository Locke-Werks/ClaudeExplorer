// All shapes and glyphs. One draw for everything between two bursts of particles.
#include "common.hlsli"

struct Inst {
    float3 o;
    float  type;
    float3 u;
    float  p0;
    float3 v;
    float  p1;
    float4 uv;
    float4 col;
    float4 prm;
};
StructuredBuffer<Inst> inst  : register(t0);
Texture2D              atlas : register(t1);

struct Vary {
    float4                 pos  : SV_Position;
    float2                 uv   : TEXCOORD0;
    float3                 soft : TEXCOORD1;   // half width of a line, dof, blur of text
    nointerpolation float4 col  : COLOR0;
    nointerpolation float4 prm  : TEXCOORD2;
    nointerpolation float3 misc : TEXCOORD3;   // type, p0, p1
};

// isnan and isinf are optimized away without strict IEEE mode, this is not.
bool broken(float4 x) { return any((asuint(x) & 0x7f800000) == 0x7f800000); }

float dofAt(float z) { return min(fog.w * abs(z - fog.y), dofMost); }

Vary vsInst(uint first : FIRST, uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    static const float2 kCorner[6] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};

    Inst   i = inst[first + iid];
    float2 c = kCorner[vid];
    Vary   o = (Vary)0;

    // One bad number would spread over the whole picture through the bloom, and stay
    // in the trails.
    if (broken(float4(i.o, i.type)) || broken(float4(i.u, i.p0)) || broken(float4(i.v, i.p1)) ||
        broken(i.uv) || broken(i.col) || broken(i.prm)) {
        o.pos = float4(2, 2, 2, 1);
        return o;
    }

    int    type  = (int)(i.type + 0.5);
#ifdef WET_SOLID
    bool   above = type == 5 || type >= 10;   // Canvas::overlay
    type -= type >= 10 ? 10 : 0;
#endif
    float  z     = fog.y;     // in the scene, for fog and focus
    float  depth = dist;      // from the eye
    float  hw    = 0;
    float2 s;

    if (type == 5) {
        s    = i.o.xy + i.u.xy * c.x + i.v.xy * c.y;
        o.uv = lerp(i.uv.xy, i.uv.zw, c);
        type = 0;
    } else if (type == 4) {
        float3 a  = toView(i.o + shockPush(i.o)), b = toView(i.u + shockPush(i.u));
        float2 sa = onScreen(a), sb = onScreen(b);
        float  vz = lerp(a.z, b.z, c.x);
        z         = vz + eye.z;
        depth     = dist + vz;

        float2 d = sb - sa;
        d /= max(length(d), 1e-3);
        hw        = max(lerp(i.v.x, i.v.y, c.x) * sizeAt(vz), 0.35 * pixel);
        float ext = (c.y * 2 - 1) * (hw + pixel + dofAt(z));
        s         = lerp(sa, sb, c.x) + float2(-d.y, d.x) * ext;
        o.uv      = float2(c.x, ext);
    } else {
        // Out of focus a shape reaches further out than its quad.
        if (fog.w > 0 && type != 0 && type != 6) {
            float3 mid  = toView(i.o + (i.u + i.v) * 0.5);
            float  more = dofAt(mid.z + eye.z) / sizeAt(mid.z);
            float2 span = max(float2(length(i.u), length(i.v)), 1e-3);
            c           = 0.5 + (c - 0.5) * (1 + 2 * more / span);
        }
        // A letter moves as a whole, so that it stays readable, and one of a name not
        // at all.
        float3 p = i.o + i.u * c.x + i.v * c.y;
        if (type != 0 || i.p1 < 0.5)
            p += shockPush(type == 0 ? i.o + (i.u + i.v) * 0.5 : p);
        p        = toView(p);
        z        = p.z + eye.z;
        depth    = dist + p.z;
        s        = onScreen(p);
        o.uv     = lerp(i.uv.xy, i.uv.zw, c);
    }

    float light = exp(-max(z - fog.y, 0) / fog.x);
    // Things very near the eye thin out instead of covering the picture.
    light *= saturate(depth / (dist * 0.35));

    o.col  = i.col * float4(light, light, light, 1);
    o.prm  = i.prm;
    o.misc = float3(type, i.p0, i.p1);
    o.soft = float3(hw, dofAt(z), clamp(abs(z - fog.y) * fog.z, 0, 4));
#ifdef WET_SOLID
    o.pos  = above ? clipPosAbove(s) : clipPos(s, depth);
#else
    o.pos  = clipPos(s);
#endif
    return o;
}

// How much light a band of half width `h` leaves at distance `x` from its middle, for
// a pixel of size `px`, out of focus by `blur`. Blur spreads the light and keeps its sum.
float band(float x, float h, float px, float blur)
{
    x           = abs(x);
    float sharp = saturate((h - x) / px + 0.5);
    if (blur <= 0)
        return sharp;
    float w    = px + 2 * blur;
    float wide = max(min(x + w * 0.5, h) - max(x - w * 0.5, -h), 0) / w;
    return lerp(sharp, wide, saturate(blur / px));
}

float4 psInst(Vary i) : SV_Target
{
    int    type = (int)(i.misc.x + 0.5);
    float3 rgb  = i.col.rgb;
    float  dof  = i.soft.y;
    float  a    = 0;
    float  hide = i.col.a;

    [branch] if (type == 0) {
        a = atlas.SampleBias(smpText, i.uv, i.soft.z - 0.6).r;
#ifdef WET_SOLID
        // Dark ink on light matter looks thinner than light on dark, since coverage is
        // mixed in linear light.
        if (hide > 0 && dot(rgb, float3(0.21, 0.72, 0.07)) < 0.2 * hide)
            a = 1 - pow(saturate(1 - a), 2.4);
#endif
    } else if (type == 1) {
        float2 p      = i.uv, h = i.prm.xy;
        bool   dashed = i.prm.z <= -1;
        float  radius = dashed ? 0 : i.prm.z;
        float2 q      = abs(p) - h + radius;
        float  d      = length(max(q, 0)) + min(max(q.x, q.y), 0) - radius;
        float  px     = max(max(fwidth(p.x), fwidth(p.y)), 1e-5);
        float  inside = saturate(0.5 - d / (px * (1 + 2 * dof / pixel)));
        float  edge   = band(d + i.prm.w * 0.5, i.prm.w * 0.5, px, dof / pixel * px);

        if (dashed && i.col.a > 0) {
            // The way along the outline from the top left corner, clockwise.
            float2 r     = abs(p) - h;
            float  s     = r.x > r.y ? (p.x > 0 ? 2 * h.x + p.y + h.y : 4 * h.x + 3 * h.y - p.y)
                                     : (p.y < 0 ? p.x + h.x : 3 * h.x + 2 * h.y - p.x);
            float  round_ = 4 * (h.x + h.y);
            float  period = round_ / max(round(round_ / i.col.a), 1);
            float  at     = frac(s / period - (-1 - i.prm.z));
            edge *= saturate(0.5 + (0.25 - abs(at - 0.25)) * period / px) +
                    saturate(0.5 + (0.25 - abs(at - 1.25)) * period / px);
        }

        float shade = lerp(1.6, 0.5, saturate(p.y / h.y * 0.5 + 0.5));
        return float4(min(rgb * (edge + inside * i.misc.z * shade), 1000), inside * i.misc.y);
    } else if (type == 2) {
        float r  = length(i.uv);
        float px = max(fwidth(r), 1e-5);
        a        = band(r - i.prm.x, i.prm.y, px, dof / pixel * px);

        float turn = atan2(i.uv.x, -i.uv.y);   // 0 at the top, clockwise
        float span = i.prm.w - i.prm.z;
        float rel  = turn - i.prm.z;
        rel -= floor(rel / kTau) * kTau;
        float edge = px * (1 + 2 * dof / pixel) / max(r, 0.05);
        if (span < 6.28)
            a *= saturate(0.5 + rel / edge) * saturate(0.5 + (span - rel) / edge);
        if (i.misc.y > 0)
            a *= step(frac(rel / kTau * i.misc.y), i.misc.z);
    } else if (type == 3) {
        // uv reaches past 1 by as much as the quad has grown. Read it back.
        float2 px   = max(fwidth(i.uv), 1e-6);
        float2 grow = 1 + dof / pixel * px;
        a           = pow(saturate(1 - length(i.uv / grow)), i.prm.x) / (grow.x * grow.y);
    } else if (type == 6) {
        a    = lerp(lerp(i.prm.x, i.prm.y, i.uv.x), lerp(i.prm.z, i.prm.w, i.uv.x), i.uv.y);
        return float4(min(rgb * a, 1000), i.misc.y);
    } else {
        a = band(i.uv.y, i.soft.x, pixel, dof) * lerp(i.prm.x, i.prm.y, i.uv.x);
        if (i.prm.z > 0)
            a *= step(frac(i.uv.x * i.prm.z - i.prm.w), 0.5);
    }
    return float4(min(rgb * a, 1000), hide * a);
}
