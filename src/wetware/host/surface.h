#pragma once

#include "host/desktop.h"
#include "host/mailbox.h"

#include <deque>
#include <mutex>

#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

namespace cx::wet {

// A swap chain in a window that another thread owns and may take away at any
// time.
//
// The two threads share only which window and which monitor, behind a lock that
// is never held across a call to Windows. The host never waits for the render
// thread: a window can go while a frame is on its way to it, and Present does
// not mind.
class DesktopSurface final : public Surface {
public:
    // Called on the render thread, and must not wait for the host.
    struct Events {
        std::function<void(HWND)> firstFrame;   // the window may be shown
        std::function<void(HWND)> emptied;      // the window has no picture now
        std::function<void()>     presented;
    };

    DesktopSurface(Monitor monitor, Events events);
    ~DesktopSurface() override;

    DesktopSurface(const DesktopSurface&)            = delete;
    DesktopSurface& operator=(const DesktopSurface&) = delete;

    // The host's thread.
    void setMonitor(const Monitor& monitor);
    void setWindow(HWND window);   // null while there is none

    // The render thread.
    const Monitor&          monitor() const override;
    bool                    bind(ID3D11Device* device) override;
    void                    unbind() override;
    HANDLE                  ready() const override;
    ID3D11RenderTargetView* target() override { return view_.Get(); }
    Shown                   present() override;

private:
    struct Place {
        HWND          window = nullptr;
        SIZE          size{};
        std::uint64_t version = 0;
    };

    Place place() const;
    bool  makeChain(ID3D11Device* device, SIZE size);
    bool  makeComposition(HWND window);
    bool  showChain();
    void  dropChain();
    void  dropComposition();

    const Events events_;

    mutable std::mutex mutex_;
    // Every state it was ever in, so that a reference from monitor() stays good.
    // It changes a few times a day.
    std::deque<Monitor> monitors_;
    HWND                window_  = nullptr;
    std::uint64_t       version_ = 1;   // goes up when bind is needed again

    // From here on the render thread only.
    Microsoft::WRL::ComPtr<IDXGISwapChain3>        chain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> view_;
    Handle                                         ready_;
    std::uint64_t                                  bound_ = 0;   // the version bind saw
    bool                                           shown_ = false;

    Microsoft::WRL::ComPtr<IDCompositionDesktopDevice> composition_;
    Microsoft::WRL::ComPtr<IDCompositionTarget>        root_;
    Microsoft::WRL::ComPtr<IDCompositionVisual2>       visual_;
    HWND                                               composed_ = nullptr;
};

} // namespace cx::wet
