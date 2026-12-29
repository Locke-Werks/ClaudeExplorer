#include "host/surface.h"

#include <algorithm>

using Microsoft::WRL::ComPtr;

namespace cx::wet {
namespace {

// One on screen, one finished in reserve, one to draw into. With two the card has
// to wait in each frame until the display lets go of the other one, and a single
// late frame is seen. A wallpaper has no use for the lower latency.
constexpr UINT kBuffers = 3;
constexpr UINT kQueued  = kBuffers - 1;

bool isDeviceLost(HRESULT hr)
{
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET
        || hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

SIZE sizeOf(const Monitor& m)
{
    return {m.bounds.right - m.bounds.left, m.bounds.bottom - m.bounds.top};
}

} // namespace

DesktopSurface::DesktopSurface(Monitor monitor, Events events) : events_(std::move(events))
{
    monitors_.push_back(std::move(monitor));
}

DesktopSurface::~DesktopSurface() = default;

void DesktopSurface::setMonitor(const Monitor& monitor)
{
    const std::lock_guard lock(mutex_);
    const Monitor&        before = monitors_.back();
    if (monitor == before)
        return;

    const SIZE was = sizeOf(before), is = sizeOf(monitor);
    if (was.cx != is.cx || was.cy != is.cy || before.adapter.HighPart != monitor.adapter.HighPart
        || before.adapter.LowPart != monitor.adapter.LowPart)
        ++version_;
    monitors_.push_back(monitor);
}

void DesktopSurface::setWindow(HWND window)
{
    const std::lock_guard lock(mutex_);
    window_ = window;
    ++version_;
}

const Monitor& DesktopSurface::monitor() const
{
    const std::lock_guard lock(mutex_);
    return monitors_.back();
}

DesktopSurface::Place DesktopSurface::place() const
{
    const std::lock_guard lock(mutex_);
    return {window_, sizeOf(monitors_.back()), version_};
}

HANDLE DesktopSurface::ready() const
{
    return chain_ && place().version == bound_ ? ready_.Get() : nullptr;
}

bool DesktopSurface::bind(ID3D11Device* device)
{
    const Place now = place();
    if (!device || !now.window || now.size.cx <= 0 || now.size.cy <= 0) {
        dropChain();
        return false;
    }

    // Only the reference in here goes. The visual keeps the old chain on screen
    // until the new one has a frame.
    dropChain();
    if (!makeChain(device, now.size) || !makeComposition(now.window)) {
        dropChain();
        return false;
    }
    bound_ = now.version;
    return true;
}

bool DesktopSurface::makeChain(ID3D11Device* device, SIZE size)
{
    ComPtr<IDXGIDevice>   dxgi;
    ComPtr<IDXGIAdapter>  adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter))
        || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))
        return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width            = static_cast<UINT>(size.cx);
    desc.Height           = static_cast<UINT>(size.cy);
    desc.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount      = kBuffers;
    desc.Scaling          = DXGI_SCALING_STRETCH;   // the only one for composition
    desc.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode        = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags            = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    ComPtr<IDXGISwapChain1> chain;
    if (FAILED(factory->CreateSwapChainForComposition(device, &desc, nullptr, &chain))
        || FAILED(chain.As(&chain_)))
        return false;

    constexpr DXGI_COLOR_SPACE_TYPE scRgb = DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;

    UINT support = 0;
    if (FAILED(chain_->CheckColorSpaceSupport(scRgb, &support))
        || !(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)
        || FAILED(chain_->SetColorSpace1(scRgb))
        || FAILED(chain_->SetMaximumFrameLatency(kQueued)))
        return false;

    ready_.Attach(chain_->GetFrameLatencyWaitableObject());
    if (!ready_.IsValid())
        return false;

    // In Direct3D 11 buffer 0 is always the one to draw into, so one view lasts.
    ComPtr<ID3D11Texture2D> buffer;
    return SUCCEEDED(chain_->GetBuffer(0, IID_PPV_ARGS(&buffer)))
        && SUCCEEDED(device->CreateRenderTargetView(buffer.Get(), nullptr, &view_));
}

bool DesktopSurface::makeComposition(HWND window)
{
    if (composed_ == window && visual_)
        return true;
    dropComposition();

    // Without a rendering device, so that it outlives the loss of one.
    if (FAILED(DCompositionCreateDevice2(nullptr, IID_PPV_ARGS(&composition_)))
        || FAILED(composition_->CreateTargetForHwnd(window, TRUE, &root_))
        || FAILED(composition_->CreateVisual(&visual_)) || FAILED(root_->SetRoot(visual_.Get()))) {
        dropComposition();
        return false;
    }
    composed_ = window;
    return true;
}

bool DesktopSurface::showChain()
{
    return SUCCEEDED(visual_->SetContent(chain_.Get())) && SUCCEEDED(composition_->Commit());
}

Surface::Shown DesktopSurface::present(int refreshes)
{
    // Present succeeds even when the window is long gone, so ask.
    if (!chain_ || place().version != bound_ || !IsWindow(composed_))
        return Shown::Again;

    const HRESULT hr = chain_->Present(static_cast<UINT>(std::clamp(refreshes, 1, kMostRefreshes)), 0);
    if (isDeviceLost(hr))
        return Shown::DeviceLost;
    if (FAILED(hr)) {
        dropChain();
        return Shown::Again;
    }

    if (!shown_) {
        if (!showChain()) {
            dropChain();
            dropComposition();
            return Shown::Again;
        }
        shown_ = true;
        events_.firstFrame(composed_);
    }
    return Shown::Ok;
}

void DesktopSurface::unbind()
{
    ComPtr<ID3D11Device>        device;
    ComPtr<ID3D11DeviceContext> context;
    if (chain_ && SUCCEEDED(chain_->GetDevice(IID_PPV_ARGS(&device))))
        device->GetImmediateContext(&context);

    const HWND window = composed_;
    dropComposition();
    dropChain();
    if (window)
        events_.emptied(window);

    // Direct3D frees a swap chain's memory only when the commands that used it
    // are gone.
    if (context) {
        context->OMSetRenderTargets(0, nullptr, nullptr);
        context->Flush();
    }
}

void DesktopSurface::dropChain()
{
    view_.Reset();
    ready_.Close();
    chain_.Reset();
    bound_ = 0;
    shown_ = false;
}

void DesktopSurface::dropComposition()
{
    if (root_ && composition_) {
        root_->SetRoot(nullptr);
        composition_->Commit();
    }
    visual_.Reset();
    root_.Reset();
    composition_.Reset();
    composed_ = nullptr;
}

} // namespace cx::wet
