#include "looks/symbiont/parts.h"

#include <cmath>

namespace cx::wet::symbiont {

void tissue(Frame& f, Solids& s, std::span<const Vec4> organs, std::span<const Vec4> buds)
{
    const auto  first = 3.f;
    const Vec4  head[3] = {
        {static_cast<float>(organs.size()) / kOrganStride, static_cast<float>(buds.size()) / kBudStride, first,
          first + static_cast<float>(organs.size())},
        {f.W / 2, f.H / 2, static_cast<float>(std::fmod(f.t, 1024.0)), 0},
        {LayoutTask::kStreamH, f.quiet, 0, 0}};
    s.push(head);
    s.push(organs);
    s.push(buds);
}

} // namespace cx::wet::symbiont
