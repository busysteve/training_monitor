#include "render.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace tmon {
namespace {

int utf8_decode(std::string_view text, std::size_t index, char32_t& cp) {
  if (index >= text.size()) return 0;
  const auto b0 = static_cast<unsigned char>(text[index]);
  if (b0 < 0x80) {
    cp = b0;
    return 1;
  }
  if ((b0 & 0xE0) == 0xC0 && index + 1 < text.size()) {
    cp = (b0 & 0x1F) << 6 | (static_cast<unsigned char>(text[index + 1]) & 0x3F);
    return 2;
  }
  if ((b0 & 0xF0) == 0xE0 && index + 2 < text.size()) {
    cp = (b0 & 0x0F) << 12 |
         (static_cast<unsigned char>(text[index + 1]) & 0x3F) << 6 |
         (static_cast<unsigned char>(text[index + 2]) & 0x3F);
    return 3;
  }
  if ((b0 & 0xF8) == 0xF0 && index + 3 < text.size()) {
    cp = (b0 & 0x07) << 18 |
         (static_cast<unsigned char>(text[index + 1]) & 0x3F) << 12 |
         (static_cast<unsigned char>(text[index + 2]) & 0x3F) << 6 |
         (static_cast<unsigned char>(text[index + 3]) & 0x3F);
    return 4;
  }
  cp = U'?';
  return 1;
}

void append_utf8(std::string& out, char32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

int utf8_cols(std::string_view text) {
  int cols = 0;
  for (std::size_t i = 0; i < text.size();) {
    char32_t cp = 0;
    const int n = utf8_decode(text, i, cp);
    if (n <= 0) break;
    i += static_cast<std::size_t>(n);
    ++cols;
  }
  return cols;
}

std::string fit_width(double value, int width) {
  if (!std::isfinite(value)) return width >= 3 ? "nan" : "?";
  char buf[64];
  const char* formats[] = {"%.6g", "%.5g", "%.4g", "%.3g", "%.2g", "%.1g", "%.0e"};
  for (const char* format : formats) {
    std::snprintf(buf, sizeof buf, format, value);
    if (static_cast<int>(std::char_traits<char>::length(buf)) <= width) return buf;
  }
  std::snprintf(buf, sizeof buf, "%.0e", value);
  std::string text(buf);
  if (static_cast<int>(text.size()) > width) text.resize(static_cast<std::size_t>(width));
  return text;
}

std::string format_value(double value) {
  if (!std::isfinite(value)) return "nan";
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.8g", value);
  return buf;
}

std::string format_delta(double value) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.4g", std::abs(value));
  return buf;
}

std::string format_x(double value) {
  if (!std::isfinite(value)) return "nan";
  const double rounded = std::round(value);
  if (std::abs(value - rounded) <= 1e-6 * std::max(1.0, std::abs(value)) &&
      std::abs(rounded) < 1e15) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.0f", rounded);
    return buf;
  }
  return format_value(value);
}

std::string format_rate(double value) {
  char buf[32];
  if (value >= 100) std::snprintf(buf, sizeof buf, "%.0f", value);
  else if (value >= 10) std::snprintf(buf, sizeof buf, "%.1f", value);
  else if (value >= 0.01) std::snprintf(buf, sizeof buf, "%.2f", value);
  else std::snprintf(buf, sizeof buf, "%.2g", value);
  return buf;
}

std::uint32_t mix(std::uint32_t from, std::uint32_t to, double t) {
  auto channel = [](std::uint32_t color, int shift) {
    return static_cast<int>((color >> shift) & 255u);
  };
  auto lerp = [&](int shift) {
    const double value = channel(from, shift) * (1.0 - t) + channel(to, shift) * t;
    int rounded = static_cast<int>(std::lround(value));
    if (rounded < 0) rounded = 0;
    if (rounded > 255) rounded = 255;
    return static_cast<std::uint32_t>(rounded);
  };
  return (lerp(16) << 16) | (lerp(8) << 8) | lerp(0);
}

// Braille dots in one cell, top to bottom, left then right.
int braille_bit(int lx, int ly) {
  static const int bits[4][2] = {
      {0x01, 0x08},
      {0x02, 0x10},
      {0x04, 0x20},
      {0x40, 0x80},
  };
  return bits[ly][lx];
}

