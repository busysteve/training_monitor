#include "parse.hpp"
#include "render.hpp"
#include "sample.hpp"
#include "series.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failed = 0;
int g_passed = 0;

void check(bool cond, const char* expr, const char* file, int line) {
  if (cond) {
    ++g_passed;
    return;
  }
  ++g_failed;
  std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
}

#define CHECK(cond) check(static_cast<bool>(cond), #cond, __FILE__, __LINE__)

std::vector<std::string> split_lines(std::string_view text) {
  std::vector<std::string> lines;
  std::size_t begin = 0;
  while (begin < text.size()) {
    std::size_t end = text.find('\n', begin);
    if (end == std::string_view::npos) end = text.size();
    std::string_view line = text.substr(begin, end - begin);
    if (!line.empty()) lines.emplace_back(line);
    if (end == text.size()) break;
    begin = end + 1;
  }
  return lines;
}

tmon::Feed sample_feed() {
  tmon::Feed feed;
  for (const std::string& line : split_lines(tmon::kSampleLog)) feed.ingest(line);
  return feed;
}

const tmon::Series* find_series(const tmon::Feed& feed, const std::string& name) {
  for (const tmon::Series& series : feed.series()) {
    if (series.name == name) return &series;
  }
  return nullptr;
}

int title_row(const tmon::Grid& grid, const std::string& name) {
  for (int row = 0; row < grid.rows; ++row) {
    const std::string text = grid.row_plain(row);
    if (text.find(name) != std::string::npos && text.find("min") != std::string::npos) return row;
  }
  return -1;
}

int topmost_dot(const tmon::Grid& grid, int col0, int col1) {
  int best = 1000000;
  for (int row = 0; row < grid.rows; ++row) {
    for (int col = col0; col < col1; ++col) {
      const char32_t cp = grid.at(row, col).cp;
      if (cp < 0x2800 || cp > 0x28FF) continue;
      const int bits = static_cast<int>(cp - 0x2800);
      static const int kBits[4][2] = {
          {0x01, 0x08},
          {0x02, 0x10},
          {0x04, 0x20},
          {0x40, 0x80},
      };
      for (int ly = 0; ly < 4; ++ly) {
        for (int lx = 0; lx < 2; ++lx) {
          if (bits & kBits[ly][lx]) best = std::min(best, row * 4 + ly);
        }
      }
    }
  }
  return best;
}

bool has_color(const tmon::Grid& grid, std::uint32_t color) {
  for (const tmon::Cell& cell : grid.cells) {
    if (cell.style.fg == color) return true;
  }
  return false;
}

}  // namespace

