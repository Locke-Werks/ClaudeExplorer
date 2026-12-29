#pragma once

#include <string>

#include <windows.h>

// The registry parts with their place as an argument, so that a test can work on
// a key of its own.
namespace cx::wet {

// `root` stands for HKEY_CURRENT_USER.
bool runValueSet(HKEY root);
bool setRunValue(HKEY root, bool on, const std::wstring& exe);

// The program `exe` of the product `name` among the uninstall entries under
// `root`, empty when none has it on disk.
std::wstring installedProgram(HKEY root, REGSAM view, const std::wstring& name,
                              const std::wstring& exe);

// Starts a program with the rights of the user, also when this one has more.
void openAsUser(const std::wstring& exe);

} // namespace cx::wet
