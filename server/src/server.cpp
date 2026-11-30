#include "server.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <random>
#include <string>
#include <thread>

#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

std::vector<std::string> splitWs(const std::string& s) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) ++i;
    if (i >= s.size()) break;
    const size_t st = i;
    while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\r') ++i;
    out.push_back(s.substr(st, i - st));
  }
  return out;
}

std::string sanitizeNick(const std::string& in) {
  std::string out;
  for (char ch : in) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c <= 0x20 || c == 0x7f) {
      out += '_';
    } else if (c >= 0x80) {
      continue;  // strip non-ASCII to keep protocol safe
    } else {
      out += ch;
    }
    if (out.size() >= 16) break;
  }
  if (out.empty()) out = "Player";
  return out;
}

std::string sanitizeChat(const std::string& in) {
  std::string out;
  out.reserve(std::min<size_t>(in.size(), 120));
  for (char ch : in) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c < 0x20 || c == 0x7f) continue;  // strip control chars / newlines
    out += ch;
    if (out.size() >= 120) break;
  }
  // trim leading and trailing spaces
  size_t s = 0;
  while (s < out.size() && out[s] == ' ') ++s;
  size_t e = out.size();
  while (e > s && out[e - 1] == ' ') --e;
  return out.substr(s, e - s);
}

void writeAll(int fd, const std::string& data) {
  size_t off = 0;
  while (off < data.size()) {
    const ssize_t n = ::send(fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        struct pollfd p{fd, POLLOUT, 0};
        if (poll(&p, 1, 2000) <= 0) return;
        continue;
      }
      return;
    }
    if (n == 0) return;
    off += static_cast<size_t>(n);
  }
}

}  // namespace

GameMode parseGameMode(const std::string& name) {
  if (name == "connect4") return GameMode::Connect4;
  if (name == "gomoku") return GameMode::Gomoku;
  if (name == "othello") return GameMode::Othello;
  if (name == "battleship") return GameMode::Battleship;
  if (name == "2048") return GameMode::Duel2048;
  return GameMode::TicTacToe;
}

const char* gameModeName(GameMode m) {
  switch (m) {
    case GameMode::Connect4: return "connect4";
    case GameMode::Gomoku: return "gomoku";
    case GameMode::Othello: return "othello";
    case GameMode::Battleship: return "battleship";
    case GameMode::Duel2048: return "2048";
    default: return "tictactoe";
  }
}

// ===========================================================================
// Session
// ===========================================================================
Session::Session(int fd, Server* server) : fd_(fd), server_(server) {
  static std::atomic<long> counter{1};
  id_ = counter.fetch_add(1);
}

Session::~Session() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

void Session::sendRawLocked(const std::string& line) {
  if (fd_ < 0) return;
  writeAll(fd_, line + "\n");
}

void Session::send(const std::string& line) {
  std::lock_guard<std::mutex> lk(writeMtx_);
  if (fd_ < 0) return;
  if (channel_.ready()) {
    std::string hex;
    if (!channel_.encryptFrame(line, hex)) return;
    sendRawLocked("ENC " + hex);
  } else {
    sendRawLocked(line);
  }
  if (server_ && server_->verbose()) server_->log("-> #" + std::to_string(id_) + " " + line);
}

void Session::closeSession() {
  alive_ = false;
  inQueue_ = false;
  {
    std::lock_guard<std::mutex> lk(writeMtx_);
    if (fd_ >= 0) {
      ::shutdown(fd_, SHUT_RDWR);
      ::close(fd_);
      fd_ = -1;
    }
  }
}

void Session::start() {
  auto self = shared_from_this();
  std::thread([self]() { self->run(); }).detach();
}

