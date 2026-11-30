#include "minigames.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

#include "theme.h"
#include "ui.h"

namespace mini {
namespace {

std::mt19937& rng() {
  static std::mt19937 gen(
      static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
  return gen;
}

int randInt(int n) { return n <= 0 ? 0 : static_cast<int>(rng()() % static_cast<unsigned>(n)); }

std::string padCenter(const std::string& s, int w) {
  const int tw = tui::textWidth(s);
  if (tw >= w) return s;
  const int l = (w - tw) / 2;
  const int r = w - tw - l;
  return std::string(static_cast<size_t>(l), ' ') + s + std::string(static_cast<size_t>(r), ' ');
}

const char* kSpin = "|/-\\";
std::string spin(long long frames) { return std::string(1, kSpin[(frames / 2) % 4]); }

}  // namespace

// ===========================================================================
// 1. Connect Four
// ===========================================================================
void Connect4Game::reset() {
  std::memset(grid_, 0, sizeof(grid_));
  curCol_ = 3;
  turn_ = 1;
  over_ = false;
  winner_ = 0;
  botPending_ = false;
  botAt_ = 0;
  winLine_.clear();
}

int Connect4Game::dropRow(int col) const {
  if (col < 0 || col >= kCols) return -1;
  for (int r = kRows - 1; r >= 0; --r) {
    if (grid_[r][col] == 0) return r;
  }
  return -1;
}

bool Connect4Game::boardFull() const {
  for (int c = 0; c < kCols; ++c)
    if (grid_[0][c] == 0) return false;
  return true;
}

bool Connect4Game::checkWin(int mark, std::vector<std::pair<int, int>>& line) const {
  static const int D[4][2] = {{0, 1}, {1, 0}, {1, 1}, {1, -1}};
  for (int r = 0; r < kRows; ++r) {
    for (int c = 0; c < kCols; ++c) {
      if (grid_[r][c] != mark) continue;
      for (const auto& d : D) {
        std::vector<std::pair<int, int>> pts;
        for (int k = 0; k < 4; ++k) {
          const int rr = r + d[0] * k;
          const int cc = c + d[1] * k;
          if (rr < 0 || rr >= kRows || cc < 0 || cc >= kCols || grid_[rr][cc] != mark) break;
          pts.emplace_back(rr, cc);
        }
        if (pts.size() == 4) {
          line = pts;
          return true;
        }
      }
    }
  }
  return false;
}

int Connect4Game::pickBotCol() const {
  std::vector<int> legal;
  for (int c = 0; c < kCols; ++c)
    if (dropRow(c) >= 0) legal.push_back(c);
  if (legal.empty()) return -1;

  // 1. Immediate win
  for (int c : legal) {
    Connect4Game sim = *this;
    int r = sim.dropRow(c);
    if (r < 0) continue;
    sim.grid_[r][c] = 2;
    std::vector<std::pair<int, int>> tmp;
    if (sim.checkWin(2, tmp)) return c;
  }
  // 2. Immediate block
  for (int c : legal) {
    Connect4Game sim = *this;
    int r = sim.dropRow(c);
    if (r < 0) continue;
    sim.grid_[r][c] = 1;
    std::vector<std::pair<int, int>> tmp;
    if (sim.checkWin(1, tmp)) return c;
  }
  // 3. Heuristic: avoid giving player an immediate win above, prefer center
  int bestCol = legal[0];
  int bestScore = -100000;
  for (int c : legal) {
    int score = 30 - std::abs(c - 3) * 8 + randInt(5);
    Connect4Game sim = *this;
    int r = sim.dropRow(c);
    if (r < 0) continue;
    sim.grid_[r][c] = 2;
    if (r > 0) {
      sim.grid_[r - 1][c] = 1;
      std::vector<std::pair<int, int>> tmp;
      if (sim.checkWin(1, tmp)) score -= 500;
    }
    if (score > bestScore) {
      bestScore = score;
      bestCol = c;
    }
  }
  return bestCol;
}

void Connect4Game::place(int col, int mark, long long nowMs) {
  const int r = dropRow(col);
  if (r < 0) return;
  grid_[r][col] = mark;
  std::vector<std::pair<int, int>> line;
  if (checkWin(mark, line)) {
    over_ = true;
    winner_ = mark;
    winLine_ = line;
    if (mark == 1) ++wins_;
    else ++losses_;
    return;
  }
  if (boardFull()) {
    over_ = true;
    winner_ = 0;
    ++draws_;
    return;
  }
  turn_ = (mark == 1) ? 2 : 1;
  if (turn_ == 2) {
    botPending_ = true;
    botAt_ = nowMs + 260;
  }
}

void Connect4Game::tick(long long nowMs) {
  if (!over_ && botPending_ && nowMs >= botAt_) {
    botPending_ = false;
    const int c = pickBotCol();
    if (c >= 0) place(c, 2, nowMs);
  }
}

void Connect4Game::handleKey(int key, long long nowMs) {
  if (key == 'r' || key == 'R') {
    reset();
    return;
  }
  if (over_) {
    if (key == tui::KEY_ENTER || key == ' ') reset();
    return;
  }
  if (key == tui::KEY_LEFT || key == 'a' || key == 'A') {
    curCol_ = (curCol_ + kCols - 1) % kCols;
  } else if (key == tui::KEY_RIGHT || key == 'd' || key == 'D') {
    curCol_ = (curCol_ + 1) % kCols;
  } else if ((key == tui::KEY_ENTER || key == ' ' || key == tui::KEY_DOWN) && turn_ == 1) {
    place(curCol_, 1, nowMs);
  }
}

void Connect4Game::draw(tui::Screen& scr, long long frames) const {
  const std::string right = "W " + std::to_string(wins_) + " \u00b7 D " +
                            std::to_string(draws_) + " \u00b7 L " + std::to_string(losses_);
  ui::titleBar(scr, "MORE GAMES \u00b7 Connect Four", right);

  const int bw = kCols * 4 + 1;
  const int bh = kRows * 2 + 1;
  const int ox = std::max(2, (scr.cols() - bw) / 2);
  const int oy = std::max(4, (scr.rows() - bh) / 2);

  // Drop indicator above selected column
  if (!over_ && turn_ == 1) {
    scr.put(ox + curCol_ * 4 + 2, oy - 1, "\u25bc", tui::Style(theme::GOLD, theme::BG).B());
  }

  auto inWin = [&](int r, int c) {
    for (const auto& p : winLine_)
      if (p.first == r && p.second == c) return true;
    return false;
  };

  const tui::Style bSt(theme::BORDER, theme::BG_PANEL);
  scr.fill(ox, oy, bw, bh, tui::Style(theme::TEXT, theme::BG_PANEL));
  for (int r = 0; r <= kRows; ++r) {
    const int y = oy + r * 2;
    for (int c = 0; c < kCols; ++c) scr.hline(ox + c * 4 + 1, y, 3, bSt);
  }
  for (int c = 0; c <= kCols; ++c) {
    const int x = ox + c * 4;
    for (int r = 0; r < kRows; ++r) scr.vline(x, oy + r * 2 + 1, 1, bSt);
  }
  for (int r = 0; r <= kRows; ++r) {
    for (int c = 0; c <= kCols; ++c) {
      std::string g;
      if (r == 0) g = (c == 0) ? "\u250c" : (c == kCols ? "\u2510" : "\u252c");
      else if (r == kRows) g = (c == 0) ? "\u2514" : (c == kCols ? "\u2518" : "\u2534");
      else g = (c == 0) ? "\u251c" : (c == kCols ? "\u2524" : "\u253c");
      scr.put(ox + c * 4, oy + r * 2, g, bSt);
    }
  }

  for (int r = 0; r < kRows; ++r) {
    for (int c = 0; c < kCols; ++c) {
      const int v = grid_[r][c];
      const bool win = inWin(r, c);
      const bool colHi = (!over_ && turn_ == 1 && c == curCol_ && v == 0);
      int bg = win ? theme::BG_WIN : (colHi ? theme::BG_SEL : theme::BG_PANEL);
      int fg = (v == 1) ? theme::X_COLOR : (v == 2 ? theme::O_COLOR : theme::FAINT);
      if (win) fg = theme::GOLD;
      tui::Style st(fg, bg);
      if (v != 0) st.bold = true;
      scr.put(ox + c * 4 + 1, oy + r * 2 + 1, "   ", st);
      if (v != 0) scr.put(ox + c * 4 + 2, oy + r * 2 + 1, "\u25cf", st);
    }
  }

  const int statY = oy + bh + 1;
  if (over_) {
    const std::string msg = winner_ == 1 ? "\u2605  YOU WIN!  \u2605"
                                         : (winner_ == 2 ? "Bot wins \u00b7 try again" : "DRAW");
    const int fg = winner_ == 1 ? theme::GOOD : (winner_ == 2 ? theme::BAD : theme::WARN);
    scr.textCentered(0, statY, scr.cols(), msg, tui::Style(fg, theme::BG).B());
  } else if (botPending_) {
    scr.textCentered(0, statY, scr.cols(), "Bot thinking " + spin(frames),
                     tui::Style(theme::ACCENT2, theme::BG).B());
  } else {
    scr.textCentered(0, statY, scr.cols(), "Your turn (\u25cf) \u00b7 choose column & Enter",
                     tui::Style(theme::TEXT_SOFT, theme::BG));
  }

  ui::footer(scr, {{"\u2190\u2192", "column"}, {"Enter", "drop"}, {"R", "restart"}, {"Esc", "back"}});
}

// ===========================================================================
// 2. 2048
// ===========================================================================
void Game2048::reset() {
  std::memset(grid_, 0, sizeof(grid_));
  score_ = 0;
  won_ = false;
  over_ = false;
  spawnTile();
  spawnTile();
}

void Game2048::spawnTile() {
  std::vector<std::pair<int, int>> empties;
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      if (grid_[r][c] == 0) empties.emplace_back(r, c);
  if (empties.empty()) return;
  auto p = empties[static_cast<size_t>(randInt(static_cast<int>(empties.size())))];
  grid_[p.first][p.second] = (randInt(10) == 0) ? 4 : 2;
}

bool Game2048::canMove() const {
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) {
      if (grid_[r][c] == 0) return true;
      if (c + 1 < 4 && grid_[r][c] == grid_[r][c + 1]) return true;
      if (r + 1 < 4 && grid_[r][c] == grid_[r + 1][c]) return true;
    }
  return false;
}

bool Game2048::slide(int dir) {
  bool moved = false;
  auto compressLine = [&](int line[4]) {
    int out[4] = {0, 0, 0, 0};
    int k = 0;
    for (int i = 0; i < 4; ++i)
      if (line[i] != 0) out[k++] = line[i];
    for (int i = 0; i < 3; ++i) {
      if (out[i] != 0 && out[i] == out[i + 1]) {
        out[i] *= 2;
        score_ += out[i];
        if (score_ > best_) best_ = score_;
        if (out[i] >= 2048) won_ = true;
        for (int j = i + 1; j < 3; ++j) out[j] = out[j + 1];
        out[3] = 0;
      }
    }
    for (int i = 0; i < 4; ++i) {
      if (line[i] != out[i]) moved = true;
      line[i] = out[i];
    }
  };

  for (int i = 0; i < 4; ++i) {
    int line[4];
    for (int j = 0; j < 4; ++j) {
      if (dir == 0) line[j] = grid_[i][j];
      else if (dir == 1) line[j] = grid_[i][3 - j];
      else if (dir == 2) line[j] = grid_[j][i];
      else line[j] = grid_[3 - j][i];
    }
    compressLine(line);
    for (int j = 0; j < 4; ++j) {
      if (dir == 0) grid_[i][j] = line[j];
      else if (dir == 1) grid_[i][3 - j] = line[j];
      else if (dir == 2) grid_[j][i] = line[j];
      else grid_[3 - j][i] = line[j];
    }
  }
  return moved;
}

void Game2048::handleKey(int key) {
  if (key == 'r' || key == 'R') {
    reset();
    return;
  }
  if (over_) {
    if (key == tui::KEY_ENTER) reset();
    return;
  }
  int dir = -1;
  if (key == tui::KEY_LEFT || key == 'a' || key == 'A') dir = 0;
  else if (key == tui::KEY_RIGHT || key == 'd' || key == 'D') dir = 1;
  else if (key == tui::KEY_UP || key == 'w' || key == 'W') dir = 2;
  else if (key == tui::KEY_DOWN || key == 's' || key == 'S') dir = 3;
  if (dir >= 0 && slide(dir)) {
    spawnTile();
    if (!canMove()) over_ = true;
  }
}

void Game2048::draw(tui::Screen& scr) const {
  const std::string right = "Score " + std::to_string(score_) + "  \u00b7  Best " + std::to_string(best_);
  ui::titleBar(scr, "MORE GAMES \u00b7 2048", right);

  const int cellW = 7;
  const int bw = 4 * cellW + 5;
  const int bh = 4 * 3 + 5;
  const int ox = std::max(2, (scr.cols() - bw) / 2);
  const int oy = std::max(2, (scr.rows() - bh) / 2);

  ui::panel(scr, ox, oy, bw, bh);

  auto tileColors = [](int v, int& fg, int& bg) {
    switch (v) {
      case 0:    fg = theme::FAINT; bg = theme::BG_SEL; break;
      case 2:    fg = 255; bg = 239; break;
      case 4:    fg = 255; bg = 241; break;
      case 8:    fg = 232; bg = 215; break;
      case 16:   fg = 232; bg = 209; break;
      case 32:   fg = 255; bg = 203; break;
      case 64:   fg = 255; bg = 196; break;
      case 128:  fg = 232; bg = 221; break;
      case 256:  fg = 232; bg = 220; break;
      case 512:  fg = 232; bg = 214; break;
      case 1024: fg = 232; bg = 48;  break;
      default:   fg = 232; bg = 51;  break;
    }
  };

  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) {
      const int v = grid_[r][c];
      int fg = theme::TEXT, bg = theme::BG_SEL;
      tileColors(v, fg, bg);
      const int tx = ox + 1 + c * (cellW + 1);
      const int ty = oy + 1 + r * 4;
      tui::Style st(fg, bg);
      st.bold = (v != 0);
      scr.fill(tx, ty, cellW, 3, st);
      const std::string lbl = v == 0 ? "\u00b7" : std::to_string(v);
      scr.put(tx, ty + 1, padCenter(lbl, cellW), st);
    }
  }

  const int statY = std::min(scr.rows() - 2, oy + bh + 1);
  if (over_) {
    scr.textCentered(0, statY, scr.cols(), "GAME OVER \u00b7 Press Enter or R to restart",
                     tui::Style(theme::BAD, theme::BG).B());
  } else if (won_) {
    scr.textCentered(0, statY, scr.cols(), "\u2605  2048 REACHED! Keep going or press R  \u2605",
                     tui::Style(theme::GOOD, theme::BG).B());
  }

  ui::footer(scr, {{"\u2190\u2191\u2193\u2192", "slide"}, {"R", "restart"}, {"Esc", "back"}});
}