int map_coord(double value, double lo, double hi, int pixels, bool high_is_zero) {
  if (pixels <= 1) return 0;
  if (!(hi > lo)) return pixels / 2;
  double t = high_is_zero ? (hi - value) / (hi - lo) : (value - lo) / (hi - lo);
  if (t < 0) t = 0;
  if (t > 1) t = 1;
  return static_cast<int>(std::lround(t * (pixels - 1)));
}

void stamp_dot(std::vector<std::uint8_t>& mask, int width, int height, int x, int y) {
  if (x < 0 || y < 0 || x >= width || y >= height) return;
  mask[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] = 1;
}

void stroke(std::vector<std::uint8_t>& mask, int width, int height, int x0, int y0, int x1, int y1) {
  const int dx = std::abs(x1 - x0);
  const int sx = x0 < x1 ? 1 : -1;
  const int dy = -std::abs(y1 - y0);
  const int sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    stamp_dot(mask, width, height, x0, y0);
    // One extra dot downward keeps the stroke visible on a tall panel.
    stamp_dot(mask, width, height, x0, y0 + 1);
    if (x0 == x1 && y0 == y1) break;
    const int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

struct RawRange {
  bool any = false;
  double lo = 0;
  double hi = 0;
};

RawRange raw_limits(const Series& series, const Window& window) {
  RawRange raw;
  for (const Point& point : series.points) {
    if (point.x < window.xmin || point.x > window.xmax || !std::isfinite(point.y)) continue;
    if (!raw.any) {
      raw.lo = raw.hi = point.y;
      raw.any = true;
    } else {
      raw.lo = std::min(raw.lo, point.y);
      raw.hi = std::max(raw.hi, point.y);
    }
  }
  return raw;
}

void paint(Grid& grid, int row, int col, char32_t cp, Style style) {
  if (row < 0 || col < 0 || row >= grid.rows || col >= grid.cols) return;
  grid.at(row, col) = Cell{cp, style};
}

void fill_row(Grid& grid, int row, Style style) {
  if (row < 0 || row >= grid.rows) return;
  for (int col = 0; col < grid.cols; ++col) paint(grid, row, col, U' ', style);
}

void center_text(Grid& grid, int row, std::string_view text, Style style) {
  if (row < 0 || row >= grid.rows) return;
  const int width = utf8_cols(text);
  const int col = std::max(0, (grid.cols - width) / 2);
  grid.text(row, col, grid.cols, text, style);
}

int visible_panels(int rows, int series_count) {
  if (series_count <= 0) return 0;
  const int avail = rows - 2;
  if (avail < 2) return 0;
  int shown = series_count;
  while (shown > 1 && avail / shown < 2) --shown;
  if (shown < 1 || avail / shown < 2) return 0;
  return shown;
}

std::string ansi_from(const Grid& grid, bool fullscreen) {
  std::string out;
  out.reserve(static_cast<std::size_t>(grid.rows) * static_cast<std::size_t>(grid.cols) * 8);
  if (fullscreen) out += "\033[?2026h";
  Style current{};
  bool have = false;
  auto set_style = [&](const Style& style) {
    if (have && style.fg == current.fg && style.bg == current.bg && style.attr == current.attr) return;
    current = style;
    have = true;
    out += "\033[0;";
    if (style.attr & 1) out += "1;";
    if (style.attr & 2) out += "2;";
    char buf[80];
    std::snprintf(buf, sizeof buf, "38;2;%u;%u;%u;48;2;%u;%u;%um",
                  (style.fg >> 16) & 255u, (style.fg >> 8) & 255u, style.fg & 255u,
                  (style.bg >> 16) & 255u, (style.bg >> 8) & 255u, style.bg & 255u);
    out += buf;
  };

  for (int row = 0; row < grid.rows; ++row) {
    if (fullscreen) {
      char cup[32];
      std::snprintf(cup, sizeof cup, "\033[%d;1H", row + 1);
      out += cup;
    }
    const int limit = (fullscreen && row == grid.rows - 1) ? std::max(0, grid.cols - 1) : grid.cols;
    for (int col = 0; col < limit; ++col) {
      const Cell& cell = grid.at(row, col);
      set_style(cell.style);
      append_utf8(out, cell.cp);
    }
    if (!fullscreen) out += '\n';
  }
  out += "\033[0m";
  if (fullscreen) out += "\033[?2026l";
  return out;
}

void draw_header(Grid& grid, const Feed& feed, const DrawOptions& opt, const Window* window) {
  const Style base{layout::kFg, layout::kHeaderBg, 0};
  fill_row(grid, 0, base);

  const bool following = opt.follow_samples > 0;
  const std::string mode = following ? ("FOLLOW " + std::to_string(opt.follow_samples)) : "FIT";
  const std::string state = feed.eof() ? "EOF" : "LIVE";
  const int right_width = 1 + utf8_cols(mode) + 2 + utf8_cols(state) + 1;
  const int right_col = std::max(0, grid.cols - right_width);
  const Style mode_style = following ? Style{layout::kFollow, layout::kHeaderBg, 1}
                                     : Style{layout::kDim, layout::kHeaderBg, 0};
  const Style state_style = feed.eof() ? Style{layout::kEof, layout::kHeaderBg, 1}
                                       : Style{layout::kLive, layout::kHeaderBg, 1};
  grid.text(0, right_col, grid.cols, " " + mode, mode_style);
  grid.text(0, right_col + 1 + utf8_cols(mode) + 2, grid.cols, state, state_style);

  int col = 1;
  auto put = [&](std::string_view text, Style style) {
    if (col >= right_col) return;
    style.bg = layout::kHeaderBg;
    grid.text(0, col, right_col, text, style);
    col += utf8_cols(text);
  };

  put("training monitor", Style{layout::kFg, layout::kHeaderBg, 1});
  if (feed.epoch().has_value() || feed.step().has_value()) {
    std::string counter = "  ";
    if (const std::optional<double> ep = feed.epoch()) {
      counter += " epoch " + format_x(*ep);
    }
    if (const std::optional<double> st = feed.step()) {
      counter += feed.epoch().has_value() ? "  step " : " step ";
      counter += format_x(*st);
    }
    put(counter, Style{layout::kFg, layout::kHeaderBg, 0});
  }
  put("   " + std::to_string(feed.accepted()) + (feed.accepted() == 1 ? " sample" : " samples"),
      Style{layout::kDim, layout::kHeaderBg, 0});
  if (const std::optional<double> rate = feed.sample_rate()) {
    put("   " + format_rate(*rate) + " sample/s", Style{layout::kDim, layout::kHeaderBg, 0});
  }
  if (window != nullptr && feed.accepted() > 0) {
    put("   x " + format_x(window->xmin) + "\u2013" + format_x(window->xmax),
        Style{layout::kDim, layout::kHeaderBg, 0});
  }
  if (!feed.timestamp().empty()) {
    put("   " + feed.timestamp(), Style{layout::kDim, layout::kHeaderBg, 0});
  }
}

void draw_footer(Grid& grid, const Feed& feed, const DrawOptions& opt, int hidden_panels) {
  if (grid.rows < 1) return;
  const Style dim{layout::kDim, layout::kBg, 0};
  fill_row(grid, grid.rows - 1, dim);
  const int next = next_follow_samples(opt.follow_samples);
  std::string text = next > 0 ? (" q quit   f follow " + std::to_string(next)) : " q quit   f fit";
  if (feed.eof()) text += "   feed closed";
  if (feed.skipped() > 0) text += "   " + std::to_string(feed.skipped()) + " skipped";
  const int hidden = feed.hidden_series() + hidden_panels;
  if (hidden > 0) text += "   +" + std::to_string(hidden) + " hidden";
  grid.text(grid.rows - 1, 0, grid.cols - 1, text, dim);
}

void draw_empty(Grid& grid) {
  const int mid = grid.rows / 2;
  center_text(grid, mid - 1, "waiting for training lines", Style{layout::kFg, layout::kBg, 0});
  center_text(grid, mid + 1, "pipe a log on stdin, or run training_monitor --demo",
              Style{layout::kDim, layout::kBg, 0});
  center_text(grid, mid + 3, "2026-12-03 12:23:39 loss 0.67 lr 2.4e-4 grad_norm 0.18",
              Style{layout::kMuted, layout::kBg, 0});
}

void draw_xlabels(Grid& grid, int row, const Window& window) {
  const Style dim{layout::kDim, layout::kBg, 0};
  const int plot = layout::kPlot;
  const int plot_w = grid.cols - plot;
  if (plot_w <= 0) return;
  const bool single = std::abs(window.xmax - window.xmin) <= 1e-9 * std::max(1.0, std::abs(window.xmax));
  const std::string left = format_x(window.xmin);
  grid.text(row, plot, grid.cols, left, dim);
  if (single) return;
  const std::string right = format_x(window.xmax);
  const int right_cols = utf8_cols(right);
  if (plot_w > right_cols) grid.text(row, plot + plot_w - right_cols, grid.cols, right, dim);
  const std::string mid = format_x((window.xmin + window.xmax) * 0.5);
  const int mid_cols = utf8_cols(mid);
  const int mid_pos = plot + (plot_w - mid_cols) / 2;
  const int left_end = plot + utf8_cols(left) + 2;
  const int right_start = plot + plot_w - right_cols - 2;
  if (mid_pos >= left_end && mid_pos + mid_cols <= right_start) {
    grid.text(row, mid_pos, right_start, mid, dim);
  }
}

void draw_chart(Grid& grid, int row, int plot_rows, const Series& series, const Window& window) {
  const int plot_cols = grid.cols - layout::kPlot;
  if (plot_rows <= 0 || plot_cols <= 0 || series.points.empty()) return;

  const int dots_x = plot_cols * 2;
  const int dots_y = plot_rows * 4;
  const Range range = y_limits(series.points, window.xmin, window.xmax);
  std::vector<std::uint8_t> line(static_cast<std::size_t>(dots_x) * static_cast<std::size_t>(dots_y), 0);
  std::vector<std::uint8_t> fill(line.size(), 0);
  std::vector<std::uint8_t> guide(line.size(), 0);

  bool have = false;
  int prev_x = 0;
  int prev_y = 0;
  bool any = false;
  bool in_window = false;
  for (const Point& point : series.points) {
    if (point.x < window.xmin || point.x > window.xmax) {
      have = false;
      continue;
    }
    in_window = true;
    // A non-finite sample is a gap. The next real value starts a new stroke.
    if (!std::isfinite(point.y)) {
      have = false;
      continue;
    }
    const int x = map_coord(point.x, window.xmin, window.xmax, dots_x, false);
    const int y = map_coord(point.y, range.lo, range.hi, dots_y, true);
    if (have) stroke(line, dots_x, dots_y, prev_x, prev_y, x, y);
    else stamp_dot(line, dots_x, dots_y, x, y);
    prev_x = x;
    prev_y = y;
    have = true;
    any = true;
  }
  if (!any) {
    grid.text(row, layout::kPlot, grid.cols, in_window ? "off" : "outside window",
              Style{layout::kMuted, layout::kBg, 0});
    return;
  }

  for (int x = 0; x < dots_x; ++x) {
    int bottom = -1;
    for (int y = 0; y < dots_y; ++y) {
      if (line[static_cast<std::size_t>(y) * static_cast<std::size_t>(dots_x) + static_cast<std::size_t>(x)]) {
        bottom = y;
      }
    }
    if (bottom < 0) continue;
    for (int y = bottom + 1; y < dots_y; ++y) {
      fill[static_cast<std::size_t>(y) * static_cast<std::size_t>(dots_x) + static_cast<std::size_t>(x)] = 1;
    }
  }

  if (range.lo < 0 && range.hi > 0) {
    const int zero_y = map_coord(0, range.lo, range.hi, dots_y, true);
    for (int x = 0; x < dots_x; x += 2) stamp_dot(guide, dots_x, dots_y, x, zero_y);
  }

  const std::uint32_t fill_color = mix(layout::kBg, series.color, 0.34);
  for (int cell_y = 0; cell_y < plot_rows; ++cell_y) {
    for (int cell_x = 0; cell_x < plot_cols; ++cell_x) {
      int bits = 0;
      bool any_line = false;
      bool any_guide = false;
      bool any_fill = false;
      for (int ly = 0; ly < 4; ++ly) {
        for (int lx = 0; lx < 2; ++lx) {
          const int x = cell_x * 2 + lx;
          const int y = cell_y * 4 + ly;
          const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(dots_x) +
                                    static_cast<std::size_t>(x);
          const int bit = braille_bit(lx, ly);
          if (line[index]) {
            bits |= bit;
            any_line = true;
          } else if (guide[index]) {
            bits |= bit;
            any_guide = true;
          } else if (fill[index]) {
            bits |= bit;
            any_fill = true;
          }
        }
      }
      if (bits == 0) continue;
      Style style{series.color, layout::kBg, 1};
      if (!any_line && any_guide) style = Style{layout::kMuted, layout::kBg, 0};
      else if (!any_line && any_fill) style = Style{fill_color, layout::kBg, 0};
      paint(grid, row + cell_y, layout::kPlot + cell_x,
            static_cast<char32_t>(0x2800 + bits), style);
    }
  }

  auto label_row = [&](int offset, double value) {
    if (offset < 0 || offset >= plot_rows) return;
    const std::string text = fit_width(value, layout::kLabelWidth);
    const int start = layout::kLabel + std::max(0, layout::kLabelWidth - utf8_cols(text));
    grid.text(row + offset, start, layout::kLabel + layout::kLabelWidth, text,
              Style{layout::kDim, layout::kBg, 0});
    paint(grid, row + offset, layout::kMarker, U'\u2524', Style{layout::kMuted, layout::kBg, 0});
  };

  if (plot_rows == 1) {
    label_row(0, (range.lo + range.hi) * 0.5);
  } else if (plot_rows == 2) {
    label_row(0, range.hi);
    label_row(1, range.lo);
  } else {
    label_row(0, range.hi);
    label_row(plot_rows / 2, (range.lo + range.hi) * 0.5);
    label_row(plot_rows - 1, range.lo);
  }
  for (int offset = 0; offset < plot_rows; ++offset) {
    if (grid.at(row + offset, layout::kMarker).cp == U' ') {
      paint(grid, row + offset, layout::kMarker, U'\u2502', Style{layout::kMuted, layout::kBg, 0});
    }
  }
}

void draw_panel(Grid& grid, int row, int height, const Series& series, const Window& window) {
  const Style stripe{series.color, layout::kBg, 1};
  for (int i = 0; i < height; ++i) paint(grid, row + i, layout::kBar, U'\u2588', stripe);

  const bool xlabels = height >= 5 && (grid.cols - layout::kPlot) >= 8;
  int plot_rows = height - 1 - (xlabels ? 1 : 0);
  if (plot_rows < 1) plot_rows = 1;

  int col = layout::kLabel;
  const int limit = grid.cols;
  auto put = [&](std::string_view text, Style style) {
    if (col >= limit) return;
    grid.text(row, col, limit, text, style);
    col += utf8_cols(text);
  };

  put(series.name, Style{series.color, layout::kBg, 1});
  if (!series.points.empty()) {
    const bool live = std::isfinite(series.points.back().y);
    const Point* latest = nullptr;
    for (auto it = series.points.rbegin(); it != series.points.rend(); ++it) {
      if (!std::isfinite(it->y)) continue;
      latest = &(*it);
      break;
    }
    const Style dim{layout::kDim, layout::kBg, 0};
    put("  ", dim);
    if (latest != nullptr) {
      put(format_value(latest->y), live ? Style{layout::kFg, layout::kBg, 1} : dim);
    }
    if (!live) {
      put("  off", Style{layout::kEof, layout::kBg, 1});
    } else if (series.points.size() >= 2 && std::isfinite(series.points[series.points.size() - 2].y)) {
      const double delta = series.points.back().y - series.points[series.points.size() - 2].y;
      const DeltaTone tone = delta_tone(series.name, delta);
      std::uint32_t color = layout::kDim;
      if (tone == DeltaTone::Good) color = layout::kGood;
      if (tone == DeltaTone::Bad) color = layout::kBad;
      const char* arrow = "  = ";
      if (delta < 0) arrow = "  \u2193 ";
      else if (delta > 0) arrow = "  \u2191 ";
      const Style delta_style{color, layout::kBg, 0};
      put(arrow, delta_style);
      put(format_delta(delta), delta_style);
    }
    const RawRange raw = raw_limits(series, window);
    if (raw.any) {
      put("   min ", dim);
      put(format_value(raw.lo), dim);
      put("  max ", dim);
      put(format_value(raw.hi), dim);
    }
  }

  draw_chart(grid, row + 1, plot_rows, series, window);
  if (xlabels) draw_xlabels(grid, row + 1 + plot_rows, window);
}

}  // namespace

