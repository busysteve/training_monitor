#pragma once

#include <string>

#include <termios.h>

namespace tmon {

// Full-screen terminal. Data comes from stdin. Keys and the frame go through
// /dev/tty, so a pipe on stdin still accepts q and f.
class Terminal {
 public:
  enum Event {
    kData = 1,
    kKey = 2,
    kResize = 4,
    kStop = 8,
  };

  Terminal() = default;
  ~Terminal();
  Terminal(const Terminal&) = delete;
  Terminal& operator=(const Terminal&) = delete;

  // watch_stdin is false for --demo, which does not read the feed.
  bool open(bool watch_stdin);
  bool ok() const { return ok_; }
  int rows() const { return rows_; }
  int cols() const { return cols_; }

  void write_frame(std::string_view frame);
  int poll_events(int timeout_ms);
  // Appends bytes that are ready. Returns false when stdin has reached EOF.
  bool read_stdin(std::string& out);
  void drain_keys();
  int pop_key();

 private:
  void refresh_size();
  void leave();

  int tty_ = -1;
  int rows_ = 24;
  int cols_ = 80;
  int stdin_flags_ = -1;
  bool watch_stdin_ = false;
  bool stdin_changed_ = false;
  bool stdin_eof_ = false;
  bool ok_ = false;
  bool raw_set_ = false;
  bool alt_set_ = false;
  bool signals_installed_ = false;
  std::string keys_;
  termios orig_{};
};

}  // namespace tmon