// ===========================================================================
// 3. Snake
// ===========================================================================
void SnakeGame::reset(long long nowMs) {
  body_.clear();
  body_.push_back({kW / 2, kH / 2});
  body_.push_back({kW / 2 - 1, kH / 2});
  body_.push_back({kW / 2 - 2, kH / 2});
  dirX_ = nextDirX_ = 1;
  dirY_ = nextDirY_ = 0;
  score_ = 0;
  paused_ = false;
  over_ = false;
  lastStep_ = nowMs;
  spawnFood();
}

int SnakeGame::stepIntervalMs() const {
  return std::max(75, 165 - score_ * 3);
}

void SnakeGame::spawnFood() {
  std::vector<std::pair<int, int>> freeCells;
  for (int y = 0; y < kH; ++y) {
    for (int x = 0; x < kW; ++x) {
      bool occ = false;
      for (const auto& b : body_)
        if (b.first == x && b.second == y) {
          occ = true;
          break;
        }
      if (!occ) freeCells.emplace_back(x, y);
    }
  }
  if (freeCells.empty()) {
    over_ = true;
    return;
  }
  food_ = freeCells[static_cast<size_t>(randInt(static_cast<int>(freeCells.size())))];
}

void SnakeGame::tick(long long nowMs) {
  if (over_ || paused_) return;
  if (lastStep_ == 0) lastStep_ = nowMs;
  if (nowMs - lastStep_ < stepIntervalMs()) return;
  lastStep_ = nowMs;

  dirX_ = nextDirX_;
  dirY_ = nextDirY_;
  const int nx = body_.front().first + dirX_;
  const int ny = body_.front().second + dirY_;
  if (nx < 0 || nx >= kW || ny < 0 || ny >= kH) {
    over_ = true;
    return;
  }
  const bool eating = (nx == food_.first && ny == food_.second);
  const size_t checkLen = eating ? body_.size() : (body_.size() - 1);
  for (size_t i = 0; i < checkLen; ++i) {
    if (body_[i].first == nx && body_[i].second == ny) {
      over_ = true;
      return;
    }
  }
  body_.push_front({nx, ny});
  if (eating) {
    ++score_;
    if (score_ > best_) best_ = score_;
    spawnFood();
  } else {
    body_.pop_back();
  }
}