Cell& Grid::at(int r, int c) { return cells.at(static_cast<std::size_t>(r) * static_cast<std::size_t>(cols) + static_cast<std::size_t>(c)); }

const Cell& Grid::at(int r, int c) const {
  return cells.at(static_cast<std::size_t>(r) * static_cast<std::size_t>(cols) + static_cast<std::size_t>(c));
}

void Grid::text(int row, int col, int col_end, std::string_view utf8, Style style) {
  if (row < 0 || row >= rows || col >= cols) return;
  if (col < 0) col = 0;
  if (col_end > cols) col_end = cols;
  for (std::size_t i = 0; i < utf8.size() && col < col_end;) {
    char32_t cp = 0;
    const int n = utf8_decode(utf8, i, cp);
    if (n <= 0) break;
    i += static_cast<std::size_t>(n);
    at(row, col) = Cell{cp, style};
    ++col;
  }
}

std::string Grid::row_plain(int row) const {
  std::string out;
  if (row < 0 || row >= rows) return out;
  for (int col = 0; col < cols; ++col) append_utf8(out, at(row, col).cp);
  return out;
}

std::string Grid::plain() const {
  std::string out;
  for (int row = 0; row < rows; ++row) {
    if (row) out.push_back('\n');
    out += row_plain(row);
  }
  return out;
}

