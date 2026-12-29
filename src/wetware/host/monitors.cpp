#include "host/monitors.h"

#include <algorithm>
#include <cmath>
#include <cwchar>

#include <dwmapi.h>
#include <shellscalingapi.h>

using Microsoft::WRL::ComPtr;

namespace cx::wet {
namespace {

constexpr float  kNominalWhite   = 80;   // nits of scRGB 1.0
constexpr double kNominalRefresh = 60;

// Rectangles and scale are only real numbers for a thread that says it knows
// about DPI, whatever the program's manifest says.
class DpiAware {
public:
    DpiAware() : before_(SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
    {
    }
    ~DpiAware()
    {
        if (before_)
            SetThreadDpiAwarenessContext(before_);
    }

    DpiAware(const DpiAware&)            = delete;
    DpiAware& operator=(const DpiAware&) = delete;

private:
    DPI_AWARENESS_CONTEXT before_;
};

struct Path {
    std::wstring  gdiName;   // \\.\DISPLAY1
    std::wstring  device;
    std::wstring  name;
    DisplayTarget target;
    double        refresh = 0;   // 0 when unknown
};

struct Output {
    HMONITOR monitor = nullptr;
    LUID     adapter{};
    bool     hdr = false;
};

template <typename T>
bool ask(T& question, DISPLAYCONFIG_DEVICE_INFO_TYPE type, LUID adapter, UINT32 id)
{
    question.header.type      = type;
    question.header.size      = sizeof(question);
    question.header.adapterId = adapter;
    question.header.id        = id;
    return DisplayConfigGetDeviceInfo(&question.header) == ERROR_SUCCESS;
}

// A tenth is enough, since the clock of the frames follows the real one, and hides
// the noise of a rate that is measured. Virtual displays can say anything.
double rateOf(UINT32 numerator, UINT32 denominator)
{
    if (denominator == 0)
        return 0;
    const double hertz = std::round(10. * numerator / denominator) / 10;
    return hertz >= 20 && hertz <= 1000 ? hertz : 0;
}

double composedRate()
{
    DWM_TIMING_INFO info{};
    info.cbSize = sizeof(info);
    if (FAILED(DwmGetCompositionTimingInfo(nullptr, &info)))
        return 0;
    return rateOf(info.rateRefresh.uiNumerator, info.rateRefresh.uiDenominator);
}

std::vector<Path> readPaths()
{
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;

    // The sizes can be out of date by the time of the second call.
    LONG result = ERROR_INSUFFICIENT_BUFFER;
    for (int i = 0; i < 5 && result == ERROR_INSUFFICIENT_BUFFER; ++i) {
        UINT32 pathCount = 0, modeCount = 0;
        result = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
        if (result != ERROR_SUCCESS)
            break;
        paths.resize(pathCount);
        modes.resize(modeCount);
        result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount,
                                    modes.data(), nullptr);
        paths.resize(pathCount);
    }
    if (result != ERROR_SUCCESS)
        return {};

    std::vector<Path> out;
    for (const DISPLAYCONFIG_PATH_INFO& p : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
        if (!ask(source, DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, p.sourceInfo.adapterId,
                 p.sourceInfo.id)
            || !ask(target, DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, p.targetInfo.adapterId,
                    p.targetInfo.id))
            continue;

        Path path;
        path.gdiName = source.viewGdiDeviceName;
        path.device  = target.monitorDevicePath;
        path.name    = target.monitorFriendlyDeviceName;
        path.target  = {p.targetInfo.adapterId, p.targetInfo.id, true};
        path.refresh = rateOf(p.targetInfo.refreshRate.Numerator, p.targetInfo.refreshRate.Denominator);
        out.push_back(std::move(path));
    }
    return out;
}

std::vector<Output> readOutputs()
{
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return {};

    std::vector<Output>   out;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf()) == S_OK; ++a) {
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)))
            continue;

        ComPtr<IDXGIOutput> output;
        for (UINT o = 0; adapter->EnumOutputs(o, output.ReleaseAndGetAddressOf()) == S_OK; ++o) {
            DXGI_OUTPUT_DESC1    od{};
            ComPtr<IDXGIOutput6> output6;
            if (FAILED(output.As(&output6)) || FAILED(output6->GetDesc1(&od)))
                continue;
            out.push_back({od.Monitor, desc.AdapterLuid,
                           od.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020});
        }
    }
    return out;
}

float whiteOf(const DisplayTarget& target)
{
    DISPLAYCONFIG_SDR_WHITE_LEVEL level{};
    if (!target.known
        || !ask(level, DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL, target.adapter, target.id)
        || level.SDRWhiteLevel == 0)
        return kNominalWhite;
    return static_cast<float>(level.SDRWhiteLevel) * kNominalWhite / 1000;
}

