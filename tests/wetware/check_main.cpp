#include "check.h"

#include <cstring>

namespace cx::check {

namespace {
int gFailed = 0;
}

std::vector<Case>& cases()
{
    static std::vector<Case> all;
    return all;
}

void fail(const char* file, int line, const std::string& what)
{
    ++gFailed;
    std::printf("  %s(%d): %s\n", file, line, what.c_str());
    std::fflush(stdout);
}

} // namespace cx::check

int main(int argc, char** argv)
{
    int ran = 0, bad = 0;
    for (const cx::check::Case& c : cx::check::cases()) {
        if (argc > 1 && !std::strstr(c.name, argv[1]))
            continue;
        const int before = cx::check::gFailed;
        std::printf("%s\n", c.name);
        std::fflush(stdout);
        c.run();
        ++ran;
        bad += cx::check::gFailed != before;
    }
    std::printf("%d tests, %d failed\n", ran, bad);
    return ran == 0 || bad > 0 ? 1 : 0;
}
