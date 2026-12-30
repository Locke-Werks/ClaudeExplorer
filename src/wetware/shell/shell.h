#pragma once

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <windows.h>
#include <shellapi.h>

// The tray icon, its menu, the settings window and what they remember. All on
// the main thread.
namespace cx::wet {

struct Shortcut {
    UINT modifiers = MOD_CONTROL | MOD_ALT;
    UINT key       = 'W';
    bool operator==(const Shortcut&) const = default;
};

struct Settings {
    std::string look = "cortex";
    bool        hidden        = false;
    bool        changeLooks   = false;
    int         changeMinutes = 30;
    bool        only30        = false;   // never more than 30 frames a second
    bool        dimQuiet      = false;   // only what works keeps all of its light
    Shortcut    hide;
    std::vector<std::wstring> monitorsOff;   // Monitor::id

    bool operator==(const Settings&) const = default;
};

// %LOCALAPPDATA%\Wetware\settings.json. A missing or broken file, or one unknown
// field, costs only what cannot be read. Written to a new file that replaces the
// old one, so a crash cannot leave half of one. Saving keeps the fields a later
// version wrote, and refuses when the old file is there but cannot be opened.
std::wstring settingsFile();
Settings     loadSettings(const std::wstring& file);
bool         saveSettings(const std::wstring& file, const Settings& s);

// The Run key of the user. `exe` is what it starts.
bool startsWithWindows();
bool setStartWithWindows(bool on, const std::wstring& exe);

// The path of an installed Claude Explorer, empty when there is none.
std::wstring claudeExplorerPath();

struct LookName {
    std::string  id;
    std::wstring title;
};
struct MonitorName {
    std::wstring id;
    std::wstring name;
};

class Shell {
public:
    struct Events {
        // Already saved, except when `hidden` changed: then this comes first and
        // the disk after it, because hiding must not wait.
        std::function<void(const Settings&)> changed;
        std::function<void()>                quit;
        std::function<bool()>                hooksMissing;   // for the settings window
        // Runs the hook program's install. True when it worked.
        std::function<bool()>                installHooks;
        std::function<std::vector<MonitorName>()> monitors;
    };

    // Everything that reaches outside the program. An empty member means the
    // real thing. Tests replace all of them.
    struct System {
        std::function<bool(DWORD, NOTIFYICONDATAW*)> notifyIcon;
        std::function<bool(HWND, int, UINT, UINT)>   registerHotKey;
        std::function<bool(HWND, int)>               unregisterHotKey;
        std::function<bool()>                        startsWithWindows;
        std::function<bool(bool)>                    setStartWithWindows;
        std::function<std::wstring()>                claudeExplorer;
        std::function<void(const std::wstring&)>     open;
        std::function<bool()>                        dark;
        UINT                                         dpi = 0;   // of the settings window
    };

    // `window` is the hidden top-level window that gets the tray's messages.
    static std::unique_ptr<Shell> start(HWND window, std::vector<LookName> looks,
                                        std::wstring file, Events events, System system);
    static std::unique_ptr<Shell> start(HWND window, std::vector<LookName> looks,
                                        std::wstring file, Events events)
    {
        return start(window, std::move(looks), std::move(file), std::move(events), System());
    }
    virtual ~Shell() = default;   // takes the icon and the shortcut away

    virtual const Settings& settings() const = 0;
    // Changes from outside, such as the timed change of looks. Saves and calls
    // `changed`, unless it is the look already.
    virtual void setLook(const std::string& id) = 0;

    // From the window's procedure: the tray, WM_HOTKEY, WM_COMMAND and the
    // message "TaskbarCreated". True when it was one of its own. Pass it every
    // message: it also looks at WM_SETTINGCHANGE and WM_DISPLAYCHANGE, for which
    // it answers false.
    virtual bool handle(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) = 0;
};

} // namespace cx::wet