void SnakeGame::handleKey(int key, long long nowMs) {
  if (key == 'r' || key == 'R') {
    reset(nowMs);
    return;
  }
  if (over_) {
    if (key == tui::KEY_ENTER || key == ' ') reset(nowMs);
    return;
  }
  if (key == 'p' || key == 'P' || key == tui::KEY_ENTER || key == ' ') {
    paused_ = !paused_;
    lastStep_ = nowMs;
    return;
  }
  if ((key == tui::KEY_UP || key == 'w' || key == 'W') && dirY_ != 1) {
    nextDirX_ = 0;
    nextDirY_ = -1;
  } else if ((key == tui::KEY_DOWN || key == 's' || key == 'S') && dirY_ != -1) {
    nextDirX_ = 0;
    nextDirY_ = 1;
  } else if ((key == tui::KEY_LEFT || key == 'a' || key == 'A') && dirX_ != 1) {
    nextDirX_ = -1;
    nextDirY_ = 0;
  } else if ((key == tui::KEY_RIGHT || key == 'd' || key == 'D') && dirX_ != -1) {
    nextDirX_ = 1;
    nextDirY_ = 0;
  }
}

void SnakeGame::draw(tui::Screen& scr) const {
  const std::string right = "Score " + std::to_string(score_) + "  \u00b7  Best " + std::to_string(best_);
  ui::titleBar(scr, "MORE GAMES \u00b7 Snake", right);

  const int bw = kW * 2 + 2;
  const int bh = kH + 2;
  const int ox = std::max(1, (scr.cols() - bw) / 2);
  const int oy = std::max(2, (scr.rows() - bh) / 2);
  ui::panel(scr, ox, oy, bw, bh);

  // Food
  scr.put(ox + 1 + food_.first * 2, oy + 1 + food_.second, "\u25cf ",
          tui::Style(theme::BAD, theme::BG_PANEL).B());

  // Snake body
  for (size_t i = 0; i < body_.size(); ++i) {
    const auto& seg = body_[i];
    const int fg = (i == 0) ? theme::GOLD : theme::GOOD;
    const std::string g = (i == 0) ? "\u2588\u2588" : "\u2593\u2593";
    scr.put(ox + 1 + seg.first * 2, oy + 1 + seg.second, g, tui::Style(fg, theme::BG_PANEL).B());
  }

  const int statY = std::min(scr.rows() - 2, oy + bh + 1);
  if (over_) {
    scr.textCentered(0, statY, scr.cols(), "GAME OVER \u00b7 Press Enter or R to restart",
                     tui::Style(theme::BAD, theme::BG).B());
  } else if (paused_) {
    scr.textCentered(0, statY, scr.cols(), "PAUSED \u00b7 Press Enter to resume",
                     tui::Style(theme::WARN, theme::BG).B());
  }

  ui::footer(scr, {{"\u2190\u2191\u2193\u2192", "steer"}, {"Enter", "pause"}, {"R", "restart"}, {"Esc", "back"}});
}

