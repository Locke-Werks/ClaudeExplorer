#include <initguid.h>

#include "shell/settings_window.h"

#include "shell/gdiplus_all.h"
#include "shell/shortcut.h"
#include "shell/theme.h"

#include <algorithm>
#include <cstdlib>
#include <type_traits>

#include <commctrl.h>
#include <dwmapi.h>
#include <oleacc.h>
#include <uiautomation.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <wrl/client.h>

// Buttons only ask their parent to draw them in version 6 of the common
// controls. This line puts the request for it into the manifest of whatever
// program links this file.
#pragma comment(linker,                                                                            \
                "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' "     \
                "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' "   \
                "language='*'\"")

namespace cx::wet {
namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT_PTR kMinutesTimer = 1;
constexpr UINT_PTR kDisplayTimer = 2;

// Long enough to type "15" without the 1 becoming a setting of its own.
constexpr UINT kMinutesWaitMs = 700;
// A display that is plugged in reports several changes in a row.
constexpr UINT kDisplayWaitMs = 400;

constexpr DWORD kStyle   = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
constexpr DWORD kExStyle = WS_EX_CONTROLPARENT;

// Sizes at 100 percent.
constexpr int kWidth       = 520;
constexpr int kMargin      = 24;
constexpr int kPad         = 14;   // inside a card, left and right
constexpr int kPadY        = 6;
constexpr int kRow         = 36;
constexpr int kButton      = 32;
constexpr int kHeadingGap  = 8;
constexpr int kSectionGap  = 20;
constexpr int kMark        = 20;
constexpr int kMarkInset   = 3;   // room for the focus ring
constexpr int kMarkGap     = 11;
constexpr int kEditWidth   = 60;
constexpr int kEditPad     = 10;
constexpr int kButtonPad   = 16;

struct GdiCloser {
    void operator()(HGDIOBJ object) const { DeleteObject(object); }
};
using FontHandle  = std::unique_ptr<std::remove_pointer_t<HFONT>, GdiCloser>;
using BrushHandle = std::unique_ptr<std::remove_pointer_t<HBRUSH>, GdiCloser>;

Gdiplus::Color color(COLORREF c) { return Gdiplus::Color(GetRValue(c), GetGValue(c), GetBValue(c)); }

void roundedPath(Gdiplus::GraphicsPath& path, const RECT& r, float inset, float radius)
{
    const float left   = static_cast<float>(r.left) + inset;
    const float top    = static_cast<float>(r.top) + inset;
    const float right  = static_cast<float>(r.right) - inset;
    const float bottom = static_cast<float>(r.bottom) - inset;
    const float d      = radius * 2;
    path.AddArc(left, top, d, d, 180, 90);
    path.AddArc(right - d, top, d, d, 270, 90);
    path.AddArc(right - d, bottom - d, d, d, 0, 90);
    path.AddArc(left, bottom - d, d, d, 90, 90);
    path.CloseFigure();
}

std::wstring windowText(HWND window)
{
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(window)) + 1, L'\0');
    const int    length = GetWindowTextW(window, text.data(), static_cast<int>(text.size()));
    text.resize(static_cast<size_t>(std::max(length, 0)));
    return text;
}

UINT heldModifiers()
{
    UINT held = 0;
    if (GetKeyState(VK_CONTROL) < 0)
        held |= MOD_CONTROL;
    if (GetKeyState(VK_MENU) < 0)
        held |= MOD_ALT;
    if (GetKeyState(VK_SHIFT) < 0)
        held |= MOD_SHIFT;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0)
        held |= MOD_WIN;
    return held;
}

bool isModifier(UINT key)
{
    return key == VK_CONTROL || key == VK_MENU || key == VK_SHIFT || key == VK_LWIN || key == VK_RWIN;
}

class Window final : public SettingsWindow {
public:
    explicit Window(Host host) : host_(std::move(host)) {}

    ~Window() override
    {
        if (hwnd_)
            DestroyWindow(hwnd_);
    }

    void open() override;
    void refresh() override;

private:
    struct Card {
        RECT area{};
    };

    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK keyHook(int code, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK shortcutProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR,
                                         DWORD_PTR self);

    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    void    command(int id, int code);
    void    closed();

    // Building
    HWND add(const wchar_t* cls, const wchar_t* text, DWORD style, int id);
    void build();
    void rebuildMonitors();
    void describe();
    void takeTheme();
    void makeFonts();
    void fillIn();
    void updateNotes();
    void rename(HWND control, const wchar_t* name);
    void announce(HWND control);

    // Placing
    int  px(int dip) const { return MulDiv(dip, static_cast<int>(dpi_), 96); }
    SIZE measure(const std::wstring& text, HFONT font, int width) const;
    int  textHeight() const { return measure(L"Wg", font_.get(), 0).cy; }
    int  arrange();   // the height of everything
    void fit(bool center);
    void scrollTo(int y);
    void showFocused();

    // Drawing
    void    paint(HDC dc);
    LRESULT drawButton(const NMCUSTOMDRAW& draw);
    void    drawMark(HDC dc, const RECT& area, HWND button, UINT state);
    void    drawPush(HDC dc, const RECT& area, HWND button, UINT state);
    void    focusRing(HDC dc, const RECT& area);

    // Acting
    void change(const std::function<void(Settings&)>& edit);
    void commitMinutes(bool leaving);
    void toggleMonitor(size_t index);
    void install();
    void startRecording();
    void stopRecording();
    void record(UINT key);

    Host    host_;
    Drawing drawing_;
    HWND    hwnd_ = nullptr;
    HHOOK   hook_ = nullptr;
    UINT    dpi_  = 96;
    Theme   theme_;