void Session::run() {
  char buf[2048];
  for (;;) {
    struct pollfd p{fd_, POLLIN, 0};
    const int pr = poll(&p, 1, 500);
    if (!alive_) break;
    if (pr < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (pr == 0) continue;
    const ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
    if (n <= 0) break;
    inbuf_.append(buf, static_cast<size_t>(n));
    if (inbuf_.size() > 8192) break;  // flood protection
    size_t pos;
    while ((pos = inbuf_.find('\n')) != std::string::npos) {
      std::string line = inbuf_.substr(0, pos);
      inbuf_.erase(0, pos + 1);
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (!line.empty()) handleRawLine(line);
      if (!alive_) break;
    }
  }

  // cleanup
  if (auto room = this->room()) {
    room->handleLeave(this, "disconnect");
  } else if (server_) {
    server_->removeSession(this);
  }
  closeSession();
}

void Session::handleRawLine(const std::string& line) {
  if (!channel_.ready()) {
    const std::vector<std::string> t = splitWs(line);
    if (t.size() == 2 && t[0] == "KEYX") {
      sec::KeyExchange kex;
      std::array<uint8_t, sec::kKeyLen> txKey{};
      std::array<uint8_t, sec::kKeyLen> rxKey{};
      if (!kex.generate() || !kex.deriveSessionKeys(t[1], /*isClient=*/false, txKey, rxKey)) {
        send("ERR key exchange failed");
        return;
      }
      {
        std::lock_guard<std::mutex> lk(writeMtx_);
        sendRawLocked("KEYX_OK " + kex.publicKeyHex());
        channel_.setKeys(txKey, rxKey);
      }
      vichaos_secure_zeroize(txKey.data(), txKey.size());
      vichaos_secure_zeroize(rxKey.data(), rxKey.size());
      if (server_ && server_->verbose())
        server_->log("#" + std::to_string(id_) + " X25519 + ViChaos v3 channel established");
      return;
    }
    send("ERR encryption required (send KEYX)");
    return;
  }

  // Encrypted channel is active: reject any unencrypted frame
  if (line.size() < 5 || line.compare(0, 4, "ENC ") != 0) {
    send("ERR encrypted frame required");
    return;
  }
  std::string plain;
  if (!channel_.decryptFrame(line.substr(4), plain)) {
    if (server_ && server_->verbose())
      server_->log("#" + std::to_string(id_) + " auth/replay failure, closing session");
    closeSession();
    return;
  }
  handleCommand(plain);
}

void Session::handleCommand(const std::string& line) {
  const std::vector<std::string> t = splitWs(line);
  if (t.empty()) return;
  const std::string& cmd = t[0];

  if (cmd == "HELLO") {
    if (t.size() > 1) nick_ = sanitizeNick(t[1]);
    send("HELLO_OK " + std::to_string(id_));
    return;
  }
  if (cmd == "PING") {
    send("PONG");
    return;
  }
  if (cmd == "FIND") {
    if (auto r = room()) {
      if (!r->ended()) {
        send("ERR already in a match");
        return;
      }
    }
    const GameMode mode = (t.size() >= 2) ? parseGameMode(t[1]) : GameMode::TicTacToe;
    server_->enqueue(shared_from_this(), mode);
    return;
  }
  if (cmd == "CANCEL") {
    server_->dequeue(this);
    send("QUEUE_CANCELLED");
    return;
  }
  if (cmd == "MOVE") {
    if (t.size() < 3) {
      send("ERR usage: MOVE r c");
      return;
    }
    auto r = room();
    if (!r) {
      send("ERR no active match");
      return;
    }
    r->handleMove(this, std::atoi(t[1].c_str()), std::atoi(t[2].c_str()));
    return;
  }
  if (cmd == "SCORE") {
    auto r = room();
    if (!r || r->ended()) {
      send("ERR no active match");
      return;
    }
    if (t.size() < 2) {
      send("ERR usage: SCORE pts [done]");
      return;
    }
    const int pts = std::max(0, std::atoi(t[1].c_str()));
    const bool done = (t.size() >= 3 && std::atoi(t[2].c_str()) != 0);
    r->handleScore(this, pts, done);
    return;
  }
  if (cmd == "CHAT") {
    auto r = room();
    if (!r || r->ended()) {
      send("ERR no active match");
      return;
    }
    size_t pos = line.find("CHAT");
    pos = (pos == std::string::npos) ? line.size() : pos + 4;
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
    const std::string msg = sanitizeChat(pos < line.size() ? line.substr(pos) : "");
    if (msg.empty()) {
      send("ERR empty chat message");
      return;
    }
    r->handleChat(this, msg);
    return;
  }
  if (cmd == "E2E_PUB") {
    auto r = room();
    if (!r || r->ended()) {
      send("ERR no active match");
      return;
    }
    if (t.size() < 2 || t[1].size() != sec::kPubKeyLen * 2) {
      send("ERR invalid E2E_PUB");
      return;
    }
    r->handleE2EPub(this, t[1]);
    return;
  }
  if (cmd == "E2E_CHAT") {
    auto r = room();
    if (!r || r->ended()) {
      send("ERR no active match");
      return;
    }
    if (t.size() < 2 || t[1].empty() || t[1].size() > 1024) {
      send("ERR invalid E2E_CHAT");
      return;
    }
    r->handleE2EChat(this, t[1]);
    return;
  }
  if (cmd == "PUB_JOIN") {
    if (t.size() < 2 || t[1].size() != sec::kPubKeyLen * 2) {
      send("ERR invalid PUB_JOIN");
      return;
    }
    server_->joinPublicChat(shared_from_this(), t[1]);
    return;
  }
  if (cmd == "PUB_LEAVE") {
    server_->leavePublicChat(this);
    send("PUB_LEFT_OK");
    return;
  }
  if (cmd == "PUB_KEY") {
    if (!inPubChat_) {
      send("ERR not in public chat");
      return;
    }
    if (t.size() < 3 || t[2].empty() || t[2].size() > 512) {
      send("ERR invalid PUB_KEY");
      return;
    }
    server_->relayPublicKey(this, std::atol(t[1].c_str()), t[2]);
    return;
  }
  if (cmd == "PUB_MSG") {
    if (!inPubChat_) {
      send("ERR not in public chat");
      return;
    }
    if (t.size() < 2 || t[1].empty() || t[1].size() > 1024) {
      send("ERR invalid PUB_MSG");
      return;
    }
    server_->relayPublicMsg(this, t[1]);
    return;
  }
  if (cmd == "LEAVE" || cmd == "QUIT") {
    if (auto r = room()) {
      r->handleLeave(this, cmd == "QUIT" ? "quit" : "leave");
    } else {
      server_->removeSession(this);
    }
    send("BYE");
    // close after buffer is flushed
    std::thread([self = shared_from_this()]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(120));
      self->closeSession();
    }).detach();
    return;
  }
  send("ERR unknown command");
}