// ===========================================================================
// 4. Minesweeper
// ===========================================================================
void MinesweeperGame::reset() {
  std::memset(mine_, 0, sizeof(mine_));
  std::memset(revealed_, 0, sizeof(revealed_));
  std::memset(flagged_, 0, sizeof(flagged_));
  std::memset(adj_, 0, sizeof(adj_));
  curR_ = kRows / 2;
  curC_ = kCols / 2;
  generated_ = false;
  over_ = false;
  won_ = false;
  flags_ = 0;
}

void MinesweeperGame::placeMines(int safeR, int safeC) {
  std::vector<std::pair<int, int>> pool;
  for (int r = 0; r < kRows; ++r)
    for (int c = 0; c < kCols; ++c)
      if (std::abs(r - safeR) > 1 || std::abs(c - safeC) > 1) pool.emplace_back(r, c);
  std::shuffle(pool.begin(), pool.end(), rng());
  for (int i = 0; i < kMines && i < static_cast<int>(pool.size()); ++i) {
    mine_[pool[static_cast<size_t>(i)].first][pool[static_cast<size_t>(i)].second] = true;
  }
  for (int r = 0; r < kRows; ++r) {
    for (int c = 0; c < kCols; ++c) {
      int cnt = 0;
      for (int dr = -1; dr <= 1; ++dr)
        for (int dc = -1; dc <= 1; ++dc) {
          const int rr = r + dr, cc = c + dc;
          if (rr >= 0 && rr < kRows && cc >= 0 && cc < kCols && mine_[rr][cc]) ++cnt;
        }
      adj_[r][c] = cnt;
    }
  }
  generated_ = true;
}

