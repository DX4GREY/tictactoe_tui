// server.h — authoritative TicTacToe server (TCP, 1 thread per connection).
#pragma once

#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "crypto.h"
#include "game.h"

class Server;

// Online match configuration.
constexpr int kRounds = 3;
constexpr int kRoundSizes[kRounds] = {3, 4, 5};
constexpr int kPtsWin = 3;
constexpr int kPtsDraw = 1;
constexpr int kPtsLose = 0;

enum class GameMode { TicTacToe, Connect4, Gomoku, Othello, Battleship, Duel2048 };
GameMode parseGameMode(const std::string& name);
const char* gameModeName(GameMode m);

// ---------------------------------------------------------------------------
class Session : public std::enable_shared_from_this<Session> {
 public:
  Session(int fd, Server* server);
  ~Session();

  void start();

  void send(const std::string& line);
  void closeSession();

  const std::string& nick() const { return nick_; }
  void setNick(const std::string& n) { nick_ = n; }
  bool alive() const { return alive_; }
  void setInQueue(bool v) { inQueue_ = v; }
  bool inQueue() const { return inQueue_; }
  void setInPubChat(bool v) { inPubChat_ = v; }
  bool inPubChat() const { return inPubChat_; }
  const std::string& pubChatKey() const { return pubChatKey_; }
  void setPubChatKey(const std::string& k) { pubChatKey_ = k; }

  void setRoom(std::shared_ptr<class Room> r) { room_ = r; }
  std::shared_ptr<class Room> room() { return room_.lock(); }
  void clearRoom() { room_.reset(); }

  long id() const { return id_; }

 private:
  void run();
  void handleRawLine(const std::string& line);
  void handleCommand(const std::string& line);
  void sendRawLocked(const std::string& line);

  int fd_;
  Server* server_;
  long id_;
  std::string nick_ = "Player";
  std::atomic<bool> alive_{true};
  std::atomic<bool> inQueue_{false};
  std::atomic<bool> inPubChat_{false};
  std::string pubChatKey_;
  std::mutex writeMtx_;
  std::mutex roomMtx_;
  std::weak_ptr<class Room> room_;
  std::string inbuf_;
  sec::Channel channel_;
};

// ---------------------------------------------------------------------------
class Room : public std::enable_shared_from_this<Room> {
 public:
  Room(std::shared_ptr<Session> a, std::shared_ptr<Session> b, GameMode mode, bool verbose);

  void start();
  bool ended() const { return ended_.load(); }
  void handleMove(Session* who, int r, int c);
  void handleScore(Session* who, int score, bool done);
  void handleChat(Session* who, const std::string& msg);
  void handleE2EPub(Session* who, const std::string& pubHex);
  void handleE2EChat(Session* who, const std::string& hexCipher);
  void handleLeave(Session* who, const char* reason);

 private:
  void beginRound(int index);
  void handleTicTacToeOrGomokuMove(Session* who, int r, int c);
  void handleConnect4Move(Session* who, int col);
  void handleOthelloMove(Session* who, int r, int c);
  void handleBattleshipMove(Session* who, int r, int c);

  int othelloFlips(int r, int c, int mark, bool apply);
  bool othelloHasLegal(int mark);
  void sendOthelloState();
  void initBattleshipBoards();

  // skip: session that does not need to receive MATCH_END (e.g., player who QUIT).
  void finishMatch(const char* reasonFor, int matchResultForA, Session* skip = nullptr);

  std::mutex mtx_;
  std::shared_ptr<Session> a_, b_;
  GameMode mode_;
  int totalRounds_ = kRounds;
  bool verbose_;
  std::atomic<bool> ended_{false};
  int roundIdx_ = 0;
  int turn_ = 1;      // mark whose turn it is
  int starter_ = 1;   // mark starting this round
  Board board_;
  int scoreA_ = 0;
  int scoreB_ = 0;

  int c4_[6][7]{};
  int oth_[8][8]{};
  int bsShips_[2][8][8]{};
  int bsShots_[2][8][8]{};
  int bsHits_[2]{0, 0};
  bool duelDoneA_ = false;
  bool duelDoneB_ = false;
};

// ---------------------------------------------------------------------------
class Server {
 public:
  Server(int port, std::string bindAddr, bool verbose);
  ~Server();

  int run();
  bool verbose() const { return verbose_; }
  void log(const std::string& msg);

  // matchmaking
  void enqueue(const std::shared_ptr<Session>& s, GameMode mode = GameMode::TicTacToe);
  void dequeue(Session* s);
  void removeSession(Session* s);

  // stateless E2E public chat relay (zero message storage)
  void joinPublicChat(const std::shared_ptr<Session>& s, const std::string& pubKeyHex);
  void leavePublicChat(Session* s);
  void relayPublicKey(Session* from, long targetId, const std::string& encKeyHex);
  void relayPublicMsg(Session* from, const std::string& cipherHex);

 private:
  void startMatch(const std::shared_ptr<Session>& a, const std::shared_ptr<Session>& b,
                  GameMode mode);
  void reapRoomsLocked();
  void removePublicChatLocked(Session* s, std::vector<std::shared_ptr<Session>>& notifyPeers,
                              long& leftId, std::string& leftNick);

  int port_;
  std::string bindAddr_;
  bool verbose_;
  int listenFd_ = -1;

  std::mutex mtx_;
  std::map<GameMode, std::deque<std::weak_ptr<Session>>> queues_;
  std::vector<std::weak_ptr<Session>> peers_;
  std::vector<std::weak_ptr<Session>> pubChat_;
  std::vector<std::shared_ptr<class Room>> rooms_;  // owns active matches
};
