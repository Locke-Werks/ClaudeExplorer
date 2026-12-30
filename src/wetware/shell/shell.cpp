#include "shell/shell.h"

#include "shell/menu.h"
#include "shell/settings_window.h"
#include "shell/shortcut.h"
#include "shell/system.h"
#include "shell/theme.h"
#include "shell/tray_icon.h"

#include <algorithm>

#include <objbase.h>
#include <windowsx.h>

namespace cx::wet {
namespace {

constexpr UINT kTrayMessage = WM_APP + 0x57;
constexpr int  kHotKey      = 0x5701;

// The icon is known by the window and this number, not by a GUID. Windows ties
// a GUID to the path of the program, so a build folder and an installed copy
// would lock each other out. A GUID would only keep the icon's settings across
// a change of path, which an update does not make.
constexpr UINT kTrayId = 1;

// At sign-in the taskbar can be too busy to take the icon.
constexpr UINT kRetryMs = 2000;

class Com {
public:
    Com() : ok_(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {}
    ~Com()
    {
        if (ok_)
            CoUninitialize();
    }
    Com(const Com&)            = delete;
    Com& operator=(const Com&) = delete;

private:
    bool ok_;   // false also when the program chose another apartment, which is fine
};

std::wstring ownPath()
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0)
            return {};
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

void fillIn(Shell::System& s)
{
    if (!s.notifyIcon)
        s.notifyIcon = [](DWORD what, NOTIFYICONDATAW* data) { return Shell_NotifyIconW(what, data) != 0; };
    if (!s.registerHotKey)
        s.registerHotKey = [](HWND w, int id, UINT m, UINT k) { return RegisterHotKey(w, id, m, k) != 0; };
    if (!s.unregisterHotKey)
        s.unregisterHotKey = [](HWND w, int id) { return UnregisterHotKey(w, id) != 0; };
    if (!s.startsWithWindows)
        s.startsWithWindows = [] { return cx::wet::startsWithWindows(); };
    if (!s.setStartWithWindows)
        s.setStartWithWindows = [](bool on) { return cx::wet::setStartWithWindows(on, ownPath()); };
    if (!s.claudeExplorer)
        s.claudeExplorer = claudeExplorerPath;
    if (!s.open)
        s.open = openAsUser;
    if (!s.dark)
        s.dark = systemIsDark;
}

void fillIn(Shell::Events& e)
{
    if (!e.changed)
        e.changed = [](const Settings&) {};
    if (!e.quit)
        e.quit = [] {};
    if (!e.hooksMissing)
        e.hooksMissing = [] { return false; };
    if (!e.installHooks)
        e.installHooks = [] { return false; };
    if (!e.monitors)
        e.monitors = [] { return std::vector<MonitorName>(); };
}

class ShellImpl final : public Shell {
public:
    ShellImpl(HWND window, std::vector<LookName> looks, std::wstring file, Events events, System system)
        : window_(window), looks_(std::move(looks)), file_(std::move(file)),
          events_(std::move(events)), system_(std::move(system))
    {
        // Tests bring their own idea of dark. Their pictures then also use the
        // standard accent color.
        const bool testing = static_cast<bool>(system_.dark);
        fillIn(events_);
        fillIn(system_);

        settings_ = loadSettings(file_);
        const bool known = std::any_of(looks_.begin(), looks_.end(),
                                       [this](const LookName& l) { return l.id == settings_.look; });
        if (!known && !looks_.empty())
            settings_.look = looks_.front().id;

        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        // Explorer's message does not reach an elevated program otherwise.
        ChangeWindowMessageFilterEx(window_, taskbarCreated_, MSGFLT_ALLOW, nullptr);

        themeMenus();
        makeSettingsWindow(!testing);
        shortcutOn(true);
        makeIcons();
        addIcon();
    }

    ~ShellImpl() override
    {
        settingsWindow_.reset();
        shortcutOn(false);
        KillTimer(window_, timerId());
        NOTIFYICONDATAW data = iconData();
        system_.notifyIcon(NIM_DELETE, &data);
    }

    const Settings& settings() const override { return settings_; }

    void setLook(const std::string& id) override
    {
        const bool known = std::any_of(looks_.begin(), looks_.end(),
                                       [&id](const LookName& l) { return l.id == id; });
        if (!known)
            return;
        Settings s = settings_;
        s.look     = id;
        apply(s);
    }

