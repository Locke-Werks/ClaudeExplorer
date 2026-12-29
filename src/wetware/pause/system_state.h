#pragma once

#include <windows.h>

namespace cx::wet {

// Whether anybody can see this session at all.
struct SystemState {
    bool locked    = false;
    bool connected = true;   // false after a switch to another user
    bool displayOn = true;   // dimmed counts as on
    bool suspended = false;

    bool visible() const { return !locked && connected && displayOn && !suspended; }

    // Takes in WM_WTSSESSION_CHANGE and WM_POWERBROADCAST. True when the
    // message was about one of the above, whether or not it changed.
    bool take(UINT msg, WPARAM wp, LPARAM lp);
};

// Reads lock and connection now. What Windows does not say counts as visible.
void readSession(SystemState& state);

// Reads whether the display is on, now. Waits for the answer, a moment at most.
void readDisplay(SystemState& state);

} // namespace cx::wet
