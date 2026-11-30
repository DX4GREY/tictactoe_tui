#include "game.h"

#include <algorithm>

namespace {
const int DIRS[4][2] = {{0, 1}, {1, 0}, {1, 1}, {1, -1}};
}

int winLengthFor(int size) { return size <= 3 ? 3 : 4; }

void Board::reset(int n, int customWinLen) {
  size_ = std::max(3, std::min(9, n));
  winLen_ = (customWinLen > 0) ? customWinLen : winLengthFor(size_);
  cells_.assign(static_cast<size_t>(size_) * static_cast<size_t>(size_), 0);
}

bool Board::full() const {
  for (int v : cells_)
    if (v == 0) return false;
  return true;
}

int Board::moves() const {
  int n = 0;
  for (int v : cells_)
    if (v != 0) ++n;
  return n;
}

bool Board::place(int r, int c, int mark) {
  if (!inside(r, c) || mark < 1 || mark > 2) return false;
  int& v = cells_[static_cast<size_t>(r) * static_cast<size_t>(size_) + static_cast<size_t>(c)];
  if (v != 0) return false;
  v = mark;
  return true;
}

WinInfo Board::around(int r, int c, int mark) const {
  WinInfo info;
  if (mark == 0) return info;
  for (const auto& d : DIRS) {
    std::vector<std::pair<int, int>> line;
    int rr = r, cc = c;
    while (inside(rr, cc) && at(rr, cc) == mark) {
      rr -= d[0];
      cc -= d[1];
    }
    rr += d[0];
    cc += d[1];
    while (inside(rr, cc) && at(rr, cc) == mark) {
      line.emplace_back(rr, cc);
      rr += d[0];
      cc += d[1];
    }
    if (static_cast<int>(line.size()) >= winLen_) {
      info.winner = mark;
      info.line = line;
      return info;
    }
  }
  return info;
}

WinInfo Board::scanWinner() const {
  for (int r = 0; r < size_; ++r)
    for (int c = 0; c < size_; ++c) {
      const int m = at(r, c);
      if (m == 0) continue;
      WinInfo info = around(r, c, m);
      if (info.winner != 0) return info;
    }
  return WinInfo{};
}
