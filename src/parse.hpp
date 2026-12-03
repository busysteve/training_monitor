#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tmon {

struct Field {
  std::string name;
  double value = 0;
};

struct Parsed {
  std::string timestamp;
  std::int64_t stamp_ms = -1;
  std::vector<Field> fields;
};

struct ParseResult {
  bool blank = false;
  std::optional<Parsed> sample;
};

// Metric lines are either a local timestamp plus name/value pairs (other words
// on that line are ignored) or a line that is only name/value pairs.
ParseResult parse_log_line(std::string_view line);

}  // namespace tmon
