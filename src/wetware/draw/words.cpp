#include "draw/core.h"
#include "scene/text_maker.h"

#include <algorithm>
#include <cstdio>

namespace cx::wet {
namespace {

std::string thousands(std::int64_t n)
{
    char b[32];
    if (n >= 1'000'000)
        std::snprintf(b, sizeof b, "%.2fM", n / 1e6);
    else
        std::snprintf(b, sizeof b, "%lldk", static_cast<long long>((n + 500) / 1000));
    return b;
}

std::string ago(std::int64_t ms)
{
    const long long s = std::max<std::int64_t>(ms, 0) / 1000;
    char            b[32];
    if (s < 60)
        std::snprintf(b, sizeof b, "%llds", s);
    else if (s < 3600)
        std::snprintf(b, sizeof b, "%lldm", s / 60);
    else
        std::snprintf(b, sizeof b, "%lldh %lldm", s / 3600, s / 60 % 60);
    return b;
}

} // namespace

float presence(const Life& life, std::int64_t now)
{
    float p = 1;
    if (life.bornMs)
        p = ease(static_cast<float>(now - life.bornMs) / kEnterMs);
    if (life.goneMs)
        p = std::min(p, 1 - ease(static_cast<float>(now - life.goneMs) / kLeaveMs));
    return p;
}

std::int64_t sinceSeen(const Scene& s, std::int64_t atMs, std::int64_t now)
{
    constexpr std::int64_t kNever = 1'000'000'000'000;
    return atMs == 0 || atMs > now || atMs < s.quietBeforeMs ? kNever : now - atMs;
}

Text stateLine(const Session& s, std::int64_t now, bool context)
{
    std::string o;
    switch (s.state) {
    case State::Working: o = "working"; break;
    case State::NeedsYou: o = "waiting for you"; break;
    case State::Awaiting: o = s.awaits.empty() ? "waiting on background work" : s.awaits.str(); break;
    case State::Idle: o = "idle"; break;
    }
    if (s.state != State::Working && s.state != State::Awaiting && s.lastMs)
        o += " " + ago(now - s.lastMs);
    if (context && s.context >= 0)
        o += "  " + thousands(s.contextTokens) + " context";
    return TextMaker::make(std::move(o));
}

Text contextText(const Session& s)
{
    return s.context < 0 ? Text() : TextMaker::make(thousands(s.contextTokens));
}

Text doneText(const TaskList& t)
{
    return TextMaker::make(std::to_string(t.done) + "/" + std::to_string(t.items.size()));
}

std::vector<Text> wrap(const Metrics& m, Font f, float size, const Text& t, float maxW, int lines)
{
    const auto width = [&](const std::string& s) {
        float w = 0;
        Canvas::forEach(s, [&](char32_t c) { w += m.advance(f, c); });
        return w * size;
    };

    std::vector<std::string> out;
    const std::string&       s = t.str();
    std::size_t              i = 0;
    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ')
            ++i;
        std::size_t end = s.find(' ', i);
        if (end == std::string::npos)
            end = s.size();
        if (end == i)
            break;
        const std::string word = s.substr(i, end - i);
        i                      = end;

        if (!out.empty()) {
            const std::string longer = out.back() + " " + word;
            // The last line takes all that is left. Canvas::text cuts it.
            if (static_cast<int>(out.size()) >= lines || width(longer) <= maxW) {
                out.back() = longer;
                continue;
            }
        }
        out.push_back(word);
    }

    std::vector<Text> r;
    for (std::string& line : out)
        r.push_back(TextMaker::make(std::move(line)));
    return r;
}

} // namespace cx::wet
