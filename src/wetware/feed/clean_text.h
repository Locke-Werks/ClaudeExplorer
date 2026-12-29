#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// Words on their way from a file into the scene.
namespace cx::wet {

inline constexpr std::size_t kMostText = 400;   // bytes

// One line of valid UTF-8 without control characters, terminal sequences or
// marks that turn the direction of writing, cut to `most` bytes between two
// characters. Line breaks and tabs become spaces, spaces at the end go.
std::string cleanText(std::string_view s, std::size_t most = kMostText);

// "mcp__some_server__report" is "report".
std::string shortTool(std::string_view name);

// The same for "tool  what it was given", as AgentCard::activity has it.
std::string shortToolLine(std::string_view line);

} // namespace cx::wet
