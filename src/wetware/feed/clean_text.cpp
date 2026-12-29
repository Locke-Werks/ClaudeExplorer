#include "feed/clean_text.h"

namespace cx::wet {
namespace {

// The character at `at` and how many bytes it takes, 0 bytes when it is not
// valid UTF-8.
struct Decoded {
    char32_t    c     = 0;
    std::size_t bytes = 0;
};

Decoded decode(std::string_view s, std::size_t at)
{
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(s[i]); };

    const unsigned char first = byte(at);
    if (first < 0x80)
        return {first, 1};

    const std::size_t count = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : 2;
    if (first < 0xC2 || first > 0xF4 || at + count > s.size())
        return {};

    char32_t c = first & (0x7Fu >> count);
    for (std::size_t i = 1; i < count; ++i) {
        if ((byte(at + i) & 0xC0) != 0x80)
            return {};
        c = (c << 6) | (byte(at + i) & 0x3Fu);
    }
    const bool tooLong   = (count == 3 && c < 0x800) || (count == 4 && c < 0x10000);
    const bool surrogate = c >= 0xD800 && c <= 0xDFFF;
    if (tooLong || surrogate || c > 0x10FFFF)
        return {};
    return {c, count};
}

bool turnsWriting(char32_t c)
{
    return c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069);
}

// Behind the escape character at `at`: "[0;31m" and the like go as a whole.
std::size_t afterEscape(std::string_view s, std::size_t at)
{
    ++at;
    if (at >= s.size() || s[at] != '[')
        return at;
    for (++at; at < s.size(); ++at) {
        if (s[at] >= 0x40 && s[at] <= 0x7E)
            return at + 1;
    }
    return at;
}

} // namespace

std::string cleanText(std::string_view s, std::size_t most)
{
    std::string out;
    for (std::size_t at = 0; at < s.size();) {
        const Decoded d = decode(s, at);
        if (d.bytes == 0) {
            ++at;
            continue;
        }
        if (d.c == 0x1B) {
            at = afterEscape(s, at);
            continue;
        }

        const bool space   = d.c == '\n' || d.c == '\r' || d.c == '\t' || d.c == 0x2028 || d.c == 0x2029;
        const bool control = d.c < 0x20 || (d.c >= 0x7F && d.c < 0xA0) || d.c == 0xFEFF || turnsWriting(d.c);
        const std::size_t bytes = space ? 1 : control ? 0 : d.bytes;
        if (out.size() + bytes > most)
            break;
        if (space)
            out += ' ';
        else if (!control)
            out.append(s.substr(at, d.bytes));
        at += d.bytes;
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

std::string shortTool(std::string_view name)
{
    const std::size_t at = name.rfind("__");
    if (at != std::string_view::npos && at + 2 < name.size())
        name.remove_prefix(at + 2);
    return std::string(name);
}

std::string shortToolLine(std::string_view line)
{
    const std::size_t end = line.find(' ');
    if (end == std::string_view::npos)
        return shortTool(line);
    return shortTool(line.substr(0, end)) + std::string(line.substr(end));
}

} // namespace cx::wet
