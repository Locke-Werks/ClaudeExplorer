#include "host/desktop.h"

#include "host/display_reader.h"
#include "host/mailbox.h"
#include "host/surface.h"

#include <algorithm>
#include <exception>
#include <future>
#include <thread>

namespace cx::wet {
namespace {

constexpr wchar_t kClass[] = L"WetwareSurface";

// Undocumented: asks Progman to put the wallpaper into a WorkerW of its own, so
// that something fits between it and the icons.
constexpr UINT kSplitDesktop = 0x052C;

constexpr ULONGLONG kCheckMs = 1000;

// Explorer takes from half a second to many seconds to come back.
constexpr ULONGLONG kRetryFirstMs = 250;
constexpr ULONGLONG kRetryMostMs  = 8000;

constexpr ULONGLONG kNever = ~0ull;

// Where the pictures go: into Progman, right under the icons.
//
//     Progman
//         SHELLDLL_DefView   the icons
//         our windows
//         WorkerW            the normal wallpaper
struct Spot {
    HWND progman = nullptr;
    HWND icons   = nullptr;
};

struct Entry {
    std::shared_ptr<DesktopSurface> surface;
    HWND                            window = nullptr;
};

HWND iconsIn(HWND progman)
{
    return progman ? FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr) : nullptr;
}

HWND wallpaperIn(HWND progman)
{
    return progman ? FindWindowExW(progman, nullptr, L"WorkerW", nullptr) : nullptr;
}

class DesktopHost final : public Desktop {
public:
    DesktopHost(Events events, Options options);
    ~DesktopHost() override;

    bool start();

    std::vector<Monitor>                  monitors() override;
    void                                  show(const std::vector<std::wstring>& ids) override;
    std::vector<std::shared_ptr<Surface>> surfaces() override;
    void                                  hideNow() override;
    void                                  explorerRestarted() override;
    void                                  displaysChanged() override;
    void                                  setChecking(bool on) override;

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT msg, WPARAM wp, LPARAM lp);

    // From here on the host's thread only.
    void run();
    void runJobs();
    void runTimers();
    DWORD untilNextTimer() const;
    void tellIfChanged();

    void  update();
    void  takeDown();
    void  setMonitors(std::vector<Monitor> monitors);
    void  publish();
    Entry makeEntry(const Monitor& monitor);

    HWND findProgman() const;
    Spot findSpot();
    void attach();
    bool createWindow(Entry& entry, const Spot& spot);
    void removeWindow(Entry& entry);
    void retryLater();

    void check();
    bool inOrder(HWND icons) const;
    void place(const Entry& entry) const;
    void reveal(HWND window);
    void conceal(HWND window);
    void windowDied(HWND window);

    const Events  events_;
    const Options options_;

    const std::shared_ptr<Mailbox>      mail_  = std::make_shared<Mailbox>();
    const std::shared_ptr<DisplayWatch> watch_ = std::make_shared<DisplayWatch>();
    std::unique_ptr<DisplayReader>      reader_;
    std::thread                         thread_;

    std::mutex                            mutex_;   // the three below
    std::vector<std::wstring>             wanted_;
    std::vector<std::shared_ptr<Surface>> published_;
    std::vector<Monitor>                  publishedMonitors_;

    std::vector<Entry>   entries_;
    std::vector<Monitor> monitors_;
    HWND                 asked_    = nullptr;   // the Progman that got kSplitDesktop
    bool                 quit_     = false;
    bool                 changed_  = false;
    bool                 checking_ = false;
    ULONGLONG            checkAt_  = kNever;
    ULONGLONG            retryAt_  = kNever;
    ULONGLONG            retryMs_  = kRetryFirstMs;
};

DesktopHost::DesktopHost(Events events, Options options)
    : events_(std::move(events)), options_(std::move(options))
{
}

DesktopHost::~DesktopHost()
{
    // The reader first: it posts to the mailbox, and must not outlive the rest.
    if (thread_.joinable()) {
        mail_->post([this] { quit_ = true; });
        thread_.join();
    }
    reader_.reset();
}

