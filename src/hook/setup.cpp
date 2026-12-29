#include "setup.h"

#include "hook.h"

#include <windows.h>
#include <restartmanager.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <cstdio>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace cx::hook {
namespace {

constexpr const wchar_t* kAppFile  = L"Wetware.exe";
constexpr const wchar_t* kRunValue = L"Wetware";
constexpr const wchar_t* kRunKey   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

// Where Windows notes that the user switched the entry off in Task Manager. Left
// behind, it would keep a later install from starting with Windows.
constexpr const wchar_t* kApprovedKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

// How long an ended process may take to be gone, after the restart manager's own
// 30 seconds.
constexpr DWORD kExitWaitMs = 5000;

struct Handle {
    HANDLE h = nullptr;

    explicit Handle(HANDLE handle) : h(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    Handle(Handle&& other) noexcept : h(std::exchange(other.h, nullptr)) {}
    Handle& operator=(Handle&&) = delete;
    ~Handle()
    {
        if (h)
            CloseHandle(h);
    }
};

int failed(const char* what, LSTATUS code)
{
    std::fprintf(stderr, "wetware: %s: error %ld\n", what, static_cast<long>(code));
    return 1;
}

bool sameText(std::wstring_view a, std::wstring_view b)
{
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

// The same file, whatever way its path is written: case, short names, links.
bool sameFile(const fs::path& a, const fs::path& b)
{
    if (sameText(a.native(), b.native()))
        return true;
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

fs::path appPath()
{
    const fs::path self = selfPath();
    return self.empty() ? fs::path() : self.parent_path() / kAppFile;
}

struct Running {
    Handle            process;
    RM_UNIQUE_PROCESS id{};
};

// Every Wetware.exe of this session that runs from `exe`. One that cannot be
// opened belongs to somebody else, and is left out.
std::vector<Running> runningCopies(const fs::path& exe)
{
    std::vector<Running> found;

    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session))
        return found;

    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot.h)
        return found;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot.h, &entry); more;
         more      = Process32NextW(snapshot.h, &entry)) {
        DWORD theirs = 0;
        if (!sameText(entry.szExeFile, kAppFile)
            || !ProcessIdToSessionId(entry.th32ProcessID, &theirs) || theirs != session) {
            continue;
        }

        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE,
                                   entry.th32ProcessID));
        if (!process.h)
            continue;

        std::wstring path(32768, L'\0');
        DWORD        length = static_cast<DWORD>(path.size());
        if (!QueryFullProcessImageNameW(process.h, 0, path.data(), &length))
            continue;
        path.resize(length);
        if (!sameFile(path, exe))
            continue;

        FILETIME created{}, ended{}, kernel{}, user{};
        if (!GetProcessTimes(process.h, &created, &ended, &kernel, &user))
            continue;

        found.push_back({ std::move(process), { entry.th32ProcessID, created } });
    }
    return found;
}

// True when a Run value starts `exe`. Written with quotes or without, and with
// or without arguments behind it.
bool starts(std::wstring_view command, const fs::path& exe)
{
    const std::wstring& path = exe.native();

    std::wstring_view plain = command;
    if (plain.starts_with(L'"'))
        plain.remove_prefix(1);
    if (plain.size() >= path.size() && sameText(plain.substr(0, path.size()), path)) {
        const std::wstring_view rest = plain.substr(path.size());
        if (rest.empty() || rest.front() == L'"' || rest.front() == L' ')
            return true;
    }

    int          count = 0;
    LPWSTR*      parts = CommandLineToArgvW(std::wstring(command).c_str(), &count);
    const bool   same  = parts && count > 0 && sameFile(parts[0], exe);
    LocalFree(parts);
    return same;
}

LSTATUS removeValue(HKEY root, const wchar_t* key)
{
    const LSTATUS result = RegDeleteKeyValueW(root, key, kRunValue);
    return result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND ? ERROR_SUCCESS
                                                                            : result;
}

int autostartOffIn(HKEY root, const fs::path& exe)
{
    // Read with room for any path. RegGetValueW expands %VARIABLES% on the way.
    std::wstring  command(32768, L'\0');
    DWORD         bytes = static_cast<DWORD>(command.size() * sizeof(wchar_t));
    const LSTATUS read  = RegGetValueW(root, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr,
                                       command.data(), &bytes);

    if (read == ERROR_SUCCESS) {
        command.resize(wcsnlen(command.c_str(), command.size()));
        if (!starts(command, exe)) {
            std::printf("  another copy of Wetware starts with Windows; left as it is\n");
            return 0;
        }
        if (const LSTATUS gone = removeValue(root, kRunKey); gone != ERROR_SUCCESS)
            return failed("cannot remove the Run value", gone);
        std::printf("  Wetware no longer starts with Windows\n");
    } else if (read == ERROR_FILE_NOT_FOUND || read == ERROR_PATH_NOT_FOUND) {
        std::printf("  Wetware does not start with Windows\n");
    } else {
        return failed("cannot read the Run value", read);
    }

    if (const LSTATUS gone = removeValue(root, kApprovedKey); gone != ERROR_SUCCESS)
        return failed("cannot remove the StartupApproved value", gone);
    return 0;
}

} // namespace

int closeApp()
{
    const fs::path exe = appPath();
    if (exe.empty())
        return failed("cannot resolve this executable's own path", ERROR_PATH_NOT_FOUND);

    const std::vector<Running> running = runningCopies(exe);
    if (running.empty()) {
        std::printf("  Wetware is not running\n");
        return 0;
    }

    // By process and not by file. Whoever else has the file open, such as Explorer
    // reading its icon, would be on the list and closed as well.
    std::vector<RM_UNIQUE_PROCESS> ids;
    for (const Running& r : running)
        ids.push_back(r.id);

    DWORD   session = 0;
    wchar_t key[CCH_RM_SESSION_KEY + 1]{};
    if (const DWORD rc = RmStartSession(&session, 0, key); rc != ERROR_SUCCESS)
        return failed("cannot reach the restart manager", static_cast<LSTATUS>(rc));

    DWORD rc = RmRegisterResources(session, 0, nullptr, static_cast<UINT>(ids.size()),
                                   ids.data(), 0, nullptr);
    if (rc == ERROR_SUCCESS)
        rc = RmShutdown(session, RmForceShutdown, nullptr);
    RmEndSession(session);

    // The processes themselves say whether it worked, not the return value.
    for (const Running& r : running) {
        if (WaitForSingleObject(r.process.h, kExitWaitMs) != WAIT_OBJECT_0)
            return failed("Wetware is still running", static_cast<LSTATUS>(rc));
    }
    std::printf("  Wetware was closed\n");
    return 0;
}

int autostartOff()
{
    const fs::path exe = appPath();
    if (exe.empty())
        return failed("cannot resolve this executable's own path", ERROR_PATH_NOT_FOUND);

    const fs::path root = testRoot();
    if (root.empty())
        return autostartOffIn(HKEY_CURRENT_USER, exe);

    HKEY          hive = nullptr;
    const LSTATUS rc   = RegLoadAppKeyW((root / "registry.dat").c_str(), &hive,
                                        KEY_READ | KEY_WRITE, 0, 0);
    if (rc != ERROR_SUCCESS)
        return failed("cannot open the test hive", rc);
    const int result = autostartOffIn(hive, exe);
    RegCloseKey(hive);
    return result;
}

} // namespace cx::hook
