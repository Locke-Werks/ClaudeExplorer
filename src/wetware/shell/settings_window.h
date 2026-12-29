#pragma once

#include "shell/shell.h"

#include <functional>
#include <memory>

// The settings window. Real Windows controls, drawn in the colors of the theme.
namespace cx::wet {

inline constexpr wchar_t kSettingsClass[] = L"WetwareSettings";

// The controls, for WM_COMMAND and for tests.
enum SettingsControl : int {
    kIdChange       = 100,
    kIdMinutes      = 101,
    kIdMinutesAfter = 102,
    kIdAutomatic    = 110,
    kIdOnly30       = 111,
    kIdStart        = 120,
    kIdShortcut     = 121,
    kIdShortcutNote = 122,
    kIdInstall      = 130,
    kIdHooksNote    = 131,
    kIdSaveNote     = 132,
    kIdMonitorFirst = 1000,
};

class SettingsWindow {
public:
    // What the window needs from the shell. All of them have to be there.
    struct Host {
        std::function<const Settings&()>          settings;
        std::function<void(const Settings&)>      apply;   // saves too
        std::function<bool()>                     saved;   // whether the last save worked
        std::function<bool()>                     shortcutWorks;
        // Off while the user presses a new one, or the old one would act.
        std::function<void(bool)>                 shortcutOn;
        std::function<bool(const Shortcut&)>      tryShortcut;   // takes and saves it
        std::function<bool()>                     startsWithWindows;
        std::function<bool(bool)>                 setStartWithWindows;
        std::function<bool()>                     hooksMissing;
        std::function<bool()>                     installHooks;
        std::function<std::vector<MonitorName>()> monitors;
        std::function<bool()>                     dark;
        bool                                      ownAccent = true;
        UINT                                      dpi       = 0;   // 0: that of the monitor
    };

    static std::unique_ptr<SettingsWindow> make(Host host);
    virtual ~SettingsWindow() = default;   // closes it

    // Opens the window, or brings the open one to the front.
    virtual void open() = 0;
    // The settings changed elsewhere.
    virtual void refresh() = 0;
};

// Two monitors of the same name get a number.
std::vector<std::wstring> monitorLabels(const std::vector<MonitorName>& monitors);

} // namespace cx::wet
