#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <windows.h>

struct IDXGIAdapter;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;

// The place behind the desktop icons, and the monitors it spans. All that is
// undocumented about it stays in here.
//
// The windows live on a thread of their own that does nothing but handle their
// messages: they are children of Explorer's window, so a thread that is busy
// drawing would hold up Explorer.
namespace cx::wet {

struct Monitor {
    std::wstring id;       // device path, the same after a reconnect
    std::wstring name;     // for the settings window
    HMONITOR     handle = nullptr;
    RECT         bounds{};
    RECT         workArea{};
    float        scale   = 1;   // 1.5 is 150 percent
    bool         primary = false;
    LUID         adapter{};     // the adapter whose output owns it
    bool         hdr      = false;
    float        sdrWhite = 80;   // nits
    double       refresh  = 60;   // times a second that it can show a new frame

    bool operator==(const Monitor& o) const;
};

// Reads them now. Any thread.
std::vector<Monitor> readMonitors();

// The picture on one monitor. All calls on the render thread, except monitor.
//
// Whoever has bound one keeps it until after unbind: letting go of the last one
// frees the swap chain on the thread that does so.
class Surface {
public:
    virtual ~Surface() = default;

    // As it is now. Any thread. The reference stays good, and stays as it was,
    // for as long as the surface lives.
    virtual const Monitor& monitor() const = 0;

    // Makes the swap chain on this device, or makes it again. False when it
    // cannot, also while there is no desktop to attach to; try after `changed`.
    // Without an unbind before it, the old picture stays until the first new
    // frame.
    virtual bool bind(ID3D11Device* device) = 0;
    // Before the device goes. Takes the picture away until the next first frame.
    virtual void unbind() = 0;

    // Signalled when the next frame may be drawn. Wait for it once for each
    // frame, also the first. Null when not bound, or when bind is wanted again
    // because of a new window, size or adapter. The surface owns the handle, and
    // the next bind or unbind closes it.
    virtual HANDLE ready() const = 0;

    // The back buffer, FP16. Null when not bound.
    virtual ID3D11RenderTargetView* target() = 0;

    // Shows the frame, for at least so many refreshes of the display, 4 at most.
    // The window becomes visible after its first one.
    // `Again`: attach or display changed, a complete new frame is wanted.
    enum class Shown { Ok, Again, DeviceLost };
    static constexpr int kMostRefreshes = 4;
    virtual Shown present(int refreshes = 1) = 0;
};

class Desktop {
public:
    struct Events {
        // Surfaces came, went or have to be bound again, or a monitor changed or
        // is new. On the host's thread, which holds up Explorer while it waits:
        // set a flag and return.
        std::function<void()> changed;
    };

    // For tests: a window that stands in for Progman, on a hidden desktop.
    struct Options {
        HWND progman = nullptr;   // null: find the real one
        std::vector<Monitor> monitors;   // empty: the real ones

        // For what changes during a test. They win over the two above.
        std::function<HWND()>                 findProgman;    // on the host's thread
        std::function<std::vector<Monitor>()> readMonitors;   // on a thread of its own
    };

    static std::unique_ptr<Desktop> start(Events events, Options options);
    static std::unique_ptr<Desktop> start(Events events) { return start(std::move(events), Options()); }

    // Takes all windows away and joins the thread. Not from inside `changed`.
    virtual ~Desktop() = default;

    // The monitors as last read, also those without a picture. Any thread.
    virtual std::vector<Monitor> monitors() = 0;

    // Which monitors get a picture. An empty list means none. The surfaces that
    // stay keep their state.
    virtual void show(const std::vector<std::wstring>& monitorIds) = 0;

    // The surfaces as they are now. Shared, so that one that has just gone can
    // still be used safely: its present says Again and does nothing.
    virtual std::vector<std::shared_ptr<Surface>> surfaces() = 0;

    // Removes the picture at once and shows the normal wallpaper. Returns after
    // it is gone. show() brings it back.
    virtual void hideNow() = 0;

    // From a hidden top-level window: "TaskbarCreated" and WM_DISPLAYCHANGE.
    // The host's own check runs once a second while `checking` is on. It is off
    // at the start.
    virtual void explorerRestarted() = 0;
    virtual void displaysChanged()   = 0;
    virtual void setChecking(bool on) = 0;
};

} // namespace cx::wet