void MinesweeperGame::reveal(int r, int c) {
  if (r < 0 || r >= kRows || c < 0 || c >= kCols) return;
  if (revealed_[r][c] || flagged_[r][c]) return;
  if (!generated_) placeMines(r, c);

  revealed_[r][c] = true;
  if (mine_[r][c]) {
    over_ = true;
    won_ = false;
    return;
  }
  if (adj_[r][c] == 0) {
    for (int dr = -1; dr <= 1; ++dr)
      for (int dc = -1; dc <= 1; ++dc)
        if (dr != 0 || dc != 0) reveal(r + dr, c + dc);
  }
  checkWin();
}

void MinesweeperGame::checkWin() {
  int hiddenSafe = 0;
  for (int r = 0; r < kRows; ++r)
    for (int c = 0; c < kCols; ++c)
      if (!mine_[r][c] && !revealed_[r][c]) ++hiddenSafe;
  if (hiddenSafe == 0) {
    over_ = true;
    won_ = true;
  }
}

void MinesweeperGame::handleKey(int key) {
  if (key == 'r' || key == 'R') {
    reset();
    return;
  }
  if (over_) {
    if (key == tui::KEY_ENTER || key == ' ') reset();
    return;
  }
  if (key == tui::KEY_UP || key == 'w' || key == 'W') curR_ = (curR_ + kRows - 1) % kRows;
  else if (key == tui::KEY_DOWN || key == 's' || key == 'S') curR_ = (curR_ + 1) % kRows;
  else if (key == tui::KEY_LEFT || key == 'a' || key == 'A') curC_ = (curC_ + kCols - 1) % kCols;
  else if (key == tui::KEY_RIGHT || key == 'd' || key == 'D') curC_ = (curC_ + 1) % kCols;
  else if (key == tui::KEY_ENTER || key == ' ') reveal(curR_, curC_);
  else if (key == 'f' || key == 'F' || key == 'u' || key == 'U') {
    if (!revealed_[curR_][curC_]) {
      flagged_[curR_][curC_] = !flagged_[curR_][curC_];
      flags_ += flagged_[curR_][curC_] ? 1 : -1;
    }
  }
}

