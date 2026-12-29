#pragma once

#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// A test program for one part of Wetware, without Qt.
//
//     TEST(oneThing) { CHECK(1 + 1 == 2); }
//
// The file's main comes from check_main.cpp. Without arguments every test runs,
// with one only those whose name contains it.
namespace cx::check {

struct Case {
    const char* name;
    void (*run)();
};
std::vector<Case>& cases();
void               fail(const char* file, int line, const std::string& what);

struct Add {
    Add(const char* name, void (*run)()) { cases().push_back({name, run}); }
};

} // namespace cx::check

#define TEST(name)                                                                                 \
    static void                   test_##name();                                                   \
    static const cx::check::Add   add_##name(#name, test_##name);                                  \
    static void                   test_##name()

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x))                                                                                  \
            cx::check::fail(__FILE__, __LINE__, #x);                                               \
    } while (false)

#define CHECK_NOTE(x, note)                                                                        \
    do {                                                                                           \
        if (!(x))                                                                                  \
            cx::check::fail(__FILE__, __LINE__, std::string(#x) + ": " + (note));                  \
    } while (false)
