#pragma once

#include "draw/look.h"

#include <algorithm>
#include <span>
#include <string_view>

// Which look is shown for what the settings say. A name in them may be of a look that a
// later version has or that this one no longer has: then it is the default.
namespace cx::wet {

inline const Look& lookOrDefault(std::span<const Look* const> all, std::string_view id)
{
    const auto it = std::find_if(all.begin(), all.end(), [id](const Look* l) { return id == l->id; });
    return it == all.end() ? *all.front() : **it;
}

// The next one in the menu, for the timed change.
inline const Look& lookAfter(std::span<const Look* const> all, std::string_view id)
{
    const auto it = std::find(all.begin(), all.end(), &lookOrDefault(all, id));
    return it + 1 == all.end() ? *all.front() : **(it + 1);
}

} // namespace cx::wet