// ===========================================================================
// Room (supports TicTacToe, Connect4, Gomoku, Othello, Battleship, 2048 Duel)
// ===========================================================================
Room::Room(std::shared_ptr<Session> a, std::shared_ptr<Session> b, GameMode mode, bool verbose)
    : a_(std::move(a)), b_(std::move(b)), mode_(mode), verbose_(verbose) {
  if (mode_ == GameMode::TicTacToe || mode_ == GameMode::Connect4) totalRounds_ = kRounds;
  else totalRounds_ = 1;
  board_.reset(kRoundSizes[0]);
}

void Room::start() {
  a_->setRoom(shared_from_this());
  b_->setRoom(shared_from_this());
  if (mode_ == GameMode::TicTacToe) {
    // Keep exact legacy format for backward compatibility
    a_->send("MATCH_FOUND " + b_->nick() + " " + std::to_string(totalRounds_));
    b_->send("MATCH_FOUND " + a_->nick() + " " + std::to_string(totalRounds_));
  } else {
    const std::string g = gameModeName(mode_);
    a_->send("MATCH_FOUND " + b_->nick() + " " + std::to_string(totalRounds_) + " " + g);
    b_->send("MATCH_FOUND " + a_->nick() + " " + std::to_string(totalRounds_) + " " + g);
  }
  beginRound(0);
}

void Room::initBattleshipBoards() {
  std::memset(bsShips_, 0, sizeof(bsShips_));
  std::memset(bsShots_, 0, sizeof(bsShots_));
  bsHits_[0] = bsHits_[1] = 0;

  std::mt19937 gen(static_cast<unsigned>(
      std::chrono::steady_clock::now().time_since_epoch().count() ^
      static_cast<unsigned>(a_->id() * 2654435761u)));
  static const int kShipLens[5] = {4, 3, 3, 2, 2};  // 14 cells total

  for (int p = 0; p < 2; ++p) {
    for (int len : kShipLens) {
      bool placed = false;
      for (int tries = 0; tries < 200 && !placed; ++tries) {
        const bool horiz = (gen() % 2 == 0);
        const int r = static_cast<int>(gen() % (horiz ? 8 : (9 - len)));
        const int c = static_cast<int>(gen() % (horiz ? (9 - len) : 8));
        bool ok = true;
        for (int k = 0; k < len; ++k) {
          if (bsShips_[p][r + (horiz ? 0 : k)][c + (horiz ? k : 0)] != 0) {
            ok = false;
            break;
          }
        }
        if (ok) {
          for (int k = 0; k < len; ++k)
            bsShips_[p][r + (horiz ? 0 : k)][c + (horiz ? k : 0)] = 1;
          placed = true;
        }
      }
    }
  }
}

void Room::beginRound(int index) {
  std::lock_guard<std::mutex> lk(mtx_);
  if (ended_) return;
  roundIdx_ = index;
  starter_ = (index % 2 == 0) ? 1 : 2;
  turn_ = starter_;

  if (mode_ == GameMode::TicTacToe || mode_ == GameMode::Gomoku) {
    const int size = (mode_ == GameMode::Gomoku) ? 9 : kRoundSizes[index];
    const int winLen = (mode_ == GameMode::Gomoku) ? 5 : 0;
    board_.reset(size, winLen);
    const std::string body = std::to_string(index + 1) + " " + std::to_string(totalRounds_) + " " +
                             std::to_string(size) + " " + std::to_string(board_.winLen());
    a_->send("ROUND_BEGIN " + body + " 1 " + std::to_string(starter_) + " " + std::to_string(turn_));
    b_->send("ROUND_BEGIN " + body + " 2 " + std::to_string(starter_) + " " + std::to_string(turn_));
  } else if (mode_ == GameMode::Connect4) {
    std::memset(c4_, 0, sizeof(c4_));
    const std::string body = std::to_string(index + 1) + " " + std::to_string(totalRounds_) + " 6 7";
    a_->send("C4_BEGIN " + body + " 1 " + std::to_string(starter_) + " " + std::to_string(turn_));
    b_->send("C4_BEGIN " + body + " 2 " + std::to_string(starter_) + " " + std::to_string(turn_));
  } else if (mode_ == GameMode::Othello) {
    std::memset(oth_, 0, sizeof(oth_));
    oth_[3][3] = 2;
    oth_[3][4] = 1;
    oth_[4][3] = 1;
    oth_[4][4] = 2;
    turn_ = 1;
    a_->send("OTH_BEGIN 1 1");
    b_->send("OTH_BEGIN 2 1");
    sendOthelloState();
  } else if (mode_ == GameMode::Battleship) {
    initBattleshipBoards();
    turn_ = 1;
    auto encodeShips = [&](int p) {
      std::string s;
      s.reserve(64);
      for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c) s.push_back(bsShips_[p][r][c] ? '1' : '0');
      return s;
    };
    a_->send("BS_BEGIN 1 1 " + encodeShips(0));
    b_->send("BS_BEGIN 2 1 " + encodeShips(1));
  } else if (mode_ == GameMode::Duel2048) {
    scoreA_ = 0;
    scoreB_ = 0;
    duelDoneA_ = false;
    duelDoneB_ = false;
    a_->send("DUEL_BEGIN 90");
    b_->send("DUEL_BEGIN 90");
    auto self = shared_from_this();
    std::thread([self]() {
      for (int s = 0; s < 90; ++s) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (self->ended()) return;
      }
      std::lock_guard<std::mutex> lk2(self->mtx_);
      if (!self->ended_) self->finishMatch("duel_timeout", -2);
    }).detach();
  }
}

