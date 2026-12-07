#pragma once

#include "series.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tmon {

namespace layout {
constexpr int kBar = 0;
constexpr int kLabel = 2;
constexpr int kLabelWidth = 8;
constexpr int kMarker = 10;
constexpr int kPlot = 11;
constexpr std::uint32_t kBg = 0x0B0E14;
constexpr std::uint32_t kHeaderBg = 0x12171F;
constexpr std::uint32_t kFg = 0xE6EDF3;
constexpr std::uint32_t kDim = 0x8B949E;
constexpr std::uint32_t kMuted = 0x46505E;
constexpr std::uint32_t kGood = 0x86EFAC;
constexpr std::uint32_t kBad = 0xF07178;
constexpr std::uint32_t kLive = 0x3DDC97;
constexpr std::uint32_t kEof = 0xE5C07B;
constexpr std::uint32_t kFollow = 0xE5C07B;
}  // namespace layout

struct Style {
  std::uint32_t fg = layout::kFg;
  std::uint32_t bg = layout::kBg;
  std::uint8_t attr = 0;  // 1 bold, 2 dim
};

struct Cell {
  char32_t cp = U' ';
  Style style{};
};

struct Grid {
  int rows = 0;
  int cols = 0;
  std::vector<Cell> cells;

  Cell& at(int r, int c);
  const Cell& at(int r, int c) const;
  // Writes one column per code point and stops before col_end.
  void text(int row, int col, int col_end, std::string_view utf8, Style style);
  // Full-screen frame. Cursor addressing, no newlines. Omits the bottom-right
  // cell so the terminal does not scroll.
  std::string ansi() const;
  // Scrollback frame with a newline after every row.
  std::string ansi_lines() const;
  std::string plain() const;
  std::string row_plain(int row) const;
};

struct DrawOptions {
  // 0 fits the whole run; positive values follow the last N samples.
  int follow_samples = 0;
};

struct Window {
  double xmin = 0;
  double xmax = 1;
};

// Cycles 0 (fit) -> 100 -> 1000 -> 10000 -> 0.
int next_follow_samples(int current);

// Shared horizontal window. follow_samples <= 0 fits every point. Positive
// follow_samples keeps the last follow_samples points of the densest series.
Window x_window(const Feed& feed, int follow_samples);

Grid draw(const Feed& feed, int rows, int cols, DrawOptions opt = {});

}  // namespace tmon