bool DesktopHost::start()
{
    if (!mail_->valid())
        return false;

    WNDCLASSW wc{};
    wc.lpfnWndProc   = windowProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClass;
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    DisplayReader::Read read = options_.readMonitors;
    if (!read && !options_.monitors.empty())
        read = [fixed = options_.monitors] { return fixed; };

    reader_ = std::make_unique<DisplayReader>(
        std::move(read), [mail = mail_, this](std::vector<Monitor> monitors) {
            mail->post([this, monitors = std::move(monitors)] { setMonitors(monitors); });
        });
    monitors_          = reader_->first();
    publishedMonitors_ = monitors_;

    thread_ = std::thread([this] { run(); });
    reader_->start();
    return true;
}

// ---- any thread ----

std::vector<Monitor> DesktopHost::monitors()
{
    const std::lock_guard lock(mutex_);
    return publishedMonitors_;
}

std::vector<std::shared_ptr<Surface>> DesktopHost::surfaces()
{
    const std::lock_guard lock(mutex_);
    return published_;
}

void DesktopHost::show(const std::vector<std::wstring>& ids)
{
    {
        const std::lock_guard lock(mutex_);
        wanted_ = ids;
    }
    mail_->post([this] { update(); });
}

void DesktopHost::hideNow()
{
    {
        const std::lock_guard lock(mutex_);
        wanted_.clear();
    }
    if (std::this_thread::get_id() == thread_.get_id()) {
        takeDown();
        return;
    }

    // A dropped job breaks its promise, which ends the wait as well.
    auto              done = std::make_shared<std::promise<void>>();
    std::future<void> gone = done->get_future();
    mail_->post([this, done = std::move(done)] {
        takeDown();
        done->set_value();
    });
    gone.wait();
}

void DesktopHost::explorerRestarted()
{
    mail_->post([this] {
        retryAt_ = kNever;
        retryMs_ = kRetryFirstMs;
        check();
    });
}

void DesktopHost::displaysChanged()
{
    reader_->request();
}

void DesktopHost::setChecking(bool on)
{
    mail_->post([this, on] {
        if (checking_ == on)
            return;
        checking_ = on;
        // At once, because anything may have happened in the meantime.
        checkAt_ = on ? GetTickCount64() : kNever;
    });
}

// ---- the thread ----

void DesktopHost::run()
{
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    while (!quit_) {
        const HANDLE event = mail_->event();
        MsgWaitForMultipleObjectsEx(1, &event, untilNextTimer(), QS_ALLINPUT, MWMO_INPUTAVAILABLE);

        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&msg);
        runJobs();
        runTimers();
        tellIfChanged();
    }
    takeDown();
    mail_->close();
}

void DesktopHost::runJobs()
{
    for (const Mailbox::Job& job : mail_->take()) {
        try {
            job();
        } catch (const std::exception&) {
            // Out of memory. The next check puts right what is missing.
            retryLater();
        }
    }
}

void DesktopHost::runTimers()
{
    const ULONGLONG now = GetTickCount64();
    if (now >= checkAt_) {
        checkAt_ = now + kCheckMs;
        check();
        reader_->compare();
    }
    if (now >= retryAt_) {
        retryAt_ = kNever;
        attach();
    }
}

DWORD DesktopHost::untilNextTimer() const
{
    const ULONGLONG next = std::min(checkAt_, retryAt_);
    if (next == kNever)
        return INFINITE;
    const ULONGLONG now = GetTickCount64();
    return next <= now ? 0 : static_cast<DWORD>(next - now);
}

void DesktopHost::tellIfChanged()
{
    if (!std::exchange(changed_, false) || !events_.changed)
        return;
    try {
        events_.changed();
    } catch (const std::exception&) {
        // Not the host's to handle, and no reason to lose the windows.
    }
}

// ---- which monitors ----

void DesktopHost::setMonitors(std::vector<Monitor> monitors)
{
    if (monitors == monitors_)
        return;
    monitors_ = std::move(monitors);
    changed_  = true;
    update();
}

Entry DesktopHost::makeEntry(const Monitor& monitor)
{
    // The render thread may call these after the host has ended. The mailbox
    // outlives it, and a closed one drops the job with its pointer.
    DesktopSurface::Events events;
    events.firstFrame = [mail = mail_, this](HWND window) {
        mail->post([this, window] { reveal(window); });
    };
    events.emptied = [mail = mail_, this](HWND window) {
        mail->post([this, window] { conceal(window); });
    };
    events.presented = [mail = mail_, watch = watch_, this] {
        if (watch->changed())
            mail->post([this] { reader_->request(); });
    };
    return {std::make_shared<DesktopSurface>(monitor, std::move(events)), nullptr};
}