void Room::handleMove(Session* who, int r, int c) {
  std::lock_guard<std::mutex> lk(mtx_);
  if (ended_) return;
  switch (mode_) {
    case GameMode::TicTacToe:
    case GameMode::Gomoku:
      handleTicTacToeOrGomokuMove(who, r, c);
      break;
    case GameMode::Connect4:
      handleConnect4Move(who, c);
      break;
    case GameMode::Othello:
      handleOthelloMove(who, r, c);
      break;
    case GameMode::Battleship:
      handleBattleshipMove(who, r, c);
      break;
    case GameMode::Duel2048:
      who->send("ERR use SCORE in 2048 duel");
      break;
  }
}

void Room::handleTicTacToeOrGomokuMove(Session* who, int r, int c) {
  const int mark = (who == a_.get()) ? 1 : 2;
  if (mark != turn_) {
    who->send("ERR not your turn");
    return;
  }
  if (!board_.place(r, c, mark)) {
    who->send("ERR invalid move");
    return;
  }
  const std::string mv = "MOVE " + std::to_string(r) + " " + std::to_string(c) + " " +
                         std::to_string(mark);
  a_->send(mv);
  b_->send(mv);

  const WinInfo w = board_.around(r, c, mark);
  const bool isDraw = (w.winner == 0 && board_.full());
  if (w.winner == 0 && !isDraw) {
    turn_ = mark == 1 ? 2 : 1;
    return;
  }

  const bool aWon = (w.winner == 1);
  const bool bWon = (w.winner == 2);
  if (aWon) scoreA_ += kPtsWin;
  else if (bWon) scoreB_ += kPtsWin;
  else {
    scoreA_ += kPtsDraw;
    scoreB_ += kPtsDraw;
  }

  std::string cells;
  if (!w.line.empty()) {
    cells = " " + std::to_string(w.line.size());
    for (const auto& p : w.line)
      cells += " " + std::to_string(p.first) + " " + std::to_string(p.second);
  }

  const std::string resA = aWon ? "WIN" : (bWon ? "LOSE" : "DRAW");
  const std::string resB = bWon ? "WIN" : (aWon ? "LOSE" : "DRAW");
  a_->send("ROUND_END " + resA + " " + std::to_string(scoreA_) + " " + std::to_string(scoreB_) + cells);
  b_->send("ROUND_END " + resB + " " + std::to_string(scoreB_) + " " + std::to_string(scoreA_) + cells);

  if (roundIdx_ + 1 >= totalRounds_) {
    finishMatch("rounds_done", -2);
    return;
  }
  const int next = roundIdx_ + 1;
  auto self = shared_from_this();
  std::thread([self, next]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(2600));
    if (!self->ended()) self->beginRound(next);
  }).detach();
}

