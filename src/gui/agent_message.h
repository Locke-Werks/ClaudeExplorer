#pragma once

#include <cstdint>
#include <string>
#include <vector>

// One session telling another something, as the canvas shows it: that it happened
// and between whom. What was said is nowhere in here on purpose.
namespace cx::gui {

struct AgentMessage {
    std::string  id;     // the tool_use_id of the SendMessage call, always the same
    std::string  from;   // session ids, as on the cards
    std::string  to;
    std::int64_t atMs = 0;
};

// What one look for messages came to.
struct MessageLook {
    std::vector<AgentMessage> messages;   // new since the last look, oldest first

    // Something is under way that can become a message any moment, so the next
    // look should not wait for a directory to change.
    bool pending = false;
};

} // namespace cx::gui
