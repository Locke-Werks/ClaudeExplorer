#pragma once

#include "shell/shell.h"

#include <memory>
#include <string>
#include <type_traits>
#include <vector>

// The tray's menu, first as data and then as a real one.
namespace cx::wet {

enum MenuCommand : UINT {
    kMenuHide       = 0x4001,
    kMenuChange     = 0x4002,
    kMenuSettings   = 0x4003,
    kMenuExplorer   = 0x4004,
    kMenuQuit       = 0x4005,
    kMenuDim        = 0x4006,
    kMenuLookFirst  = 0x4100,   // plus the index of the look
    kMenuLookBehind = 0x4200,
};

struct MenuItem {
    enum class Kind { Command, Radio, Check, Submenu };

    Kind                  kind = Kind::Command;
    UINT                  id   = 0;
    std::wstring          text;       // with & before the access key
    std::wstring          shortcut;
    bool                  marked = false;
    std::vector<MenuItem> children;
};

// `shortcutWorks`: a shortcut another program holds is not shown.
std::vector<MenuItem> menuItems(const Settings& s, const std::vector<LookName>& looks,
                                bool shortcutWorks, bool explorerInstalled);

std::wstring tooltipText(const Settings& s, const std::vector<LookName>& looks);

struct MenuCloser {
    void operator()(HMENU menu) const { DestroyMenu(menu); }
};
using MenuHandle = std::unique_ptr<std::remove_pointer_t<HMENU>, MenuCloser>;

// Null when Windows could not make it.
MenuHandle makeMenu(const std::vector<MenuItem>& items);

} // namespace cx::wet
