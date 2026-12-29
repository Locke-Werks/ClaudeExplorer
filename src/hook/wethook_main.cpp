#include "hook.h"
#include "setup.h"
#include "strutil.h"

#include <string>
#include <vector>

// wethook.exe, Wetware's receiver. What main.cpp says about cxhook.exe holds
// here too: with no argument there is nothing to do before the receiver runs.
int main(int argc, char** argv)
{
    std::vector<std::string> args;
    args.reserve(argc > 1 ? static_cast<std::size_t>(argc - 1) : 0);
    for (int i = 1; i < argc; ++i)
        args.emplace_back(argv[i]);

    if (!args.empty() && cx::iequals(args[0], "close"))
        return cx::hook::closeApp();
    if (!args.empty() && cx::iequals(args[0], "autostart-off"))
        return cx::hook::autostartOff();

    return cx::hook::run(args);
}
