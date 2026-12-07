#include "render.hpp"
#include "sample.hpp"
#include "term.hpp"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include <sys/ioctl.h>
#include <unistd.h>

namespace {

void usage(std::FILE* out) {
  std::fputs(
      "usage: training_monitor [--demo] [--once]\n"
      "\n"
      "Read training log lines and draw one self-scaling chart per numeric field.\n"
      "Only lines that begin with a timestamp are read. Each numeric field gets\n"
      "its own chart. epoch and step are shown in the header instead of charted.\n"
      "The x axis is the sample number.\n"
      "\n"
      "  training_monitor            follow a log on stdin\n"
      "  training_monitor --demo     play a built-in sample\n"
      "  training_monitor --once     read stdin to EOF and print one frame\n"
      "\n"
      "Keys: q quit, f cycle fit / follow 100 / 1000 / 10000 samples.\n"
      "A sample line looks like:\n"
      "  2026-12-03 12:23:39.992 epoch 1 step 1470 loss 0.675612 lr 0.0002463955 grad_norm 0.184274\n",
      out);
}

std::vector<std::string> split_lines(std::string_view text) {
  std::vector<std::string> lines;
  std::size_t begin = 0;
  while (begin < text.size()) {
    std::size_t end = text.find('\n', begin);
    if (end == std::string_view::npos) end = text.size();
    std::string_view line = text.substr(begin, end - begin);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (!line.empty()) lines.emplace_back(line);
    if (end == text.size()) break;
    begin = end + 1;
  }
  return lines;
}

void ingest_pending(tmon::Feed& feed, std::string& pending, bool flush) {
  std::size_t used = 0;
  while (used < pending.size()) {
    const std::size_t pos = pending.find('\n', used);
    if (pos == std::string::npos) break;
    std::string_view line(pending.data() + used, pos - used);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    feed.ingest(line);
    used = pos + 1;
  }
  if (used > 0) pending.erase(0, used);
  if (flush && !pending.empty()) {
    feed.ingest(pending);
    pending.clear();
  }
}

class Demo {
 public:
  explicit Demo(std::vector<std::string> lines) : lines_(std::move(lines)) {}

  bool done() const { return next_ >= lines_.size(); }

  void prime(tmon::Feed& feed) {
    if (lines_.empty()) {
      feed.set_eof(true);
      return;
    }
    feed.ingest(lines_[0]);
    next_ = 1;
    if (done()) feed.set_eof(true);
    else next_at_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
  }

  int ms_until() const {
    if (done()) return -1;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        next_at_ - std::chrono::steady_clock::now())
                        .count();
    if (ms < 0) return 0;
    if (ms > 60000) return 60000;
    return static_cast<int>(ms);
  }

  bool pump(tmon::Feed& feed) {
    if (done() || std::chrono::steady_clock::now() < next_at_) return false;
    feed.ingest(lines_[next_++]);
    if (done()) feed.set_eof(true);
    else next_at_ += std::chrono::milliseconds(200);
    return true;
  }

 private:
  std::vector<std::string> lines_;
  std::size_t next_ = 0;
  std::chrono::steady_clock::time_point next_at_{};
};

int env_size(const char* name) {
  const char* value = std::getenv(name);
  if (value == nullptr || value[0] == '\0') return 0;
  char* end = nullptr;
  const long parsed = std::strtol(value, &end, 10);
  if (end == value || parsed <= 0 || parsed > 1000) return 0;
  return static_cast<int>(parsed);
}

int run_once(tmon::Feed feed) {
  feed.set_eof(true);
  int rows = env_size("LINES");
  int cols = env_size("COLUMNS");
  if ((rows == 0 || cols == 0) && ::isatty(STDOUT_FILENO)) {
    winsize size{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0) {
      if (rows == 0 && size.ws_row > 0) rows = size.ws_row;
      if (cols == 0 && size.ws_col > 0) cols = size.ws_col;
    }
  }
  if (rows == 0) rows = 40;
  if (cols == 0) cols = 120;
  const tmon::Grid grid = tmon::draw(feed, rows, cols, {});
  const std::string frame = grid.ansi_lines();
  std::fwrite(frame.data(), 1, frame.size(), stdout);
  return std::fflush(stdout) == 0 ? 0 : 1;
}

tmon::Feed feed_from_stdin() {
  tmon::Feed feed;
  std::string pending;
  char buf[8192];
  for (;;) {
    const ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
    if (n > 0) {
      pending.append(buf, static_cast<std::size_t>(n));
      ingest_pending(feed, pending, false);
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    break;
  }
  ingest_pending(feed, pending, true);
  return feed;
}

int run_live(bool demo) {
  tmon::Terminal terminal;
  if (!terminal.open(!demo)) {
    std::fputs("training_monitor: could not open a terminal\n", stderr);
    return 1;
  }

  tmon::Feed feed;
  Demo player(demo ? split_lines(tmon::kSampleLog) : std::vector<std::string>{});
  if (demo) player.prime(feed);

  std::string pending;
  int follow_samples = 0;
  bool dirty = true;
  for (;;) {
    if (dirty) {
      const tmon::Grid grid =
          tmon::draw(feed, terminal.rows(), terminal.cols(), tmon::DrawOptions{follow_samples});
      terminal.write_frame(grid.ansi());
      dirty = false;
    }

    const int timeout = demo ? player.ms_until() : -1;
    const int events = terminal.poll_events(timeout);
    if (events & tmon::Terminal::kStop) break;
    if (events & tmon::Terminal::kResize) dirty = true;
    if (events & tmon::Terminal::kKey) {
      terminal.drain_keys();
      for (;;) {
        const int key = terminal.pop_key();
        if (key < 0) break;
        if (key == 'q' || key == 'Q' || key == 3) return 0;
        if (key == 'f' || key == 'F') {
          follow_samples = tmon::next_follow_samples(follow_samples);
          dirty = true;
        }
        if (key == 12) dirty = true;
      }
    }
    if (!demo && (events & tmon::Terminal::kData)) {
      std::string chunk;
      const bool more = terminal.read_stdin(chunk);
      if (!chunk.empty()) {
        pending += chunk;
        ingest_pending(feed, pending, false);
        dirty = true;
      }
      if (!more) {
        ingest_pending(feed, pending, true);
        feed.set_eof(true);
        dirty = true;
      }
    }
    if (demo && player.pump(feed)) dirty = true;
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  bool demo = false;
  bool once = false;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg(argv[i]);
    if (arg == "--demo") demo = true;
    else if (arg == "--once") once = true;
    else if (arg == "--help" || arg == "-h") {
      usage(stdout);
      return 0;
    } else {
      usage(stderr);
      return 2;
    }
  }

  if (once) {
    tmon::Feed feed;
    if (demo) {
      for (const std::string& line : split_lines(tmon::kSampleLog)) feed.ingest(line);
    } else {
      feed = feed_from_stdin();
    }
    return run_once(std::move(feed));
  }

  if (!demo && ::isatty(STDIN_FILENO)) {
    usage(stderr);
    std::fputs("\nstdin is a terminal. Pipe a log, or pass --demo.\n", stderr);
    return 2;
  }
  return run_live(demo);
}