void Room::handleConnect4Move(Session* who, int col) {
  const int mark = (who == a_.get()) ? 1 : 2;
  if (mark != turn_) {
    who->send("ERR not your turn");
    return;
  }
  if (col < 0 || col >= 7) {
    who->send("ERR invalid move");
    return;
  }
  int row = -1;
  for (int r = 5; r >= 0; --r) {
    if (c4_[r][col] == 0) {
      row = r;
      break;
    }
  }
  if (row < 0) {
    who->send("ERR column full");
    return;
  }
  c4_[row][col] = mark;
  const std::string mv =
      "MOVE " + std::to_string(row) + " " + std::to_string(col) + " " + std::to_string(mark);
  a_->send(mv);
  b_->send(mv);

  // Check 4-in-a-row
  static const int D[4][2] = {{0, 1}, {1, 0}, {1, 1}, {1, -1}};
  std::vector<std::pair<int, int>> winLine;
  for (const auto& d : D) {
    std::vector<std::pair<int, int>> pts;
    int rr = row, cc = col;
    while (rr >= 0 && rr < 6 && cc >= 0 && cc < 7 && c4_[rr][cc] == mark) {
      rr -= d[0];
      cc -= d[1];
    }
    rr += d[0];
    cc += d[1];
    while (rr >= 0 && rr < 6 && cc >= 0 && cc < 7 && c4_[rr][cc] == mark) {
      pts.emplace_back(rr, cc);
      rr += d[0];
      cc += d[1];
    }
    if (pts.size() >= 4) {
      winLine = pts;
      break;
    }
  }

  bool full = true;
  for (int c = 0; c < 7; ++c)
    if (c4_[0][c] == 0) full = false;

  if (winLine.empty() && !full) {
    turn_ = (mark == 1) ? 2 : 1;
    return;
  }

  const bool aWon = (!winLine.empty() && mark == 1);
  const bool bWon = (!winLine.empty() && mark == 2);
  if (aWon) scoreA_ += kPtsWin;
  else if (bWon) scoreB_ += kPtsWin;
  else {
    scoreA_ += kPtsDraw;
    scoreB_ += kPtsDraw;
  }

  std::string cells;
  if (!winLine.empty()) {
    cells = " " + std::to_string(winLine.size());
    for (const auto& p : winLine)
      cells += " " + std::to_string(p.first) + " " + std::to_string(p.second);
  }
  const std::string resA = aWon ? "WIN" : (bWon ? "LOSE" : "DRAW");
  const std::string resB = bWon ? "WIN" : (aWon ? "LOSE" : "DRAW");
  a_->send("ROUND_END " + resA + " " + std::to_string(scoreA_) + " " + std::to_string(scoreB_) + cells);
  b_->send("ROUND_END " + resB + " " + std::to_string(scoreB_) + " " + std::to_string(scoreA_) + cells);

  if (roundIdx_ + 1 >= totalRounds_) {
    finishMatch("rounds_done", -2);
    return;
  }
  const int next = roundIdx_ + 1;
  auto self = shared_from_this();
  std::thread([self, next]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(2600));
    if (!self->ended()) self->beginRound(next);
  }).detach();
}

int Room::othelloFlips(int r, int c, int mark, bool apply) {
  if (r < 0 || r >= 8 || c < 0 || c >= 8 || oth_[r][c] != 0) return 0;
  const int opp = (mark == 1) ? 2 : 1;
  static const int D[8][2] = {{-1,-1},{-1,0},{-1,1},{0,-1},{0,1},{1,-1},{1,0},{1,1}};
  int total = 0;
  for (const auto& d : D) {
    int rr = r + d[0], cc = c + d[1];
    int cnt = 0;
    while (rr >= 0 && rr < 8 && cc >= 0 && cc < 8 && oth_[rr][cc] == opp) {
      rr += d[0];
      cc += d[1];
      ++cnt;
    }
    if (cnt > 0 && rr >= 0 && rr < 8 && cc >= 0 && cc < 8 && oth_[rr][cc] == mark) {
      total += cnt;
      if (apply) {
        int fr = r + d[0], fc = c + d[1];
        for (int k = 0; k < cnt; ++k) {
          oth_[fr][fc] = mark;
          fr += d[0];
          fc += d[1];
        }
      }
    }
  }
  if (apply && total > 0) oth_[r][c] = mark;
  return total;
}

bool Room::othelloHasLegal(int mark) {
  for (int r = 0; r < 8; ++r)
    for (int c = 0; c < 8; ++c)
      if (othelloFlips(r, c, mark, false) > 0) return true;
  return false;
}

void Room::sendOthelloState() {
  std::string grid;
  grid.reserve(64);
  int s1 = 0, s2 = 0;
  for (int r = 0; r < 8; ++r) {
    for (int c = 0; c < 8; ++c) {
      grid.push_back(static_cast<char>('0' + oth_[r][c]));
      if (oth_[r][c] == 1) ++s1;
      else if (oth_[r][c] == 2) ++s2;
    }
  }
  scoreA_ = s1;
  scoreB_ = s2;
  const std::string line = "OTH_STATE " + grid + " " + std::to_string(s1) + " " +
                           std::to_string(s2) + " " + std::to_string(turn_);
  a_->send(line);
  b_->send(line);
}

void Room::handleOthelloMove(Session* who, int r, int c) {
  const int mark = (who == a_.get()) ? 1 : 2;
  if (mark != turn_) {
    who->send("ERR not your turn");
    return;
  }
  if (othelloFlips(r, c, mark, true) <= 0) {
    who->send("ERR invalid othello move");
    return;
  }
  const int opp = (mark == 1) ? 2 : 1;
  if (othelloHasLegal(opp)) {
    turn_ = opp;
    sendOthelloState();
  } else if (othelloHasLegal(mark)) {
    // Opponent has no legal moves -> auto-pass back to current player
    turn_ = mark;
    sendOthelloState();
  } else {
    turn_ = 0;
    sendOthelloState();
    finishMatch("othello_done", -2);
  }
}

