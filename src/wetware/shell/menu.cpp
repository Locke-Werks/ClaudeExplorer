#include "shell/menu.h"

#include "shell/shortcut.h"

namespace cx::wet {
namespace {

bool isFunctionKey(UINT key) { return key >= VK_F1 && key <= VK_F24; }

// Keys whose name in the layout is missing, shouted or in the wrong place.
const wchar_t* fixedName(UINT key)
{
    switch (key) {
    case VK_SPACE:    return L"Space";
    case VK_RETURN:   return L"Enter";
    case VK_BACK:     return L"Backspace";
    case VK_INSERT:   return L"Insert";
    case VK_DELETE:   return L"Delete";
    case VK_HOME:     return L"Home";
    case VK_END:      return L"End";
    case VK_PRIOR:    return L"Page Up";
    case VK_NEXT:     return L"Page Down";
    case VK_LEFT:     return L"Left";
    case VK_RIGHT:    return L"Right";
    case VK_UP:       return L"Up";
    case VK_DOWN:     return L"Down";
    case VK_PAUSE:    return L"Pause";
    case VK_MULTIPLY: return L"Num *";
    case VK_ADD:      return L"Num +";
    case VK_SUBTRACT: return L"Num -";
    case VK_DECIMAL:  return L"Num .";
    case VK_DIVIDE:   return L"Num /";
    default:          return nullptr;
    }
}

std::wstring keyName(UINT key)
{
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'))
        return std::wstring(1, static_cast<wchar_t>(key));
    if (isFunctionKey(key))
        return L"F" + std::to_wstring(key - VK_F1 + 1);
    if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9)
        return L"Num " + std::to_wstring(key - VK_NUMPAD0);
    if (const wchar_t* name = fixedName(key))
        return name;

    const UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
    wchar_t    text[64]{};
    if (scan && GetKeyNameTextW(static_cast<LONG>(scan << 16), text, ARRAYSIZE(text)) > 0)
        return text;
    return {};
}

// A look's or a program's name is not ours, so an & in it is only an &.
std::wstring escaped(const std::wstring& text)
{
    std::wstring out;
    for (const wchar_t c : text) {
        out += c;
        if (c == L'&')
            out += c;
    }
    return out;
}

bool append(HMENU menu, const MenuItem& item)
{
    std::wstring text = item.text;
    if (!item.shortcut.empty())
        text += L"\t" + item.shortcut;

    MENUITEMINFOW info{};
    info.cbSize     = sizeof(info);
    info.fMask      = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_STRING;
    info.fType      = item.kind == MenuItem::Kind::Radio ? MFT_STRING | MFT_RADIOCHECK : MFT_STRING;
    info.fState     = item.marked ? MFS_CHECKED : MFS_UNCHECKED;
    info.wID        = item.id;
    info.dwTypeData = text.data();

    MenuHandle children;
    if (item.kind == MenuItem::Kind::Submenu) {
        children = makeMenu(item.children);
        if (!children)
            return false;
        info.fMask |= MIIM_SUBMENU;
        info.hSubMenu = children.get();
    }
    if (!InsertMenuItemW(menu, static_cast<UINT>(GetMenuItemCount(menu)), TRUE, &info))
        return false;
    children.release();   // goes with its parent now
    return true;
}

} // namespace

std::wstring modifiersText(UINT modifiers)
{
    std::wstring text;
    if (modifiers & MOD_WIN)
        text += L"Win+";
    if (modifiers & MOD_CONTROL)
        text += L"Ctrl+";
    if (modifiers & MOD_ALT)
        text += L"Alt+";
    if (modifiers & MOD_SHIFT)
        text += L"Shift+";
    return text;
}

std::wstring shortcutText(const Shortcut& s)
{
    return modifiersText(s.modifiers) + keyName(s.key);
}

bool usable(const Shortcut& s)
{
    if ((s.modifiers & MOD_WIN) || s.key == VK_F12 || s.key == VK_ESCAPE || s.key == VK_TAB)
        return false;
    if (keyName(s.key).empty())
        return false;
    // The modifiers themselves have names too.
    if ((s.key >= VK_SHIFT && s.key <= VK_MENU) || (s.key >= VK_LSHIFT && s.key <= VK_RMENU) ||
        s.key == VK_LWIN || s.key == VK_RWIN || s.key == VK_CAPITAL || s.key == VK_NUMLOCK ||
        s.key == VK_SCROLL)
        return false;
    // Windows keeps Ctrl+Alt+Delete for itself.
    if (s.key == VK_DELETE && (s.modifiers & MOD_CONTROL) && (s.modifiers & MOD_ALT))
        return false;

    const int  count = ((s.modifiers & MOD_CONTROL) != 0) + ((s.modifiers & MOD_ALT) != 0) +
                      ((s.modifiers & MOD_SHIFT) != 0);
    const bool strong = (s.modifiers & (MOD_CONTROL | MOD_ALT)) != 0;
    if (isFunctionKey(s.key))
        return strong && !(s.key == VK_F4 && (s.modifiers & MOD_ALT));
    return count >= 2;
}

std::vector<MenuItem> menuItems(const Settings& s, const std::vector<LookName>& looks,
                                bool shortcutWorks, bool explorerInstalled)
{
    using Kind = MenuItem::Kind;
    std::vector<MenuItem> items;

    items.push_back({Kind::Command, kMenuHide, s.hidden ? L"S&how wallpaper" : L"&Hide wallpaper",
                     shortcutWorks ? shortcutText(s.hide) : std::wstring(), false, {}});

    MenuItem look{Kind::Submenu, 0, L"&Look", {}, false, {}};
    for (size_t i = 0; i < looks.size() && kMenuLookFirst + i < kMenuLookBehind; ++i) {
        look.children.push_back({Kind::Radio, kMenuLookFirst + static_cast<UINT>(i),
                                 escaped(looks[i].title), {}, looks[i].id == s.look, {}});
    }
    const std::wstring every = s.changeMinutes == 1
                                   ? L"Change every &minute"
                                   : L"Change every " + std::to_wstring(s.changeMinutes) + L" &minutes";
    look.children.push_back({Kind::Check, kMenuChange, every, {}, s.changeLooks, {}});
    items.push_back(std::move(look));
    items.push_back({Kind::Check, kMenuDim, L"&Dim what is quiet", {}, s.dimQuiet, {}});

    items.push_back({Kind::Command, kMenuSettings, L"&Settings...", {}, false, {}});
    if (explorerInstalled)
        items.push_back({Kind::Command, kMenuExplorer, L"&Open Claude Explorer", {}, false, {}});
    items.push_back({Kind::Command, kMenuQuit, L"&Quit", {}, false, {}});
    return items;
}

std::wstring tooltipText(const Settings& s, const std::vector<LookName>& looks)
{
    if (s.hidden)
        return L"Wetware: hidden";
    for (const LookName& look : looks) {
        if (look.id == s.look)
            return L"Wetware: " + look.title;
    }
    return L"Wetware";
}

MenuHandle makeMenu(const std::vector<MenuItem>& items)
{
    MenuHandle menu(CreatePopupMenu());
    if (!menu)
        return nullptr;
    for (const MenuItem& item : items) {
        if (!append(menu.get(), item))
            return nullptr;
    }
    return menu;
}

} // namespace cx::wet