    bool handle(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) override
    {
        if (msg == kTrayMessage) {
            result = 0;
            trayEvent(wp, lp);
            return true;
        }
        if (msg == taskbarCreated_ && taskbarCreated_ != 0) {
            makeIcons();
            addIcon();
            return false;   // the desktop's part waits for it too
        }
        switch (msg) {
        case WM_HOTKEY:
            if (static_cast<int>(wp) != kHotKey)
                return false;
            result = 0;
            toggleHidden();
            return true;
        case WM_COMMAND:
            if (lp != 0 || HIWORD(wp) != 0 || !command(LOWORD(wp)))
                return false;
            result = 0;
            return true;
        case WM_SETTINGCHANGE:
            if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0)
                themeMenus();
            return false;
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            if (trayIconSize() != iconSize_) {
                makeIcons();
                updateIcon();
            }
            return false;
        default:
            return false;
        }
    }

private:
    void makeSettingsWindow(bool ownAccent)
    {
        SettingsWindow::Host host;
        host.settings            = [this]() -> const Settings& { return settings_; };
        host.apply               = [this](const Settings& s) { apply(s); };
        host.saved               = [this] { return saved_; };
        host.shortcutWorks       = [this] { return shortcutWorks_; };
        host.shortcutOn          = [this](bool on) { shortcutOn(on); };
        host.tryShortcut         = [this](const Shortcut& s) { return tryShortcut(s); };
        host.startsWithWindows   = system_.startsWithWindows;
        host.setStartWithWindows = system_.setStartWithWindows;
        host.hooksMissing        = events_.hooksMissing;
        host.installHooks        = events_.installHooks;
        host.monitors            = events_.monitors;
        host.dark                = system_.dark;
        host.ownAccent           = ownAccent;
        host.dpi                 = system_.dpi;
        settingsWindow_          = SettingsWindow::make(std::move(host));
    }

    void apply(const Settings& wanted)
    {
        if (wanted == settings_)
            return;
        const Settings now         = wanted;   // `wanted` may be a part of this object
        const bool     hidingFirst = now.hidden != settings_.hidden;
        settings_                  = now;
        if (hidingFirst)
            events_.changed(now);
        saved_ = saveSettings(file_, now);
        updateIcon();
        if (!hidingFirst)
            events_.changed(now);
        if (settingsWindow_)   // it can save a last change while it is being closed
            settingsWindow_->refresh();
    }

    void toggleHidden()
    {
        Settings s = settings_;
        s.hidden   = !s.hidden;
        apply(s);
    }

    // ------------------------------------------------------------ shortcut

    bool take(const Shortcut& s)
    {
        return system_.registerHotKey(window_, kHotKey, s.modifiers | MOD_NOREPEAT, s.key);
    }

    void shortcutOn(bool on)
    {
        if (shortcutWorks_)
            system_.unregisterHotKey(window_, kHotKey);
        shortcutWorks_ = on && take(settings_.hide);
    }

    // The old one is off while this is asked, and comes back if this fails.
    bool tryShortcut(const Shortcut& s)
    {
        shortcutOn(false);
        if (!take(s))
            return false;
        shortcutWorks_ = true;
        Settings changed = settings_;
        changed.hide     = s;
        apply(changed);
        return true;
    }

    // ------------------------------------------------------------ icon

    void makeIcons()
    {
        iconSize_ = trayIconSize();
        icon_     = programIcon(iconSize_);
        dimmed_   = icon_ ? dimmedIcon(icon_.get(), iconSize_) : nullptr;
    }

    HICON icon() const
    {
        if (settings_.hidden && dimmed_)
            return dimmed_.get();
        return icon_ ? icon_.get() : LoadIconW(nullptr, IDI_APPLICATION);
    }

    NOTIFYICONDATAW iconData() const
    {
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd   = window_;
        data.uID    = kTrayId;
        return data;
    }

    NOTIFYICONDATAW fullIconData() const
    {
        NOTIFYICONDATAW data = iconData();
        // Version 4 shows no tooltip of its own accord, hence NIF_SHOWTIP.
        data.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        data.uCallbackMessage = kTrayMessage;
        data.hIcon            = icon();
        wcsncpy_s(data.szTip, tooltipText(settings_, looks_).c_str(), _TRUNCATE);
        return data;
    }

