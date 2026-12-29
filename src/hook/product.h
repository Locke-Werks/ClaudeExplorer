#pragma once

// Which program this build of the receiver is.
//
// Claude Explorer and Wetware each bring a receiver of their own, built from the
// same source, and both register in the same settings.json. Everything that
// tells the two apart is here. An entry belongs to a product when it carries
// that product's marker or runs a file of that product's name, so as long as no
// two products share either, installing or removing one leaves the other alone.
//
// The values for Claude Explorer are on disk on every machine that has it. They
// never change.
namespace cx::hook {

struct Product {
    const char* title;      // what a person calls the app
    const char* program;    // how a person starts the receiver
    const char* file;       // its file name, one of the two signs of an entry
    const char* marker;     // the key in every entry it writes, the other sign
    const char* prefix;     // in front of an error on stderr
    const char* verbs;      // what it takes, for the usage line
    const char* logFolder;  // under %LOCALAPPDATA%

    // Beside settings.json. Apart, because two receivers that write the same
    // temporary file at the same moment would rename a mix of both into place.
    const char* backupSuffix;
    const char* tempSuffix;
};

#ifdef CX_HOOK_WETWARE
inline constexpr Product kProduct{
    .title        = "Wetware",
    .program      = "wethook",
    .file         = "wethook.exe",
    .marker       = "_wetware",
    .prefix       = "wetware",
    .verbs        = "install|uninstall|status|close|autostart-off",
    .logFolder    = "Wetware",
    .backupSuffix = ".wet-backup",
    .tempSuffix   = ".wet-tmp",
};
#else
inline constexpr Product kProduct{
    .title        = "Claude Explorer",
    .program      = "cxhook",
    .file         = "cxhook.exe",
    .marker       = "_claudeexplorer",
    .prefix       = "claudeexplorer",
    .verbs        = "install|uninstall|status",
    .logFolder    = "ClaudeExplorer",
    .backupSuffix = ".cx-backup",
    .tempSuffix   = ".cx-tmp",
};
#endif

} // namespace cx::hook
