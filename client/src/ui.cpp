#include "ui.h"

#include <algorithm>

#include "theme.h"

namespace ui {
namespace {
const std::string kHLine = "\u2500";
const std::string kVLine = "\u2502";
}  // namespace

void titleBar(tui::Screen& s, const std::string& title, const std::string& right) {
  const int w = s.cols();
  tui::Style bar(theme::ACCENT, theme::BG_PANEL);
  s.fill(0, 0, w, 1, bar);
  s.put(1, 0, title, tui::Style(theme::ACCENT, theme::BG_PANEL).B());
  if (!right.empty()) {
    const int tw = tui::textWidth(right);
    const int x = std::max(1, w - tw - 2);
    s.put(x, 0, right, tui::Style(theme::MUTED, theme::BG_PANEL));
  }
}

void footer(tui::Screen& s, const std::vector<Hint>& hints) {
  const int y = s.rows() - 1;
  s.fill(0, y, s.cols(), 1, tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));
  int x = 2;
  for (size_t i = 0; i < hints.size(); ++i) {
    if (x + 2 >= s.cols()) break;
    const std::string key = " " + hints[i].first + " ";
    s.put(x, y, key, tui::Style(theme::BG, theme::ACCENT).B());
    x += tui::textWidth(key) + 1;
    s.put(x, y, hints[i].second, tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));
    x += tui::textWidth(hints[i].second) + 3;
  }
}

void panel(tui::Screen& s, int x, int y, int w, int h, const std::string& title) {
  if (w < 4 || h < 3) return;
  s.fill(x, y, w, h, tui::Style(theme::TEXT, theme::BG_PANEL));
  s.border(x, y, w, h, tui::Style(theme::BORDER, theme::BG_PANEL), title,
           tui::Style(theme::ACCENT2, theme::BG_PANEL).B());
}

int boardWidth(int n) { return n * 4 + 1; }
int boardHeight(int n) { return n * 2 + 1; }

std::string markGlyph(int mark) { return mark == 1 ? "X" : (mark == 2 ? "O" : "\u00b7"); }

int markColor(int mark) { return mark == 1 ? theme::X_COLOR : (mark == 2 ? theme::O_COLOR : theme::FAINT); }

int markBg(int mark) { return mark == 1 ? 94 : (mark == 2 ? 24 : theme::BG_PANEL); }

std::string markName(int mark) { return mark == 1 ? "X" : (mark == 2 ? "O" : "-"); }

void pill(tui::Screen& s, int x, int y, const std::string& text, int fg, int bg) {
  s.put(x, y, " " + text + " ", tui::Style(fg, bg).B());
}

void board(tui::Screen& s, const Board& b, int ox, int oy, const BoardView& v) {
  const int n = b.size();
  const tui::Style border(theme::BORDER, theme::BG_PANEL);

  auto inLine = [&](int r, int c) {
    for (const auto& p : v.line)
      if (p.first == r && p.second == c) return true;
    return false;
  };

  // Board background
  s.fill(ox, oy, boardWidth(n), boardHeight(n), tui::Style(theme::TEXT, theme::BG_PANEL));

  // Horizontal lines
  for (int j = 0; j <= n; ++j) {
    const int y = oy + j * 2;
    for (int i = 0; i < n; ++i) s.hline(ox + i * 4 + 1, y, 3, border, kHLine);
  }
  // Vertical lines
  for (int i = 0; i <= n; ++i) {
    const int x = ox + i * 4;
    for (int j = 0; j < n; ++j) s.vline(x, oy + j * 2 + 1, 1, border, kVLine);
  }
  // Intersections
  for (int j = 0; j <= n; ++j) {
    for (int i = 0; i <= n; ++i) {
      const int x = ox + i * 4;
      const int y = oy + j * 2;
      std::string g;
      if (j == 0) g = (i == 0) ? "\u250c" : (i == n ? "\u2510" : "\u252c");
      else if (j == n) g = (i == 0) ? "\u2514" : (i == n ? "\u2518" : "\u2534");
      else g = (i == 0) ? "\u251c" : (i == n ? "\u2524" : "\u253c");
      s.put(x, y, g, border);
    }
  }

  // Coordinate labels for larger boards
  if (n >= 4) {
    for (int i = 0; i < n; ++i) {
      const std::string lbl(1, static_cast<char>('a' + i));
      s.put(ox + i * 4 + 2, oy - 1, lbl, tui::Style(theme::FAINT, theme::BG));
      s.put(ox - 2, oy + i * 2 + 1, std::to_string(i + 1), tui::Style(theme::FAINT, theme::BG));
    }
  }

  // Cell contents
  for (int r = 0; r < n; ++r) {
    for (int c = 0; c < n; ++c) {
      const int x = ox + c * 4 + 1;
      const int y = oy + r * 2 + 1;
      const int val = b.at(r, c);
      const bool isCur = v.cursor && r == v.curR && c == v.curC;
      const bool isLast = (r == v.lastR && c == v.lastC);
      const bool isWin = inLine(r, c);

      int bg = theme::BG_PANEL;
      if (isWin) bg = theme::BG_WIN;
      else if (isCur) bg = theme::BG_FOCUS;

      tui::Style st(theme::FAINT, bg);
      if (val != 0) {
        st.fg = isWin ? theme::GOLD : markColor(val);
        st.bold = true;
        if (isLast && !isWin) st.underline = true;
      } else if (isCur) {
        st.fg = theme::ACCENT;
      }
      if (isCur) st.reverse = false;
      s.put(x, y, "   ", st);
      if (val != 0) s.put(x + 1, y, markGlyph(val), st);
      else if (isCur) s.put(x + 1, y, "+", st);
    }
  }
}

}  // namespace ui