void MinesweeperGame::draw(tui::Screen& scr) const {
  const std::string right = "Mines " + std::to_string(kMines - flags_) + "  \u00b7  9x9";
  ui::titleBar(scr, "MORE GAMES \u00b7 Minesweeper", right);

  const int bw = kCols * 3 + 2;
  const int bh = kRows * 2 + 1;
  const int ox = std::max(2, (scr.cols() - bw) / 2);
  const int oy = std::max(2, (scr.rows() - bh) / 2);
  ui::panel(scr, ox, oy, bw, bh);

  static const int kNumColors[9] = {
      theme::FAINT, 39, 48, 203, 141, 209, 51, 255, 245};

  for (int r = 0; r < kRows; ++r) {
    for (int c = 0; c < kCols; ++c) {
      const int x = ox + 1 + c * 3;
      const int y = oy + 1 + r * 2;
      const bool cur = (!over_ && r == curR_ && c == curC_);
      int bg = cur ? theme::BG_FOCUS : (revealed_[r][c] ? theme::BG : theme::BG_SEL);
      int fg = theme::TEXT;
      std::string sym = " ";

      if (over_ && mine_[r][c]) {
        bg = won_ ? theme::BG_WIN : theme::BG_BAD;
        fg = theme::GOLD;
        sym = "*";
      } else if (revealed_[r][c]) {
        const int a = adj_[r][c];
        fg = kNumColors[a];
        sym = (a == 0) ? "\u00b7" : std::to_string(a);
      } else if (flagged_[r][c]) {
        fg = theme::WARN;
        sym = "F";
      } else {
        fg = cur ? theme::ACCENT : theme::MUTED;
        sym = "\u25a0";
      }
      tui::Style st(fg, bg);
      st.bold = (sym != "\u00b7");
      scr.put(x, y, " " + sym + " ", st);
    }
  }

  const int statY = std::min(scr.rows() - 2, oy + bh + 1);
  if (over_) {
    const std::string msg = won_ ? "\u2605  BOARD CLEARED!  \u2605" : "BOOM! Mine hit \u00b7 press R";
    scr.textCentered(0, statY, scr.cols(), msg,
                     tui::Style(won_ ? theme::GOOD : theme::BAD, theme::BG).B());
  }

  ui::footer(scr, {{"\u2190\u2191\u2193\u2192", "move"}, {"Enter", "open"}, {"F/U", "flag"}, {"R", "restart"}, {"Esc", "back"}});
}

}  // namespace mini
