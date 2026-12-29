#pragma once

#include "pause/cover_watch.h"
#include "pause/pause.h"
#include "pause/system_state.h"

#include <functional>
#include <memory>

// Where a PauseWatch gets what it knows. PauseWatch::start fills in the real
// ones, tests bring their own.
namespace cx::wet {

struct PauseSources {
    CoverWatch::Clock            clock;
    CoverWatch::Windows          windows;
    std::function<SystemState()> system;   // read once, after the registrations
    // Events of this program's own windows. Only tests want them.
    bool ownEvents = false;
};

std::unique_ptr<PauseWatch> startPauseWatch(HWND                                          window,
                                            std::function<void(const PauseWatch::State&)> changed,
                                            PauseSources                                  sources);

} // namespace cx::wet