    FontHandle  font_;
    FontHandle  strong_;
    BrushHandle windowBrush_;
    BrushHandle cardBrush_;
    BrushHandle editBrush_;

    ComPtr<IAccPropServices> names_;

    std::vector<MonitorName> monitors_;
    std::vector<HWND>        monitorBoxes_;
    HWND headMonitors_ = nullptr, headLooks_ = nullptr, headRate_ = nullptr, headGeneral_ = nullptr;
    HWND hooksNote_ = nullptr, install_ = nullptr;
    HWND change_ = nullptr, minutes_ = nullptr, minutesAfter_ = nullptr;
    HWND automatic_ = nullptr, only30_ = nullptr;
    HWND start_ = nullptr, shortcutLabel_ = nullptr, shortcut_ = nullptr, shortcutNote_ = nullptr;
    HWND saveNote_ = nullptr;
    HWND lastFocus_ = nullptr;

    std::vector<Card> cards_;
    RECT              editFrame_{};
    int               scroll_  = 0;
    int               content_ = 0;

    bool         filling_       = false;   // changes to the controls are ours
    bool         recording_     = false;
    bool         noteIsProblem_ = false;
    std::wstring recordingNote_;
    enum class Hooks { Fine, Missing, Installed, Failed } hooks_ = Hooks::Fine;
    bool startFailed_ = false;
};

// The one that is open, for the hook, which gets no pointer of ours.
thread_local Window* openWindow = nullptr;

void Window::open()
{
    if (hwnd_) {
        if (IsIconic(hwnd_))
            ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        return;
    }

    const HINSTANCE module = GetModuleHandleW(nullptr);
    WNDCLASSEXW     cls{};
    cls.cbSize        = sizeof(cls);
    cls.lpfnWndProc   = proc;
    cls.hInstance     = module;
    cls.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon         = LoadIconW(module, MAKEINTRESOURCEW(1));
    cls.lpszClassName = kSettingsClass;
    if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return;

    // Made on the monitor the user works on, which gives it that monitor's
    // scale before anything is measured.
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor);

    openWindow = this;
    if (!CreateWindowExW(kExStyle, kSettingsClass, L"Wetware settings", kStyle, monitor.rcWork.left,
                         monitor.rcWork.top, 100, 100, nullptr, nullptr, module, this)) {
        openWindow = nullptr;
        return;
    }
    hook_ = SetWindowsHookExW(WH_GETMESSAGE, keyHook, nullptr, GetCurrentThreadId());

    dpi_ = host_.dpi ? host_.dpi : GetDpiForWindow(hwnd_);
    takeTheme();
    makeFonts();
    build();
    fillIn();
    fit(true);

    // Focus rings and underlines show once the keyboard is used.
    SendMessageW(hwnd_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_INITIALIZE, 0), 0);
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    if (HWND first = GetNextDlgTabItem(hwnd_, nullptr, FALSE))
        SetFocus(first);
}

void Window::closed()
{
    if (recording_) {
        recording_ = false;
        host_.shortcutOn(true);
    }
    if (hook_)
        UnhookWindowsHookEx(hook_);
    hook_      = nullptr;
    openWindow = nullptr;
    hwnd_      = nullptr;
    lastFocus_ = nullptr;
    monitorBoxes_.clear();
    names_.Reset();
    scroll_        = 0;
    hooks_         = Hooks::Fine;
    startFailed_   = false;
    noteIsProblem_ = false;
    recordingNote_.clear();
}

// ---------------------------------------------------------------- building

HWND Window::add(const wchar_t* cls, const wchar_t* text, DWORD style, int id)
{
    const HWND control =
        CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd_,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                        nullptr);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font_.get()), FALSE);
    return control;
}

// In the order of the Tab key.
void Window::build()
{
    constexpr DWORD kCheck = BS_AUTOCHECKBOX | WS_TABSTOP;
    constexpr DWORD kLabel = SS_LEFT | SS_NOPREFIX;

    hooks_     = host_.hooksMissing() ? Hooks::Missing : Hooks::Fine;
    hooksNote_ = add(L"STATIC", L"", kLabel, kIdHooksNote);
    install_   = add(L"BUTTON", L"&Install the hooks", BS_PUSHBUTTON | WS_TABSTOP, kIdInstall);

    headMonitors_ = add(L"STATIC", L"Monitors", kLabel, 0);

    headLooks_    = add(L"STATIC", L"Looks", kLabel, 0);
    change_       = add(L"BUTTON", L"&Change the look every", kCheck, kIdChange);
    minutes_      = add(L"EDIT", L"", ES_NUMBER | ES_AUTOHSCROLL | WS_TABSTOP, kIdMinutes);
    minutesAfter_ = add(L"STATIC", L"minutes", kLabel, kIdMinutesAfter);
    SendMessageW(minutes_, EM_LIMITTEXT, 4, 0);

    headRate_  = add(L"STATIC", L"Frame rate", kLabel, 0);
    automatic_ = add(L"BUTTON", L"&Automatic: 60 while something moves, otherwise 30",
                     BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, kIdAutomatic);
    only30_    = add(L"BUTTON", L"&30 frames a second at most", BS_AUTORADIOBUTTON, kIdOnly30);

    headGeneral_   = add(L"STATIC", L"General", kLabel | WS_GROUP, 0);
    start_         = add(L"BUTTON", L"&Start with Windows", kCheck, kIdStart);
    shortcutLabel_ = add(L"STATIC", L"Hide or show the wallpaper", kLabel, 0);
    shortcut_      = add(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP, kIdShortcut);
    shortcutNote_  = add(L"STATIC", L"", kLabel, kIdShortcutNote);
    saveNote_      = add(L"STATIC", L"Your changes could not be saved. They last until you quit Wetware.",
                         kLabel, kIdSaveNote);
    SetWindowSubclass(shortcut_, shortcutProc, 0, reinterpret_cast<DWORD_PTR>(this));

    rebuildMonitors();
    for (HWND heading : {headMonitors_, headLooks_, headRate_, headGeneral_})
        SendMessageW(heading, WM_SETFONT, reinterpret_cast<WPARAM>(strong_.get()), FALSE);
    describe();
}

