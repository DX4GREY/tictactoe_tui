#include "tui.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <cstdlib>

#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

namespace tui {
namespace {

termios g_orig;
bool g_have_termios = false;
volatile sig_atomic_t g_winch = 0;

void onWinch(int) { g_winch = 1; }

void writeAll(const char* data, size_t len) {
  size_t off = 0;
  while (off < len) {
    ssize_t n = ::write(STDOUT_FILENO, data + off, len - off);
    if (n < 0) {
      if (errno == EINTR) continue;
      return;
    }
    if (n == 0) return;
    off += static_cast<size_t>(n);
  }
}

void writeStr(const std::string& s) { writeAll(s.data(), s.size()); }

// --- UTF-8 ---------------------------------------------------------------
int decode(const std::string& s, size_t& i) {
  const unsigned char c = static_cast<unsigned char>(s[i]);
  if (c < 0x80) {
    ++i;
    return c;
  }
  int need = 0, cp = 0;
  if ((c & 0xE0) == 0xC0) {
    need = 1;
    cp = c & 0x1F;
  } else if ((c & 0xF0) == 0xE0) {
    need = 2;
    cp = c & 0x0F;
  } else if ((c & 0xF8) == 0xF0) {
    need = 3;
    cp = c & 0x07;
  } else {
    ++i;
    return 0xFFFD;
  }
  if (i + static_cast<size_t>(need) >= s.size()) {
    ++i;
    return 0xFFFD;
  }
  for (int k = 0; k < need; ++k) {
    const unsigned char cc = static_cast<unsigned char>(s[i + 1 + static_cast<size_t>(k)]);
    if ((cc & 0xC0) != 0x80) {
      ++i;
      return 0xFFFD;
    }
    cp = (cp << 6) | (cc & 0x3F);
  }
  i += static_cast<size_t>(need) + 1;
  return cp;
}

void encode(int cp, std::string& out) {
  if (cp < 0) return;
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

int cpWidth(int cp) {
  if (cp <= 0) return 0;
  if (cp < 32 || (cp >= 0x7F && cp < 0xA0)) return 0;
  if (cp >= 0x0300 && cp <= 0x036F) return 0;  // combining
  if (cp >= 0x200B && cp <= 0x200F) return 0;
  if (cp >= 0xFE00 && cp <= 0xFE0F) return 0;
  if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0x303E) ||
      (cp >= 0x3041 && cp <= 0x33FF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
      (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xA000 && cp <= 0xA4CF) ||
      (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
      (cp >= 0xFE30 && cp <= 0xFE6F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
      (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1F64F) ||
      (cp >= 0x1F900 && cp <= 0x1F9FF) || (cp >= 0x1FA70 && cp <= 0x1FAFF) ||
      (cp >= 0x20000 && cp <= 0x3FFFD))
    return 2;
  return 1;
}

void appendSgr(std::string& out, const Style& st) {
  out += "\x1b[0";
  if (st.bold) out += ";1";
  if (st.dim) out += ";2";
  if (st.italic) out += ";3";
  if (st.underline) out += ";4";
  if (st.reverse) out += ";7";
  out += ";39";
  out += ";49";
  if (st.fg >= 0) {
    out += ";38;5;";
    out += std::to_string(st.fg);
  }
  if (st.bg >= 0) {
    out += ";48;5;";
    out += std::to_string(st.bg);
  }
  out += 'm';
}

}  // namespace

int textWidth(const std::string& s) {
  size_t i = 0;
  int w = 0;
  while (i < s.size()) {
    int cp = decode(s, i);
    w += cpWidth(cp);
  }
  return w;
}

Screen::~Screen() {
  if (inited_) shutdown();
}

bool Screen::init(std::string& err) {
  if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
    err = "requires an interactive terminal (TTY)";
    return false;
  }
  if (tcgetattr(STDIN_FILENO, &g_orig) != 0) {
    err = std::string("tcgetattr: ") + std::strerror(errno);
    return false;
  }
  termios raw = g_orig;
  raw.c_iflag &= ~static_cast<tcflag_t>(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR |
                                        IGNCR | ICRNL | IXON);
  raw.c_oflag &= ~static_cast<tcflag_t>(OPOST);
  raw.c_lflag &= ~static_cast<tcflag_t>(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
  raw.c_cflag |= CS8;
  raw.c_cc[VMIN] = 0;
  raw.c_cc[VTIME] = 0;
  if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) {
    err = std::string("tcsetattr: ") + std::strerror(errno);
    return false;
  }
  g_have_termios = true;

  struct sigaction sa;
  std::memset(&sa, 0, sizeof sa);
  sa.sa_handler = onWinch;
  sigaction(SIGWINCH, &sa, nullptr);
  std::signal(SIGPIPE, SIG_IGN);

  static const char kEnter[] = "\x1b[?1049h\x1b[?25l\x1b[?7l\x1b[0m\x1b[2J\x1b[H";
  writeAll(kEnter, sizeof(kEnter) - 1);

  inited_ = true;
  resized_ = true;
  forceFull_ = true;
  refreshSize();
  return true;
}

void Screen::shutdown() {
  if (!inited_) return;
  static const char kLeave[] = "\x1b[0m\x1b[?7h\x1b[?25h\x1b[?1049l";
  writeAll(kLeave, sizeof(kLeave) - 1);
  if (g_have_termios) {
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_orig);
    g_have_termios = false;
  }
  inited_ = false;
}

void Screen::refreshSize() {
  struct winsize ws;
  int c = 80, r = 24;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
    c = ws.ws_col;
    r = ws.ws_row;
  }
  if (c != cols_ || r != rows_) {
    cols_ = c;
    rows_ = r;
    resized_ = true;
    forceFull_ = true;
  }
}