void Room::handleBattleshipMove(Session* who, int r, int c) {
  const int mark = (who == a_.get()) ? 1 : 2;
  if (mark != turn_) {
    who->send("ERR not your turn");
    return;
  }
  if (r < 0 || r >= 8 || c < 0 || c >= 8) {
    who->send("ERR invalid move");
    return;
  }
  const int idx = (mark == 1) ? 0 : 1;
  const int def = 1 - idx;
  if (bsShots_[idx][r][c] != 0) {
    who->send("ERR already fired there");
    return;
  }
  const bool hit = (bsShips_[def][r][c] != 0);
  bsShots_[idx][r][c] = hit ? 2 : 1;
  if (hit) ++bsHits_[idx];

  scoreA_ = bsHits_[0];
  scoreB_ = bsHits_[1];
  const bool won = (bsHits_[idx] >= 14);
  const int nextTurn = won ? 0 : (mark == 1 ? 2 : 1);
  turn_ = nextTurn;

  const std::string res = hit ? "HIT" : "MISS";
  a_->send("BS_SHOT " + std::to_string(mark) + " " + std::to_string(r) + " " + std::to_string(c) +
           " " + res + " " + std::to_string(bsHits_[0]) + " " + std::to_string(bsHits_[1]) + " " +
           std::to_string(nextTurn));
  b_->send("BS_SHOT " + std::to_string(mark) + " " + std::to_string(r) + " " + std::to_string(c) +
           " " + res + " " + std::to_string(bsHits_[1]) + " " + std::to_string(bsHits_[0]) + " " +
           std::to_string(nextTurn));

  if (won) {
    finishMatch("battleship_sunk", mark == 1 ? 1 : -1);
  }
}

void Room::handleScore(Session* who, int score, bool done) {
  std::lock_guard<std::mutex> lk(mtx_);
  if (ended_ || mode_ != GameMode::Duel2048) return;
  if (who == a_.get()) {
    scoreA_ = std::max(scoreA_, score);
    if (done) duelDoneA_ = true;
    b_->send("OPP_SCORE " + std::to_string(scoreA_));
  } else {
    scoreB_ = std::max(scoreB_, score);
    if (done) duelDoneB_ = true;
    a_->send("OPP_SCORE " + std::to_string(scoreB_));
  }
  if (duelDoneA_ && duelDoneB_) {
    finishMatch("duel_done", -2);
  }
}

void Room::finishMatch(const char* /*reason*/, int forced, Session* skip) {
  // called with mtx_ locked
  if (ended_) return;
  ended_ = true;

  int resA;
  if (forced == -2) {
    resA = (scoreA_ > scoreB_) ? 1 : (scoreA_ < scoreB_ ? -1 : 0);
  } else {
    resA = forced;  // 1 = A wins, -1 = A loses, 0 = draw
  }
  const std::string rA = resA > 0 ? "WIN" : (resA < 0 ? "LOSE" : "DRAW");
  const std::string rB = resA > 0 ? "LOSE" : (resA < 0 ? "WIN" : "DRAW");
  if (a_.get() != skip)
    a_->send("MATCH_END " + rA + " " + std::to_string(scoreA_) + " " +
             std::to_string(scoreB_));
  if (b_.get() != skip)
    b_->send("MATCH_END " + rB + " " + std::to_string(scoreB_) + " " +
             std::to_string(scoreA_));
  a_->clearRoom();
  b_->clearRoom();
  if (verbose_) {
    std::printf("[room] match ended: A %s (%d - %d)\n", rA.c_str(), scoreA_, scoreB_);
    std::fflush(stdout);
  }
}

void Room::handleChat(Session* who, const std::string& msg) {
  std::lock_guard<std::mutex> lk(mtx_);
  if (ended_) return;
  const std::string line = "CHAT " + who->nick() + " " + msg;
  a_->send(line);
  b_->send(line);
  if (verbose_) {
    std::printf("[room] chat <%s>: %s\n", who->nick().c_str(), msg.c_str());
    std::fflush(stdout);
  }
}

void Room::handleE2EPub(Session* who, const std::string& pubHex) {
  std::lock_guard<std::mutex> lk(mtx_);
  if (ended_) return;
  Session* other = (who == a_.get()) ? b_.get() : a_.get();
  other->send("E2E_PUB " + pubHex);
}

void Room::handleE2EChat(Session* who, const std::string& hexCipher) {
  std::lock_guard<std::mutex> lk(mtx_);
  if (ended_) return;
  Session* other = (who == a_.get()) ? b_.get() : a_.get();
  other->send("E2E_CHAT " + who->nick() + " " + hexCipher);
}

void Room::handleLeave(Session* who, const char* reason) {
  std::lock_guard<std::mutex> lk(mtx_);
  if (ended_) {
    who->clearRoom();
    return;
  }
  const bool aLeft = (who == a_.get());
  Session* other = aLeft ? b_.get() : a_.get();
  if (verbose_) {
    std::printf("[room] #%ld left (%s) on round %d\n", who->id(), reason, roundIdx_ + 1);
    std::fflush(stdout);
  }
  // remaining rounds (including current) are awarded as walkover to opponent
  if (mode_ == GameMode::TicTacToe || mode_ == GameMode::Connect4) {
    const int remaining = std::max(1, totalRounds_ - roundIdx_);
    if (aLeft) scoreB_ += kPtsWin * remaining;
    else scoreA_ += kPtsWin * remaining;
  }

  other->send("OPP_LEFT");
  finishMatch("forfeit", aLeft ? -1 : 1, who);
  who->clearRoom();
}

