// game.h — N×N TicTacToe board logic + 4-level bot AI.
#pragma once

#include <string>
#include <utility>
#include <vector>

// Win length rule by board dimension:
//   3x3 -> 3 in a row, 4x4 -> 4 in a row, 5x5 and larger -> 4 in a row.
int winLengthFor(int size);

struct WinInfo {
  int winner = 0;  // 0 = none
  std::vector<std::pair<int, int>> line;
};

class Board {
 public:
  Board() { reset(3); }
  explicit Board(int n) { reset(n); }

  void reset(int n);

  int size() const { return size_; }
  int winLen() const { return winLen_; }
  const std::vector<int>& cells() const { return cells_; }

  bool inside(int r, int c) const { return r >= 0 && r < size_ && c >= 0 && c < size_; }
  int at(int r, int c) const {
    return inside(r, c) ? cells_[static_cast<size_t>(r) * static_cast<size_t>(size_) + static_cast<size_t>(c)]
                        : -1;
  }
  bool isFree(int r, int c) const { return at(r, c) == 0; }
  bool full() const;
  int count(int mark) const;
  int empties() const;

  bool place(int r, int c, int mark);
  void undo(int r, int c);
  std::vector<std::pair<int, int>> legalMoves() const;

  // Scan the entire board (used for state restoration / validation).
  WinInfo scanWinner() const;
  // Check for a win passing through cell (r,c) belonging to `mark`.
  WinInfo around(int r, int c, int mark) const;

 private:
  int size_ = 3;
  int winLen_ = 3;
  std::vector<int> cells_;
};

namespace bot {

enum Level { EASY = 0, MEDIUM = 1, HARD = 2, IMPOSSIBLE = 3, LEVEL_COUNT = 4 };

const char* levelName(Level lv);
const char* levelDesc(Level lv);

struct Move {
  int r = -1;
  int c = -1;
  bool valid() const { return r >= 0 && c >= 0; }
};

// Choose the best move for `me` (1=X, 2=O).
Move choose(const Board& board, int me, Level lv);

}  // namespace bot
