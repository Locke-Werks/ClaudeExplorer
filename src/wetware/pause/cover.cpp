#include "pause/cover.h"

#include <algorithm>
#include <iterator>

namespace cx::wet {
namespace {

bool isEmpty(const RECT& r)
{
    return r.right <= r.left || r.bottom <= r.top;
}

long long areaOf(const RECT& r)
{
    return isEmpty(r) ? 0 : 1LL * (r.right - r.left) * (r.bottom - r.top);
}

// Takes `cut` out of every open rectangle. What is left of each are at most
// four that do not overlap.
void subtract(std::vector<RECT>& open, const RECT& cut)
{
    std::vector<RECT> left;
    left.reserve(open.size() + 4);
    for (const RECT& o : open) {
        const RECT hit{std::max(o.left, cut.left), std::max(o.top, cut.top),
                       std::min(o.right, cut.right), std::min(o.bottom, cut.bottom)};
        if (isEmpty(hit)) {
            left.push_back(o);
            continue;
        }
        const RECT parts[] = {
            {o.left, o.top, o.right, hit.top},
            {o.left, hit.bottom, o.right, o.bottom},
            {o.left, hit.top, hit.left, hit.bottom},
            {hit.right, hit.top, o.right, hit.bottom},
        };
        for (const RECT& part : parts)
            if (!isEmpty(part))
                left.push_back(part);
    }
    open.swap(left);
}

} // namespace

bool countsAsCover(const WindowFacts& w)
{
    return w.visible && !w.minimized && !w.cloaked && !w.own && !w.desktop && !w.shell &&
           !w.clickThrough && !w.toolWindow && !w.translucent && !w.shaped && !w.unreadable;
}

bool isShellClass(std::wstring_view windowClass)
{
    // CoreWindow: Store apps have theirs inside an ApplicationFrameWindow. One
    // that stands alone and is not cloaked is Start, Search or a notification.
    static constexpr std::wstring_view kClasses[] = {
        L"Shell_TrayWnd",
        L"Shell_SecondaryTrayWnd",
        L"NotifyIconOverflowWindow",
        L"TopLevelWindowForOverflowXamlIsland",
        L"XamlExplorerHostIslandWindow",
        L"MultitaskingViewFrame",
        L"TaskSwitcherWnd",
        L"TaskSwitcherOverlayWnd",
        L"TaskListThumbnailWnd",
        L"ForegroundStaging",
        L"ControlCenterWindow",
        L"WindowsDashboard",
        L"Shell_InputSwitchTopLevelWindow",
        L"Shell_LightDismissOverlay",
        L"Windows.UI.Core.CoreWindow",
        L"Xaml_WindowedPopupClass",
        L"EdgeUiInputTopWndClass",
        L"LauncherTipWnd",
    };
    return std::find(std::begin(kClasses), std::end(kClasses), windowClass) != std::end(kClasses);
}

bool isCovered(const std::vector<WindowFacts>& windows, const RECT& workArea)
{
    // `open` is what can be seen. `spots` are the upper left corners where a
    // square one pixel larger than a seam fits into it. Looking at the size of
    // the open rectangles would not do: two windows can cut one gap into slices
    // that are each thin enough.
    std::vector<RECT> open{workArea};
    std::vector<RECT> spots{
        {workArea.left, workArea.top, workArea.right - kSeamPx, workArea.bottom - kSeamPx}};
    if (isEmpty(spots.front()))
        return false;

    for (const WindowFacts& w : windows) {
        if (w.desktop)
            break;
        if (!countsAsCover(w) || isEmpty(w.frame))
            continue;
        subtract(open, w.frame);
        subtract(spots, {w.frame.left - kSeamPx, w.frame.top - kSeamPx, w.frame.right,
                         w.frame.bottom});
        if (open.empty())
            return true;
    }
    if (!spots.empty())
        return false;

    long long visible = 0;
    for (const RECT& o : open)
        visible += areaOf(o);
    return visible * 100 < areaOf(workArea);
}

} // namespace cx::wet