float scaleOf(HMONITOR monitor)
{
    UINT x = 0, y = 0;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y)) || x == 0)
        return 1;
    return static_cast<float>(x) / USER_DEFAULT_SCREEN_DPI;
}

BOOL CALLBACK collect(HMONITOR monitor, HDC, LPRECT, LPARAM out)
{
    reinterpret_cast<std::vector<HMONITOR>*>(out)->push_back(monitor);
    return TRUE;
}

} // namespace

bool Monitor::operator==(const Monitor& o) const
{
    return id == o.id && name == o.name && handle == o.handle && EqualRect(&bounds, &o.bounds)
        && EqualRect(&workArea, &o.workArea) && scale == o.scale && primary == o.primary
        && adapter.HighPart == o.adapter.HighPart && adapter.LowPart == o.adapter.LowPart
        && hdr == o.hdr && sdrWhite == o.sdrWhite && refresh == o.refresh;
}

Displays readDisplays()
{
    const DpiAware aware;

    std::vector<HMONITOR> handles;
    EnumDisplayMonitors(nullptr, nullptr, collect, reinterpret_cast<LPARAM>(&handles));
    const std::vector<Path>   paths   = readPaths();
    const std::vector<Output> outputs = readOutputs();

    Displays out;
    out.composed = composedRate();
    for (HMONITOR handle : handles) {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(handle, &info)) {
            out.complete = false;
            continue;
        }
        // What Windows makes up while no display is connected.
        if (std::wcscmp(info.szDevice, L"WinDisc") == 0)
            continue;

        Monitor m;
        m.handle   = handle;
        m.bounds   = info.rcMonitor;
        m.workArea = info.rcWork;
        m.primary  = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
        m.scale    = scaleOf(handle);

        const auto output = std::find_if(outputs.begin(), outputs.end(),
                                         [&](const Output& o) { return o.monitor == handle; });
        if (output != outputs.end()) {
            m.adapter = output->adapter;
            m.hdr     = output->hdr;
        } else {
            out.complete = false;
        }

        DisplayTarget target;
        const auto    path = std::find_if(paths.begin(), paths.end(), [&](const Path& p) {
            return p.gdiName == info.szDevice;
        });
        if (path != paths.end()) {
            m.id   = path->device;
            m.name = path->name;
            target = path->target;
        }
        // Frames reach a monitor at its own rate or at that of the primary one,
        // depending on how Windows shows them. Taking the lower one is safe: too
        // high a guess would leave out frames that could have been shown.
        const double own = path != paths.end() ? path->refresh : 0;
        if (own > 0 && out.composed > 0)
            m.refresh = std::min(own, out.composed);
        else if (own > 0 || out.composed > 0)
            m.refresh = std::max(own, out.composed);
        else
            m.refresh = kNominalRefresh;
        const bool taken = std::any_of(out.monitors.begin(), out.monitors.end(),
                                       [&](const Monitor& other) { return other.id == m.id; });
        if (m.id.empty() || taken) {
            m.id         = info.szDevice;
            out.complete = false;
        }
        if (m.name.empty()) {
            const std::wstring device = info.szDevice;
            m.name = device.starts_with(L"\\\\.\\") ? device.substr(4) : device;
        }
        // In SDR 1.0 is white, whatever level is kept for the HDR mode.
        m.sdrWhite = m.hdr ? whiteOf(target) : kNominalWhite;

        out.monitors.push_back(std::move(m));
        out.targets.push_back(target);
    }

    // The primary one first. The two lists have to stay in step.
    for (std::size_t i = 1; i < out.monitors.size(); ++i) {
        if (out.monitors[i].primary) {
            std::swap(out.monitors[0], out.monitors[i]);
            std::swap(out.targets[0], out.targets[i]);
            break;
        }
    }
    return out;
}

std::vector<Monitor> readMonitors()
{
    return readDisplays().monitors;
}

bool stillTrue(const Displays& displays)
{
    // More than the noise of a rate that is measured.
    if (std::fabs(composedRate() - displays.composed) > .5)
        return false;

    const DpiAware aware;
    for (std::size_t i = 0; i < displays.monitors.size(); ++i) {
        const Monitor& m = displays.monitors[i];

        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(m.handle, &info) || !EqualRect(&info.rcMonitor, &m.bounds)
            || !EqualRect(&info.rcWork, &m.workArea) || scaleOf(m.handle) != m.scale)
            return false;
        if (m.hdr && whiteOf(displays.targets[i]) != m.sdrWhite)
            return false;
    }
    return true;
}

DisplayWatch::DisplayWatch()
{
    CreateDXGIFactory1(IID_PPV_ARGS(&factory_));
}

bool DisplayWatch::changed()
{
    if (factory_ && factory_->IsCurrent())
        return false;
    // A factory never becomes current again.
    const bool had = factory_ != nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory_.ReleaseAndGetAddressOf()))))
        factory_.Reset();
    return had;
}

} // namespace cx::wet
