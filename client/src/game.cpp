#include "game.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <random>

namespace {
const int DIRS[4][2] = {{0, 1}, {1, 0}, {1, 1}, {1, -1}};
inline int opponentOf(int m) { return m == 1 ? 2 : 1; }

std::mt19937& rng() {
  static std::mt19937 gen(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
  return gen;
}
int randInt(int n) { return n <= 0 ? 0 : static_cast<int>(rng()() % static_cast<unsigned>(n)); }

}  // namespace

int winLengthFor(int size) {
  if (size <= 3) return 3;
  return 4;
}

// ---------------------------------------------------------------------------
// Board
// ---------------------------------------------------------------------------
void Board::reset(int n) {
  size_ = std::max(3, std::min(9, n));
  winLen_ = winLengthFor(size_);
  cells_.assign(static_cast<size_t>(size_) * static_cast<size_t>(size_), 0);
}

bool Board::full() const {
  for (int v : cells_)
    if (v == 0) return false;
  return true;
}

int Board::count(int mark) const {
  int n = 0;
  for (int v : cells_)
    if (v == mark) ++n;
  return n;
}

int Board::empties() const { return static_cast<int>(cells_.size()) - count(1) - count(2); }

bool Board::place(int r, int c, int mark) {
  if (!inside(r, c) || mark < 1 || mark > 2) return false;
  int& v = cells_[static_cast<size_t>(r) * static_cast<size_t>(size_) + static_cast<size_t>(c)];
  if (v != 0) return false;
  v = mark;
  return true;
}

void Board::undo(int r, int c) {
  if (!inside(r, c)) return;
  cells_[static_cast<size_t>(r) * static_cast<size_t>(size_) + static_cast<size_t>(c)] = 0;
}

std::vector<std::pair<int, int>> Board::legalMoves() const {
  std::vector<std::pair<int, int>> out;
  out.reserve(cells_.size());
  for (int r = 0; r < size_; ++r)
    for (int c = 0; c < size_; ++c)
      if (at(r, c) == 0) out.emplace_back(r, c);
  return out;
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
  for (int r = 0; r < size_; ++r) {
    for (int c = 0; c < size_; ++c) {
      const int m = at(r, c);
      if (m == 0) continue;
      WinInfo info = around(r, c, m);
      if (info.winner != 0) return info;
    }
  }
  return WinInfo{};
}

// ---------------------------------------------------------------------------
// Bot
// ---------------------------------------------------------------------------
namespace bot {
namespace {

const int SCORE_BY_COUNT[9] = {0, 1, 12, 150, 2200, 30000, 400000, 5000000, 60000000};
constexpr int WIN_SCORE = 100000000;

// Board score from `me`'s perspective (positive = good for me).
int evalFor(const Board& b, int me) {
  const int opp = opponentOf(me);
  const int n = b.size();
  const int k = b.winLen();
  int score = 0;

  for (int r = 0; r < n; ++r) {
    for (int c = 0; c < n; ++c) {
      for (const auto& d : DIRS) {
        const int er = r + d[0] * (k - 1);
        const int ec = c + d[1] * (k - 1);
        if (!b.inside(er, ec)) continue;
        int mine = 0, theirs = 0;
        for (int i = 0; i < k; ++i) {
          const int v = b.at(r + d[0] * i, c + d[1] * i);
          if (v == me) ++mine;
          else if (v == opp) ++theirs;
        }
        if (mine && theirs) continue;
        if (mine) score += SCORE_BY_COUNT[mine];
        else if (theirs) score -= SCORE_BY_COUNT[theirs];
      }
    }
  }
  // Center control bonus
  const int mid = n / 2;
  for (int r = 0; r < n; ++r)
    for (int c = 0; c < n; ++c) {
      const int v = b.at(r, c);
      if (v == 0) continue;
      const int dist = std::abs(r - mid) + std::abs(c - mid);
      const int bonus = std::max(0, 2 * n - dist * 3);
      score += (v == me ? bonus : -bonus);
    }
  return score;
}

// Find an immediate winning move for `mark`. Returns {-1,-1} if none.
std::pair<int, int> findImmediateWin(Board& b, int mark) {
  const int n = b.size();
  for (int r = 0; r < n; ++r)
    for (int c = 0; c < n; ++c) {
      if (b.at(r, c) != 0) continue;
      b.place(r, c, mark);
      const bool win = b.around(r, c, mark).winner != 0;
      b.undo(r, c);
      if (win) return {r, c};
    }
  return {-1, -1};
}

std::vector<std::pair<int, int>> candidates(const Board& b, int radius) {
  const int n = b.size();
  std::vector<std::pair<int, int>> out;
  bool any = false;
  for (int v : b.cells())
    if (v != 0) {
      any = true;
      break;
    }
  if (!any) {
    const int m = n / 2;
    out.emplace_back(m, m);
    return out;
  }
  std::vector<int> mark(n * static_cast<size_t>(n), 0);
  for (int r = 0; r < n; ++r)
    for (int c = 0; c < n; ++c) {
      if (b.at(r, c) == 0) continue;
      for (int dr = -radius; dr <= radius; ++dr)
        for (int dc = -radius; dc <= radius; ++dc) {
          const int rr = r + dr, cc = c + dc;
          if (rr < 0 || cc < 0 || rr >= n || cc >= n) continue;
          mark[static_cast<size_t>(rr) * static_cast<size_t>(n) + static_cast<size_t>(cc)] = 1;
        }
    }
  for (int r = 0; r < n; ++r)
    for (int c = 0; c < n; ++c)
      if (mark[static_cast<size_t>(r) * static_cast<size_t>(n) + static_cast<size_t>(c)] &&
          b.at(r, c) == 0)
        out.emplace_back(r, c);
  if (out.empty()) out = b.legalMoves();
  return out;
}

// Order candidate moves by fast heuristic (local score).
void orderMoves(Board& b, int turn, std::vector<std::pair<int, int>>& moves) {
  const int n = b.size();
  const int mid = n / 2;
  std::vector<std::pair<int, std::pair<int, int>>> scored;
  scored.reserve(moves.size());
  for (const auto& m : moves) {
    b.place(m.first, m.second, turn);
    const bool win = b.around(m.first, m.second, turn).winner != 0;
    int s = win ? WIN_SCORE : evalFor(b, turn);
    b.undo(m.first, m.second);
    s += std::max(0, 40 - (std::abs(m.first - mid) + std::abs(m.second - mid)) * 6);
    scored.push_back({s, m});
  }
  std::stable_sort(scored.begin(), scored.end(),
                   [](const auto& a, const auto& bb) { return a.first > bb.first; });
  for (size_t i = 0; i < moves.size(); ++i) moves[i] = scored[i].second;
}

struct Searcher {
  Board& b;
  int me;
  long long nodes = 0;
  long long nodeBudget = 400000;
  std::chrono::steady_clock::time_point deadline{};
  bool aborted = false;

