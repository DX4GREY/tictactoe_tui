// app.h — TUI application state machine.
#pragma once

#include <array>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "crypto.h"
#include "game.h"
#include "minigames.h"
#include "net.h"
#include "tui.h"

struct Config {
  std::string nick;
  std::string host = "public";
  int port = 7070;
  int lastMode = bot::HARD;
  int lastSize = 3;
  int win = 0, lose = 0, draw = 0;
};

bool loadConfig(Config& cfg);
bool saveConfig(const Config& cfg);

enum class ScreenId {
  MainMenu,
  Setup,
  SingleGame,
  OnlineMenu,
  Online,
  PublicChat,
  MoreGames,
  MiniGame,
  Help,
  Settings
};

struct SingleState {
  Board board{3};
  bot::Level level = bot::HARD;
  int human = 1;
  int turn = 1;
  bool over = false;
  int winner = 0;
  std::vector<std::pair<int, int>> line;
  int curR = 0, curC = 0;
  int lastR = -1, lastC = -1;
  int win = 0, lose = 0, draw = 0;

  struct Hist {
    int r, c, mark;
  };
  std::vector<Hist> history;

  bool botThinking = false;
  long long botAt = 0;
};

struct OnlineState {
  net::Client net;
  enum Phase { Idle, Connecting, Searching, Playing, MatchOver, Failed } phase = Idle;

  std::string game = "tictactoe";  // tictactoe | connect4 | gomoku | othello | battleship | 2048
  std::string oppNick;
  int myMark = 1;
  int totalRounds = 3;
  int roundIdx = 0;
  int size = 3;
  int winLen = 3;
  int starter = 1;
  int turn = 1;

  Board board{3};
  int c4[6][7]{};
  int oth[8][8]{};
  int bsOwn[8][8]{};     // 0=water, 1=ship, 2=hit, 3=miss
  int bsEnemy[8][8]{};   // 0=unknown, 1=miss, 2=hit
  mini::Game2048 duel2048;
  long long duelStartMs = 0;
  int duelDurationSec = 90;

  int curR = 0, curC = 0;
  int lastR = -1, lastC = -1;

  int youScore = 0, oppScore = 0;
  std::vector<std::pair<int, int>> line;

  std::string roundResult;  // "WIN" / "LOSE" / "DRAW"
  bool roundOver = false;
  std::string status;
  std::string err;
  int matchResult = 0;  // 1 win, -1 lose, 0 draw

  long long searchStart = 0;
  long long lastPing = 0;
  long long roundOverAt = 0;

  struct ChatMsg {
    std::string sender;
    std::string text;
    bool self = false;
  };
  std::deque<ChatMsg> chat;
  bool chatActive = false;
  std::string chatInput;

  // Player-to-player E2E chat key exchange (X25519 + ViChaos v3 AES-256-GCM)
  sec::KeyExchange chatKex;
  std::array<uint8_t, sec::kKeyLen> chatKey{};
  bool chatE2EReady = false;
};

struct PublicChatState {
  net::Client net;
  enum Phase { Idle, Connecting, Active, Failed } phase = Idle;

  struct Peer {
    std::string nick;
    std::string pubHex;
    std::array<uint8_t, sec::kKeyLen> senderKey{};
    bool hasKey = false;
  };
  struct Msg {
    std::string sender;
    std::string text;
    bool self = false;
    bool system = false;
  };

  sec::KeyExchange kex;
  std::array<uint8_t, sec::kKeyLen> mySenderKey{};
  std::map<long, Peer> peers;
  std::deque<Msg> messages;
  std::string input;
  std::string err;
  int onlineCount = 1;
  bool joined = false;
  long long lastPing = 0;
  long long connectStart = 0;
};

class App {
 public:
  int run();

 private:
  // loop
  void tick();
  void draw();
  void handleKey(int key);

  // screens
  void drawMainMenu();
  void drawSetup();
  void drawSingle();
  void drawOnlineMenu();
  void drawOnline();
  void drawPublicChat();
  void drawMoreGames();
  void drawMiniGame();
  void drawHelp();
  void drawSettings();
  void drawTooSmall();

  void keyMainMenu(int key);
  void keySetup(int key);
  void keySingle(int key);
  void keyOnlineMenu(int key);
  void keyOnline(int key);
  void keyPublicChat(int key);
  void keyMoreGames(int key);
  void keyMiniGame(int key);
  void keyHelp(int key);
  void keySettings(int key);

  // helper
  int centerX(int w) const { return (scr_.cols() - w) / 2; }
  void layoutBoard(int n, int reserveTop, int reserveBottom, int& ox, int& oy) const;
  void startSingle();
  void restartSingleRound();
  void singlePlace(int r, int c);
  void doBotMove();
  void syncSingleFromHistory();

  void onlineBeginConnect();
  void onlineTick();
  void handleServerLine(const std::string& line);
  void onlineLeave(bool forfeit);
  void onlineSendMove(int r, int c);
  void onlineSendChat(const std::string& text);
  void drawOnlineChat(int x, int y, int w, int h);
  bool myTurnOnline() const;
  void applyWinStats(int result);

  void pubChatBeginConnect();
  void pubChatTick();
  void pubChatHandleLine(const std::string& line);
  void pubChatSend(const std::string& text);
  void pubChatLeave();

  tui::Screen scr_;
  Config cfg_;
  ScreenId screen_ = ScreenId::MainMenu;
  bool quit_ = false;
  long long frames_ = 0;

  int menuSel_ = 0;
  int onlineMenuSel_ = 0;
  int setupRow_ = 0;

  int settingSel_ = 0;
  int editField_ = -1;
  std::string editBuf_;

  int helpScroll_ = 0;

  SingleState single_;
  OnlineState online_;
  PublicChatState pubChat_;

  int moreSel_ = 0;
  mini::GameId activeMini_ = mini::GameId::Connect4;
  mini::Connect4Game c4_;
  mini::Game2048 g2048_;
  mini::SnakeGame snake_;
  mini::MinesweeperGame mines_;
};
