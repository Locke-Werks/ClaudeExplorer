#include "scene.h"

namespace cx::wet {

Key keyOf(const std::string& id)
{
    Key h = 1469598103934665603ULL;
    for (const char c : id) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

} // namespace cx::wet
