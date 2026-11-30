// game.h — board logic (used by server for authoritative validation).
#pragma once

#include <utility>
#include <vector>

int winLengthFor(int size);

struct WinInfo {
  int winner = 0;
  std::vector<std::pair<int, int>> line;
};

class Board {
 public:
  Board() { reset(3); }
  explicit Board(int n) { reset(n); }

  void reset(int n, int customWinLen = 0);

  int size() const { return size_; }
  int winLen() const { return winLen_; }
  const std::vector<int>& cells() const { return cells_; }

  bool inside(int r, int c) const { return r >= 0 && r < size_ && c >= 0 && c < size_; }
  int at(int r, int c) const {
    return inside(r, c)
               ? cells_[static_cast<size_t>(r) * static_cast<size_t>(size_) + static_cast<size_t>(c)]
               : -1;
  }
  bool isFree(int r, int c) const { return at(r, c) == 0; }
  bool full() const;
  int moves() const;

  bool place(int r, int c, int mark);
  WinInfo around(int r, int c, int mark) const;
  WinInfo scanWinner() const;

 private:
  int size_ = 3;
  int winLen_ = 3;
  std::vector<int> cells_;
};