// ===========================================================================
// Server
// ===========================================================================
Server::Server(int port, std::string bindAddr, bool verbose)
    : port_(port), bindAddr_(std::move(bindAddr)), verbose_(verbose) {}

Server::~Server() {
  if (listenFd_ >= 0) ::close(listenFd_);
}

void Server::log(const std::string& msg) {
  if (!verbose_) return;
  static std::mutex lk;
  std::lock_guard<std::mutex> g(lk);
  std::printf("[srv] %s\n", msg.c_str());
  std::fflush(stdout);
}

void Server::enqueue(const std::shared_ptr<Session>& s, GameMode mode) {
  std::pair<std::shared_ptr<Session>, std::shared_ptr<Session>> startNow;
  {
    std::lock_guard<std::mutex> lk(mtx_);
    if (s->inQueue()) return;
    auto& q = queues_[mode];

    // drop dead or cancelled entries
    while (!q.empty()) {
      auto front = q.front().lock();
      if (!front || !front->alive() || !front->inQueue()) {
        q.pop_front();
        continue;
      }
      break;
    }

    if (!q.empty()) {
      auto other = q.front().lock();
      q.pop_front();
      if (other && other->alive() && other->id() != s->id()) {
        other->setInQueue(false);
        s->setInQueue(false);
        startNow.first = other;
        startNow.second = s;
      }
    }

    peers_.push_back(s);

    if (!startNow.first) {
      s->setInQueue(true);
      q.push_back(s);
      log("#" + std::to_string(s->id()) + " (" + s->nick() + ") joined queue [" +
          gameModeName(mode) + "]");
    } else {
      log("#" + std::to_string(s->id()) + " (" + s->nick() + ") matched immediately [" +
          gameModeName(mode) + "]");
    }
  }

  if (startNow.first) startMatch(startNow.first, startNow.second, mode);
}

void Server::dequeue(Session* s) {
  std::lock_guard<std::mutex> lk(mtx_);
  s->setInQueue(false);
  for (auto& kv : queues_) {
    auto& q = kv.second;
    for (auto it = q.begin(); it != q.end(); ++it) {
      auto p = it->lock();
      if (!p || p.get() == s) {
        q.erase(it);
        break;
      }
    }
  }
}

void Server::removePublicChatLocked(Session* s, std::vector<std::shared_ptr<Session>>& notifyPeers,
                                    long& leftId, std::string& leftNick) {
  if (!s->inPubChat()) return;
  s->setInPubChat(false);
  leftId = s->id();
  leftNick = s->nick();
  std::vector<std::weak_ptr<Session>> kept;
  kept.reserve(pubChat_.size());
  for (const auto& w : pubChat_) {
    auto p = w.lock();
    if (!p || !p->alive() || !p->inPubChat() || p.get() == s) continue;
    kept.push_back(p);
    notifyPeers.push_back(p);
  }
  pubChat_.swap(kept);
}

void Server::joinPublicChat(const std::shared_ptr<Session>& s, const std::string& pubKeyHex) {
  std::vector<std::shared_ptr<Session>> existing;
  {
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<std::weak_ptr<Session>> kept;
    for (const auto& w : pubChat_) {
      auto p = w.lock();
      if (!p || !p->alive() || !p->inPubChat()) continue;
      if (p.get() == s.get()) continue;
      kept.push_back(p);
      existing.push_back(p);
    }
    s->setPubChatKey(pubKeyHex);
    s->setInPubChat(true);
    kept.push_back(s);
    pubChat_.swap(kept);
  }
  s->send("PUB_JOINED " + std::to_string(existing.size() + 1));
  const std::string joinLine =
      "PUB_PEER " + std::to_string(s->id()) + " " + s->nick() + " " + pubKeyHex;
  for (const auto& peer : existing) {
    s->send("PUB_PEER " + std::to_string(peer->id()) + " " + peer->nick() + " " +
            peer->pubChatKey());
    peer->send(joinLine);
  }
}

void Server::leavePublicChat(Session* s) {
  std::vector<std::shared_ptr<Session>> notify;
  long leftId = 0;
  std::string leftNick;
  {
    std::lock_guard<std::mutex> lk(mtx_);
    removePublicChatLocked(s, notify, leftId, leftNick);
  }
  if (leftId > 0) {
    const std::string line = "PUB_LEFT " + std::to_string(leftId) + " " + leftNick;
    for (const auto& p : notify) p->send(line);
  }
}

void Server::relayPublicKey(Session* from, long targetId, const std::string& encKeyHex) {
  std::shared_ptr<Session> target;
  {
    std::lock_guard<std::mutex> lk(mtx_);
    for (const auto& w : pubChat_) {
      auto p = w.lock();
      if (p && p->alive() && p->inPubChat() && p->id() == targetId) {
        target = p;
        break;
      }
    }
  }
  if (target) {
    target->send("PUB_KEY " + std::to_string(from->id()) + " " + encKeyHex);
  }
}