int main() {
  {
    const tmon::ParseResult blank = tmon::parse_log_line("   \t  ");
    CHECK(blank.blank);
    CHECK(!blank.sample);
    const tmon::ParseResult junk = tmon::parse_log_line("one pass is 10 steps at batch 8");
    CHECK(!junk.blank);
    CHECK(!junk.sample);
    const tmon::ParseResult encoded = tmon::parse_log_line("encoded 1234 tokens");
    CHECK(!encoded.sample);
  }

  {
    const tmon::ParseResult parsed = tmon::parse_log_line(
        "2026-12-03 12:23:39.992 step 1470 loss 0.675612 lr 0.0002463955 grad_norm 0.184274");
    CHECK(parsed.sample.has_value());
    CHECK(parsed.sample->fields.size() == 4);
    CHECK(parsed.sample->fields[0].name == "step");
    CHECK(parsed.sample->fields[0].value == 1470);
    CHECK(parsed.sample->fields[1].name == "loss");
    CHECK(std::abs(parsed.sample->fields[1].value - 0.675612) < 1e-12);
    CHECK(parsed.sample->fields[2].name == "lr");
    CHECK(std::abs(parsed.sample->fields[2].value - 0.0002463955) < 1e-15);
    CHECK(parsed.sample->fields[3].name == "grad_norm");
    CHECK(std::abs(parsed.sample->fields[3].value - 0.184274) < 1e-12);
    CHECK(parsed.sample->timestamp == "2026-12-03 12:23:39.992");
  }

  {
    const auto early = tmon::parse_log_line(
        "2026-12-03 12:00:00.000 early_stop step 10 best_step 8 best_eval_ce 1.5");
    CHECK(early.sample.has_value());
    CHECK(early.sample->fields.size() == 3);
    CHECK(early.sample->fields[0].name == "step");
    CHECK(early.sample->fields[1].name == "best_step");
    CHECK(early.sample->fields[2].name == "best_eval_ce");
    CHECK(early.sample->fields[2].value == 1.5);

    const auto stopped = tmon::parse_log_line("2026-12-03 12:00:00 stop step 4");
    CHECK(stopped.sample.has_value());
    CHECK(stopped.sample->fields.size() == 1);
    CHECK(stopped.sample->fields[0].value == 4);

    const auto bare = tmon::parse_log_line("stop step 4");
    CHECK(!bare.sample);

    const auto pairs = tmon::parse_log_line("step 3 loss -1.25 lr 1.5e-4");
    CHECK(!pairs.sample);
    const auto dated = tmon::parse_log_line("1970-01-01 00:00:00 step 3 loss -1.25 lr 1.5e-4");
    CHECK(dated.sample.has_value());
    CHECK(dated.sample->fields.size() == 3);
    CHECK(dated.sample->fields[1].value == -1.25);
    CHECK(std::abs(dated.sample->fields[2].value - 0.00015) < 1e-12);

    const auto bare_color = tmon::parse_log_line("\033[31mloss\033[0m 1.25");
    CHECK(!bare_color.sample);
    const auto colored = tmon::parse_log_line("\033[31m1970-01-01 00:00:00 loss\033[0m 1.25");
    CHECK(colored.sample.has_value());
    CHECK(colored.sample->fields.size() == 1);
    CHECK(colored.sample->fields[0].name == "loss");
    CHECK(colored.sample->fields[0].value == 1.25);

    const auto nonfinite = tmon::parse_log_line("1970-01-01 00:00:00 step 1 loss nan");
    CHECK(nonfinite.sample.has_value());
    CHECK(nonfinite.sample->fields.size() == 1);
    CHECK(nonfinite.sample->fields[0].name == "step");
  }

  {
    const auto epoch = tmon::parse_log_line("1970-01-01 00:00:00.000 step 1 loss 1");
    const auto later = tmon::parse_log_line("1970-01-01 00:00:00.5 step 2 loss 1");
    CHECK(epoch.sample.has_value());
    CHECK(epoch.sample->stamp_ms == 0);
    CHECK(later.sample.has_value());
    CHECK(later.sample->stamp_ms == 500);

    const auto a = tmon::parse_log_line("2026-12-03 12:23:39.992 step 1470 loss 1");
    const auto b = tmon::parse_log_line("2026-12-03 12:31:35.620 step 1600 loss 1");
    CHECK(a.sample && b.sample);
    CHECK(b.sample->stamp_ms - a.sample->stamp_ms == 475628);
  }

  {
    const tmon::Feed feed = sample_feed();
    CHECK(feed.accepted() == 14);
    CHECK(feed.skipped() == 0);
    CHECK(feed.series().size() == 3);
    CHECK(find_series(feed, "epoch") == nullptr);
    CHECK(find_series(feed, "step") == nullptr);
    CHECK(feed.epoch().has_value() && *feed.epoch() == 2);
    CHECK(feed.step().has_value() && *feed.step() == 1600);
    CHECK(feed.xmin() == 1);
    CHECK(feed.xmax() == 14);
    const auto rate = feed.sample_rate();
    CHECK(rate.has_value());
    CHECK(std::abs(*rate - (13.0 / 475.628)) < 1e-9);

    const tmon::Series* loss = find_series(feed, "loss");
    const tmon::Series* lr = find_series(feed, "lr");
    CHECK(loss != nullptr && lr != nullptr);
    CHECK(loss->points.size() == 14);
    CHECK(loss->points.back().y == 0.602236 || std::abs(loss->points.back().y - 0.602236) < 1e-12);
    const tmon::Range loss_range = tmon::y_limits(loss->points, feed.xmin(), feed.xmax());
    const tmon::Range lr_range = tmon::y_limits(lr->points, feed.xmin(), feed.xmax());
    CHECK(loss_range.lo < 0.602236);
    CHECK(loss_range.hi > 0.675612);
    CHECK(loss_range.hi - loss_range.lo > 0.07);
    CHECK(loss_range.hi - loss_range.lo < 0.10);
    CHECK(lr_range.hi < 0.001);
    CHECK(lr_range.lo > 0.0002);
    CHECK(lr_range.hi - lr_range.lo < 0.00002);
    CHECK(tmon::delta_tone("loss", -0.01) == tmon::DeltaTone::Good);
    CHECK(tmon::delta_tone("loss", 0.01) == tmon::DeltaTone::Bad);
    CHECK(tmon::delta_tone("lr", -0.01) == tmon::DeltaTone::Neutral);
    CHECK(tmon::delta_tone("reward", 0.2) == tmon::DeltaTone::Good);
    CHECK(tmon::delta_tone("recon", -0.01) == tmon::DeltaTone::Good);
    CHECK(tmon::series_color("recon", 3) == 0x2DD4BFu);
  }

  {
    tmon::Feed early;
    early.ingest("1970-01-01 00:00:00 step 1 loss 1");
    early.ingest("1970-01-01 00:00:01 step 2 loss 1");
    CHECK(find_series(early, "recon") == nullptr);
    early.ingest("1970-01-01 00:00:02 step 3 loss 1 recon 0.5");
    early.ingest("1970-01-01 00:00:03 step 4 loss 1");
    const tmon::Series* recon = find_series(early, "recon");
    CHECK(recon != nullptr);
    CHECK(recon->points.size() == 2);
    CHECK(recon->points[0].x == 3);
    CHECK(recon->points[0].y == 0.5);
    CHECK(recon->points[1].x == 4);
    CHECK(!std::isfinite(recon->points[1].y));
    const tmon::Grid grid = tmon::draw(early, 28, 100, {});
    const int row = title_row(grid, "recon");
    CHECK(row >= 0);
    const std::string title = grid.row_plain(row);
    CHECK(title.find("0.5") != std::string::npos);
    CHECK(title.find("off") != std::string::npos);

    tmon::Feed other;
    other.ingest("1970-01-01 00:00:00 loss 1 lr 0.1");
    other.ingest("1970-01-01 00:00:01 loss 2");
    const tmon::Series* lr = find_series(other, "lr");
    CHECK(lr != nullptr);
    CHECK(lr->points.size() == 2);
    CHECK(lr->points[0].y == 0.1);
    CHECK(!std::isfinite(lr->points[1].y));
    CHECK(find_series(other, "loss")->points.size() == 2);
    CHECK(std::isfinite(find_series(other, "loss")->points[1].y));
  }

  {
    tmon::Feed feed;
    for (int step = 0; step <= 8; ++step) {
      std::string line = "1970-01-01 00:00:00 step " + std::to_string(step) + " loss 1";
      if (step < 3 || step > 5) line += " recon " + std::to_string(10 + step);
      feed.ingest(line);
    }
    const tmon::Series* recon = find_series(feed, "recon");
    const tmon::Series* loss = find_series(feed, "loss");
    CHECK(recon != nullptr && loss != nullptr);
    CHECK(loss->points.size() == 9);
    CHECK(recon->points.size() == 9);
    for (int step = 0; step <= 8; ++step) {
      CHECK(recon->points[static_cast<std::size_t>(step)].x == step + 1);
      const bool present = step < 3 || step > 5;
      CHECK(std::isfinite(recon->points[static_cast<std::size_t>(step)].y) == present);
      if (present) CHECK(recon->points[static_cast<std::size_t>(step)].y == 10 + step);
      CHECK(std::isfinite(loss->points[static_cast<std::size_t>(step)].y));
    }
    const tmon::Range range = tmon::y_limits(recon->points, feed.xmin(), feed.xmax());
    CHECK(range.lo > 9);
    CHECK(range.lo < 10);
    CHECK(range.hi > 18);
    CHECK(range.hi < 19);
    tmon::Feed scale;
    scale.ingest("1970-01-01 00:00:00 step 1 loss 1 recon 5");
    scale.ingest("1970-01-01 00:00:01 step 2 loss 1");
    scale.ingest("1970-01-01 00:00:02 step 3 loss 1 recon 6");
    const tmon::Range scaled = tmon::y_limits(find_series(scale, "recon")->points, 0, 10);
    CHECK(scaled.lo > 4);
    CHECK(scaled.hi < 7);

    const tmon::Grid grid = tmon::draw(feed, 32, 120, {});
    const int recon_row = title_row(grid, "recon");
    CHECK(recon_row >= 0);
    CHECK(title_row(grid, "step") < 0);
    CHECK(grid.row_plain(recon_row).find("off") == std::string::npos);
    const int plot_cols = grid.cols - tmon::layout::kPlot;
    const int dots = plot_cols * 2;
    auto pixel = [&](double x) {
      return static_cast<int>(std::lround(((x - 1.0) / 8.0) * (dots - 1)));
    };
    const int gap_lo = pixel(3) + 3;
    const int gap_hi = pixel(7) - 3;
    bool gap_ink = false;
    bool left_ink = false;
    for (int row = recon_row + 1; row < grid.rows - 1; ++row) {
      for (int col = 0; col < plot_cols; ++col) {
        const char32_t cp = grid.at(row, tmon::layout::kPlot + col).cp;
        if (cp < 0x2800 || cp > 0x28FF) continue;
        const int px = col * 2;
        if (px >= gap_lo && px <= gap_hi) gap_ink = true;
        if (px <= pixel(3)) left_ink = true;
      }
    }
    CHECK(left_ink);
    CHECK(!gap_ink);
  }

  {
    tmon::Feed feed;
    feed.ingest("1970-01-01 00:00:00 step 1 loss 0.5");
    feed.ingest("1970-01-01 00:00:01 step 2 loss 0.5");
    const tmon::Range flat = tmon::y_limits(find_series(feed, "loss")->points, 0, 10);
    CHECK(flat.lo < 0.5);
    CHECK(flat.hi > 0.5);
    feed.ingest("1970-01-01 00:00:02 step 3 loss 2");
    const tmon::Range wide = tmon::y_limits(find_series(feed, "loss")->points, 0, 10);
    CHECK(wide.hi > flat.hi);
    CHECK(wide.hi > 2);
  }

  {
    tmon::Feed feed;
    feed.ingest("not a sample");
    feed.ingest("");
    feed.ingest("step 1 loss 1");
    feed.ingest("1970-01-01 00:00:00 epoch 3 step 1 loss 1");
    feed.ingest("1970-01-01 00:00:01 epoch 4 step 2");
    feed.ingest("1970-01-01 00:00:02 epoch 5");
    CHECK(feed.skipped() == 2);
    CHECK(feed.accepted() == 1);
    CHECK(find_series(feed, "epoch") == nullptr);
    CHECK(find_series(feed, "step") == nullptr);
    CHECK(feed.epoch().has_value() && *feed.epoch() == 3);
    CHECK(feed.step().has_value() && *feed.step() == 1);
    CHECK(find_series(feed, "loss")->points.size() == 1);
    CHECK(find_series(feed, "loss")->points[0].x == 1);
  }

  {
    tmon::Feed named;
    named.ingest("2026-12-03 12:00:00.000 early_stop step 10 best_step 8 best_eval_ce 1.5");
    CHECK(named.accepted() == 1);
    CHECK(find_series(named, "step") == nullptr);
    CHECK(find_series(named, "best_step") != nullptr);
    CHECK(find_series(named, "best_step")->points[0].x == 1);
    CHECK(find_series(named, "best_step")->points[0].y == 8);
    CHECK(find_series(named, "best_eval_ce") != nullptr);
    CHECK(find_series(named, "best_eval_ce")->points[0].y == 1.5);
  }

  {
    tmon::Feed feed;
    std::string line = "1970-01-01 00:00:00 step 1";
    for (int i = 0; i < 20; ++i) line += " f" + std::to_string(i) + " 1";
    feed.ingest(line);
    CHECK(feed.series().size() == tmon::Feed::kMaxSeries);
    CHECK(feed.hidden_series() > 0);
  }

  {
    CHECK(tmon::next_follow_samples(0) == 100);
    CHECK(tmon::next_follow_samples(100) == 1000);
    CHECK(tmon::next_follow_samples(1000) == 10000);
    CHECK(tmon::next_follow_samples(10000) == 0);
    CHECK(tmon::next_follow_samples(42) == 0);

    tmon::Feed feed;
    for (int i = 0; i < 12000; ++i) {
      feed.ingest("1970-01-01 00:00:00 step " + std::to_string(i) + " loss " + std::to_string(i));
    }
    const tmon::Window fit = tmon::x_window(feed, 0);
    const tmon::Window f100 = tmon::x_window(feed, 100);
    const tmon::Window f1000 = tmon::x_window(feed, 1000);
    const tmon::Window f10000 = tmon::x_window(feed, 10000);
    CHECK(fit.xmin == 1 && fit.xmax == 12000);
    CHECK(f100.xmin == 11901 && f100.xmax == 12000);
    CHECK(f1000.xmin == 11001 && f1000.xmax == 12000);
    CHECK(f10000.xmin == 2001 && f10000.xmax == 12000);

    constexpr int kCols = 120;
    const tmon::Grid g_fit = tmon::draw(feed, 24, kCols, tmon::DrawOptions{0});
    CHECK(g_fit.row_plain(0).find("FIT") != std::string::npos);
    CHECK(g_fit.row_plain(23).find("f follow 100") != std::string::npos);

    const tmon::Grid g100 = tmon::draw(feed, 24, kCols, tmon::DrawOptions{100});
    CHECK(g100.row_plain(0).find("FOLLOW 100") != std::string::npos);
    CHECK(g100.row_plain(0).find("x 11901\u2013""12000") != std::string::npos);
    CHECK(g100.row_plain(23).find("f follow 1000") != std::string::npos);

    const tmon::Grid g1000 = tmon::draw(feed, 24, kCols, tmon::DrawOptions{1000});
    CHECK(g1000.row_plain(0).find("FOLLOW 1000") != std::string::npos);
    CHECK(g1000.row_plain(0).find("x 11001\u2013""12000") != std::string::npos);
    CHECK(g1000.row_plain(23).find("f follow 10000") != std::string::npos);

    const tmon::Grid g10000 = tmon::draw(feed, 24, kCols, tmon::DrawOptions{10000});
    CHECK(g10000.row_plain(0).find("FOLLOW 10000") != std::string::npos);
    CHECK(g10000.row_plain(0).find("x 2001\u2013""12000") != std::string::npos);
    CHECK(g10000.row_plain(23).find("f fit") != std::string::npos);
  }

  {
    const tmon::Feed feed = sample_feed();
    const tmon::Grid grid = tmon::draw(feed, 36, 120, {});
    const std::string header = grid.row_plain(0);
    CHECK(header.find("training monitor") != std::string::npos);
    CHECK(header.find("epoch 2") != std::string::npos);
    CHECK(header.find("step 1600") != std::string::npos);
    CHECK(header.find("14 samples") != std::string::npos);
    CHECK(header.find("0.03 sample/s") != std::string::npos);
    CHECK(header.find("x 1\u2013""14") != std::string::npos);
    CHECK(header.find("LIVE") != std::string::npos);
    const int loss_row = title_row(grid, "loss");
    const int lr_row = title_row(grid, "lr");
    const int grad_row = title_row(grid, "grad_norm");
    CHECK(loss_row >= 0);
    CHECK(lr_row > loss_row);
    CHECK(grad_row > lr_row);
    CHECK(title_row(grid, "epoch") < 0);
    CHECK(title_row(grid, "step") < 0);
    CHECK(grid.row_plain(loss_row).find("0.602236") != std::string::npos);
    int arrow = -1;
    for (int col = 0; col < grid.cols; ++col) {
      if (grid.at(loss_row, col).cp == U'\u2193') arrow = col;
    }
    CHECK(arrow >= 0);
    CHECK(grid.at(loss_row, arrow).style.fg == tmon::layout::kGood);
    CHECK(has_color(grid, tmon::series_color("loss", 0)));
    CHECK(has_color(grid, tmon::series_color("lr", 1)));
    CHECK(has_color(grid, tmon::series_color("grad_norm", 2)));

    int braille = 0;
    for (const tmon::Cell& cell : grid.cells) {
      if (cell.cp >= 0x2800 && cell.cp <= 0x28FF) ++braille;
    }
    CHECK(braille > 30);
    const std::string frame = grid.ansi();
    CHECK(frame.find("38;2;") != std::string::npos);
  }

  {
    tmon::Feed feed;
    feed.ingest("1970-01-01 00:00:00 step 1 loss 100");
    feed.ingest("1970-01-01 00:00:01 step 2 loss 70");
    feed.ingest("1970-01-01 00:00:02 step 3 loss 30");
    feed.ingest("1970-01-01 00:00:03 step 4 loss 0");
    const tmon::Grid grid = tmon::draw(feed, 30, 90, {});
    const int mid = tmon::layout::kPlot + (90 - tmon::layout::kPlot) / 2;
    const int left = topmost_dot(grid, tmon::layout::kPlot, mid);
    const int right = topmost_dot(grid, mid, 90);
    CHECK(left < 1000000);
    CHECK(right < 1000000);
    CHECK(left < right);
  }

  {
    const tmon::Grid waiting = tmon::draw(tmon::Feed{}, 24, 80, {});
    CHECK(waiting.plain().find("waiting for training lines") != std::string::npos);
    const tmon::Grid tiny = tmon::draw(sample_feed(), 3, 40, {});
    CHECK(tiny.plain().find("terminal too small") != std::string::npos);
  }

  if (g_failed != 0) {
    std::fprintf(stderr, "%d failed, %d passed\n", g_failed, g_passed);
    return 1;
  }
  std::printf("%d passed\n", g_passed);
  return 0;
}
