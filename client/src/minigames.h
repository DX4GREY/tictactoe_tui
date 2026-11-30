// minigames.h — Built-in extra TUI games: Connect Four, 2048, Snake, Minesweeper.
#pragma once

#include <array>
#include <deque>
#include <utility>
#include <vector>

#include "tui.h"

namespace mini {

enum class GameId { Connect4 = 0, Game2048 = 1, Snake = 2, Minesweeper = 3, Count = 4 };

// ---------------------------------------------------------------------------
// 1. Connect Four (7 cols x 6 rows, Player vs Bot)
// ---------------------------------------------------------------------------
class Connect4Game {
 public:
  static constexpr int kRows = 6;
  static constexpr int kCols = 7;

  Connect4Game() { reset(); }
  void reset();
  void tick(long long nowMs);
  void handleKey(int key, long long nowMs);
  void draw(tui::Screen& scr, long long frames) const;

 private:
  int dropRow(int col) const;
  bool checkWin(int mark, std::vector<std::pair<int, int>>& line) const;
  bool boardFull() const;
  int pickBotCol() const;
  void place(int col, int mark, long long nowMs);

  int grid_[kRows][kCols]{};
  int curCol_ = 3;
  int turn_ = 1;  // 1 = player, 2 = bot
  bool over_ = false;
  int winner_ = 0;
  bool botPending_ = false;
  long long botAt_ = 0;
  int wins_ = 0, losses_ = 0, draws_ = 0;
  std::vector<std::pair<int, int>> winLine_;
};

// ---------------------------------------------------------------------------
// 2. 2048 (4x4 sliding tile puzzle)
// ---------------------------------------------------------------------------
class Game2048 {
 public:
  Game2048() { reset(); }
  void reset();
  void handleKey(int key);
  void draw(tui::Screen& scr) const;
  int score() const { return score_; }
  bool isOver() const { return over_; }
  int cellAt(int r, int c) const { return grid_[r][c]; }

 private:
  void spawnTile();
  bool slide(int dir);  // 0=left, 1=right, 2=up, 3=down
  bool canMove() const;

  int grid_[4][4]{};
  int score_ = 0;
  int best_ = 0;
  bool won_ = false;
  bool over_ = false;
};

// ---------------------------------------------------------------------------
// 3. Snake (real-time arcade)
// ---------------------------------------------------------------------------
class SnakeGame {
 public:
  static constexpr int kW = 24;
  static constexpr int kH = 14;

  SnakeGame() { reset(0); }
  void reset(long long nowMs);
  void tick(long long nowMs);
  void handleKey(int key, long long nowMs);
  void draw(tui::Screen& scr) const;

 private:
  void spawnFood();
  int stepIntervalMs() const;

  std::deque<std::pair<int, int>> body_;
  int dirX_ = 1, dirY_ = 0;
  int nextDirX_ = 1, nextDirY_ = 0;
  std::pair<int, int> food_{12, 7};
  int score_ = 0;
  int best_ = 0;
  bool paused_ = false;
  bool over_ = false;
  long long lastStep_ = 0;
};

// ---------------------------------------------------------------------------
// 4. Minesweeper (9x9, 10 mines, safe first click)
// ---------------------------------------------------------------------------
class MinesweeperGame {
 public:
  static constexpr int kRows = 9;
  static constexpr int kCols = 9;
  static constexpr int kMines = 10;

  MinesweeperGame() { reset(); }
  void reset();
  void handleKey(int key);
  void draw(tui::Screen& scr) const;

 private:
  void placeMines(int safeR, int safeC);
  void reveal(int r, int c);
  void checkWin();

  bool mine_[kRows][kCols]{};
  bool revealed_[kRows][kCols]{};
  bool flagged_[kRows][kCols]{};
  int adj_[kRows][kCols]{};
  int curR_ = 4, curC_ = 4;
  bool generated_ = false;
  bool over_ = false;
  bool won_ = false;
  int flags_ = 0;
};

}  // namespace mini
