#include "shell/system.h"

#include "shell/shell.h"

#include <filesystem>
#include <system_error>
#include <vector>

#include <shellapi.h>
#include <shlobj.h>

namespace cx::wet {
namespace {

constexpr wchar_t kRunKey[]    = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kUninstall[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
constexpr wchar_t kValue[]     = L"Wetware";

// Where Task Manager and the Settings app note that the user switched a Run
// entry off. Not documented. Without it the check mark would claim a start that
// does not happen; if the format ever changes, only that is lost.
constexpr wchar_t kApproved[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

class Key {
public:
    Key() = default;
    ~Key()
    {
        if (key_)
            RegCloseKey(key_);
    }
    Key(const Key&)            = delete;
    Key& operator=(const Key&) = delete;

    HKEY  get() const { return key_; }
    HKEY* put() { return &key_; }

private:
    HKEY key_ = nullptr;
};

std::wstring readText(HKEY key, const wchar_t* name)
{
    DWORD bytes = 0;
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS)
        return {};
    std::wstring text(bytes / sizeof(wchar_t) + 1, L'\0');
    bytes = static_cast<DWORD>(text.size() * sizeof(wchar_t));
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, text.data(), &bytes) !=
        ERROR_SUCCESS)
        return {};
    text.resize(wcsnlen(text.c_str(), text.size()));
    return text;
}

bool switchedOff(HKEY root)
{
    BYTE        data[64]{};
    DWORD       bytes  = sizeof(data);
    const LONG  result = RegGetValueW(root, kApproved, kValue, RRF_RT_REG_BINARY, nullptr, data, &bytes);
    return result == ERROR_SUCCESS && bytes > 0 && (data[0] & 1) != 0;
}

bool isFile(const std::filesystem::path& path)
{
    std::error_code error;
    return std::filesystem::is_regular_file(path, error);
}

std::wstring withoutQuotes(std::wstring text)
{
    std::erase(text, L'"');
    return text;
}

bool elevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION elevation{};
    DWORD           bytes = 0;
    const BOOL ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &bytes);
    CloseHandle(token);
    return ok && elevation.TokenIsElevated != 0;
}

} // namespace

bool runValueSet(HKEY root)
{
    const LONG found = RegGetValueW(root, kRunKey, kValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr);
    return found == ERROR_SUCCESS && !switchedOff(root);
}

bool setRunValue(HKEY root, bool on, const std::wstring& exe)
{
    if (on && exe.empty())
        return false;

    Key key;
    if (RegCreateKeyExW(root, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, key.put(), nullptr) !=
        ERROR_SUCCESS)
        return false;
    if (!on) {
        const LONG gone = RegDeleteValueW(key.get(), kValue);
        return gone == ERROR_SUCCESS || gone == ERROR_FILE_NOT_FOUND;
    }

    const std::wstring command = L"\"" + exe + L"\"";
    const DWORD        bytes   = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
    if (RegSetValueExW(key.get(), kValue, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(command.c_str()), bytes) != ERROR_SUCCESS)
        return false;
    // The user has just switched it on, which outweighs an earlier off.
    if (switchedOff(root))
        RegDeleteKeyValueW(root, kApproved, kValue);
    return true;
}

bool startsWithWindows() { return runValueSet(HKEY_CURRENT_USER); }

bool setStartWithWindows(bool on, const std::wstring& exe)
{
    return setRunValue(HKEY_CURRENT_USER, on, exe);
}

std::wstring installedProgram(HKEY root, REGSAM view, const std::wstring& name,
                              const std::wstring& exe)
{
    Key all;
    if (RegOpenKeyExW(root, kUninstall, 0, KEY_READ | view, all.put()) != ERROR_SUCCESS)
        return {};

    for (DWORD i = 0;; ++i) {
        wchar_t    entry[256]{};
        DWORD      length = ARRAYSIZE(entry);
        const LONG next =
            RegEnumKeyExW(all.get(), i, entry, &length, nullptr, nullptr, nullptr, nullptr);
        if (next == ERROR_NO_MORE_ITEMS)
            return {};
        if (next != ERROR_SUCCESS)
            continue;

        Key one;
        if (RegOpenKeyExW(all.get(), entry, 0, KEY_READ | view, one.put()) != ERROR_SUCCESS ||
            readText(one.get(), L"DisplayName") != name)
            continue;

        const std::wstring folder = withoutQuotes(readText(one.get(), L"InstallLocation"));
        if (!folder.empty() && isFile(std::filesystem::path(folder) / exe))
            return (std::filesystem::path(folder) / exe).wstring();

        // "C:\...\Program.exe,0"
        std::wstring icon = withoutQuotes(readText(one.get(), L"DisplayIcon"));
        if (const size_t comma = icon.rfind(L','); comma != std::wstring::npos)
            icon.resize(comma);
        const std::filesystem::path program(icon);
        if (_wcsicmp(program.filename().c_str(), exe.c_str()) == 0 && isFile(program))
            return icon;
    }
}

std::wstring claudeExplorerPath()
{
    constexpr wchar_t kExe[] = L"ClaudeExplorer.exe";

    // The usual place first. It spares reading some hundred registry keys each
    // time the menu opens.
    PWSTR folder = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &folder))) {
        const auto usual = std::filesystem::path(folder) / L"Locke Werks" / L"Claude Explorer" / kExe;
        CoTaskMemFree(folder);
        if (isFile(usual))
            return usual.wstring();
    }

    std::wstring found =
        installedProgram(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, L"Claude Explorer", kExe);
    if (found.empty())
        found = installedProgram(HKEY_CURRENT_USER, 0, L"Claude Explorer", kExe);
    return found;
}

void openAsUser(const std::wstring& exe)
{
    const std::wstring quoted = L"\"" + exe + L"\"";
    const std::wstring folder = std::filesystem::path(exe).parent_path().wstring();

    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask  = SEE_MASK_FLAG_NO_UI;
    info.nShow  = SW_SHOWNORMAL;
    std::wstring explorer;
    if (elevated()) {
        // A child of an elevated program is elevated too. Explorer hands the
        // start to the one that is already running, which is not.
        wchar_t      windows[MAX_PATH]{};
        const UINT   length = GetWindowsDirectoryW(windows, ARRAYSIZE(windows));
        if (length == 0 || length >= ARRAYSIZE(windows))
            return;
        explorer          = std::wstring(windows) + L"\\explorer.exe";
        info.lpFile       = explorer.c_str();
        info.lpParameters = quoted.c_str();
    } else {
        info.lpFile      = exe.c_str();
        info.lpDirectory = folder.c_str();
    }
    ShellExecuteExW(&info);
}

} // namespace cx::wet
