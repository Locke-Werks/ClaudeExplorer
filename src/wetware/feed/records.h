#pragma once

#include "fs.h"
#include "scene/scene.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Everything that the transcripts say of the last hour, one Record for each thing that
// was done, was said or happened. The hook log has the rest, see scene_keeper.cpp.
namespace cx::wet {

struct Record {
    std::string  id;        // tool_use_id of a call, else made from the record and never twice
    NodeKind     kind = NodeKind::Other;
    std::string  name;      // as nodeName() makes it, clean
    std::string  object;    // clean, one line. May be empty
    Outcome      outcome = Outcome::None;
    std::int64_t atMs  = 0;
    std::int64_t endMs = 0;
};

// What a tool is, by its name. Unknown ones are Tool.
NodeKind kindOfTool(std::string_view tool);
// What stands beside the node of a call: "Bash", "TaskUpdate", and for an MCP tool
// "server: tool".
std::string nameOfTool(std::string_view tool);
// What a call is about, short: the file name without its folder, the first words of the
// command, the pattern, the host, the receiver. `summary` is the line the hook wrote.
std::string objectOfTool(std::string_view tool, std::string_view summary);

// Reads the transcripts as they grow. A file is read once from where the hour begins, and
// after that only what was added. Nothing in here throws for a broken line.
class RecordReader {
public:
    RecordReader();
    ~RecordReader();

    struct Source {
        fs::path    file;
        std::string session, agent;   // agent empty for the session's own transcript
    };

    // Reads what is new in these. Files that are no longer named are forgotten. At most
    // about kBudget bytes in one call, so that the first reading of many long files does
    // not hold up the feed. True when a record is new or changed.
    bool poll(const std::vector<Source>& sources, std::int64_t nowMs);
    // Whether poll() stopped at its budget and wants to be called again at once.
    bool more() const;

    // By time, oldest first. Null for one that is not read.
    const std::vector<Record>* of(const std::string& session, const std::string& agent) const;

    static constexpr std::size_t  kBudget = 8u << 20;
    static constexpr std::int64_t kHourMs = 3'600'000;

private:
    struct File;
    std::map<fs::path, std::unique_ptr<File>> files_;
    bool                                      more_ = false;
};

} // namespace cx::wet