// Brings the windows in line with the monitors and the list from show.
void DesktopHost::update()
{
    std::vector<std::wstring> wanted;
    {
        const std::lock_guard lock(mutex_);
        wanted = wanted_;
    }

    std::vector<Entry> next;
    for (const Monitor& monitor : monitors_) {
        if (std::find(wanted.begin(), wanted.end(), monitor.id) == wanted.end())
            continue;
        const auto known = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) {
            return e.surface && e.surface->monitor().id == monitor.id;
        });
        if (known == entries_.end()) {
            next.push_back(makeEntry(monitor));
            changed_ = true;
            continue;
        }
        known->surface->setMonitor(monitor);
        place(*known);
        next.push_back(std::move(*known));
        *known = {};
    }
    std::swap(entries_, next);

    for (Entry& gone : next) {
        if (!gone.surface)
            continue;
        removeWindow(gone);
        changed_ = true;
    }
    publish();
    attach();
}

void DesktopHost::publish()
{
    std::vector<std::shared_ptr<Surface>> surfaces;
    for (const Entry& e : entries_)
        surfaces.push_back(e.surface);

    const std::lock_guard lock(mutex_);
    published_         = std::move(surfaces);
    publishedMonitors_ = monitors_;
}

void DesktopHost::takeDown()
{
    // All out of sight before the slower work of destroying them.
    for (const Entry& e : entries_) {
        if (e.window)
            ShowWindow(e.window, SW_HIDE);
    }
    for (Entry& e : entries_)
        removeWindow(e);

    changed_ = changed_ || !entries_.empty();
    entries_.clear();
    retryAt_ = kNever;
    publish();
}

// ---- attaching ----

HWND DesktopHost::findProgman() const
{
    HWND progman = nullptr;
    if (options_.findProgman)
        progman = options_.findProgman();
    else if (options_.progman)
        progman = options_.progman;
    else
        progman = FindWindowW(L"Progman", nullptr);
    return IsWindow(progman) ? progman : nullptr;
}

Spot DesktopHost::findSpot()
{
    const HWND progman = findProgman();
    if (!progman)
        return {};

    if ((!iconsIn(progman) || !wallpaperIn(progman)) && asked_ != progman) {
        // Once for each Explorer. It has nothing more to give after that, and a
        // desktop without a wallpaper layer still has the place under the icons.
        asked_ = progman;
        DWORD_PTR ignored = 0;
        SendMessageTimeoutW(progman, kSplitDesktop, 0xD, 0x1, SMTO_ABORTIFHUNG, 1000, &ignored);
        if (!wallpaperIn(progman))
            return {};
    }
    const HWND icons = iconsIn(progman);
    return icons ? Spot{progman, icons} : Spot{};
}

void DesktopHost::attach()
{
    const auto missing = [](const Entry& e) { return !e.window; };
    if (std::none_of(entries_.begin(), entries_.end(), missing)) {
        retryAt_ = kNever;
        retryMs_ = kRetryFirstMs;
        return;
    }

    const Spot spot = findSpot();
    bool       all  = spot.progman != nullptr;
    if (all) {
        for (Entry& e : entries_) {
            if (e.window)
                continue;
            if (createWindow(e, spot))
                changed_ = true;
            else
                all = false;
        }
    }
    if (all) {
        retryAt_ = kNever;
        retryMs_ = kRetryFirstMs;
    } else {
        retryLater();
    }
}

void DesktopHost::retryLater()
{
    retryAt_ = GetTickCount64() + retryMs_;
    retryMs_ = std::min(retryMs_ * 2, kRetryMostMs);
}

