#pragma once

class QWidget;

namespace cx::gui::wallpaper {

// Parents a top-level widget into the shell's desktop layer, behind the icons,
// and sizes it to the primary monitor. Returns false when the shell gave no
// window to attach to, in which case the widget is left untouched.
//
// Explorer recreates that layer whenever it restarts, which takes the widget
// down with it. Call attach() again after the TaskbarCreated broadcast.
bool attach(QWidget* w);

// The registered message Explorer broadcasts once its shell windows exist again.
unsigned taskbarCreatedMessage();

} // namespace cx::gui::wallpaper
