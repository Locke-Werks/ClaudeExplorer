#include "shell/shell.h"

#include "json.h"
#include "shell/shortcut.h"
#include "strutil.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>

#include <shlobj.h>

namespace cx::wet {
namespace {

constexpr LONGLONG kLargestFile = 1 << 20;

// Virus scanners and backup programs hold a new file for a moment.
constexpr int   kTries   = 5;
constexpr DWORD kRetryMs = 20;

class File {
public:
    explicit File(HANDLE h) : h_(h) {}
    ~File()
    {
        if (valid())
            CloseHandle(h_);
    }
    File(const File&)            = delete;
    File& operator=(const File&) = delete;

    bool   valid() const { return h_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return h_; }

private:
    HANDLE h_;
};

enum class Read { Ok, Missing, Failed };

Read readFile(const std::wstring& path, std::string* out)
{
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < kTries; ++i) {
        h = CreateFileW(path.c_str(), GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE)
            break;
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            return Read::Missing;
        if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED)
            return Read::Failed;
        Sleep(kRetryMs);
    }
    const File file(h);
    if (!file.valid())
        return Read::Failed;

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size) || size.QuadPart > kLargestFile)
        return Read::Failed;
    out->resize(static_cast<size_t>(size.QuadPart));
    DWORD got = 0;
    if (!ReadFile(file.get(), out->data(), static_cast<DWORD>(out->size()), &got, nullptr))
        return Read::Failed;
    out->resize(got);
    return Read::Ok;
}

// The document as an object. A file that is not one counts as empty.
Read readObject(const std::wstring& path, json::Value* out)
{
    *out = json::makeObject({});
    std::string text;
    const Read  read = readFile(path, &text);
    if (read != Read::Ok)
        return read;

    std::string_view view = text;
    if (view.starts_with("\xEF\xBB\xBF"))   // Notepad may have added one
        view.remove_prefix(3);
    json::Value value;
    std::string error;
    if (json::parse(view, &value, &error) && value.type == json::Value::Type::Object)
        *out = std::move(value);
    return Read::Ok;
}

void readBool(const json::Value& o, std::string_view key, bool* out)
{
    const json::Value* v = o.find(key);
    if (v && v->type == json::Value::Type::Bool)
        *out = v->boolean;
}

std::optional<std::int64_t> readInt(const json::Value& o, std::string_view key)
{
    const json::Value* v = o.find(key);
    if (v && v->type == json::Value::Type::Number && v->isInteger)
        return v->integer;
    return std::nullopt;
}

void put(json::Value* o, std::string_view key, json::Value value)
{
    for (auto& [name, old] : o->object) {
        if (name == key) {
            old = std::move(value);
            return;
        }
    }
    o->object.emplace_back(std::string(key), std::move(value));
}

bool writeWhole(const std::wstring& path, const std::string& text)
{
    const File file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.valid())
        return false;
    DWORD put = 0;
    return WriteFile(file.get(), text.data(), static_cast<DWORD>(text.size()), &put, nullptr) &&
           put == text.size() && FlushFileBuffers(file.get());
}

} // namespace

std::wstring settingsFile()
{
    PWSTR         folder = nullptr;
    const HRESULT hr     = SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &folder);
    std::wstring  path;
    if (SUCCEEDED(hr))
        path = std::wstring(folder) + L"\\Wetware\\settings.json";
    CoTaskMemFree(folder);
    return path;
}

Settings loadSettings(const std::wstring& file)
{
    Settings    s;
    json::Value o;
    if (readObject(file, &o) != Read::Ok)
        return s;

    const json::Value* look = o.find("look");
    if (look && look->type == json::Value::Type::String && !look->string.empty())
        s.look = look->string;

    readBool(o, "hidden", &s.hidden);
    readBool(o, "changeLooks", &s.changeLooks);
    readBool(o, "only30", &s.only30);
    readBool(o, "dimQuiet", &s.dimQuiet);
    if (const auto minutes = readInt(o, "changeMinutes")) {
        s.changeMinutes = static_cast<int>(
            std::clamp<std::int64_t>(*minutes, kFewestMinutes, kMostMinutes));
    }

    if (const json::Value* hide = o.find("hide")) {
        const auto modifiers = readInt(*hide, "modifiers");
        const auto key       = readInt(*hide, "key");
        if (modifiers && key && *modifiers >= 0 && *modifiers <= 0xF && *key > 0 && *key <= 0xFE) {
            const Shortcut wanted{static_cast<UINT>(*modifiers), static_cast<UINT>(*key)};
            if (usable(wanted))
                s.hide = wanted;
        }
    }

    const json::Value* off = o.find("monitorsOff");
    if (off && off->type == json::Value::Type::Array) {
        for (const json::Value& id : off->array) {
            if (id.type == json::Value::Type::String && !id.string.empty())
                s.monitorsOff.push_back(widen(id.string));
        }
    }
    return s;
}

bool saveSettings(const std::wstring& file, const Settings& s)
{
    if (file.empty())
        return false;

    // Start from what is there, so that fields this version does not know stay.
    json::Value o;
    if (readObject(file, &o) == Read::Failed)
        return false;

    put(&o, "look", json::makeString(s.look));
    put(&o, "hidden", json::makeBool(s.hidden));
    put(&o, "changeLooks", json::makeBool(s.changeLooks));
    put(&o, "changeMinutes", json::makeInt(s.changeMinutes));
    put(&o, "only30", json::makeBool(s.only30));
    put(&o, "dimQuiet", json::makeBool(s.dimQuiet));

    const json::Value* oldHide = o.find("hide");
    json::Value        hide    = oldHide && oldHide->type == json::Value::Type::Object
                                     ? *oldHide
                                     : json::makeObject({});
    put(&hide, "modifiers", json::makeInt(s.hide.modifiers));
    put(&hide, "key", json::makeInt(s.hide.key));
    put(&o, "hide", std::move(hide));

    std::vector<json::Value> off;
    for (const std::wstring& id : s.monitorsOff)
        off.push_back(json::makeString(narrow(id)));
    put(&o, "monitorsOff", json::makeArray(std::move(off)));

    std::error_code ignored;   // a folder that is missing shows when writing fails
    std::filesystem::create_directories(std::filesystem::path(file).parent_path(), ignored);

    const std::wstring fresh = file + L"." + std::to_wstring(GetCurrentProcessId()) + L".new";
    if (!writeWhole(fresh, json::dumpPretty(o) + "\n")) {
        DeleteFileW(fresh.c_str());
        return false;
    }
    for (int i = 0; i < kTries; ++i) {
        if (MoveFileExW(fresh.c_str(), file.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        Sleep(kRetryMs);
    }
    DeleteFileW(fresh.c_str());
    return false;
}

} // namespace cx::wet