void Window::rebuildMonitors()
{
    std::vector<MonitorName> now = host_.monitors();
    const auto               same = [](const MonitorName& a, const MonitorName& b) {
        return a.id == b.id && a.name == b.name;
    };
    if (!monitorBoxes_.empty() &&
        std::equal(now.begin(), now.end(), monitors_.begin(), monitors_.end(), same))
        return;

    const HWND focus       = GetFocus();
    bool       focusIsGone = false;
    for (HWND box : monitorBoxes_) {
        focusIsGone = focusIsGone || box == focus;
        if (box == lastFocus_)
            lastFocus_ = nullptr;
        DestroyWindow(box);
    }
    monitorBoxes_.clear();
    monitors_ = std::move(now);

    // Behind the heading, one after the other, so that Tab goes down the list.
    HWND before = headMonitors_;
    int  id     = kIdMonitorFirst;
    for (std::wstring label : monitorLabels(monitors_)) {
        const HWND box = add(L"BUTTON", label.c_str(), BS_AUTOCHECKBOX | WS_TABSTOP, id++);
        SetWindowPos(box, before, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        monitorBoxes_.push_back(box);
        before = box;
    }
    if (focusIsGone)
        SetFocus(monitorBoxes_.empty() ? change_ : monitorBoxes_.front());
}

// What a screen reader says where the text on screen is not enough.
void Window::describe()
{
    if (FAILED(CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&names_))))
        return;
    rename(minutes_, L"Minutes until the look changes");

    // Notes that appear while the user does something else are read out.
    VARIANT assertive{};
    assertive.vt   = VT_I4;
    assertive.lVal = Assertive;
    for (HWND note : {shortcutNote_, hooksNote_, saveNote_}) {
        names_->SetHwndProp(note, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF,
                            LiveSetting_Property_GUID, assertive);
    }
}

void Window::rename(HWND control, const wchar_t* name)
{
    if (names_)
        names_->SetHwndPropStr(control, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF,
                               PROPID_ACC_NAME, name);
}

void Window::announce(HWND control)
{
    NotifyWinEvent(EVENT_OBJECT_LIVEREGIONCHANGED, control, OBJID_CLIENT, CHILDID_SELF);
}

void Window::takeTheme()
{
    theme_ = makeTheme(host_.dark(), contrastThemeOn(), host_.ownAccent);
    windowBrush_.reset(CreateSolidBrush(theme_.window));
    cardBrush_.reset(CreateSolidBrush(theme_.card));
    editBrush_.reset(CreateSolidBrush(theme_.control));

    const BOOL dark = theme_.dark && !theme_.contrast;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    // The scroll bar. If this Windows has no such theme, it keeps the light one.
    SetWindowTheme(hwnd_, dark ? L"DarkMode_Explorer" : nullptr, nullptr);
}

void Window::makeFonts()
{
    const auto make = [this](const wchar_t* face, int weight) {
        return FontHandle(CreateFontW(-px(14), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                      DEFAULT_PITCH | FF_SWISS, face));
    };
    font_   = make(L"Segoe UI Variable Text", FW_NORMAL);
    strong_ = make(L"Segoe UI Variable Text Semibold", FW_SEMIBOLD);
}

