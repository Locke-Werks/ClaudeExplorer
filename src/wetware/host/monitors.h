#pragma once

#include "host/desktop.h"

#include <mutex>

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
};

// Reads everything. Takes many milliseconds while displays change, so never on
// the thread that owns the windows.
Displays readDisplays();

// Scale, work area, HDR switch and SDR white level against a reading. None of
// them announces itself to a program without a visible top-level window.
bool stillTrue(const Displays& displays);

// Tells when DXGI's view of the displays has gone stale. Any thread.
class DisplayWatch {
public:
    DisplayWatch();

    // Looks at most once a second and says true once for each change.
    bool changed();

private:
    std::mutex                             mutex_;
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory_;
    ULONGLONG                              looked_ = 0;
};

} // namespace cx::wet