void Screen::ensureBuffers() {
  const size_t n = static_cast<size_t>(cols_) * static_cast<size_t>(rows_);
  if (cur_.size() != n) {
    cur_.assign(n, Cell{});
    prev_.clear();
    prevCols_ = -1;
    prevRows_ = -1;
    forceFull_ = true;
  }
}

void Screen::clear(const Style& st) {
  ensureBuffers();
  for (auto& c : cur_) {
    c.ch = " ";
    c.st = st;
  }
}

void Screen::put(int x, int y, const std::string& text, const Style& st) {
  if (y < 0 || y >= rows_) return;
  ensureBuffers();
  int cx = x;
  size_t i = 0;
  while (i < text.size()) {
    const int cp = decode(text, i);
    const int w = cpWidth(cp);
    if (w == 0) continue;
    if (cx >= cols_) break;
    if (cx >= 0) {
      if (w == 2 && cx + 1 >= cols_) {
        Cell& c = cur_[static_cast<size_t>(y) * static_cast<size_t>(cols_) + static_cast<size_t>(cx)];
        c.ch = " ";
        c.st = st;
      } else {
        Cell& c = cur_[static_cast<size_t>(y) * static_cast<size_t>(cols_) + static_cast<size_t>(cx)];
        std::string glyph;
        encode(cp, glyph);
        c.ch = glyph;
        c.st = st;
      }
      if (w == 2 && cx + 1 < cols_) {
        Cell& c2 = cur_[static_cast<size_t>(y) * static_cast<size_t>(cols_) + static_cast<size_t>(cx) + 1];
        c2.ch.clear();  // continuation cell (wide char)
        c2.st = st;
      }
    }
    cx += w;
  }
}

void Screen::fill(int x, int y, int w, int h, const Style& st) {
  for (int j = 0; j < h; ++j)
    for (int i = 0; i < w; ++i) put(x + i, y + j, " ", st);
}

void Screen::hline(int x, int y, int len, const Style& st, const std::string& ch) {
  for (int i = 0; i < len; ++i) put(x + i, y, ch, st);
}

void Screen::vline(int x, int y, int len, const Style& st, const std::string& ch) {
  for (int i = 0; i < len; ++i) put(x, y + i, ch, st);
}

void Screen::border(int x, int y, int w, int h, const Style& st, const std::string& title,
                    const Style& titleSt) {
  if (w < 2 || h < 2) return;
  hline(x + 1, y, w - 2, st);
  hline(x + 1, y + h - 1, w - 2, st);
  vline(x, y + 1, h - 2, st);
  vline(x + w - 1, y + 1, h - 2, st);
  put(x, y, "\u250c", st);
  put(x + w - 1, y, "\u2510", st);
  put(x, y + h - 1, "\u2514", st);
  put(x + w - 1, y + h - 1, "\u2518", st);
  if (!title.empty()) {
    std::string t = " ";
    t += title;
    t += " ";
    int tw = textWidth(t);
    int tx = x + (w - tw) / 2;
    if (tx < x + 1) tx = x + 1;
    put(tx, y, t, titleSt);
  }
}

void Screen::textCentered(int x, int y, int w, const std::string& s, const Style& st) {
  const int tw = textWidth(s);
  int px = x + (w - tw) / 2;
  if (px < x) px = x;
  put(px, y, s, st);
}

void Screen::present() {
  ensureBuffers();
  const bool full = forceFull_ || prev_.size() != cur_.size() || prevCols_ != cols_ ||
                    prevRows_ != rows_;
  std::string out;
  out.reserve(static_cast<size_t>(cols_) * static_cast<size_t>(rows_) * 3 + 1024);
  out += "\x1b[?2026h";  // synchronized output (ignored by older terminals)
  if (full) {
    out += "\x1b[0m\x1b[2J";
    prev_.assign(cur_.size(), Cell{});
    prevCols_ = cols_;
    prevRows_ = rows_;
  }
  for (int y = 0; y < rows_; ++y) {
    const size_t base = static_cast<size_t>(y) * static_cast<size_t>(cols_);
    bool changed = full;
    if (!changed) {
      for (int x = 0; x < cols_; ++x)
        if (!(cur_[base + static_cast<size_t>(x)] == prev_[base + static_cast<size_t>(x)])) {
          changed = true;
          break;
        }
    }
    if (!changed) continue;
    out += "\x1b[";
    out += std::to_string(y + 1);
    out += ";1H";
    Style last;
    bool have = false;
    for (int x = 0; x < cols_; ++x) {
      const Cell& c = cur_[base + static_cast<size_t>(x)];
      if (c.ch.empty()) continue;
      if (!have || !(c.st == last)) {
        appendSgr(out, c.st);
        last = c.st;
        have = true;
      }
      out += c.ch;
    }
    out += "\x1b[0m\x1b[K";
  }
  out += "\x1b[?2026l";
  writeStr(out);
  prev_ = cur_;
  prevCols_ = cols_;
  prevRows_ = rows_;
  forceFull_ = false;
  resized_ = false;
}