  bool timeUp() {
    if (aborted) return true;
    if (nodes >= nodeBudget) {
      aborted = true;
      return true;
    }
    if ((nodes & 1023) == 0 && std::chrono::steady_clock::now() > deadline) {
      aborted = true;
      return true;
    }
    return false;
  }

  // Score relative to player `turn`.
  int negamax(int turn, int depth, int alpha, int beta) {
    ++nodes;
    if (timeUp()) return evalFor(b, turn);
    if (depth == 0 || b.full()) return evalFor(b, turn);

    auto moves = candidates(b, depth >= 3 ? 2 : 1);
    orderMoves(b, turn, moves);
    const size_t limit = (depth >= 4) ? 12u : 16u;
    if (moves.size() > limit) moves.resize(limit);

    int best = -INT_MAX / 2;
    for (const auto& m : moves) {
      b.place(m.first, m.second, turn);
      int score;
      if (b.around(m.first, m.second, turn).winner != 0) {
        score = WIN_SCORE - (100 - depth);  // faster wins are preferred
      } else {
        score = -negamax(opponentOf(turn), depth - 1, -beta, -alpha);
      }
      b.undo(m.first, m.second);
      if (aborted) {
        if (best > -INT_MAX / 2) return best;
        return evalFor(b, turn);
      }
      if (score > best) best = score;
      if (best > alpha) alpha = best;
      if (alpha >= beta) break;
    }
    return best;
  }
};

int depthForSize(int size) {
  switch (size) {
    case 3: return 8;
    case 4: return 6;
    case 5: return 5;
    case 6: return 4;
    default: return 4;
  }
}

}  // namespace

const char* levelName(Level lv) {
  switch (lv) {
    case EASY: return "Easy";
    case MEDIUM: return "Medium";
    case HARD: return "Hard";
    case IMPOSSIBLE: return "Impossible";
    default: return "?";
  }
}

const char* levelDesc(Level lv) {
  switch (lv) {
    case EASY: return "Random moves, frequent blunders.";
    case MEDIUM: return "Takes obvious wins/blocks, otherwise random.";
    case HARD: return "Threat heuristics + 2-ply lookahead.";
    case IMPOSSIBLE: return "Alpha-beta minimax, practically unbeatable.";
    default: return "";
  }
}

Move choose(const Board& board, int me, Level lv) {
  Board b = board;
  const int opp = opponentOf(me);
  auto moves = b.legalMoves();
  if (moves.empty()) return Move{};

  auto pick = [&](std::pair<int, int> p) { return Move{p.first, p.second}; };
  auto randomMove = [&]() {
    auto m = moves[static_cast<size_t>(randInt(static_cast<int>(moves.size())))];
    return Move{m.first, m.second};
  };
  auto centerFirst = [&]() {
    const int n = b.size();
    const int mid = n / 2;
    if (b.at(mid, mid) == 0) return Move{mid, mid};
    if (n % 2 == 1 && b.at(mid, mid) == 0) return Move{mid, mid};
    return randomMove();
  };

  // All levels: if we can win right now, take it.
  auto winNow = findImmediateWin(b, me);
  if (winNow.first >= 0) return pick(winNow);

  switch (lv) {
    case EASY: {
      // 75% pure random, 25% block-aware
      if (randInt(100) < 25) {
        auto blk = findImmediateWin(b, opp);
        if (blk.first >= 0) return pick(blk);
      }
      return randomMove();
    }
    case MEDIUM: {
      auto blk = findImmediateWin(b, opp);
      if (blk.first >= 0) return pick(blk);
      if (randInt(100) < 55) return centerFirst();
      auto cand = candidates(b, 1);
      auto m = cand[static_cast<size_t>(randInt(static_cast<int>(cand.size())))];
      return Move{m.first, m.second};
    }
    case HARD: {
      auto blk = findImmediateWin(b, opp);
      if (blk.first >= 0) return pick(blk);
      auto cand = candidates(b, 2);
      std::pair<int, int> best{-1, -1};
      long long bestScore = LLONG_MIN;
      for (const auto& m : cand) {
        b.place(m.first, m.second, me);
        long long s = evalFor(b, me);
        b.undo(m.first, m.second);
        // opponent's best reply (1 ply)
        long long worst = LLONG_MAX;
        auto replies = candidates(b, 1);
        for (const auto& rp : replies) {
          b.place(rp.first, rp.second, opp);
          long long rs = evalFor(b, me);
          b.undo(rp.first, rp.second);
          worst = std::min(worst, rs);
        }
        if (replies.empty()) worst = s;
        long long total = s * 2 + worst;
        if (total > bestScore) {
          bestScore = total;
          best = m;
        }
      }
      if (best.first >= 0) return pick(best);
      return centerFirst();
    }
    case IMPOSSIBLE:
    default: {
      auto blk = findImmediateWin(b, opp);
      if (blk.first >= 0) return pick(blk);

      auto cand = candidates(b, 2);
      orderMoves(b, me, cand);
      if (cand.size() > 14) cand.resize(14);

      Searcher s{b, me};
      s.nodeBudget = (b.size() == 3) ? 1200000LL : 450000LL;
      s.deadline = std::chrono::steady_clock::now() +
                   std::chrono::milliseconds(b.size() == 3 ? 900 : 380);
      const int depth = depthForSize(b.size());

      std::pair<int, int> best = cand.front();
      int bestScore = INT_MIN;
      int alpha = -INT_MAX / 2;
      for (const auto& m : cand) {
        b.place(m.first, m.second, me);
        int score;
        if (b.around(m.first, m.second, me).winner != 0) {
          score = WIN_SCORE;
        } else {
          score = -s.negamax(opp, depth - 1, -INT_MAX / 2, -alpha);
        }
        b.undo(m.first, m.second);
        if (s.aborted && bestScore != INT_MIN) break;
        if (score > bestScore) {
          bestScore = score;
          best = m;
        }
        if (bestScore > alpha) alpha = bestScore;
      }
      return pick(best);
    }
  }
}

}  // namespace bot
