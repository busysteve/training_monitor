#include "term.hpp"

#include <cerrno>
#include <csignal>
#include <cstdio>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace tmon {
namespace {

volatile std::sig_atomic_t g_resize = 0;
volatile std::sig_atomic_t g_stop = 0;

void on_resize(int) { g_resize = 1; }
void on_stop(int) { g_stop = 1; }

struct sigaction g_old_winch {};
struct sigaction g_old_int {};
struct sigaction g_old_term {};
struct sigaction g_old_hup {};

void write_all(int fd, std::string_view data) {
  // The tty is non-blocking so key polls do not stall. A full frame is larger
  // than the pty buffer, and dropping the tail leaves only the first chart.
  while (!data.empty()) {
    const ssize_t n = ::write(fd, data.data(), data.size());
    if (n > 0) {
      data.remove_prefix(static_cast<std::size_t>(n));
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    if (n == 0 || (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))) {
      if (g_stop) return;
      pollfd pfd{fd, POLLOUT, 0};
      const int rc = ::poll(&pfd, 1, 50);
      if (rc < 0 && errno != EINTR) return;
      continue;
    }
    return;
  }
}

}  // namespace

Terminal::~Terminal() { leave(); }

bool Terminal::open(bool watch_stdin) {
  watch_stdin_ = watch_stdin;
  tty_ = ::open("/dev/tty", O_RDWR | O_CLOEXEC);
  if (tty_ < 0) return false;

  termios original{};
  if (tcgetattr(tty_, &original) != 0) {
    ::close(tty_);
    tty_ = -1;
    return false;
  }

  termios raw = original;
  raw.c_lflag = static_cast<tcflag_t>(raw.c_lflag & ~(ICANON | ECHO | ISIG));
  raw.c_iflag = static_cast<tcflag_t>(raw.c_iflag & ~(IXON | ICRNL | INLCR));
  raw.c_oflag = static_cast<tcflag_t>(raw.c_oflag & ~OPOST);
  raw.c_cc[VMIN] = 0;
  raw.c_cc[VTIME] = 0;
  if (tcsetattr(tty_, TCSAFLUSH, &raw) != 0) {
    ::close(tty_);
    tty_ = -1;
    return false;
  }
  raw_set_ = true;
  orig_ = original;

  if (watch_stdin_ && !::isatty(STDIN_FILENO)) {
    stdin_flags_ = ::fcntl(STDIN_FILENO, F_GETFL, 0);
    if (stdin_flags_ >= 0) {
      ::fcntl(STDIN_FILENO, F_SETFL, stdin_flags_ | O_NONBLOCK);
      stdin_changed_ = true;
    }
  }
  const int tty_flags = ::fcntl(tty_, F_GETFL, 0);
  if (tty_flags >= 0) ::fcntl(tty_, F_SETFL, tty_flags | O_NONBLOCK);

  struct sigaction action {};
  action.sa_handler = on_resize;
  sigemptyset(&action.sa_mask);
  action.sa_flags = 0;
  sigaction(SIGWINCH, &action, &g_old_winch);
  action.sa_handler = on_stop;
  sigaction(SIGINT, &action, &g_old_int);
  sigaction(SIGTERM, &action, &g_old_term);
  sigaction(SIGHUP, &action, &g_old_hup);
  signals_installed_ = true;

  write_all(tty_, "\033[?1049h\033[?25l\033[?7l");
  alt_set_ = true;
  refresh_size();
  ok_ = true;
  return true;
}

void Terminal::leave() {
  if (alt_set_ && tty_ >= 0) {
    write_all(tty_, "\033[?7h\033[?25h\033[?1049l\033[0m");
    alt_set_ = false;
  }
  if (raw_set_ && tty_ >= 0) {
    tcsetattr(tty_, TCSAFLUSH, &orig_);
    raw_set_ = false;
  }
  if (stdin_changed_ && stdin_flags_ >= 0) {
    ::fcntl(STDIN_FILENO, F_SETFL, stdin_flags_);
    stdin_changed_ = false;
  }
  if (signals_installed_) {
    sigaction(SIGWINCH, &g_old_winch, nullptr);
    sigaction(SIGINT, &g_old_int, nullptr);
    sigaction(SIGTERM, &g_old_term, nullptr);
    sigaction(SIGHUP, &g_old_hup, nullptr);
    signals_installed_ = false;
  }
  if (tty_ >= 0) {
    ::close(tty_);
    tty_ = -1;
  }
  ok_ = false;
}

void Terminal::refresh_size() {
  winsize size{};
  if (tty_ >= 0 && ::ioctl(tty_, TIOCGWINSZ, &size) == 0 && size.ws_row > 0 && size.ws_col > 0) {
    rows_ = size.ws_row;
    cols_ = size.ws_col;
  }
}

void Terminal::write_frame(std::string_view frame) {
  if (tty_ >= 0) write_all(tty_, frame);
}

int Terminal::poll_events(int timeout_ms) {
  if (g_stop) return kStop;
  if (g_resize) {
    g_resize = 0;
    refresh_size();
    return kResize;
  }

  pollfd fds[2];
  int count = 0;
  int stdin_index = -1;
  if (watch_stdin_ && !stdin_eof_) {
    stdin_index = count;
    fds[count++] = pollfd{STDIN_FILENO, POLLIN, 0};
  }
  const int tty_index = count;
  fds[count++] = pollfd{tty_, POLLIN, 0};

  int rc = 0;
  do {
    rc = ::poll(fds, static_cast<nfds_t>(count), timeout_ms);
  } while (rc < 0 && errno == EINTR && !g_stop && !g_resize);

  int events = 0;
  if (g_stop) events |= kStop;
  if (g_resize) {
    g_resize = 0;
    refresh_size();
    events |= kResize;
  }
  if (rc <= 0) return events;
  if (stdin_index >= 0 && (fds[stdin_index].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL))) {
    events |= kData;
  }
  if (fds[tty_index].revents & (POLLHUP | POLLERR | POLLNVAL)) events |= kStop;
  else if (fds[tty_index].revents & POLLIN) events |= kKey;
  return events;
}

bool Terminal::read_stdin(std::string& out) {
  out.clear();
  char buf[4096];
  for (;;) {
    const ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
    if (n > 0) {
      out.append(buf, static_cast<std::size_t>(n));
      continue;
    }
    if (n == 0) {
      stdin_eof_ = true;
      return false;
    }
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return true;
    stdin_eof_ = true;
    return false;
  }
}

void Terminal::drain_keys() {
  char buf[64];
  for (;;) {
    const ssize_t n = ::read(tty_, buf, sizeof buf);
    if (n > 0) {
      keys_.append(buf, static_cast<std::size_t>(n));
      continue;
    }
    break;
  }
}

int Terminal::pop_key() {
  if (keys_.empty()) return -1;
  const unsigned char key = static_cast<unsigned char>(keys_[0]);
  keys_.erase(keys_.begin());
  if (key == 27) {
    keys_.clear();
    return -1;
  }
  return key;
}

}  // namespace tmon