bool Screen::feedKey(int& out) {
  if (pending_.empty()) return false;
  const unsigned char c0 = static_cast<unsigned char>(pending_[0]);

  if (c0 == 0x1b) {
    if (pending_.size() == 1) {
      // might be standalone ESC or start of an escape sequence: wait briefly
      fd_set rf;
      FD_ZERO(&rf);
      FD_SET(STDIN_FILENO, &rf);
      timeval tv{0, 20000};
      if (select(STDIN_FILENO + 1, &rf, nullptr, nullptr, &tv) > 0) {
        char buf[64];
        ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
        if (n > 0) pending_.append(buf, static_cast<size_t>(n));
      }
      if (pending_.size() == 1) {
        pending_.erase(0, 1);
        out = KEY_ESC;
        return true;
      }
    }
    if (pending_.size() >= 2 && (pending_[1] == '[' || pending_[1] == 'O')) {
      size_t i = 2;
      std::string params;
      while (i < pending_.size() &&
             ((pending_[i] >= '0' && pending_[i] <= '9') || pending_[i] == ';')) {
        params += pending_[i];
        ++i;
      }
      if (i >= pending_.size()) {
        out = KEY_UNKNOWN;
        pending_.clear();
        return true;
      }
      const char fin = pending_[i];
      pending_.erase(0, i + 1);
      switch (fin) {
        case 'A': out = KEY_UP; return true;
        case 'B': out = KEY_DOWN; return true;
        case 'C': out = KEY_RIGHT; return true;
        case 'D': out = KEY_LEFT; return true;
        case 'H': out = KEY_HOME; return true;
        case 'F': out = KEY_END; return true;
        case 'Z': out = KEY_BTAB; return true;
        case '~': {
          int code = params.empty() ? 0 : std::atoi(params.c_str());
          switch (code) {
            case 1: case 7: out = KEY_HOME; return true;
            case 2: out = KEY_UNKNOWN; return true;
            case 3: out = KEY_DELETE; return true;
            case 4: case 8: out = KEY_END; return true;
            case 5: out = KEY_PGUP; return true;
            case 6: out = KEY_PGDN; return true;
            default: out = KEY_UNKNOWN; return true;
          }
        }
        default: out = KEY_UNKNOWN; return true;
      }
    }
    // Alt+<key> or malformed ESC: consume ESC only
    pending_.erase(0, 1);
    out = KEY_ESC;
    return true;
  }

  if (c0 == 0x03) {
    pending_.erase(0, 1);
    out = KEY_CTRL_C;
    return true;
  }
  if (c0 == '\r' || c0 == '\n') {
    pending_.erase(0, 1);
    out = KEY_ENTER;
    return true;
  }
  if (c0 == 0x7f || c0 == 0x08) {
    pending_.erase(0, 1);
    out = KEY_BACKSPACE;
    return true;
  }
  if (c0 == '\t') {
    pending_.erase(0, 1);
    out = KEY_TAB;
    return true;
  }
  if (c0 < 0x20) {
    pending_.erase(0, 1);
    out = KEY_UNKNOWN;
    return true;
  }
  size_t i = 0;
  const int cp = decode(pending_, i);
  pending_.erase(0, i);
  out = cp;
  return true;
}

int Screen::poll(int timeoutMs) {
  if (g_winch) {
    g_winch = 0;
    refreshSize();
    return KEY_RESIZE;
  }
  int key = KEY_NONE;
  if (feedKey(key)) return key;

  fd_set rf;
  FD_ZERO(&rf);
  FD_SET(STDIN_FILENO, &rf);
  timeval tv;
  tv.tv_sec = timeoutMs / 1000;
  tv.tv_usec = (timeoutMs % 1000) * 1000;
  const int r = select(STDIN_FILENO + 1, &rf, nullptr, nullptr, &tv);
  if (r < 0) return KEY_NONE;
  if (r == 0) return KEY_NONE;

  char buf[256];
  const ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
  if (n <= 0) return KEY_NONE;
  pending_.append(buf, static_cast<size_t>(n));
  if (feedKey(key)) return key;
  return KEY_NONE;
}

}  // namespace tui
