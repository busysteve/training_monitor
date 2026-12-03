#include "series.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace tmon {

Range padded_range(double lo, double hi) {
  if (!std::isfinite(lo) || !std::isfinite(hi) || lo > hi) return {0, 1};
  const double span = hi - lo;
  if (span == 0) {
    const double pad = std::max(std::abs(hi) * 0.05, 1e-12);
    return {hi - pad, hi + pad};
  }
  // A little headroom so the stroke does not sit on the frame.
  const double pad = span * 0.08;
  return {lo - pad, hi + pad};
}

Range y_limits(const std::deque<Point>& points, double xmin, double xmax) {
  double lo = std::numeric_limits<double>::infinity();
  double hi = -std::numeric_limits<double>::infinity();
  int count = 0;
  for (const Point& point : points) {
    if (point.x < xmin || point.x > xmax || !std::isfinite(point.y)) continue;
    lo = std::min(lo, point.y);
    hi = std::max(hi, point.y);
    ++count;
  }
  if (count == 0) return {0, 1};
  return padded_range(lo, hi);
}

namespace {

bool lower_is_better(const std::string& name) {
  return name == "loss" || name == "recon" || name == "eval_ce" || name == "best_eval_ce" ||
         name == "perplexity" || name == "grad_norm" || name == "kl";
}

bool higher_is_better(const std::string& name) { return name == "reward"; }

}  // namespace

DeltaTone delta_tone(const std::string& name, double delta) {
  if (!(delta > 0) && !(delta < 0)) return DeltaTone::Neutral;
  if (lower_is_better(name)) return delta < 0 ? DeltaTone::Good : DeltaTone::Bad;
  if (higher_is_better(name)) return delta > 0 ? DeltaTone::Good : DeltaTone::Bad;
  return DeltaTone::Neutral;
}

std::uint32_t series_color(const std::string& name, int index) {
  if (name == "loss") return 0x3DDC97;
  if (name == "recon") return 0x2DD4BF;
  if (name == "eval_ce" || name == "best_eval_ce") return 0x61AFEF;
  if (name == "perplexity") return 0xC678DD;
  if (name == "lr" || name == "learning_rate") return 0xE5C07B;
  if (name == "grad_norm") return 0xE06C75;
  if (name == "reward") return 0x56B6C2;
  if (name == "kl") return 0xD19A66;
  if (name == "step" || name == "best_step") return 0x7AA2F7;
  static const std::uint32_t palette[] = {
      0xFF9E64, 0x9ECE6A, 0x7DCFFF, 0xBB9AF7, 0xF7768E,
      0xE0AF68, 0x73DACA, 0x2AC3DE, 0xFF007C, 0xC0CAF5,
  };
  const int n = static_cast<int>(sizeof(palette) / sizeof(palette[0]));
  const int slot = index % n;
  return palette[slot < 0 ? 0 : slot];
}

Series* Feed::find(const std::string& name) {
  for (Series& series : series_) {
    if (series.name == name) return &series;
  }
  return nullptr;
}

Series& Feed::add(const std::string& name) {
  Series series;
  series.name = name;
  series.color = series_color(name, static_cast<int>(series_.size()));
  series_.push_back(std::move(series));
  return series_.back();
}

void Feed::note_hidden(const std::string& name) {
  for (const std::string& hidden : hidden_names_) {
    if (hidden == name) return;
  }
  if (hidden_names_.size() < 64) hidden_names_.push_back(name);
}

void Feed::set_eof(bool eof) { eof_ = eof; }

void Feed::ingest(std::string_view line) {
  const ParseResult parsed = parse_log_line(line);
  if (parsed.blank) return;
  if (!parsed.sample) {
    ++skipped_;
    return;
  }

  const Parsed& sample = *parsed.sample;
  double step = 0;
  bool got_step = false;
  for (const Field& field : sample.fields) {
    if (field.name == "step") {
      step = field.value;
      got_step = true;
      break;
    }
  }

  double x = 0;
  if (got_step) {
    if (!step_started_) {
      first_step_ = step;
      step_started_ = true;
    }
    last_step_ = step;
    has_step_ = true;
    x = step;
  } else {
    x = static_cast<double>(accepted_ + 1);
  }

  if (sample.stamp_ms >= 0) {
    if (first_ms_ < 0) first_ms_ = sample.stamp_ms;
    last_ms_ = sample.stamp_ms;
  }
  if (!sample.timestamp.empty()) timestamp_ = sample.timestamp;

  bool saw_recon = false;
  auto push_point = [&](Series& series, double y) {
    if (series.points.size() >= kMaxPoints) series.points.pop_front();
    series.points.push_back(Point{x, y});
  };
  for (const Field& field : sample.fields) {
    Series* series = find(field.name);
    if (series == nullptr) {
      if (static_cast<int>(series_.size()) >= kMaxSeries) {
        note_hidden(field.name);
        continue;
      }
      series = &add(field.name);
    }
    if (field.name == "recon") saw_recon = true;
    push_point(*series, field.value);
  }
  // recon is logged only on some phases. A missing sample is a gap, so the
  // stroke does not bridge the steps where the field was absent.
  if (!saw_recon) {
    if (Series* recon = find("recon")) {
      push_point(*recon, std::numeric_limits<double>::quiet_NaN());
    }
  }
  ++accepted_;
}

std::optional<double> Feed::step_rate() const {
  if (!has_step_ || first_ms_ < 0 || !(last_ms_ > first_ms_)) return std::nullopt;
  if (!(last_step_ > first_step_)) return std::nullopt;
  const double seconds = static_cast<double>(last_ms_ - first_ms_) / 1000.0;
  return (last_step_ - first_step_) / seconds;
}

double Feed::xmin() const {
  bool any = false;
  double value = 0;
  for (const Series& series : series_) {
    for (const Point& point : series.points) {
      if (!any || point.x < value) value = point.x;
      any = true;
    }
  }
  return any ? value : 0;
}

double Feed::xmax() const {
  bool any = false;
  double value = 0;
  for (const Series& series : series_) {
    for (const Point& point : series.points) {
      if (!any || point.x > value) value = point.x;
      any = true;
    }
  }
  return any ? value : 1;
}

}  // namespace tmon