void Window::fillIn()
{
    filling_          = true;
    const Settings& s = host_.settings();
    const auto      check = [](HWND box, bool on) {
        SendMessageW(box, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    };
    for (size_t i = 0; i < monitorBoxes_.size(); ++i) {
        const bool off = std::find(s.monitorsOff.begin(), s.monitorsOff.end(), monitors_[i].id) !=
                         s.monitorsOff.end();
        check(monitorBoxes_[i], !off);
    }
    check(change_, s.changeLooks);
    check(automatic_, !s.only30);
    check(only30_, s.only30);
    check(start_, host_.startsWithWindows());

    // Not under the fingers of somebody who is typing.
    if (GetFocus() != minutes_) {
        const std::wstring text = std::to_wstring(s.changeMinutes);
        if (windowText(minutes_) != text)
            SetWindowTextW(minutes_, text.c_str());
    }
    filling_ = false;
    updateNotes();
}

// The texts that depend on how things stand. Notes without a text are hidden.
void Window::updateNotes()
{
    const auto set = [this](HWND control, const std::wstring& text, bool live) {
        const bool changed = windowText(control) != text;
        if (changed)
            SetWindowTextW(control, text.c_str());
        ShowWindow(control, text.empty() ? SW_HIDE : SW_SHOWNA);
        if (changed && live && !text.empty())
            announce(control);
    };

    std::wstring hooks;
    switch (hooks_) {
    case Hooks::Fine:
        break;
    case Hooks::Missing:
        hooks = L"Wetware needs hooks in Claude Code to show tool calls and the last hour of work.";
        break;
    case Hooks::Installed:
        hooks = L"The hooks are installed.";
        break;
    case Hooks::Failed:
        hooks = L"The hooks could not be installed. You can try again.";
        break;
    }
    const bool offer = hooks_ == Hooks::Missing || hooks_ == Hooks::Failed;
    if (!offer && GetFocus() == install_)
        SetFocus(monitorBoxes_.empty() ? change_ : monitorBoxes_.front());
    set(hooksNote_, hooks, true);
    ShowWindow(install_, offer ? SW_SHOWNA : SW_HIDE);

    const std::wstring current = shortcutText(host_.settings().hide);
    if (!recording_) {
        SetWindowTextW(shortcut_, current.c_str());
        rename(shortcut_, (L"Shortcut to hide or show the wallpaper: " + current).c_str());
        noteIsProblem_ = !host_.shortcutWorks();
        set(shortcutNote_,
            noteIsProblem_ ? current + L" is used by another program. Select it to choose another."
                           : std::wstring(),
            true);
    } else {
        set(shortcutNote_, recordingNote_, true);
    }

    std::wstring failed;
    if (startFailed_)
        failed = L"Windows did not allow the change to Start with Windows.";
    else if (!host_.saved())
        failed = L"Your changes could not be saved. They last until you quit Wetware.";
    set(saveNote_, failed, true);
}

void Window::refresh()
{
    if (!hwnd_)
        return;
    fillIn();
    fit(false);
}

// ---------------------------------------------------------------- placing

SIZE Window::measure(const std::wstring& text, HFONT font, int width) const
{
    const HDC     dc  = GetDC(hwnd_);
    const HGDIOBJ old = SelectObject(dc, font);
    RECT          r{0, 0, width, 0};
    const UINT    flags = width > 0 ? DT_WORDBREAK | DT_NOPREFIX : DT_SINGLELINE;
    DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | flags);
    SelectObject(dc, old);
    ReleaseDC(hwnd_, dc);
    return {r.right, r.bottom};
}