    void addIcon()
    {
        KillTimer(window_, timerId());
        NOTIFYICONDATAW data = fullIconData();
        // A taskbar that answers too late reports a failure for an icon it has
        // taken. Changing it then works where adding it again would not.
        added_ = system_.notifyIcon(NIM_ADD, &data) || system_.notifyIcon(NIM_MODIFY, &data);
        if (!added_) {
            SetTimer(window_, timerId(), kRetryMs, retry);
            return;
        }
        data.uVersion = NOTIFYICON_VERSION_4;
        system_.notifyIcon(NIM_SETVERSION, &data);
    }

    void updateIcon()
    {
        if (!added_)
            return;   // it comes with the current state
        NOTIFYICONDATAW data = fullIconData();
        system_.notifyIcon(NIM_MODIFY, &data);
    }

    UINT_PTR timerId() const { return reinterpret_cast<UINT_PTR>(this); }

    static void CALLBACK retry(HWND, UINT, UINT_PTR id, DWORD)
    {
        reinterpret_cast<ShellImpl*>(id)->addIcon();
    }

    // ------------------------------------------------------------ menu

    void trayEvent(WPARAM wp, LPARAM lp)
    {
        switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:   // comes twice for Enter; the open menu swallows one
        case WM_CONTEXTMENU:
            showMenu({GET_X_LPARAM(wp), GET_Y_LPARAM(wp)});
            break;
        default:
            break;
        }
    }

    void showMenu(POINT at)
    {
        if (menuOpen_)
            return;
        const MenuHandle menu =
            makeMenu(menuItems(settings_, looks_, shortcutWorks_, !system_.claudeExplorer().empty()));
        if (!menu)
            return;

        // Without the foreground the menu would stay when the user clicks
        // elsewhere, and without the message after it the next one would close
        // at once.
        menuOpen_ = true;
        SetForegroundWindow(window_);
        const UINT side = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
        const int  chosen =
            TrackPopupMenuEx(menu.get(), side | TPM_BOTTOMALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                             at.x, at.y, window_, nullptr);
        PostMessageW(window_, WM_NULL, 0, 0);
        menuOpen_ = false;
        // Posted, because Quit may end this object while it is still in here.
        if (chosen)
            PostMessageW(window_, WM_COMMAND, static_cast<WPARAM>(chosen), 0);
    }

    bool command(UINT id)
    {
        if (id >= kMenuLookFirst && id < kMenuLookBehind) {
            const size_t index = id - kMenuLookFirst;
            if (index < looks_.size())
                setLook(looks_[index].id);
            return true;
        }
        switch (id) {
        case kMenuHide:
            toggleHidden();
            return true;
        case kMenuChange: {
            Settings s    = settings_;
            s.changeLooks = !s.changeLooks;
            apply(s);
            return true;
        }
        case kMenuDim: {
            Settings s = settings_;
            s.dimQuiet = !s.dimQuiet;
            apply(s);
            return true;
        }
        case kMenuSettings:
            settingsWindow_->open();
            return true;
        case kMenuExplorer:
            if (const std::wstring path = system_.claudeExplorer(); !path.empty())
                system_.open(path);
            return true;
        case kMenuQuit: {
            const auto quit = events_.quit;   // it may end this object
            quit();
            return true;
        }
        default:
            return false;
        }
    }

    Com     com_;
    Drawing drawing_;

    HWND                  window_;
    std::vector<LookName> looks_;
    std::wstring          file_;
    Events                events_;
    System                system_;
    Settings              settings_;

    UINT       taskbarCreated_ = 0;
    IconHandle icon_;
    IconHandle dimmed_;
    int        iconSize_      = 0;
    bool       added_         = false;
    bool       menuOpen_      = false;
    bool       shortcutWorks_ = false;
    bool       saved_         = true;

    std::unique_ptr<SettingsWindow> settingsWindow_;
};

} // namespace

std::unique_ptr<Shell> Shell::start(HWND window, std::vector<LookName> looks, std::wstring file,
                                    Events events, System system)
{
    if (!IsWindow(window))
        return nullptr;
    return std::make_unique<ShellImpl>(window, std::move(looks), std::move(file), std::move(events),
                                       std::move(system));
}

} // namespace cx::wet
