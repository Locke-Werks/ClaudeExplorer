#pragma once

#include "shell/shell.h"

#include <string>

namespace cx::wet {

inline constexpr int kFewestMinutes = 1;
inline constexpr int kMostMinutes   = 24 * 60;

// "Ctrl+Alt+W", with the key's name from the keyboard layout where it has one.
std::wstring shortcutText(const Shortcut& s);

// Only "Ctrl+Alt+", while the last key is still missing.
std::wstring modifiersText(UINT modifiers);

// Whether it may become a global shortcut. It takes the keys away from every
// other program, so Ctrl+C or a plain letter are refused: two of Ctrl, Alt and
// Shift with a key, or Ctrl or Alt with a function key. Never the Windows key,
// F12 (kept for debuggers) or Alt+F4.
bool usable(const Shortcut& s);

} // namespace cx::wet
