#pragma once

#include "host/desktop.h"

#include <dxgi1_6.h>
#include <wrl/client.h>

namespace cx::wet {

// What a reading needs to find out cheaply whether it is still true.
struct DisplayTarget {
    LUID   adapter{};
    UINT32 id    = 0;
    bool   known = false;
};

struct Displays {
    std::vector<Monitor>       monitors;
    std::vector<DisplayTarget> targets;   // one for each monitor
    // False while Windows is between two states, where a monitor has no device
    // path yet. Its id is then a makeshift one.
    bool complete = true;
    // The rate at which Windows puts the desktop together, 0 when unknown.
    double composed = 0;
};

// Reads everything. Takes many milliseconds while displays change, so never on
// the thread that owns the windows.
Displays readDisplays();

// Scale, work area, refresh rate and SDR white level against a reading. None of
// them announces itself to a program without a visible top-level window.
bool stillTrue(const Displays& displays);

// Tells when DXGI's view of the displays has gone stale, as after the HDR switch.
// Not on the render thread: a new factory takes longer than a frame.
class DisplayWatch {
public:
    DisplayWatch();

    // True once for each change.
    bool changed();

private:
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory_;
};

} // namespace cx::wet
