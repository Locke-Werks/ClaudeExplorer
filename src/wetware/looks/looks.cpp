#include "looks/looks.h"

namespace cx::wet {

std::span<const Look* const> looks()
{
    static const Look* const all[] = {&kCortex};
    return all;
}

const Look* findLook(std::string_view id)
{
    for (const Look* l : looks())
        if (id == l->id)
            return l;
    return nullptr;
}

} // namespace cx::wet
