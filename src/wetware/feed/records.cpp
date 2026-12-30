#include "feed/records.h"

namespace cx::wet {

struct RecordReader::File {
    std::vector<Record> records;
};

RecordReader::RecordReader()  = default;
RecordReader::~RecordReader() = default;

NodeKind    kindOfTool(std::string_view) { return NodeKind::Tool; }
std::string nameOfTool(std::string_view tool) { return std::string(tool); }
std::string objectOfTool(std::string_view, std::string_view summary) { return std::string(summary); }

bool RecordReader::poll(const std::vector<Source>&, std::int64_t) { return false; }
bool RecordReader::more() const { return more_; }

const std::vector<Record>* RecordReader::of(const std::string&, const std::string&) const { return nullptr; }

} // namespace cx::wet
