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

// A metric line begins with a local timestamp. Other words on the line are
// ignored; each name/value pair is kept, including step.
ParseResult parse_log_line(std::string_view line);

}  // namespace tmon
