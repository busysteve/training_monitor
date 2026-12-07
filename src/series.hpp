#pragma once

#include "parse.hpp"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace tmon {

struct Point {
  double x = 0;
  double y = 0;
};

struct Series {
  std::string name;
  std::uint32_t color = 0xE6EDF3;
  std::deque<Point> points;
};

struct Range {
  double lo = 0;
  double hi = 1;
};

// Expands a flat or tight span so the series can use the full chart height.
Range padded_range(double lo, double hi);

// Padded min/max of points whose x is inside [xmin, xmax].
Range y_limits(const std::deque<Point>& points, double xmin, double xmax);

enum class DeltaTone { Neutral, Good, Bad };

// Loss-like fields read a drop as good. Learning rate stays neutral.
DeltaTone delta_tone(const std::string& name, double delta);

std::uint32_t series_color(const std::string& name, int index);

class Feed {
 public:
  static constexpr int kMaxSeries = 12;
  static constexpr std::size_t kMaxPoints = 500000;

  void ingest(std::string_view line);
  void set_eof(bool eof);

  const std::vector<Series>& series() const { return series_; }
  const std::string& timestamp() const { return timestamp_; }
  std::optional<double> epoch() const { return epoch_; }
  std::optional<double> step() const { return step_; }
  int accepted() const { return accepted_; }
  int skipped() const { return skipped_; }
  int hidden_series() const { return static_cast<int>(hidden_names_.size()); }
  bool eof() const { return eof_; }

  // Accepted samples per second from the first timestamp to the latest.
  std::optional<double> sample_rate() const;

  double xmin() const;
  double xmax() const;

 private:
  Series* find(const std::string& name);
  Series& add(const std::string& name);
  void note_hidden(const std::string& name);

  std::vector<Series> series_;
  std::vector<std::string> hidden_names_;
  std::string timestamp_;
  std::optional<double> epoch_;
  std::optional<double> step_;
  std::int64_t first_ms_ = -1;
  std::int64_t last_ms_ = -1;
  int accepted_ = 0;
  int skipped_ = 0;
  bool eof_ = false;
};

}  // namespace tmon