bool DesktopHost::createWindow(Entry& entry, const Spot& spot)
{
    // No redirection bitmap: Progman has none either, and an older style window
    // in there is never composed. Disabled and transparent, so that nothing of
    // the user's input ends here.
    entry.window = CreateWindowExW(
        WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE | WS_EX_NOPARENTNOTIFY | WS_EX_TRANSPARENT
            | WS_EX_NOINHERITLAYOUT,
        kClass, L"", WS_CHILD | WS_DISABLED | WS_CLIPSIBLINGS | WS_CLIPCHILDREN, 0, 0, 0, 0,
        spot.progman, nullptr, GetModuleHandleW(nullptr), this);
    if (!entry.window)
        return false;

    SetWindowPos(entry.window, spot.icons, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    place(entry);
    entry.surface->setWindow(entry.window);
    return true;
}

void DesktopHost::removeWindow(Entry& entry)
{
    entry.surface->setWindow(nullptr);
    // Forgotten first, so that its end is not taken for Explorer's.
    const HWND window = std::exchange(entry.window, nullptr);
    if (window && IsWindow(window)) {
        ShowWindow(window, SW_HIDE);
        DestroyWindow(window);
    }
}

// The monitor's place, in the client coordinates of Progman. That starts at the
// top left of all monitors, which is negative when one is left of the primary.
void DesktopHost::place(const Entry& entry) const
{
    const HWND parent = entry.window ? GetAncestor(entry.window, GA_PARENT) : nullptr;
    if (!parent)
        return;

    RECT is{};
    RECT to = entry.surface->monitor().bounds;
    if (GetWindowRect(entry.window, &is) && EqualRect(&is, &to))
        return;

    MapWindowPoints(HWND_DESKTOP, parent, reinterpret_cast<POINT*>(&to), 2);
    SetWindowPos(entry.window, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// ---- looking after them ----

void DesktopHost::check()
{
    const HWND progman = findProgman();
    for (Entry& e : entries_) {
        if (!e.window)
            continue;
        if (progman && IsWindow(e.window) && GetAncestor(e.window, GA_PARENT) == progman) {
            place(e);
            continue;
        }
        removeWindow(e);
        changed_ = true;
    }

    // No icon view happens for a moment while Explorer rebuilds the desktop.
    // The windows are still in the right parent then, so they stay.
    const HWND icons = iconsIn(progman);
    if (icons && !inOrder(icons)) {
        for (const Entry& e : entries_) {
            if (e.window)
                SetWindowPos(e.window, icons, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }
    // A try that is already planned keeps its longer and longer waits.
    if (retryAt_ == kNever)
        attach();
}

// Whether nothing visible stands between the icons and our windows.
bool DesktopHost::inOrder(HWND icons) const
{
    auto left = std::count_if(entries_.begin(), entries_.end(),
                              [](const Entry& e) { return e.window != nullptr; });

    // The order can change while this walks through it, so not without end.
    HWND h = icons;
    for (int i = 0; left > 0 && i < 100; ++i) {
        h = GetWindow(h, GW_HWNDNEXT);
        if (!h)
            return false;
        const bool ours = std::any_of(entries_.begin(), entries_.end(),
                                      [h](const Entry& e) { return e.window == h; });
        if (ours)
            --left;
        else if (IsWindowVisible(h))
            return false;
    }
    return left == 0;
}

void DesktopHost::reveal(HWND window)
{
    for (const Entry& e : entries_) {
        if (e.window != window)
            continue;
        const HWND icons = iconsIn(GetAncestor(window, GA_PARENT));
        SetWindowPos(window, icons, 0, 0, 0, 0,
                     SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER
                         | (icons ? 0u : SWP_NOZORDER));
    }
}

void DesktopHost::conceal(HWND window)
{
    for (const Entry& e : entries_) {
        if (e.window == window)
            ShowWindow(window, SW_HIDE);
    }
}

// Explorer took its children with it. This can come in the middle of any call
// that handles messages, so it changes no list.
void DesktopHost::windowDied(HWND window)
{
    for (Entry& e : entries_) {
        if (e.window != window)
            continue;
        e.window = nullptr;
        e.surface->setWindow(nullptr);
        changed_ = true;
        retryMs_ = kRetryFirstMs;
        retryLater();
    }
}

LRESULT CALLBACK DesktopHost::windowProc(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_NCCREATE:
        SetWindowLongPtrW(
            window, GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        break;
    case WM_NCDESTROY:
        if (auto* host = reinterpret_cast<DesktopHost*>(GetWindowLongPtrW(window, GWLP_USERDATA)))
            host->windowDied(window);
        break;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    default:
        break;
    }
    return DefWindowProcW(window, msg, wp, lp);
}

} // namespace

std::unique_ptr<Desktop> Desktop::start(Events events, Options options)
{
    try {
        auto host = std::make_unique<DesktopHost>(std::move(events), std::move(options));
        if (!host->start())
            return nullptr;
        return host;
    } catch (const std::exception&) {
        return nullptr;   // no memory or no thread
    }
}

} // namespace cx::wet
