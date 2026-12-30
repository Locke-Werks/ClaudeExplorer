#include "check.h"

#include "shell/gdiplus_all.h"
#include "shell/menu.h"
#include "shell/settings_window.h"
#include "shell/shell.h"
#include "shell/shortcut.h"
#include "shell/system.h"
#include "shell/theme.h"
#include "shell/tray_icon.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <thread>

#include <commctrl.h>

// Nothing in here reaches the user's desktop: windows live on a desktop of their
// own, the tray and the shortcut are stand-ins, and the registry is a private
// hive in a file. With WETWARE_SHELL_PICTURES set to a folder, the pictures of
// the settings window go there.

using namespace cx::wet;
namespace fs = std::filesystem;

namespace {

// ---------------------------------------------------------------- helpers

class Folder {
public:
    Folder()
    {
        static int next = 0;
        path_ = fs::temp_directory_path() / (L"wetware-shell-" + std::to_wstring(GetCurrentProcessId()) +
                                             L"-" + std::to_wstring(next++));
        fs::create_directories(path_);
    }
    ~Folder()
    {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    Folder(const Folder&)            = delete;
    Folder& operator=(const Folder&) = delete;
    fs::path operator/(const wchar_t* name) const { return path_ / name; }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

void write(const fs::path& file, const std::string& text)
{
    std::ofstream(file, std::ios::binary) << text;
}

std::string read(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

// A registry of our own in a file, which nobody else sees.
class Hive {
public:
    Hive()
    {
        const LONG made = RegLoadAppKeyW((folder_ / L"test.hive").c_str(), &root_, KEY_ALL_ACCESS,
                                         REG_PROCESS_APPKEY, 0);
        if (made != ERROR_SUCCESS)
            root_ = nullptr;
        CHECK(root_ != nullptr);
    }
    ~Hive()
    {
        if (root_)
            RegCloseKey(root_);
    }
    Hive(const Hive&)            = delete;
    Hive& operator=(const Hive&) = delete;
    HKEY root() const { return root_; }

    void text(const std::wstring& key, const wchar_t* name, const std::wstring& value)
    {
        CHECK(RegSetKeyValueW(root_, key.c_str(), name, REG_SZ, value.c_str(),
                              static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
    }
    std::wstring text(const wchar_t* key, const wchar_t* name)
    {
        wchar_t buffer[512]{};
        DWORD   bytes = sizeof(buffer);
        return RegGetValueW(root_, key, name, RRF_RT_REG_SZ, nullptr, buffer, &bytes) == ERROR_SUCCESS
                   ? buffer
                   : L"";
    }

private:
    Folder folder_;   // goes after the hive is closed
    HKEY   root_ = nullptr;
};

constexpr wchar_t kRun[]      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kApproved[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

const std::vector<LookName> kLooks = {{"cortex", L"Cortex"}, {"substrate", L"Substrate"}, {"orrery", L"Orrery"}};

// Runs on a desktop that is never shown.
void onPrivateDesktop(const std::function<void()>& work)
{
    std::thread([&work] {
        const std::wstring name = L"WetwareShellTest" + std::to_wstring(GetCurrentProcessId());
        const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        CHECK(desktop != nullptr);
        if (!desktop)
            return;
        if (SetThreadDesktop(desktop)) {
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            work();
        } else {
            CHECK(!"SetThreadDesktop");
        }
        CloseDesktop(desktop);
    }).join();
}

void pump(DWORD forMs = 0)
{
    const ULONGLONG end = GetTickCount64() + forMs;
    do {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (forMs)
            Sleep(5);
    } while (GetTickCount64() < end);
}

// A shell with a stand-in for everything outside.
struct Bench {
    explicit Bench(bool dark = false, UINT dpi = 96, bool run = true)
    {
        window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
        events.changed = [this](const Settings& s) {
            changes.push_back(s);
            onDisk.push_back(loadSettings(file));
        };
        events.quit         = [this] { ++quits; };
        events.hooksMissing = [this] { return hooksMissing; };
        events.installHooks = [this] { return installWorks; };
        events.monitors     = [this] { return monitors; };

        system.notifyIcon = [this](DWORD what, NOTIFYICONDATAW* data) {
            if (what == NIM_ADD && refuseIcon)
                return false;
            if (what == NIM_MODIFY && !iconThere)
                return false;
            if (what == NIM_ADD)
                iconThere = true;
            if (what == NIM_DELETE)
                iconThere = false;
            if (what == NIM_SETVERSION)
                iconVersion = data->uVersion;
            if (what == NIM_ADD || what == NIM_MODIFY) {
                tip  = data->szTip;
                icon = data->hIcon;
                tray = data->uCallbackMessage;
            }
            calls.push_back(what);
            return true;
        };
        system.registerHotKey = [this](HWND, int id, UINT modifiers, UINT key) {
            hotKeyId = id;
            if (!(modifiers & MOD_NOREPEAT) || taken == Shortcut{modifiers & ~MOD_NOREPEAT, key})
                return false;
            held = Shortcut{modifiers & ~MOD_NOREPEAT, key};
            return true;
        };
        system.unregisterHotKey = [this](HWND, int) {
            held.reset();
            return true;
        };
        system.startsWithWindows   = [this] { return starts; };
        system.setStartWithWindows = [this](bool on) {
            starts = on;
            return true;
        };
        system.claudeExplorer = [this] { return explorer; };
        system.open           = [this](const std::wstring& path) { opened = path; };
        system.dark           = [dark] { return dark; };
        system.dpi            = dpi;
        if (run)
            start();
    }
    ~Bench()
    {
        shell.reset();
        CHECK(!iconThere);
        CHECK(!held.has_value());
        DestroyWindow(window);
    }

    void start() { shell = Shell::start(window, kLooks, file, events, system); }

    bool send(UINT msg, WPARAM wp, LPARAM lp = 0)
    {
        LRESULT result = 0;
        return shell->handle(msg, wp, lp, result);
    }
    bool command(UINT id) { return send(WM_COMMAND, id); }

    HWND settings() const { return FindWindowW(kSettingsClass, nullptr); }
    HWND control(int id) const { return GetDlgItem(settings(), id); }
    void click(int id)
    {
        SendMessageW(control(id), BM_CLICK, 0, 0);
        pump();
    }
    bool checked(int id) const { return SendMessageW(control(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
    std::wstring text(int id) const
    {
        wchar_t buffer[256]{};
        GetWindowTextW(control(id), buffer, ARRAYSIZE(buffer));
        return buffer;
    }
    bool visible(int id) const { return IsWindowVisible(control(id)) != 0; }

    // One key with modifiers, as the keyboard would send it to the focus.
    void press(UINT key, bool control = false, bool alt = false, bool shift = false)
    {
        BYTE keys[256]{};
        GetKeyboardState(keys);
        const auto set = [&](int vk, bool down) { keys[vk] = down ? 0x80 : 0; };
        set(VK_CONTROL, control);
        set(VK_MENU, alt);
        set(VK_SHIFT, shift);
        SetKeyboardState(keys);
        PostMessageW(GetFocus(), alt ? WM_SYSKEYDOWN : WM_KEYDOWN, key, 1);
        pumpWithKeys(keys);
        set(VK_CONTROL, false);
        set(VK_MENU, false);
        set(VK_SHIFT, false);
        SetKeyboardState(keys);
    }

    Folder       folder;
    std::wstring file = (folder / L"Wetware" / L"settings.json").wstring();
    HWND         window = nullptr;

    Shell::Events events;
    Shell::System system;

    std::vector<Settings>    changes, onDisk;
    std::vector<MonitorName> monitors = {{L"a", L"DELL U3225QE"}, {L"b", L"LG ULTRAGEAR"}};
    bool                     hooksMissing = false, installWorks = true, starts = false;
    int                      quits = 0;
    std::wstring             explorer, opened;

    bool                    iconThere = false, refuseIcon = false;
    UINT                    iconVersion = 0, tray = 0;
    std::wstring            tip;
    HICON                   icon = nullptr;
    std::vector<DWORD>      calls;
    std::optional<Shortcut> held, taken;
    int                     hotKeyId = 0;

    std::unique_ptr<Shell> shell;

private:
    // Taking a message from the queue brings the real state of the keys back.
    static void pumpWithKeys(BYTE (&keys)[256])
    {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            SetKeyboardState(keys);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
};

// ---------------------------------------------------------------- pictures

using Picture = std::unique_ptr<Gdiplus::Bitmap>;

Picture pictureOf(HWND window)
{
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    pump(300);   // hover and check marks fade
    RECT r{};
    GetClientRect(window, &r);
    const HDC     screen = GetDC(nullptr);
    const HDC     dc     = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, r.right, r.bottom);
    const HGDIOBJ old    = SelectObject(dc, bitmap);
    CHECK(PrintWindow(window, dc, PW_CLIENTONLY));
    SelectObject(dc, old);
    Picture picture(Gdiplus::Bitmap::FromHBITMAP(bitmap, nullptr));
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return picture;
}

void keep(Gdiplus::Bitmap& picture, const std::wstring& name)
{
    wchar_t folder[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"WETWARE_SHELL_PICTURES", folder, ARRAYSIZE(folder)) == 0)
        return;
    const CLSID png = {0x557CF406, 0x1A04, 0x11D3, {0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E}};
    fs::create_directories(folder);
    CHECK(picture.Save((fs::path(folder) / (name + L".png")).c_str(), &png) == Gdiplus::Ok);
}

COLORREF pixel(Gdiplus::Bitmap& picture, int x, int y)
{
    Gdiplus::Color c;
    picture.GetPixel(x, y, &c);
    return RGB(c.GetR(), c.GetG(), c.GetB());
}

} // namespace

// -------------------------------------------------------------------- settings

TEST(settingsRoundTrip)
{
    const Folder folder;
    const auto   file = (folder / L"settings.json").wstring();
    Settings     s;
    s.look          = "abyss";
    s.hidden        = true;
    s.changeLooks   = true;
    s.changeMinutes = 45;
    s.only30        = true;
    s.dimQuiet      = true;
    s.hide         = {MOD_CONTROL | MOD_SHIFT, VK_F9};
    s.monitorsOff   = {L"\\\\?\\DISPLAY#DEL4321#5&1", L"M\u00FCnchen \"2\""};
    CHECK(saveSettings(file, s));
    CHECK(loadSettings(file) == s);
    CHECK(saveSettings(file, Settings()));
    CHECK(loadSettings(file) == Settings());

    size_t files = 0;
    for (const auto& entry : fs::directory_iterator(folder.path())) {
        (void)entry;
        ++files;
    }
    CHECK(files == 1);   // nothing left of the file in between
}

TEST(settingsMissing)
{
    const Folder folder;
    const auto   file = (folder / L"a" / L"b" / L"settings.json").wstring();
    CHECK(loadSettings(file) == Settings());
    Settings s;
    s.look = "orrery";
    CHECK(saveSettings(file, s));   // makes the folders
    CHECK(loadSettings(file) == s);
    CHECK(!saveSettings(L"", s));
}

TEST(settingsBroken)
{
    const Folder folder;
    const auto   file = folder / L"settings.json";
    for (const char* text : {"", "{", "[]", "null", "{\"look\":\"abyss\"", "\x01\x02"}) {
        write(file, text);
        CHECK_NOTE(loadSettings(file.wstring()) == Settings(), text);
    }
    Settings s;
    s.hidden = true;
    CHECK(saveSettings(file.wstring(), s));
    CHECK(loadSettings(file.wstring()) == s);
}

TEST(settingsBadFieldCostsOnlyItself)
{
    const Folder folder;
    const auto   file = folder / L"settings.json";
    write(file, "\xEF\xBB\xBF{\"look\":7,\"hidden\":true,\"changeMinutes\":\"x\",\"only30\":1,\"dimQuiet\":1,"
                "\"hide\":{\"modifiers\":0,\"key\":67},\"monitorsOff\":[\"a\",3,\"\",\"b\"]}");
    const Settings s = loadSettings(file.wstring());
    CHECK(s.look == "cortex");
    CHECK(s.hidden);
    CHECK(s.changeMinutes == 30);
    CHECK(!s.only30);
    CHECK(!s.dimQuiet);
    CHECK(s.hide == Shortcut());   // C alone would take the letter from everybody
    CHECK((s.monitorsOff == std::vector<std::wstring>{L"a", L"b"}));

    write(file, "{\"changeMinutes\":0}");
    CHECK(loadSettings(file.wstring()).changeMinutes == 1);
    write(file, "{\"changeMinutes\":999999999999}");
    CHECK(loadSettings(file.wstring()).changeMinutes == 1440);
}

TEST(settingsKeepUnknownFields)
{
    const Folder folder;
    const auto   file = folder / L"settings.json";
    write(file, "{\"later\":{\"x\":[1,0.10]},\"look\":\"abyss\",\"hide\":{\"key\":87,\"modifiers\":3,\"side\":\"left\"}}");
    Settings s = loadSettings(file.wstring());
    s.only30   = true;
    CHECK(saveSettings(file.wstring(), s));
    const std::string text = read(file);
    CHECK(has(text, "\"later\""));
    CHECK(has(text, "0.10"));
    CHECK(has(text, "\"side\": \"left\""));
    CHECK(loadSettings(file.wstring()) == s);
}

TEST(settingsDoNotOverwriteWhatCannotBeRead)
{
    const Folder folder;
    const auto   file = folder / L"settings.json";
    write(file, "{\"later\":1}");
    const HANDLE locked = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(locked != INVALID_HANDLE_VALUE);
    CHECK(!saveSettings(file.wstring(), Settings()));
    CloseHandle(locked);
    CHECK(read(file) == "{\"later\":1}");
}

// -------------------------------------------------------------------- shortcut

TEST(shortcutTexts)
{
    CHECK(shortcutText(Shortcut()) == L"Ctrl+Alt+W");
    CHECK(shortcutText({MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F10}) == L"Ctrl+Alt+Shift+F10");
    CHECK(shortcutText({MOD_CONTROL | MOD_SHIFT, VK_PRIOR}) == L"Ctrl+Shift+Page Up");
    CHECK(shortcutText({MOD_CONTROL | MOD_ALT, VK_NUMPAD5}) == L"Ctrl+Alt+Num 5");
    CHECK(shortcutText({MOD_CONTROL | MOD_ALT, '7'}) == L"Ctrl+Alt+7");
    CHECK(modifiersText(MOD_ALT | MOD_CONTROL) == L"Ctrl+Alt+");
}

TEST(shortcutUsable)
{
    CHECK(usable(Shortcut()));
    CHECK(usable({MOD_CONTROL, VK_F9}));
    CHECK(usable({MOD_ALT | MOD_SHIFT, 'K'}));
    CHECK(!usable({0, 'K'}));
    CHECK(!usable({MOD_SHIFT, 'K'}));
    CHECK(!usable({MOD_CONTROL, 'C'}));
    CHECK(!usable({MOD_ALT, VK_F4}));
    CHECK(!usable({MOD_SHIFT, VK_F9}));
    CHECK(!usable({MOD_CONTROL | MOD_ALT, VK_F12}));
    CHECK(!usable({MOD_CONTROL | MOD_ALT, VK_DELETE}));
    CHECK(!usable({MOD_CONTROL | MOD_WIN, 'K'}));
    CHECK(!usable({MOD_CONTROL | MOD_ALT, VK_SHIFT}));
    CHECK(!usable({MOD_CONTROL | MOD_ALT, VK_TAB}));
}

// -------------------------------------------------------------------- menu

TEST(menuAsDesigned)
{
    Settings   s;
    const auto items = menuItems(s, kLooks, true, true);
    CHECK(items.size() == 6);
    if (items.size() != 6)
        return;
    CHECK(items[0].text == L"&Hide wallpaper" && items[0].shortcut == L"Ctrl+Alt+W");
    CHECK(items[1].text == L"&Look" && items[1].kind == MenuItem::Kind::Submenu);
    CHECK(items[2].text == L"&Dim what is quiet" && items[2].kind == MenuItem::Kind::Check);
    CHECK(!items[2].marked);
    CHECK(items[3].text == L"&Settings...");
    CHECK(items[4].text == L"&Open Claude Explorer");
    CHECK(items[5].text == L"&Quit");

    const auto& looks = items[1].children;
    CHECK(looks.size() == 4);
    CHECK(looks[0].text == L"Cortex" && looks[0].marked && looks[0].kind == MenuItem::Kind::Radio);
    CHECK(looks[1].text == L"Substrate" && !looks[1].marked);
    CHECK(looks[3].text == L"Change every 30 &minutes" && looks[3].kind == MenuItem::Kind::Check);
    CHECK(!looks[3].marked);
}

TEST(menuFollowsTheState)
{
    Settings s;
    s.hidden        = true;
    s.look          = "orrery";
    s.changeLooks   = true;
    s.changeMinutes = 1;
    s.dimQuiet      = true;
    const auto items = menuItems(s, kLooks, false, false);
    CHECK(items.size() == 5);
    CHECK(items[2].marked);
    CHECK(items[0].text == L"S&how wallpaper" && items[0].shortcut.empty());
    CHECK(items[1].children[2].marked && !items[1].children[0].marked);
    CHECK(items[1].children[3].marked && items[1].children[3].text == L"Change every &minute");
    CHECK(tooltipText(s, kLooks) == L"Wetware: hidden");
    s.hidden = false;
    CHECK(tooltipText(s, kLooks) == L"Wetware: Orrery");
}

TEST(menuIsReal)
{
    const MenuHandle menu = makeMenu(menuItems(Settings(), {{"a", L"This & that"}, {"cortex", L"Cortex"}}, true, false));
    CHECK(menu != nullptr);
    CHECK(GetMenuItemCount(menu.get()) == 5);
    wchar_t text[64]{};
    GetMenuStringW(menu.get(), 0, text, ARRAYSIZE(text), MF_BYPOSITION);
    CHECK(std::wstring(text) == L"&Hide wallpaper\tCtrl+Alt+W");

    const HMENU looks = GetSubMenu(menu.get(), 1);
    CHECK(GetMenuItemCount(looks) == 3);
    MENUITEMINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask  = MIIM_FTYPE | MIIM_STATE | MIIM_ID;
    CHECK(GetMenuItemInfoW(looks, 1, TRUE, &info));
    CHECK((info.fType & MFT_RADIOCHECK) && (info.fState & MFS_CHECKED) && info.wID == kMenuLookFirst + 1);
    GetMenuStringW(looks, 0, text, ARRAYSIZE(text), MF_BYPOSITION);
    CHECK(std::wstring(text) == L"This && that");
}

// -------------------------------------------------------------------- system

TEST(runKey)
{
    Hive hive;
    if (!hive.root())
        return;
    CHECK(!runValueSet(hive.root()));
    CHECK(setRunValue(hive.root(), false, L""));   // off already
    CHECK(!setRunValue(hive.root(), true, L""));
    CHECK(setRunValue(hive.root(), true, L"C:\\Program Files\\Locke Werks\\Wetware\\Wetware.exe"));
    CHECK(runValueSet(hive.root()));
    CHECK(hive.text(kRun, L"Wetware") == L"\"C:\\Program Files\\Locke Werks\\Wetware\\Wetware.exe\"");

    // Switched off in Task Manager.
    const BYTE off[12] = {3};
    CHECK(RegSetKeyValueW(hive.root(), kApproved, L"Wetware", REG_BINARY, off, sizeof(off)) == ERROR_SUCCESS);
    CHECK(!runValueSet(hive.root()));
    CHECK(setRunValue(hive.root(), true, L"C:\\Wetware.exe"));
    CHECK(runValueSet(hive.root()));

    CHECK(setRunValue(hive.root(), false, L""));
    CHECK(!runValueSet(hive.root()));
    CHECK(hive.text(kRun, L"Wetware").empty());
}

TEST(findsAnInstalledProgram)
{
    const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\";
    const Folder       folder;
    write(folder / L"ClaudeExplorer.exe", "x");
    const auto expected = (folder / L"ClaudeExplorer.exe").wstring();
    const auto find     = [](const Hive& hive) {
        return installedProgram(hive.root(), 0, L"Claude Explorer", L"ClaudeExplorer.exe");
    };

    Hive byFolder;
    if (!byFolder.root())
        return;
    CHECK(find(byFolder).empty());
    byFolder.text(key + L"Other", L"DisplayName", L"Something else");
    byFolder.text(key + L"Other", L"InstallLocation", folder.path().wstring());
    CHECK(find(byFolder).empty());
    byFolder.text(key + L"{1}", L"DisplayName", L"Claude Explorer");
    byFolder.text(key + L"{1}", L"InstallLocation", L"C:\\gone");
    CHECK(find(byFolder).empty());
    byFolder.text(key + L"{1}", L"InstallLocation", L"\"" + folder.path().wstring() + L"\"");
    CHECK(find(byFolder) == expected);

    Hive byIcon;
    byIcon.text(key + L"{1}", L"DisplayName", L"Claude Explorer");
    byIcon.text(key + L"{1}", L"DisplayIcon", expected + L",0");
    CHECK(find(byIcon) == expected);
}

TEST(dimmedIconIsGrayAndFainter)
{
    const Drawing    drawing;
    const HICON      shield = LoadIconW(nullptr, IDI_WARNING);
    const IconHandle dim    = dimmedIcon(shield, 20);
    CHECK(dim != nullptr);
    if (!dim)
        return;
    ICONINFO info{};
    CHECK(GetIconInfo(dim.get(), &info));
    BITMAP bitmap{};
    GetObjectW(info.hbmColor, sizeof(bitmap), &bitmap);
    CHECK(bitmap.bmWidth == 20 && bitmap.bmHeight == 20);
    std::vector<DWORD> pixels(400);
    BITMAPINFO         wanted{};
    wanted.bmiHeader.biSize     = sizeof(wanted.bmiHeader);
    wanted.bmiHeader.biWidth    = 20;
    wanted.bmiHeader.biHeight   = -20;
    wanted.bmiHeader.biPlanes   = 1;
    wanted.bmiHeader.biBitCount = 32;
    const HDC dc = GetDC(nullptr);
    CHECK(GetDIBits(dc, info.hbmColor, 0, 20, pixels.data(), &wanted, DIB_RGB_COLORS) == 20);
    ReleaseDC(nullptr, dc);
    DWORD most = 0;
    bool  gray = true;
    for (const DWORD p : pixels) {
        most = std::max(most, p >> 24);
        gray = gray && (p & 0xFF) == ((p >> 8) & 0xFF) && (p & 0xFF) == ((p >> 16) & 0xFF);
    }
    CHECK(gray);
    CHECK(most > 60 && most < 130);
    DeleteObject(info.hbmColor);
    DeleteObject(info.hbmMask);
}

// -------------------------------------------------------------------- shell

TEST(shellTrayAndCommands)
{
    onPrivateDesktop([] {
        Bench b;
        CHECK(b.iconThere && b.iconVersion == NOTIFYICON_VERSION_4);
        CHECK(b.tip == L"Wetware: Cortex");
        CHECK(b.held == Shortcut());

        const HICON shown = b.icon;
        CHECK(shown != nullptr);
        CHECK(b.send(WM_HOTKEY, static_cast<WPARAM>(b.hotKeyId)));
        CHECK(b.shell->settings().hidden && b.tip == L"Wetware: hidden");
        CHECK(b.changes.size() == 1 && b.changes[0].hidden);
        CHECK(!b.onDisk[0].hidden);   // hiding did not wait for the disk
        CHECK(loadSettings(b.file).hidden);
        CHECK(!b.send(WM_HOTKEY, 1));

        CHECK(b.command(kMenuHide));
        CHECK(!b.shell->settings().hidden);
        CHECK(b.command(kMenuLookFirst + 2));
        CHECK(b.shell->settings().look == "orrery" && b.tip == L"Wetware: Orrery");
        CHECK(b.onDisk.back().look == "orrery");   // everything else is saved first
        CHECK(b.command(kMenuChange) && b.shell->settings().changeLooks);

        // Takes effect at once and is remembered.
        CHECK(!b.shell->settings().dimQuiet);
        CHECK(b.command(kMenuDim) && b.shell->settings().dimQuiet);
        CHECK(b.changes.back().dimQuiet && loadSettings(b.file).dimQuiet);
        CHECK(b.command(kMenuDim) && !b.shell->settings().dimQuiet);
        CHECK(!b.changes.back().dimQuiet && !loadSettings(b.file).dimQuiet);

        const size_t before = b.changes.size();
        b.shell->setLook("orrery");
        b.shell->setLook("no such look");
        CHECK(b.changes.size() == before);
        b.shell->setLook("substrate");
        CHECK(b.changes.size() == before + 1);

        CHECK(b.command(kMenuExplorer) && b.opened.empty());
        b.explorer = L"C:\\x\\ClaudeExplorer.exe";
        CHECK(b.command(kMenuExplorer) && b.opened == b.explorer);
        CHECK(b.command(kMenuQuit) && b.quits == 1);
        CHECK(!b.command(12));
    });
}

TEST(shellAddsTheIconAgain)
{
    onPrivateDesktop([] {
        Bench b;
        b.iconThere = false;   // Explorer went and came back
        b.calls.clear();
        b.send(RegisterWindowMessageW(L"TaskbarCreated"), 0);
        CHECK(b.iconThere);
        CHECK((b.calls == std::vector<DWORD>{NIM_ADD, NIM_SETVERSION}));

        b.iconThere  = false;
        b.refuseIcon = true;
        b.send(RegisterWindowMessageW(L"TaskbarCreated"), 0);
        CHECK(!b.iconThere);
        b.refuseIcon = false;
        pump(2300);
        CHECK(b.iconThere);
    });
}

TEST(shellKeepsHiddenAndUnknownLook)
{
    onPrivateDesktop([] {
        Bench b(false, 96, false);
        fs::create_directories(fs::path(b.file).parent_path());
        write(b.file, "{\"look\":\"from later\",\"hidden\":true}");
        b.start();
        CHECK(b.shell->settings().hidden && b.tip == L"Wetware: hidden");
        CHECK(b.shell->settings().look == "cortex");
        CHECK(b.changes.empty());
    });
}

TEST(shellForgetsALookThatIsGone)
{
    onPrivateDesktop([] {
        Bench b(false, 96, false);
        fs::create_directories(fs::path(b.file).parent_path());
        write(b.file, "{\"look\":\"gone\",\"changeLooks\":true,\"changeMinutes\":30}");
        b.start();
        CHECK(b.shell->settings().look == "cortex" && b.tip == L"Wetware: Cortex");
        CHECK(b.shell->settings().changeLooks && b.shell->settings().changeMinutes == 30);

        // Whatever is saved next no longer has it.
        CHECK(b.command(kMenuDim));
        CHECK(loadSettings(b.file).look == "cortex" && !has(read(b.file), "gone"));

        // The timed change goes on, and nothing unknown gets in that way.
        b.shell->setLook("gone");
        CHECK(b.shell->settings().look == "cortex");
        b.shell->setLook("substrate");
        CHECK(loadSettings(b.file).look == "substrate" && loadSettings(b.file).changeLooks);
    });
}

// -------------------------------------------------------------------- window

TEST(windowAppliesAtOnce)
{
    onPrivateDesktop([] {
        Bench b;
        b.command(kMenuSettings);
        pump();
        const HWND window = b.settings();
        CHECK(window != nullptr);
        b.command(kMenuSettings);
        CHECK(FindWindowExW(nullptr, window, kSettingsClass, nullptr) == nullptr);   // only one

        CHECK(b.text(kIdMonitorFirst) == L"DELL U3225QE");
        CHECK(b.checked(kIdMonitorFirst) && b.checked(kIdMonitorFirst + 1));
        b.click(kIdMonitorFirst + 1);
        CHECK((loadSettings(b.file).monitorsOff == std::vector<std::wstring>{L"b"}));
        b.click(kIdMonitorFirst + 1);
        CHECK(loadSettings(b.file).monitorsOff.empty());

        CHECK(b.checked(kIdAutomatic));
        b.click(kIdOnly30);
        CHECK(loadSettings(b.file).only30 && !b.checked(kIdAutomatic));
        b.click(kIdStart);
        CHECK(b.starts && b.checked(kIdStart));
        b.click(kIdChange);
        CHECK(loadSettings(b.file).changeLooks);
        b.command(kMenuChange);   // from the menu, while the window is open
        CHECK(!b.checked(kIdChange));

        SetWindowTextW(b.control(kIdMinutes), L"1");
        SetWindowTextW(b.control(kIdMinutes), L"15");
        CHECK(b.shell->settings().changeMinutes == 30);
        pump(900);
        CHECK(loadSettings(b.file).changeMinutes == 15);
        SetFocus(b.control(kIdMinutes));
        SetWindowTextW(b.control(kIdMinutes), L"");
        SetFocus(b.control(kIdChange));
        CHECK(b.text(kIdMinutes) == L"15");

        SetWindowTextW(b.control(kIdMinutes), L"20");   // closed before the wait is over
        SendMessageW(window, WM_CLOSE, 0, 0);
        CHECK(b.settings() == nullptr);
        CHECK(loadSettings(b.file).changeMinutes == 20);
        b.command(kMenuSettings);
        CHECK(b.text(kIdMinutes) == L"20");
    });
}

TEST(windowKeyboard)
{
    onPrivateDesktop([] {
        Bench b;
        b.command(kMenuSettings);
        pump();
        const std::vector<int> order = {kIdMonitorFirst, kIdMonitorFirst + 1, kIdChange, kIdMinutes,
                                        kIdAutomatic,    kIdStart,            kIdShortcut};
        for (const int id : order) {
            CHECK_NOTE(GetDlgCtrlID(GetFocus()) == id, std::to_string(GetDlgCtrlID(GetFocus())));
            b.press(VK_TAB);
        }
        CHECK(GetDlgCtrlID(GetFocus()) == kIdMonitorFirst);

        SetFocus(b.control(kIdAutomatic));
        b.press(VK_DOWN);
        CHECK(GetDlgCtrlID(GetFocus()) == kIdOnly30 && b.shell->settings().only30);

        SetFocus(b.control(kIdMinutes));
        SetWindowTextW(b.control(kIdMinutes), L"5");
        b.press(VK_RETURN);
        CHECK(b.shell->settings().changeMinutes == 5);
        b.press(VK_ESCAPE);
        CHECK(b.settings() == nullptr);
    });
}

TEST(windowRecordsAShortcut)
{
    onPrivateDesktop([] {
        Bench b;
        b.command(kMenuSettings);
        pump();
        CHECK(b.text(kIdShortcut) == L"Ctrl+Alt+W" && !b.visible(kIdShortcutNote));

        SetFocus(b.control(kIdShortcut));
        b.press(VK_RETURN);
        CHECK(b.text(kIdShortcut) == L"Press the new shortcut");
        CHECK(!b.held);   // so that the old one can be pressed without hiding anything
        CHECK(b.visible(kIdShortcutNote));

        b.press('K', true);
        CHECK(b.shell->settings().hide == Shortcut());
        b.taken = Shortcut{MOD_CONTROL | MOD_ALT, 'K'};
        b.press('K', true, true);
        CHECK(b.shell->settings().hide == Shortcut());
        CHECK(b.text(kIdShortcutNote) == L"Ctrl+Alt+K is used by another program. Press a different one.");
        b.press('J', true, true);
        CHECK(b.text(kIdShortcut) == L"Ctrl+Alt+J");
        CHECK((b.held == Shortcut{MOD_CONTROL | MOD_ALT, 'J'}));
        CHECK((loadSettings(b.file).hide == Shortcut{MOD_CONTROL | MOD_ALT, 'J'}));
        CHECK(!b.visible(kIdShortcutNote));

        b.click(kIdShortcut);
        b.press(VK_ESCAPE);
        CHECK(b.text(kIdShortcut) == L"Ctrl+Alt+J" && b.held && b.settings());
        b.click(kIdShortcut);
        b.press(VK_TAB);   // leaves, and the old one works again
        CHECK(b.held && GetFocus() == b.control(kIdMonitorFirst));
        b.click(kIdShortcut);
        SendMessageW(b.settings(), WM_CLOSE, 0, 0);
        CHECK(b.held.has_value());
    });
}

TEST(windowSaysWhenTheShortcutIsTaken)
{
    onPrivateDesktop([] {
        Bench b(false, 96, false);
        b.taken = Shortcut();
        b.start();
        CHECK(!b.held);
        b.command(kMenuSettings);
        CHECK(b.text(kIdShortcutNote) == L"Ctrl+Alt+W is used by another program. Select it to choose another.");
        CHECK(b.visible(kIdShortcutNote));
    });
}

TEST(windowOffersTheHooks)
{
    onPrivateDesktop([] {
        Bench b;
        b.command(kMenuSettings);
        CHECK(!b.visible(kIdInstall) && !b.visible(kIdHooksNote));
        SendMessageW(b.settings(), WM_CLOSE, 0, 0);

        b.hooksMissing = true;
        b.installWorks = false;
        b.command(kMenuSettings);
        CHECK(b.visible(kIdInstall) && b.visible(kIdHooksNote));
        b.click(kIdInstall);
        CHECK(b.visible(kIdInstall));
        CHECK(b.text(kIdHooksNote) == L"The hooks could not be installed. You can try again.");
        b.installWorks = true;
        b.click(kIdInstall);
        CHECK(!b.visible(kIdInstall));
        CHECK(b.text(kIdHooksNote) == L"The hooks are installed.");
        CHECK(GetFocus() != b.control(kIdInstall));
    });
}

TEST(windowFollowsTheMonitors)
{
    CHECK((monitorLabels({{L"a", L"X"}, {L"b", L"Y & Z"}, {L"c", L"X"}, {L"d", L""}}) ==
           std::vector<std::wstring>{L"X (1)", L"Y && Z", L"X (2)", L"Monitor"}));
    onPrivateDesktop([] {
        Bench b;
        b.command(kMenuSettings);
        b.click(kIdMonitorFirst + 1);
        b.monitors = {{L"b", L"LG ULTRAGEAR"}};
        SendMessageW(b.settings(), WM_DISPLAYCHANGE, 32, 0);
        pump(600);
        CHECK(b.text(kIdMonitorFirst) == L"LG ULTRAGEAR" && !b.checked(kIdMonitorFirst));
        CHECK(b.control(kIdMonitorFirst + 1) == nullptr);
    });
}

TEST(windowScrollsWhenTheMonitorIsLow)
{
    onPrivateDesktop([] {
        const Drawing drawing;
        Bench         b(true, 192);
        for (int i = 0; i < 40; ++i)
            b.monitors.push_back({std::to_wstring(i), L"Monitor " + std::to_wstring(i)});
        b.command(kMenuSettings);
        pump();
        const HWND window = b.settings();
        const auto inView = [&](int id) {
            RECT r{}, client{};
            GetWindowRect(b.control(id), &r);
            MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&r), 2);
            GetClientRect(window, &client);
            return r.top >= 0 && r.bottom <= client.bottom;
        };
        CHECK(GetWindowLongPtrW(window, GWL_STYLE) & WS_VSCROLL);
        CHECK(inView(kIdMonitorFirst) && !inView(kIdShortcut));
        b.press(VK_TAB);
        SetFocus(b.control(kIdMonitorFirst));
        b.press(VK_TAB, false, false, true);   // backwards from the first is the last
        CHECK(GetDlgCtrlID(GetFocus()) == kIdShortcut && inView(kIdShortcut));
        keep(*pictureOf(window), L"dark-200-scrolled");
        b.press(VK_TAB);
        CHECK(inView(kIdMonitorFirst));
    });
}

TEST(windowSaysWhenItCannotSave)
{
    onPrivateDesktop([] {
        Bench b(false, 96, false);
        b.file = (b.folder / L"in the way" / L"settings.json").wstring();
        write(b.folder / L"in the way", "a file where the folder should be");
        b.start();
        b.command(kMenuSettings);
        CHECK(!b.visible(kIdSaveNote));
        b.click(kIdOnly30);
        CHECK(b.shell->settings().only30 && b.visible(kIdSaveNote));
    });
}

TEST(windowPictures)
{
    onPrivateDesktop([] {
        const Drawing drawing;
        for (const bool dark : {false, true}) {
            for (const UINT dpi : {96u, 144u}) {
                const std::wstring name = (dark ? L"dark-" : L"light-") + std::to_wstring(dpi * 100 / 96);
                Bench              b(dark, dpi);
                b.command(kMenuSettings);
                b.click(kIdChange);
                b.click(kIdMonitorFirst + 1);
                const Picture  picture = pictureOf(b.settings());
                const COLORREF corner  = pixel(*picture, 2, 2);
                CHECK(corner == (dark ? RGB(0x20, 0x20, 0x20) : RGB(0xF3, 0xF3, 0xF3)));
                CHECK(picture->GetWidth() >= 520 * dpi / 96);
                keep(*picture, name);

                // Everything that can appear, with the keyboard in use.
                b.hooksMissing = true;
                b.taken        = Shortcut{MOD_CONTROL | MOD_ALT, 'K'};
                SendMessageW(b.settings(), WM_CLOSE, 0, 0);
                b.command(kMenuSettings);
                b.press(VK_TAB);
                b.press(VK_TAB);
                b.click(kIdShortcut);
                SetFocus(b.control(kIdShortcut));
                b.press('K', true, true);
                keep(*pictureOf(b.settings()), name + L"-notes");
            }
        }
    });
}
