// tui.h — lightweight ANSI + termios TUI engine (no ncurses).
//
// Features:
//   * alternate screen, hidden cursor, autowrap disabled
//   * internal framebuffer + per-row diff rendering (flicker-free)
//   * 256 colors, bold/dim/italic/underline/reverse
//   * input: arrows, Home/End/PgUp/PgDn, Tab, Backspace, Del, Esc, UTF-8
//   * automatic resize handling (SIGWINCH)
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tui {

enum : int {
  KEY_NONE = 0,
  KEY_UP = 1000,
  KEY_DOWN,
  KEY_LEFT,
  KEY_RIGHT,
  KEY_ENTER,
  KEY_ESC,
  KEY_TAB,
  KEY_BTAB,
  KEY_BACKSPACE,
  KEY_DELETE,
  KEY_HOME,
  KEY_END,
  KEY_PGUP,
  KEY_PGDN,
  KEY_CTRL_C,
  KEY_RESIZE,
  KEY_UNKNOWN
};

// Display width (columns) of a UTF-8 string.
int textWidth(const std::string& s);

struct Style {
  int fg = -1;
  int bg = -1;
  bool bold = false;
  bool dim = false;
  bool italic = false;
  bool underline = false;
  bool reverse = false;

  Style() = default;
  explicit Style(int fg_) : fg(fg_) {}
  Style(int fg_, int bg_) : fg(fg_), bg(bg_) {}

  Style& B() { bold = true; return *this; }
  Style& D() { dim = true; return *this; }
  Style& I() { italic = true; return *this; }
  Style& U() { underline = true; return *this; }
  Style& R() { reverse = true; return *this; }

  bool operator==(const Style& o) const {
    return fg == o.fg && bg == o.bg && bold == o.bold && dim == o.dim &&
           italic == o.italic && underline == o.underline && reverse == o.reverse;
  }
  bool operator!=(const Style& o) const { return !(*this == o); }
};

class Screen {
 public:
  ~Screen();

  bool init(std::string& err);
  void shutdown();

  void refreshSize();
  int cols() const { return cols_; }
  int rows() const { return rows_; }
  bool tiny() const { return cols_ < 46 || rows_ < 16; }
  bool resized() const { return resized_; }

  void clear(const Style& st = Style());
  void put(int x, int y, const std::string& text, const Style& st = Style());
  void fill(int x, int y, int w, int h, const Style& st);
  void hline(int x, int y, int len, const Style& st, const std::string& ch = "\u2500");
  void vline(int x, int y, int len, const Style& st, const std::string& ch = "\u2502");
  void border(int x, int y, int w, int h, const Style& st, const std::string& title = "",
              const Style& titleSt = Style());
  void textCentered(int x, int y, int w, const std::string& s, const Style& st);

  void present();
  int poll(int timeoutMs);

 private:
  struct Cell {
    std::string ch{" "};
    Style st;
    bool operator==(const Cell& o) const { return ch == o.ch && st == o.st; }
  };

  void ensureBuffers();
  bool takeKey(int& out);
  bool feedKey(int& out);

  std::vector<Cell> cur_, prev_;
  int cols_ = 0, rows_ = 0, prevCols_ = 0, prevRows_ = 0;
  std::string pending_;
  bool inited_ = false;
  bool resized_ = false;
  bool forceFull_ = true;
};

}  // namespace tui