void Server::relayPublicMsg(Session* from, const std::string& cipherHex) {
  // Pure stateless relay: never store, buffer, or log public chat messages.
  std::vector<std::shared_ptr<Session>> recipients;
  {
    std::lock_guard<std::mutex> lk(mtx_);
    for (const auto& w : pubChat_) {
      auto p = w.lock();
      if (!p || !p->alive() || !p->inPubChat() || p.get() == from) continue;
      recipients.push_back(p);
    }
  }
  const std::string line =
      "PUB_MSG " + std::to_string(from->id()) + " " + from->nick() + " " + cipherHex;
  for (const auto& p : recipients) p->send(line);
}

void Server::removeSession(Session* s) {
  std::vector<std::shared_ptr<Session>> notifyPub;
  long leftId = 0;
  std::string leftNick;
  {
    std::lock_guard<std::mutex> lk(mtx_);
    reapRoomsLocked();
    s->setInQueue(false);
    removePublicChatLocked(s, notifyPub, leftId, leftNick);
    for (auto& kv : queues_) {
      auto& q = kv.second;
      for (auto it = q.begin(); it != q.end(); ++it) {
        auto p = it->lock();
        if (!p || p.get() == s) {
          q.erase(it);
          break;
        }
      }
    }
    peers_.erase(std::remove_if(peers_.begin(), peers_.end(),
                                [s](const std::weak_ptr<Session>& w) {
                                  auto p = w.lock();
                                  return !p || p.get() == s;
                                }),
                 peers_.end());
  }
  if (leftId > 0) {
    const std::string line = "PUB_LEFT " + std::to_string(leftId) + " " + leftNick;
    for (const auto& p : notifyPub) p->send(line);
  }
}

void Server::startMatch(const std::shared_ptr<Session>& a, const std::shared_ptr<Session>& b,
                        GameMode mode) {
  auto room = std::make_shared<Room>(a, b, mode, verbose_);
  {
    std::lock_guard<std::mutex> lk(mtx_);
    reapRoomsLocked();
    rooms_.push_back(room);  // server owns room (Session only holds weak_ptr)
  }
  log(std::string("match [") + gameModeName(mode) + "]: " + a->nick() + " (#" +
      std::to_string(a->id()) + ") vs " + b->nick() + " (#" + std::to_string(b->id()) + ")");
  room->start();
}

void Server::reapRoomsLocked() {
  rooms_.erase(std::remove_if(rooms_.begin(), rooms_.end(),
                              [](const std::shared_ptr<Room>& r) {
                                return !r || r->ended();
                              }),
               rooms_.end());
}

int Server::run() {
  listenFd_ = ::socket(AF_INET, SOCK_STREAM, 0);
  if (listenFd_ < 0) {
    std::fprintf(stderr, "socket: %s\n", std::strerror(errno));
    return 1;
  }
  int one = 1;
  setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);

  sockaddr_in addr;
  std::memset(&addr, 0, sizeof addr);
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port_));
  if (bindAddr_.empty() || bindAddr_ == "0.0.0.0") {
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
  } else if (::inet_pton(AF_INET, bindAddr_.c_str(), &addr.sin_addr) != 1) {
    std::fprintf(stderr, "invalid bind address: %s\n", bindAddr_.c_str());
    return 1;
  }

  if (::bind(listenFd_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    std::fprintf(stderr, "bind %s:%d failed: %s\n", bindAddr_.c_str(), port_, std::strerror(errno));
    return 1;
  }
  if (::listen(listenFd_, 32) != 0) {
    std::fprintf(stderr, "listen: %s\n", std::strerror(errno));
    return 1;
  }

  std::printf("TicTacToe server ready on %s:%d\n", bindAddr_.empty() ? "0.0.0.0" : bindAddr_.c_str(),
              port_);
  std::printf("Rounds: %d (3x3, 4x4, 5x5) - win %d pts, draw %d pt\n", kRounds, kPtsWin, kPtsDraw);
  std::printf("Press Ctrl-C to stop.\n");
  std::fflush(stdout);

  // reap finished rooms
  std::thread([this]() {
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(2));
      std::lock_guard<std::mutex> lk(mtx_);
      reapRoomsLocked();
    }
  }).detach();

  for (;;) {
    sockaddr_in peer;
    socklen_t len = sizeof peer;
    const int fd = ::accept(listenFd_, reinterpret_cast<sockaddr*>(&peer), &len);
    if (fd < 0) {
      if (errno == EINTR) continue;
      std::fprintf(stderr, "accept: %s\n", std::strerror(errno));
      continue;
    }
    char ip[64] = "?";
    ::inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof ip);
    int one2 = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one2, sizeof one2);

    auto session = std::make_shared<Session>(fd, this);
    {
      std::lock_guard<std::mutex> lk(mtx_);
      peers_.push_back(session);
    }
    log(std::string("new connection from ") + ip + " #" + std::to_string(session->id()));
    session->start();
  }
  return 0;
}
