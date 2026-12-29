#pragma once

#include "scene/scene.h"

// The one way to make words. Included by the scene builder, the core and the
// tests' scenes, never by a look: tests/wetware/test_looks_sources checks that.
namespace cx::wet {

struct TextMaker {
    static Text make(std::string s) { return Text(std::move(s)); }
};

} // namespace cx::wet
