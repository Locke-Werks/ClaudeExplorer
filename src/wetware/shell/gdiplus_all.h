#pragma once

// GDI+ without the min and max macros, which this repository switches off.
#include <algorithm>

#include <windows.h>
#include <objidl.h>

namespace Gdiplus {
using std::max;
using std::min;
} // namespace Gdiplus

#pragma warning(push)
#pragma warning(disable : 4458)
#include <gdiplus.h>
#pragma warning(pop)
