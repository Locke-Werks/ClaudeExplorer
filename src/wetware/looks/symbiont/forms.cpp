#include "looks/symbiont/parts.h"

namespace cx::wet::symbiont {

MeshPtr nodeForm(Solids& s, NodeKind kind, bool fine)
{
    const std::uint64_t key = 0x5371u + static_cast<std::uint64_t>(kind) * 2 + (fine ? 1 : 0);
    return s.keep(key, 1, [&](Form& f) {
        f.lathe({}, Axes{}, fine ? 24 : 10, fine ? 16 : 6, [](float v) { return std::sin(v * kTau / 2); },
                [](float v) { return -std::cos(v * kTau / 2); });
    });
}

Col nodeHue(NodeKind) { return {.4f, 1, .7f, 1}; }

Mat nodeMat(NodeKind kind, const NodeLook& l)
{
    Mat m;
    m.color = nodeHue(kind) * .4f;
    m.rough = .35f;
    m.kind  = static_cast<float>(Skin::Node);
    m.p[0]  = l.glow;
    m.p[1]  = l.scar;
    m.p[2]  = l.open;
    m.p[3]  = l.seed;
    return m;
}

} // namespace cx::wet::symbiont