int Window::arrange()
{
    const int left   = px(kMargin);
    const int right  = px(kWidth) - px(kMargin);
    const int inLeft = left + px(kPad);
    const int inEnd  = right - px(kPad);
    const int row    = px(kRow);
    const int line   = textHeight();
    int       y      = px(kMargin) - scroll_;

    cards_.clear();
    const auto place = [](HWND control, int x, int top, int width, int height) {
        SetWindowPos(control, nullptr, x, top, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    };
    const auto heading = [&](HWND control) {
        place(control, left, y, right - left, line);
        y += line + px(kHeadingGap);
    };
    const auto card = [&](int top) {
        cards_.push_back({RECT{left, top, right, y}});
        y += px(kSectionGap);
    };
    const auto buttonWidth = [&](HWND button) {
        const int text = measure(windowText(button), font_.get(), 0).cx;
        return text + 2 * px(kButtonPad);
    };

    if (hooks_ != Hooks::Fine) {
        const bool offer    = hooks_ != Hooks::Installed;
        const int  button   = offer ? buttonWidth(install_) : 0;
        const int  x        = inLeft + px(kMarkInset);
        const int  width    = inEnd - x - (offer ? button + px(kPad) : 0);
        const int  text     = measure(windowText(hooksNote_), font_.get(), width).cy;
        const int  inner    = std::max(text, offer ? px(kButton) : line);
        const int  top      = y;
        const int  innerTop = y + px(kPad);
        place(hooksNote_, x,innerTop + (inner - text) / 2, width, text);
        if (offer)
            place(install_, inEnd - button, innerTop + (inner - px(kButton)) / 2, button, px(kButton));
        y += inner + 2 * px(kPad);
        card(top);
    }

    heading(headMonitors_);
    int top = y;
    y += px(kPadY);
    for (HWND box : monitorBoxes_) {
        place(box, inLeft, y, inEnd - inLeft, row);
        y += row;
    }
    if (monitorBoxes_.empty())
        y += row;
    y += px(kPadY);
    card(top);

    heading(headLooks_);
    top = y;
    y += px(kPadY);
    {
        const int text = measure(windowText(change_), font_.get(), 0).cx;
        int       x    = inLeft;
        // Added up as drawMark does, or rounding cuts the last letter off.
        const int box = 2 * px(kMarkInset) + px(kMark) + px(kMarkGap) + text;
        place(change_, x, y, box, row);
        x += box + px(kMarkGap - kMarkInset);
        editFrame_ = {x, y + (row - px(kButton)) / 2, x + px(kEditWidth), 0};
        editFrame_.bottom = editFrame_.top + px(kButton);
        place(minutes_, x + px(kEditPad), y + (row - line) / 2, px(kEditWidth) - 2 * px(kEditPad), line);
        x += px(kEditWidth) + px(kMarkGap);
        place(minutesAfter_, x, y + (row - line) / 2, inEnd - x, line);
        y += row;
    }
    y += px(kPadY);
    card(top);

    heading(headRate_);
    top = y;
    y += px(kPadY);
    place(automatic_, inLeft, y, inEnd - inLeft, row);
    y += row;
    place(only30_, inLeft, y, inEnd - inLeft, row);
    y += row + px(kPadY);
    card(top);

    heading(headGeneral_);
    top = y;
    y += px(kPadY);
    place(start_, inLeft, y, inEnd - inLeft, row);
    y += row;
    {
        const int button = std::max(buttonWidth(shortcut_), px(120));
        const int height = px(kButton) + px(8);
        place(shortcut_, inEnd - button, y + (height - px(kButton)) / 2, button, px(kButton));
        const int x = inLeft + px(kMarkInset);
        place(shortcutLabel_, x, y + (height - line) / 2, inEnd - button - px(kPad) - x, line);
        y += height;
        const std::wstring note = windowText(shortcutNote_);
        if (!note.empty()) {
            const int noteHeight = measure(note, font_.get(), inEnd - x).cy;
            y += px(4);
            place(shortcutNote_, x, y, inEnd - x, noteHeight);
            y += noteHeight + px(6);
        }
    }
    y += px(kPadY);
    card(top);

    const std::wstring failed = windowText(saveNote_);
    if (!failed.empty()) {
        const int height = measure(failed, font_.get(), right - left).cy;
        place(saveNote_, left, y, right - left, height);
        y += height + px(kSectionGap);
    }
    y += px(kMargin) - px(kSectionGap);
    return y + scroll_;
}

// Gives the window the height its content has now, or a scroll bar where the
// monitor is too low for that.
void Window::fit(bool center)
{
    content_ = arrange();

    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT& work = monitor.rcWork;

    RECT frame{0, 0, px(kWidth), content_};
    AdjustWindowRectExForDpi(&frame, kStyle, FALSE, kExStyle, dpi_);
    const int  around  = (frame.bottom - frame.top) - content_;
    const int  most    = static_cast<int>(work.bottom - work.top);
    const bool tooHigh = frame.bottom - frame.top > most;
    int        width   = frame.right - frame.left;
    const int  height  = tooHigh ? most : frame.bottom - frame.top;
    if (tooHigh)
        width += GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_);

    const int page = height - around;
    SCROLLINFO info{};
    info.cbSize = sizeof(info);
    info.fMask  = SIF_RANGE | SIF_PAGE | SIF_POS;
    info.nMax   = tooHigh ? content_ - 1 : 0;
    info.nPage  = static_cast<UINT>(tooHigh ? page : 1);
    info.nPos   = scroll_;
    SetScrollInfo(hwnd_, SB_VERT, &info, TRUE);
    ShowScrollBar(hwnd_, SB_VERT, tooHigh);

    RECT now{};
    GetWindowRect(hwnd_, &now);
    int x = now.left, y = now.top;
    if (center) {
        x = work.left + (work.right - work.left - width) / 2;
        y = work.top + (work.bottom - work.top - height) / 2;
    } else if (y + height > work.bottom) {
        y = std::max(static_cast<int>(work.top), static_cast<int>(work.bottom) - height);
    }
    SetWindowPos(hwnd_, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);

    const int furthest = tooHigh ? content_ - page : 0;
    if (scroll_ > furthest)
        scrollTo(furthest);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Window::scrollTo(int y)
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    y = std::clamp(y, 0, std::max(0, content_ - static_cast<int>(client.bottom)));
    if (y == scroll_)
        return;
    scroll_ = y;
    arrange();
    SetScrollPos(hwnd_, SB_VERT, scroll_, TRUE);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

// Tab may go to a control outside of what is scrolled into view.
void Window::showFocused()
{
    const HWND focus = GetFocus();
    if (!focus || GetParent(focus) != hwnd_)
        return;
    RECT r{}, client{};
    GetWindowRect(focus, &r);
    MapWindowPoints(nullptr, hwnd_, reinterpret_cast<POINT*>(&r), 2);
    GetClientRect(hwnd_, &client);
    const int space = px(kMargin);
    if (r.top < space)
        scrollTo(scroll_ + r.top - space);
    else if (r.bottom > client.bottom - space)
        scrollTo(scroll_ + r.bottom - client.bottom + space);
}

// ---------------------------------------------------------------- drawing

void Window::paint(HDC dc)
{
    RECT client{};
    GetClientRect(hwnd_, &client);
    FillRect(dc, &client, windowBrush_.get());

    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    const float edge = static_cast<float>(std::max(1, px(1)));

    const auto box = [&](const RECT& r, int radius, COLORREF fill, COLORREF line, float width) {
        Gdiplus::GraphicsPath path;
        roundedPath(path, r, width / 2, static_cast<float>(px(radius)));
        const Gdiplus::SolidBrush brush(color(fill));
        const Gdiplus::Pen        pen(color(line), width);
        g.FillPath(&brush, &path);
        g.DrawPath(&pen, &path);
    };
    for (const Card& card : cards_)
        box(card.area, 7, theme_.card, theme_.cardEdge, edge);

    const bool typing = GetFocus() == minutes_;
    box(editFrame_, 4, theme_.control, typing ? theme_.accent : theme_.markEdge, typing ? edge * 2 : edge);
}

void Window::focusRing(HDC dc, const RECT& area)
{
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    const float           width = static_cast<float>(px(2));
    Gdiplus::GraphicsPath path;
    roundedPath(path, area, width / 2, static_cast<float>(px(4)));
    const Gdiplus::Pen pen(color(theme_.text), width);
    g.DrawPath(&pen, &path);
}

LRESULT Window::drawButton(const NMCUSTOMDRAW& draw)
{
    if (draw.dwDrawStage != CDDS_PREPAINT)
        return CDRF_DODEFAULT;

    const HWND button = draw.hdr.hwndFrom;
    RECT       area{};
    GetClientRect(button, &area);
    FillRect(draw.hdc, &area, cardBrush_.get());

    const LONG_PTR type = GetWindowLongPtrW(button, GWL_STYLE) & BS_TYPEMASK;
    const HGDIOBJ  old  = SelectObject(draw.hdc, font_.get());
    SetBkMode(draw.hdc, TRANSPARENT);
    if (type == BS_AUTOCHECKBOX || type == BS_AUTORADIOBUTTON)
        drawMark(draw.hdc, area, button, draw.uItemState);
    else
        drawPush(draw.hdc, area, button, draw.uItemState);
    SelectObject(draw.hdc, old);

    const bool cues = (SendMessageW(button, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) == 0;
    if (cues && GetFocus() == button)
        focusRing(draw.hdc, area);
    return CDRF_SKIPDEFAULT;
}

void Window::drawMark(HDC dc, const RECT& area, HWND button, UINT state)
{
    const bool on    = SendMessageW(button, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const bool radio = (GetWindowLongPtrW(button, GWL_STYLE) & BS_TYPEMASK) == BS_AUTORADIOBUTTON;
    const bool hot   = (state & CDIS_HOT) != 0;
    const bool down  = (state & CDIS_SELECTED) != 0;

    const int size = px(kMark);
    RECT      mark{};
    mark.left   = area.left + px(kMarkInset);
    mark.top    = area.top + (area.bottom - area.top - size) / 2;
    mark.right  = mark.left + size;
    mark.bottom = mark.top + size;
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        const float width = static_cast<float>(std::max(1, px(1)));
        const float x     = static_cast<float>(mark.left);
        const float y     = static_cast<float>(mark.top);
        const float full  = static_cast<float>(size);

        const COLORREF fill = on ? theme_.accent
                              : down ? theme_.controlPressed
                              : hot  ? theme_.controlHot
                                     : theme_.control;
        const Gdiplus::SolidBrush brush(color(fill));
        const Gdiplus::Pen        pen(color(on ? theme_.accent : theme_.markEdge), width);
        Gdiplus::GraphicsPath     path;
        roundedPath(path, mark, width / 2, radio ? (full - width) / 2 : static_cast<float>(px(4)));
        g.FillPath(&brush, &path);
        g.DrawPath(&pen, &path);

        if (on && radio) {
            const float               dot = full * (down ? 0.36f : hot ? 0.56f : 0.46f);
            const Gdiplus::SolidBrush inner(color(theme_.onAccent));
            g.FillEllipse(&inner, x + (full - dot) / 2, y + (full - dot) / 2, dot, dot);
        } else if (on) {
            Gdiplus::Pen tick(color(theme_.onAccent), full * 0.075f);
            tick.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
            tick.SetLineJoin(Gdiplus::LineJoinRound);
            const Gdiplus::PointF points[] = {{x + full * 0.26f, y + full * 0.52f},
                                              {x + full * 0.43f, y + full * 0.68f},
                                              {x + full * 0.75f, y + full * 0.34f}};
            g.DrawLines(&tick, points, 3);
        }
    }

    RECT text = area;
    text.left = mark.right + px(kMarkGap);
    text.right -= px(kMarkInset);
    const bool hideKeys = (SendMessageW(button, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL) != 0;
    SetTextColor(dc, theme_.text);
    DrawTextW(dc, windowText(button).c_str(), -1, &text,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | (hideKeys ? DT_HIDEPREFIX : 0));
}

void Window::drawPush(HDC dc, const RECT& area, HWND button, UINT state)
{
    const bool active = button == shortcut_ && recording_;
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        const float    width = static_cast<float>(std::max(1, px(1))) * (active ? 2.0f : 1.0f);
        const COLORREF fill  = (state & CDIS_SELECTED) ? theme_.controlPressed
                               : (state & CDIS_HOT)    ? theme_.controlHot
                                                       : theme_.control;
        Gdiplus::GraphicsPath path;
        roundedPath(path, area, width / 2, static_cast<float>(px(4)));
        const Gdiplus::SolidBrush brush(color(fill));
        const Gdiplus::Pen        pen(color(active ? theme_.accent : theme_.controlEdge), width);
        g.FillPath(&brush, &path);
        g.DrawPath(&pen, &path);
    }
    RECT       text     = area;
    const bool hideKeys = (SendMessageW(button, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL) != 0;
    SetTextColor(dc, theme_.text);
    DrawTextW(dc, windowText(button).c_str(), -1, &text,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | (hideKeys ? DT_HIDEPREFIX : 0));
}

// ---------------------------------------------------------------- acting

void Window::change(const std::function<void(Settings&)>& edit)
{
    Settings s = host_.settings();
    edit(s);
    host_.apply(s);
    refresh();
}

void Window::commitMinutes(bool leaving)
{
    KillTimer(hwnd_, kMinutesTimer);
    const std::wstring text  = windowText(minutes_);
    const int          typed = _wtoi(text.c_str());
    const int          now   = host_.settings().changeMinutes;
    const int          most  = std::min(typed, kMostMinutes);
    if (typed >= kFewestMinutes && most != now)
        change([most](Settings& s) { s.changeMinutes = most; });

    // Something that is no number of minutes goes back to what holds.
    if (leaving && hwnd_) {
        const std::wstring holds = std::to_wstring(host_.settings().changeMinutes);
        if (text != holds) {
            filling_ = true;
            SetWindowTextW(minutes_, holds.c_str());
            filling_ = false;
        }
    }
}

void Window::toggleMonitor(size_t index)
{
    if (index >= monitorBoxes_.size())
        return;
    const std::wstring id = monitors_[index].id;
    const bool on = SendMessageW(monitorBoxes_[index], BM_GETCHECK, 0, 0) == BST_CHECKED;
    change([&](Settings& s) {
        std::erase(s.monitorsOff, id);
        if (!on)
            s.monitorsOff.push_back(id);
    });
}

void Window::install()
{
    const HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    hooks_            = host_.installHooks() ? Hooks::Installed : Hooks::Failed;
    SetCursor(old);
    refresh();
}

void Window::startRecording()
{
    if (recording_)
        return;
    recording_ = true;
    host_.shortcutOn(false);
    noteIsProblem_ = false;
    recordingNote_ = L"Esc keeps " + shortcutText(host_.settings().hide) + L".";
    SetWindowTextW(shortcut_, L"Press the new shortcut");
    rename(shortcut_, L"Press the new shortcut");
    refresh();
}

void Window::stopRecording()
{
    if (!recording_)
        return;
    recording_ = false;
    host_.shortcutOn(true);
    refresh();
}

void Window::record(UINT key)
{
    const UINT held = heldModifiers();
    if (isModifier(key)) {
        SetWindowTextW(shortcut_, modifiersText(held).c_str());
        return;
    }
    const Shortcut wanted{held, key};
    if (!usable(wanted)) {
        noteIsProblem_ = true;
        recordingNote_ = L"Press two of Ctrl, Alt and Shift together with a key, for example Ctrl+Alt+W.";
    } else if (host_.tryShortcut(wanted)) {
        stopRecording();
        return;
    } else {
        noteIsProblem_ = true;
        recordingNote_ = shortcutText(wanted) + L" is used by another program. Press a different one.";
    }
    SetWindowTextW(shortcut_, L"Press the new shortcut");
    refresh();
}

LRESULT CALLBACK Window::shortcutProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR,
                                      DWORD_PTR data)
{
    Window* self = reinterpret_cast<Window*>(data);
    if (msg == WM_NCDESTROY)
        RemoveWindowSubclass(hwnd, shortcutProc, 0);
    if (!self->recording_)
        return DefSubclassProc(hwnd, msg, wp, lp);

    switch (msg) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        const UINT key = static_cast<UINT>(wp);
        if (lp & (1 << 30))   // still held from before, such as the Enter that started this
            return 0;
        if (key == VK_ESCAPE && heldModifiers() == 0) {
            self->stopRecording();
        } else if (key == VK_TAB) {
            const bool back = GetKeyState(VK_SHIFT) < 0;
            self->stopRecording();
            SetFocus(GetNextDlgTabItem(self->hwnd_, hwnd, back));
        } else {
            self->record(key);
        }
        return 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (isModifier(static_cast<UINT>(wp))) {
            const std::wstring held = modifiersText(heldModifiers());
            SetWindowTextW(hwnd, held.empty() ? L"Press the new shortcut" : held.c_str());
        }
        return 0;
    // Alt with a key must not reach the window's menu.
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_DEADCHAR:
    case WM_SYSDEADCHAR:
        return 0;
    case WM_KILLFOCUS:
        self->stopRecording();
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void Window::command(int id, int code)
{
    if (id == kIdMinutes) {
        if (code == EN_CHANGE && !filling_)
            SetTimer(hwnd_, kMinutesTimer, kMinutesWaitMs, nullptr);
        else if (code == EN_KILLFOCUS)
            commitMinutes(true);
        if (code == EN_SETFOCUS || code == EN_KILLFOCUS)
            InvalidateRect(hwnd_, &editFrame_, FALSE);
        return;
    }
    if (code != BN_CLICKED || filling_)
        return;

    switch (id) {
    case IDCANCEL:
        SendMessageW(hwnd_, WM_CLOSE, 0, 0);
        return;
    case IDOK:   // Enter
        if (GetFocus() == minutes_)
            commitMinutes(true);
        else if (GetFocus() == shortcut_ || GetFocus() == install_)
            SendMessageW(GetFocus(), BM_CLICK, 0, 0);
        return;
    case kIdChange: {
        const bool on = SendMessageW(change_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        change([on](Settings& s) { s.changeLooks = on; });
        return;
    }
    case kIdAutomatic:
    case kIdOnly30:
        if (host_.settings().only30 != (id == kIdOnly30))
            change([id](Settings& s) { s.only30 = id == kIdOnly30; });
        return;
    case kIdStart: {
        const bool on = SendMessageW(start_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        startFailed_  = !host_.setStartWithWindows(on);
        refresh();
        return;
    }
    case kIdShortcut:
        startRecording();
        return;
    case kIdInstall:
        install();
        return;
    default:
        if (id >= kIdMonitorFirst)
            toggleMonitor(static_cast<size_t>(id - kIdMonitorFirst));
        return;
    }
}

LRESULT Window::handle(UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        command(LOWORD(wp), HIWORD(wp));
        return 0;

    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lp);
        if (header->code == NM_CUSTOMDRAW)
            return drawButton(*reinterpret_cast<const NMCUSTOMDRAW*>(lp));
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;   // WM_PAINT fills everything
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const HDC   dc = BeginPaint(hwnd_, &ps);
        RECT        client{};
        GetClientRect(hwnd_, &client);
        HDC                buffer = nullptr;
        const HPAINTBUFFER paper =
            BeginBufferedPaint(dc, &client, BPBF_COMPATIBLEBITMAP, nullptr, &buffer);
        paint(paper ? buffer : dc);
        if (paper)
            EndBufferedPaint(paper, TRUE);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_PRINTCLIENT:
        paint(reinterpret_cast<HDC>(wp));
        return 0;

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        const HDC  dc      = reinterpret_cast<HDC>(wp);
        const HWND control = reinterpret_cast<HWND>(lp);
        const bool problem = control == saveNote_ || (control == shortcutNote_ && noteIsProblem_) ||
                             (control == hooksNote_ && hooks_ == Hooks::Failed);
        const bool onWindow = control == headMonitors_ || control == headLooks_ ||
                              control == headRate_ || control == headGeneral_ || control == saveNote_;
        SetTextColor(dc, problem ? theme_.problem : theme_.text);
        SetBkColor(dc, onWindow ? theme_.window : theme_.card);
        return reinterpret_cast<LRESULT>(onWindow ? windowBrush_.get() : cardBrush_.get());
    }
    case WM_CTLCOLOREDIT: {
        const HDC dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc, theme_.text);
        SetBkColor(dc, theme_.control);
        return reinterpret_cast<LRESULT>(editBrush_.get());
    }

    case WM_LBUTTONDOWN: {
        // The frame around the number belongs to it.
        const POINT at{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (PtInRect(&editFrame_, at))
            SetFocus(minutes_);
        return 0;
    }

    case WM_VSCROLL: {
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask  = SIF_ALL;
        GetScrollInfo(hwnd_, SB_VERT, &info);
        switch (LOWORD(wp)) {
        case SB_LINEUP:        scrollTo(scroll_ - px(kRow)); break;
        case SB_LINEDOWN:      scrollTo(scroll_ + px(kRow)); break;
        case SB_PAGEUP:        scrollTo(scroll_ - static_cast<int>(info.nPage)); break;
        case SB_PAGEDOWN:      scrollTo(scroll_ + static_cast<int>(info.nPage)); break;
        case SB_THUMBPOSITION:
        case SB_THUMBTRACK:    scrollTo(info.nTrackPos); break;
        default:               break;
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
        scrollTo(scroll_ - MulDiv(GET_WHEEL_DELTA_WPARAM(wp), 2 * px(kRow), WHEEL_DELTA));
        return 0;

    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            const HWND focus = GetFocus();
            if (focus && GetParent(focus) == hwnd_)
                lastFocus_ = focus;
            return 0;
        }
        // Things may have changed outside, in Task Manager for example.
        if (shortcut_ && HIWORD(wp) == 0 && start_) {
            if (hooks_ == Hooks::Missing || hooks_ == Hooks::Fine)
                hooks_ = host_.hooksMissing() ? Hooks::Missing : Hooks::Fine;
            refresh();
        }
        if (lastFocus_ && IsWindow(lastFocus_) && IsWindowVisible(lastFocus_))
            SetFocus(lastFocus_);
        return 0;

    case WM_TIMER:
        KillTimer(hwnd_, wp);
        if (wp == kMinutesTimer) {
            commitMinutes(false);
        } else if (wp == kDisplayTimer) {
            rebuildMonitors();
            refresh();
        }
        return 0;

    case WM_DISPLAYCHANGE:
        SetTimer(hwnd_, kDisplayTimer, kDisplayWaitMs, nullptr);
        return 0;

    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        if (font_) {
            takeTheme();
            RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
        }
        return 0;

    case WM_DPICHANGED: {
        if (host_.dpi || !font_)
            return 0;
        dpi_                 = HIWORD(wp);
        const FontHandle old = std::move(font_), oldStrong = std::move(strong_);
        makeFonts();
        EnumChildWindows(
            hwnd_,
            [](HWND child, LPARAM font) -> BOOL {
                SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), FALSE);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(font_.get()));
        for (HWND heading : {headMonitors_, headLooks_, headRate_, headGeneral_})
            SendMessageW(heading, WM_SETFONT, reinterpret_cast<WPARAM>(strong_.get()), FALSE);
        const RECT* wanted = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(hwnd_, nullptr, wanted->left, wanted->top, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        fit(false);
        RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        return 0;
    }

    case WM_CLOSE:
        commitMinutes(true);
        DestroyWindow(hwnd_);
        return 0;

    default:
        return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

LRESULT CALLBACK Window::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE) {
        auto* self  = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self)
        return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        self->closed();
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return self->handle(msg, wp, lp);
}

// Tab, arrows, Enter, Esc and access keys, without asking the program's message
// loop to know about this window.
LRESULT CALLBACK Window::keyHook(int code, WPARAM wp, LPARAM lp)
{
    auto* msg = reinterpret_cast<MSG*>(lp);
    if (code == HC_ACTION && wp == PM_REMOVE && openWindow && openWindow->hwnd_ &&
        !openWindow->recording_ && msg->message >= WM_KEYFIRST && msg->message <= WM_KEYLAST) {
        const HWND before = GetFocus();
        if (IsDialogMessageW(openWindow->hwnd_, msg)) {
            msg->message = WM_NULL;   // dealt with
            msg->lParam  = 0;
            msg->wParam  = 0;
            if (openWindow && openWindow->hwnd_ && GetFocus() != before)
                openWindow->showFocused();
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

} // namespace

std::unique_ptr<SettingsWindow> SettingsWindow::make(Host host)
{
    return std::make_unique<Window>(std::move(host));
}

std::vector<std::wstring> monitorLabels(const std::vector<MonitorName>& monitors)
{
    std::vector<std::wstring> labels;
    for (size_t i = 0; i < monitors.size(); ++i) {
        const std::wstring& name   = monitors[i].name;
        int                 number = 0, count = 0;
        for (size_t j = 0; j < monitors.size(); ++j) {
            if (monitors[j].name != name)
                continue;
            ++count;
            if (j <= i)
                ++number;
        }
        std::wstring label;
        for (const wchar_t c : name.empty() ? std::wstring(L"Monitor") : name) {
            label += c;
            if (c == L'&')   // or it would underline the next letter
                label += c;
        }
        if (count > 1)
            label += L" (" + std::to_wstring(number) + L")";
        labels.push_back(std::move(label));
    }
    return labels;
}

} // namespace cx::wet
