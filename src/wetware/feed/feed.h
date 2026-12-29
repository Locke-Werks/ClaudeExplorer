#pragma once

#include "scene/scene.h"

#include <cstdint>
#include <functional>
#include <memory>

// Reads the sessions and publishes scenes. One thread of its own, which wakes up
// when a file changed or when something on screen runs out, and otherwise sleeps.
// It keeps reading while the picture is paused.
namespace cx::wet {

using ScenePtr = std::shared_ptr<const Scene>;

class Feed {
public:
    // Called on the feed's thread with every new scene.
    using Sink = std::function<void(ScenePtr)>;

    static std::unique_ptr<Feed> start(Sink sink);
    virtual ~Feed() = default;   // stops and joins

    // While nobody can see the picture, things come and go without a trace of
    // when, and nothing that happens will flash or fly later. Any thread.
    virtual void setWatched(bool watched) = 0;

    // Whether any hook log was found, own or Claude Explorer's. Any thread.
    enum class Hooks { Own, ClaudeExplorer, None };
    virtual Hooks hooks() const = 0;
};

} // namespace cx::wet
