#pragma once

#include <memory>
#include <type_traits>

#include <windows.h>

// The pictures of the tray icon. A `Drawing` has to be alive.
namespace cx::wet {

struct IconCloser {
    void operator()(HICON icon) const { DestroyIcon(icon); }
};
using IconHandle = std::unique_ptr<std::remove_pointer_t<HICON>, IconCloser>;

// Icon resource 1 of the program in `size` pixels, scaled down from the next
// larger picture when that size is not in it. Null when there is no icon.
IconHandle programIcon(int size);

// The same, gray and see-through: the wallpaper is hidden.
IconHandle dimmedIcon(HICON icon, int size);

// What the taskbar of the primary monitor wants now.
int trayIconSize();

} // namespace cx::wet