std::string Grid::ansi() const { return ansi_from(*this, true); }

std::string Grid::ansi_lines() const { return ansi_from(*this, false); }

int next_follow_samples(int current) {
  if (current <= 0) return 100;
  if (current == 100) return 1000;
  if (current == 1000) return 10000;
  return 0;
}

Window x_window(const Feed& feed, int follow_samples) {
  double xmin = 0;
  double xmax = 0;
  bool any = false;
  const Series* densest = nullptr;
  for (const Series& series : feed.series()) {
    if (series.points.empty()) continue;
    if (densest == nullptr || series.points.size() > densest->points.size()) densest = &series;
    for (const Point& point : series.points) {
      if (!any) {
        xmin = xmax = point.x;
        any = true;
      } else {
        xmin = std::min(xmin, point.x);
        xmax = std::max(xmax, point.x);
      }
    }
  }
  if (!any) return {0, 1};
  if (follow_samples > 0 && densest != nullptr &&
      static_cast<int>(densest->points.size()) > follow_samples) {
    const std::deque<Point>& points = densest->points;
    xmin = points[points.size() - static_cast<std::size_t>(follow_samples)].x;
    xmax = points.back().x;
  }
  return {xmin, xmax};
}

Grid draw(const Feed& feed, int rows, int cols, DrawOptions opt) {
  if (rows < 1) rows = 1;
  if (cols < 1) cols = 1;
  Grid grid;
  grid.rows = rows;
  grid.cols = cols;
  grid.cells.assign(static_cast<std::size_t>(rows) * static_cast<std::size_t>(cols), Cell{});

  std::vector<const Series*> order;
  order.reserve(feed.series().size());
  for (const Series& series : feed.series()) order.push_back(&series);

  const bool have_data = !order.empty();
  const Window window = x_window(feed, opt.follow_samples);
  draw_header(grid, feed, opt, have_data ? &window : nullptr);

  const int shown = visible_panels(rows, static_cast<int>(order.size()));
  const int hidden_panels = have_data ? static_cast<int>(order.size()) - shown : 0;
  draw_footer(grid, feed, opt, std::max(0, hidden_panels));

  if (!have_data) {
    if (rows >= 6) draw_empty(grid);
    return grid;
  }
  if (shown == 0 || cols < layout::kPlot + 2) {
    grid.text(std::min(1, rows - 1), 2, cols, "terminal too small", Style{layout::kDim, layout::kBg, 0});
    return grid;
  }

  const int avail = rows - 2;
  const int base = avail / shown;
  const int extra = avail % shown;
  int row = 1;
  for (int i = 0; i < shown; ++i) {
    const int height = base + (i < extra ? 1 : 0);
    draw_panel(grid, row, height, *order[static_cast<std::size_t>(i)], window);
    row += height;
  }
  return grid;
}

}  // namespace tmon
