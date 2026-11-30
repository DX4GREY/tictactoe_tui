#include "app.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

#include "theme.h"
#include "ui.h"

// ---------------------------------------------------------------------------
// util
// ---------------------------------------------------------------------------
namespace {

long long nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

std::string padCenter(const std::string& s, int width) {
  const int w = tui::textWidth(s);
  if (w >= width) return s;
  const int left = (width - w) / 2;
  const int right = width - w - left;
  return std::string(static_cast<size_t>(left), ' ') + s + std::string(static_cast<size_t>(right), ' ');
}

const char* kSpinChars = "|/-\\";

std::string spin(long long frame) {
  const int i = static_cast<int>(frame / 2) % 4;
  return std::string(1, kSpinChars[i]);
}

std::string secsSince(long long start) {
  const long long d = (nowMs() - start) / 1000;
  return std::to_string(d) + "s";
}

// ---------------------------------------------------------------------------
// config
// ---------------------------------------------------------------------------
std::string configDir() {
  const char* home = std::getenv("HOME");
  const std::string base = (home && *home) ? std::string(home) : std::string(".");
  return base + "/.config/tictactoe_tui";
}

void ensureDirs(const std::string& path) {
  std::string cur;
  for (size_t i = 0; i < path.size(); ++i) {
    cur += path[i];
    if (path[i] == '/' && cur.size() > 1) ::mkdir(cur.c_str(), 0700);
  }
  if (!cur.empty() && cur != "/") ::mkdir(cur.c_str(), 0700);
}

void parseConfigText(const std::string& text, Config& cfg) {
  size_t pos = 0;
  while (pos < text.size()) {
    size_t nl = text.find('\n', pos);
    if (nl == std::string::npos) nl = text.size();
    std::string line = text.substr(pos, nl - pos);
    pos = nl + 1;
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string k = line.substr(0, eq);
    const std::string v = line.substr(eq + 1);
    if (k == "nick") cfg.nick = v;
    else if (k == "host") cfg.host = v;
    else if (k == "port") cfg.port = clampInt(std::atoi(v.c_str()), 1, 65535);
    else if (k == "mode") cfg.lastMode = clampInt(std::atoi(v.c_str()), 0, 3);
    else if (k == "size") cfg.lastSize = clampInt(std::atoi(v.c_str()), 3, 8);
    else if (k == "win") cfg.win = std::max(0, std::atoi(v.c_str()));
    else if (k == "lose") cfg.lose = std::max(0, std::atoi(v.c_str()));
    else if (k == "draw") cfg.draw = std::max(0, std::atoi(v.c_str()));
  }
}

}  // namespace

bool loadConfig(Config& cfg) {
  const std::string encPath = configDir() + "/config.dat";
  FILE* f = std::fopen(encPath.c_str(), "rb");
  if (f) {
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz > 0 && sz < 1024 * 1024) {
      std::vector<uint8_t> blob(static_cast<size_t>(sz));
      const size_t n = std::fread(blob.data(), 1, blob.size(), f);
      std::fclose(f);
      if (n == blob.size()) {
        std::string plain;
        if (sec::decryptLocalData(blob, plain)) {
          parseConfigText(plain, cfg);
          return true;
        }
      }
      // Tampered or corrupted encrypted config: reject to prevent manipulation
      return false;
    }
    std::fclose(f);
    return false;
  }

  // One-time migration from legacy plaintext config.txt if present
  const std::string legacyPath = configDir() + "/config.txt";
  FILE* lf = std::fopen(legacyPath.c_str(), "r");
  if (!lf) return false;
  std::string text;
  char buf[512];
  while (std::fgets(buf, sizeof buf, lf)) text.append(buf);
  std::fclose(lf);
  parseConfigText(text, cfg);
  saveConfig(cfg);
  std::remove(legacyPath.c_str());
  return true;
}

bool saveConfig(const Config& cfg) {
  const std::string dir = configDir();
  ensureDirs(dir);
  std::string plain;
  plain += "nick=" + cfg.nick + "\n";
  plain += "host=" + cfg.host + "\n";
  plain += "port=" + std::to_string(cfg.port) + "\n";
  plain += "mode=" + std::to_string(cfg.lastMode) + "\n";
  plain += "size=" + std::to_string(cfg.lastSize) + "\n";
  plain += "win=" + std::to_string(cfg.win) + "\n";
  plain += "lose=" + std::to_string(cfg.lose) + "\n";
  plain += "draw=" + std::to_string(cfg.draw) + "\n";

  std::vector<uint8_t> blob;
  if (!sec::encryptLocalData(plain, blob)) return false;

  const std::string path = dir + "/config.dat";
  const std::string tmpPath = path + ".tmp";
  FILE* f = std::fopen(tmpPath.c_str(), "wb");
  if (!f) return false;
  const size_t written = std::fwrite(blob.data(), 1, blob.size(), f);
  const int closed = std::fclose(f);
  if (written != blob.size() || closed != 0) {
    std::remove(tmpPath.c_str());
    return false;
  }
  ::chmod(tmpPath.c_str(), 0600);
  if (std::rename(tmpPath.c_str(), path.c_str()) != 0) {
    std::remove(tmpPath.c_str());
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// main loop
// ---------------------------------------------------------------------------
int App::run() {
  std::string err;
  if (!scr_.init(err)) {
    std::fprintf(stderr, "Failed to initialize TUI: %s\n", err.c_str());
    return 1;
  }
  loadConfig(cfg_);
  if (cfg_.nick.empty()) {
    const char* u = std::getenv("USER");
    cfg_.nick = (u && *u) ? u : "Player";
  }
  single_.level = static_cast<bot::Level>(clampInt(cfg_.lastMode, 0, 3));
  single_.board.reset(cfg_.lastSize);

  try {
    while (!quit_) {
      const int key = scr_.poll(45);
      tick();
      if (key != tui::KEY_NONE && key != tui::KEY_RESIZE) handleKey(key);
      draw();
      ++frames_;
    }
  } catch (const std::exception& e) {
    scr_.shutdown();
    std::fprintf(stderr, "Fatal error: %s\n", e.what());
    return 1;
  }

  online_.net.close();
  pubChatLeave();
  scr_.shutdown();
  saveConfig(cfg_);
  return 0;
}

void App::tick() {
  if (screen_ == ScreenId::SingleGame) {
    if (single_.botThinking && nowMs() >= single_.botAt) doBotMove();
  } else if (screen_ == ScreenId::Online) {
    onlineTick();
  } else if (screen_ == ScreenId::PublicChat) {
    pubChatTick();
  } else if (screen_ == ScreenId::MiniGame) {
    if (activeMini_ == mini::GameId::Connect4) c4_.tick(nowMs());
    else if (activeMini_ == mini::GameId::Snake) snake_.tick(nowMs());
  }
}

void App::draw() {
  scr_.clear(tui::Style(theme::TEXT, theme::BG));
  if (scr_.tiny()) {
    drawTooSmall();
    scr_.present();
    return;
  }
  switch (screen_) {
    case ScreenId::MainMenu: drawMainMenu(); break;
    case ScreenId::Setup: drawSetup(); break;
    case ScreenId::SingleGame: drawSingle(); break;
    case ScreenId::OnlineMenu: drawOnlineMenu(); break;
    case ScreenId::Online: drawOnline(); break;
    case ScreenId::PublicChat: drawPublicChat(); break;
    case ScreenId::MoreGames: drawMoreGames(); break;
    case ScreenId::MiniGame: drawMiniGame(); break;
    case ScreenId::Help: drawHelp(); break;
    case ScreenId::Settings: drawSettings(); break;
  }
  scr_.present();
}

void App::drawTooSmall() {
  const std::string msg = "Terminal too small";
  const std::string msg2 = "\u00b7 minimum 46 cols x 16 rows \u00b7";
  const std::string dim = std::to_string(scr_.cols()) + " x " + std::to_string(scr_.rows());
  scr_.textCentered(0, scr_.rows() / 2 - 1, scr_.cols(), msg, tui::Style(theme::WARN, theme::BG).B());
  scr_.textCentered(0, scr_.rows() / 2, scr_.cols(), dim, tui::Style(theme::TEXT_SOFT, theme::BG));
  scr_.textCentered(0, scr_.rows() / 2 + 1, scr_.cols(), msg2, tui::Style(theme::MUTED, theme::BG));
}

void App::handleKey(int key) {
  if (key == tui::KEY_CTRL_C) {
    if (screen_ == ScreenId::Online && online_.net.connected()) onlineLeave(true);
    if (screen_ == ScreenId::PublicChat && pubChat_.net.connected()) pubChatLeave();
    quit_ = true;
    return;
  }
  switch (screen_) {
    case ScreenId::MainMenu: keyMainMenu(key); break;
    case ScreenId::Setup: keySetup(key); break;
    case ScreenId::SingleGame: keySingle(key); break;
    case ScreenId::OnlineMenu: keyOnlineMenu(key); break;
    case ScreenId::Online: keyOnline(key); break;
    case ScreenId::PublicChat: keyPublicChat(key); break;
    case ScreenId::MoreGames: keyMoreGames(key); break;
    case ScreenId::MiniGame: keyMiniGame(key); break;
    case ScreenId::Help: keyHelp(key); break;
    case ScreenId::Settings: keySettings(key); break;
  }
}

// ---------------------------------------------------------------------------
// MAIN MENU
// ---------------------------------------------------------------------------
namespace {
struct MenuItem {
  const char* label;
  const char* desc;
};
const MenuItem kMenu[] = {
    {"Play vs Bot", "Single player \u00b7 4 difficulty levels \u00b7 custom board size"},
    {"Play Online", "Find an opponent on server \u00b7 3 rounds, varying sizes"},
    {"Public Chat", "End-to-end encrypted lobby chat \u00b7 zero server storage"},
    {"More Games", "Connect Four, 2048, Snake, Minesweeper"},
    {"How to Play", "Game rules and controls"},
    {"Settings", "Nickname, server address, statistics"},
    {"Quit", "Exit the game"},
};
const int kMenuItemCount = static_cast<int>(sizeof(kMenu) / sizeof(kMenu[0]));
}  // namespace

void App::drawMainMenu() {
  const std::string stats = "Win " + std::to_string(cfg_.win) + "  Draw " + std::to_string(cfg_.draw) +
                            "  Loss " + std::to_string(cfg_.lose);
  ui::titleBar(scr_, "TICTACTOE TUI", cfg_.nick + "  \u00b7  " + stats);

  const int step = (scr_.rows() >= 25) ? 2 : 1;
  const int W = std::max(44, std::min(scr_.cols() - 6, 62));
  const int H = 9 + kMenuItemCount * step;
  const int x = centerX(W);
  const int y = std::max(2, (scr_.rows() - H) / 2);
  ui::panel(scr_, x, y, W, H);

  scr_.textCentered(x + 1, y + 2, W - 2, "T I C   T A C   T O E",
                    tui::Style(theme::ACCENT, theme::BG_PANEL).B());
  scr_.textCentered(x + 1, y + 3, W - 2, "terminal edition \u00b7 C++ TUI",
                    tui::Style(theme::MUTED, theme::BG_PANEL).D());
  scr_.hline(x + 2, y + 5, W - 4, tui::Style(theme::FAINT, theme::BG_PANEL));

  for (int i = 0; i < kMenuItemCount; ++i) {
    const bool sel = (i == menuSel_);
    const int ry = y + 6 + i * step;
    const int bg = sel ? theme::BG_SEL : theme::BG_PANEL;
    if (sel) scr_.fill(x + 2, ry, W - 4, 1, tui::Style(theme::TEXT, bg));
    scr_.put(x + 3, ry, sel ? "\u25b8" : " ", tui::Style(theme::ACCENT, bg).B());
    scr_.put(x + 5, ry, kMenu[i].label,
             tui::Style(sel ? theme::TEXT : theme::TEXT_SOFT, bg).B());
  }

  scr_.textCentered(x + 1, y + H - 2, W - 2, kMenu[menuSel_].desc,
                    tui::Style(theme::MUTED, theme::BG_PANEL));
  ui::footer(scr_, {{"\u2191\u2193", "select"}, {"Enter", "confirm"},
                    {"Ctrl-C", "quit"}});
}

void App::keyMainMenu(int key) {
  if (key == tui::KEY_UP) menuSel_ = (menuSel_ + kMenuItemCount - 1) % kMenuItemCount;
  else if (key == tui::KEY_DOWN) menuSel_ = (menuSel_ + 1) % kMenuItemCount;
  else if (key == 'q' || key == 'Q' || key == tui::KEY_ESC) quit_ = true;
  else if (key == tui::KEY_ENTER) {
    switch (menuSel_) {
      case 0:
        setupRow_ = 0;
        screen_ = ScreenId::Setup;
        break;
      case 1:
        onlineMenuSel_ = 0;
        screen_ = ScreenId::OnlineMenu;
        break;
      case 2:
        pubChatBeginConnect();
        screen_ = ScreenId::PublicChat;
        break;
      case 3:
        moreSel_ = 0;
        screen_ = ScreenId::MoreGames;
        break;
      case 4:
        helpScroll_ = 0;
        screen_ = ScreenId::Help;
        break;
      case 5:
        settingSel_ = 0;
        editField_ = -1;
        screen_ = ScreenId::Settings;
        break;
      default: quit_ = true; break;
    }
  }
}

// ---------------------------------------------------------------------------
// SINGLE PLAYER SETUP
// ---------------------------------------------------------------------------
void App::drawSetup() {
  ui::titleBar(scr_, "TICTACTOE TUI \u00b7 Single Player", "match setup");

  const int W = std::max(44, std::min(scr_.cols() - 6, 58));
  const int H = 14;
  const int x = centerX(W);
  const int y = std::max(2, (scr_.rows() - H) / 2);
  ui::panel(scr_, x, y, W, H, " NEW MATCH ");

  scr_.textCentered(x + 1, y + 2, W - 2, "Choose bot difficulty and board size",
                    tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));

  auto drawRow = [&](int row, const std::string& label, const std::string& value) {
    const int ry = y + 4 + row * 3;
    const bool sel = (setupRow_ == row);
    const int bg = sel ? theme::BG_SEL : theme::BG_PANEL;
    if (sel) scr_.fill(x + 2, ry, W - 4, 1, tui::Style(theme::TEXT, bg));
    scr_.put(x + 3, ry, label, tui::Style(sel ? theme::ACCENT : theme::TEXT_SOFT, bg).B());
    const std::string s = "\u2039  " + padCenter(value, 12) + "  \u203a";
    scr_.put(x + 22, ry, s, tui::Style(sel ? theme::GOLD : theme::MUTED, bg).B());
  };

  drawRow(0, "Difficulty", bot::levelName(single_.level));
  drawRow(1, "Board Size", std::to_string(single_.board.size()) + " x " +
                               std::to_string(single_.board.size()));

  const bool selStart = (setupRow_ == 2);
  const std::string btn = "\u25b6  START  \u25c0";
  const int bx = x + (W - tui::textWidth(btn)) / 2;
  const int by = y + 10;
  if (selStart) {
    scr_.put(bx, by, btn, tui::Style(theme::BG, theme::GOOD).B());
  } else {
    scr_.put(bx, by, btn, tui::Style(theme::GOOD, theme::BG_PANEL));
  }

  scr_.textCentered(x + 1, y + 12, W - 2, bot::levelDesc(single_.level),
                    tui::Style(theme::MUTED, theme::BG_PANEL).I());

  ui::footer(scr_, {{"\u2191\u2193", "row"}, {"\u2190\u2192", "change"},
                    {"Enter", "start"}, {"Esc", "menu"}});
}

void App::keySetup(int key) {
  if (key == tui::KEY_UP) setupRow_ = (setupRow_ + 2) % 3;
  else if (key == tui::KEY_DOWN || key == tui::KEY_TAB) setupRow_ = (setupRow_ + 1) % 3;
  else if (key == tui::KEY_ESC) screen_ = ScreenId::MainMenu;
  else if (key == tui::KEY_LEFT || key == tui::KEY_RIGHT || key == 'h' || key == 'l') {
    const int dir = (key == tui::KEY_LEFT || key == 'h') ? -1 : 1;
    if (setupRow_ == 0) {
      int m = static_cast<int>(single_.level);
      m = (m + dir + bot::LEVEL_COUNT) % bot::LEVEL_COUNT;
      single_.level = static_cast<bot::Level>(m);
      cfg_.lastMode = m;
    } else if (setupRow_ == 1) {
      int n = clampInt(single_.board.size() + dir, 3, 8);
      single_.board.reset(n);
      cfg_.lastSize = n;
    }
  } else if (key == tui::KEY_ENTER) {
    startSingle();
    screen_ = ScreenId::SingleGame;
  }
}

// ---------------------------------------------------------------------------
// SINGLE PLAYER
// ---------------------------------------------------------------------------
void App::startSingle() {
  single_.board.reset(clampInt(single_.board.size(), 3, 8));
  single_.human = 1;
  single_.turn = 1;
  single_.over = false;
  single_.winner = 0;
  single_.line.clear();
  single_.history.clear();
  single_.lastR = single_.lastC = -1;
  single_.curR = single_.curC = single_.board.size() / 2;
  single_.botThinking = false;
}

void App::restartSingleRound() {
  const int n = single_.board.size();
  startSingle();
  single_.board.reset(n);
  single_.curR = single_.curC = n / 2;
}

void App::syncSingleFromHistory() {
  const int n = single_.board.size();
  single_.board.reset(n);
  for (const auto& h : single_.history) single_.board.place(h.r, h.c, h.mark);
  single_.line.clear();
  single_.winner = 0;
  single_.over = false;
  if (!single_.history.empty()) {
    const auto& last = single_.history.back();
    const WinInfo w = single_.board.scanWinner();
    if (w.winner != 0) {
      single_.winner = w.winner;
      single_.line = w.line;
      single_.over = true;
    }
    single_.turn = (last.mark == 1) ? 2 : 1;
    single_.lastR = last.r;
    single_.lastC = last.c;
  } else {
    single_.turn = 1;
    single_.lastR = single_.lastC = -1;
  }
}

void App::singlePlace(int r, int c) {
  if (single_.over || !single_.board.isFree(r, c)) return;
  if (single_.turn != single_.human) return;
  single_.board.place(r, c, single_.human);
  single_.history.push_back({r, c, single_.human});
  single_.lastR = r;
  single_.lastC = c;

  const WinInfo w = single_.board.around(r, c, single_.human);
  if (w.winner != 0) {
    single_.over = true;
    single_.winner = w.winner;
    single_.line = w.line;
    single_.win++;
    applyWinStats(1);
    return;
  }
  if (single_.board.full()) {
    single_.over = true;
    single_.winner = 0;
    single_.draw++;
    applyWinStats(0);
    return;
  }
  single_.turn = 2;
  single_.botThinking = true;
  single_.botAt = nowMs() + 200;
}

void App::doBotMove() {
  single_.botThinking = false;
  if (single_.over) return;
  if (single_.turn != 2) return;
  const bot::Move m = bot::choose(single_.board, 2, single_.level);
  if (!m.valid()) {
    single_.over = true;
    single_.winner = 0;
    single_.draw++;
    applyWinStats(0);
    return;
  }
  single_.board.place(m.r, m.c, 2);
  single_.history.push_back({m.r, m.c, 2});
  single_.lastR = m.r;
  single_.lastC = m.c;

  const WinInfo w = single_.board.around(m.r, m.c, 2);
  if (w.winner != 0) {
    single_.over = true;
    single_.winner = 2;
    single_.line = w.line;
    single_.lose++;
    applyWinStats(-1);
    return;
  }
  if (single_.board.full()) {
    single_.over = true;
    single_.winner = 0;
    single_.draw++;
    applyWinStats(0);
    return;
  }
  single_.turn = 1;
}

void App::keySingle(int key) {
  const int n = single_.board.size();
  switch (key) {
    case tui::KEY_UP: case 'w': case 'W':
      single_.curR = (single_.curR + n - 1) % n;
      break;
    case tui::KEY_DOWN: case 's': case 'S':
      single_.curR = (single_.curR + 1) % n;
      break;
    case tui::KEY_LEFT: case 'a': case 'A':
      single_.curC = (single_.curC + n - 1) % n;
      break;
    case tui::KEY_RIGHT: case 'd': case 'D':
      single_.curC = (single_.curC + 1) % n;
      break;
    case tui::KEY_ENTER: case ' ':
      if (single_.over) restartSingleRound();
      else singlePlace(single_.curR, single_.curC);
      break;
    case 'u': case 'U': {
      if (single_.over) break;
      if (single_.history.empty()) break;
      // undo bot move then player move
      if (!single_.history.empty() && single_.history.back().mark == 2) single_.history.pop_back();
      if (!single_.history.empty() && single_.history.back().mark == 1) single_.history.pop_back();
      single_.botThinking = false;
      syncSingleFromHistory();
      break;
    }
    case 'r': case 'R':
      restartSingleRound();
      break;
    case tui::KEY_ESC:
      screen_ = ScreenId::MainMenu;
      break;
    default:
      break;
  }
}

void App::drawSingle() {
  const int n = single_.board.size();
  const std::string right = std::string(bot::levelName(single_.level)) + "  \u00b7  " +
                            std::to_string(n) + "x" + std::to_string(n) + "  \u00b7  win " +
                            std::to_string(single_.board.winLen());
  ui::titleBar(scr_, "TICTACTOE TUI \u00b7 Single Player", right);

  int ox = 0, oy = 0;
  layoutBoard(n, 5, 3, ox, oy);
  const int bw = ui::boardWidth(n);

  // player strip
  const int sy = std::max(2, oy - 3);
  const std::string L = " " + ui::markGlyph(1) + "  You ";
  const std::string R = " " + ui::markGlyph(2) + "  Bot ";
  const std::string mid = "W " + std::to_string(single_.win) + " \u00b7 D " +
                          std::to_string(single_.draw) + " \u00b7 L " + std::to_string(single_.lose);
  const bool lActive = (!single_.over && single_.turn == 1);
  const bool rActive = (!single_.over && single_.turn == 2);
  auto pillStyle = [&](bool active, int mark) {
    return tui::Style(active ? theme::TEXT : theme::MUTED, active ? ui::markBg(mark) : theme::BG).B();
  };
  const int stripW = std::min(scr_.cols() - 2,
                              std::max(bw, tui::textWidth(L) + tui::textWidth(mid) + tui::textWidth(R) + 6));
  const int stripX = std::max(1, ox + (bw - stripW) / 2);
  scr_.put(stripX, sy, L, pillStyle(lActive, 1));
  scr_.put(stripX + stripW - tui::textWidth(R), sy, R, pillStyle(rActive, 2));
  scr_.textCentered(stripX, sy, stripW, mid, tui::Style(theme::MUTED, theme::BG));

  ui::BoardView v;
  v.curR = single_.curR;
  v.curC = single_.curC;
  v.lastR = single_.lastR;
  v.lastC = single_.lastC;
  v.line = single_.line;
  v.cursor = !single_.over && single_.turn == single_.human;
  ui::board(scr_, single_.board, ox, oy, v);

  // status
  const int statY = std::min(scr_.rows() - 2, oy + ui::boardHeight(n) + 1);
  std::string status;
  int sfg = theme::TEXT_SOFT;
  if (single_.over) {
    if (single_.winner == single_.human) {
      status = "\u2605  YOU WIN!  \u2605";
      sfg = theme::GOOD;
    } else if (single_.winner == 0) {
      status = "DRAW \u00b7 board full";
      sfg = theme::WARN;
    } else {
      status = "Bot wins \u00b7 try again";
      sfg = theme::BAD;
    }
  } else if (single_.botThinking) {
    status = "Bot thinking " + spin(frames_);
    sfg = theme::ACCENT2;
  } else {
    status = "Your turn \u00b7 select a cell and press Enter";
  }
  scr_.textCentered(0, statY, scr_.cols(), status, tui::Style(sfg, theme::BG).B());

  if (single_.over) {
    scr_.textCentered(0, statY + 1, scr_.cols(), "Enter / R to play again \u00b7 Esc for menu",
                      tui::Style(theme::MUTED, theme::BG));
  }

  ui::footer(scr_, {{"\u2190\u2191\u2193\u2192", "move"}, {"Enter", "place"}, {"U", "undo"},
                    {"R", "restart"}, {"Esc", "menu"}});
}

void App::layoutBoard(int n, int reserveTop, int reserveBottom, int& ox, int& oy) const {
  const int bw = ui::boardWidth(n);
  const int bh = ui::boardHeight(n);
  ox = (scr_.cols() - bw) / 2;
  if (ox < 4) ox = 4;
  const int avail = scr_.rows() - reserveTop - reserveBottom;
  oy = reserveTop + std::max(0, (avail - bh) / 2);
  if (oy < reserveTop) oy = reserveTop;
  if (oy + bh > scr_.rows() - reserveBottom) oy = scr_.rows() - reserveBottom - bh;
  if (oy < 5) oy = 5;
}

// ---------------------------------------------------------------------------
// ONLINE GAME SELECTOR
// ---------------------------------------------------------------------------
namespace {
struct OnlineGameOpt {
  const char* id;
  const char* label;
  const char* desc;
};
const OnlineGameOpt kOnlineGames[] = {
    {"tictactoe", "TicTacToe", "3 rounds (3x3, 4x4, 5x5) \u00b7 classic online match"},
    {"connect4", "Connect Four", "3 rounds (7x6) \u00b7 4-in-a-row drop duel"},
    {"gomoku", "Gomoku 9x9", "9x9 board \u00b7 first to 5-in-a-row wins"},
    {"othello", "Othello / Reversi", "8x8 board \u00b7 flip opponent discs, most discs wins"},
    {"battleship", "Battleship 8x8", "8x8 naval radar \u00b7 sink all 5 enemy ships (14 hits)"},
    {"2048", "2048 Duel", "90-second live race \u00b7 highest 2048 score wins"},
    {"back", "Back", "Return to main menu"},
};
const int kOnlineGameCount = static_cast<int>(sizeof(kOnlineGames) / sizeof(kOnlineGames[0]));
}  // namespace

void App::drawOnlineMenu() {
  ui::titleBar(scr_, "TICTACTOE TUI \u00b7 Play Online", net::displayHost(cfg_.host));

  const int step = (scr_.rows() >= 25) ? 2 : 1;
  const int W = std::max(44, std::min(scr_.cols() - 6, 62));
  const int H = 7 + kOnlineGameCount * step;
  const int x = centerX(W);
  const int y = std::max(2, (scr_.rows() - H) / 2);
  ui::panel(scr_, x, y, W, H, " SELECT ONLINE GAME ");

  scr_.textCentered(x + 1, y + 2, W - 2, "Choose a 1v1 encrypted online mode",
                    tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));

  for (int i = 0; i < kOnlineGameCount; ++i) {
    const bool sel = (i == onlineMenuSel_);
    const int ry = y + 4 + i * step;
    const int bg = sel ? theme::BG_SEL : theme::BG_PANEL;
    if (sel) scr_.fill(x + 2, ry, W - 4, 1, tui::Style(theme::TEXT, bg));
    scr_.put(x + 3, ry, sel ? "\u25b8" : " ", tui::Style(theme::ACCENT, bg).B());
    scr_.put(x + 5, ry, kOnlineGames[i].label,
             tui::Style(sel ? theme::TEXT : theme::TEXT_SOFT, bg).B());
  }

  scr_.textCentered(x + 1, y + H - 2, W - 2, kOnlineGames[onlineMenuSel_].desc,
                    tui::Style(theme::MUTED, theme::BG_PANEL));
  ui::footer(scr_, {{"\u2191\u2193", "select"}, {"Enter", "find match"}, {"Esc", "menu"}});
}

void App::keyOnlineMenu(int key) {
  if (key == tui::KEY_UP) onlineMenuSel_ = (onlineMenuSel_ + kOnlineGameCount - 1) % kOnlineGameCount;
  else if (key == tui::KEY_DOWN) onlineMenuSel_ = (onlineMenuSel_ + 1) % kOnlineGameCount;
  else if (key == tui::KEY_ESC) screen_ = ScreenId::MainMenu;
  else if (key == tui::KEY_ENTER) {
    if (onlineMenuSel_ == kOnlineGameCount - 1) {
      screen_ = ScreenId::MainMenu;
      return;
    }
    online_.game = kOnlineGames[onlineMenuSel_].id;
    onlineBeginConnect();
    screen_ = ScreenId::Online;
  }
}

// ---------------------------------------------------------------------------
// ONLINE
// ---------------------------------------------------------------------------
void App::onlineBeginConnect() {
  // reset state (net::Client is non-copyable, so reset fields manually)
  online_.net.close();
  online_.phase = OnlineState::Connecting;
  online_.oppNick.clear();
  online_.myMark = 1;
  online_.totalRounds = (online_.game == "tictactoe" || online_.game == "connect4") ? 3 : 1;
  online_.roundIdx = 0;
  online_.size = 3;
  online_.winLen = 3;
  online_.starter = 1;
  online_.turn = 1;
  online_.board.reset(3);
  std::memset(online_.c4, 0, sizeof(online_.c4));
  std::memset(online_.oth, 0, sizeof(online_.oth));
  std::memset(online_.bsOwn, 0, sizeof(online_.bsOwn));
  std::memset(online_.bsEnemy, 0, sizeof(online_.bsEnemy));
  online_.duel2048.reset();
  online_.duelStartMs = 0;
  online_.duelDurationSec = 90;
  online_.curR = online_.curC = 1;
  online_.lastR = online_.lastC = -1;
  online_.youScore = online_.oppScore = 0;
  online_.line.clear();
  online_.roundResult.clear();
  online_.roundOver = false;
  online_.status.clear();
  online_.err.clear();
  online_.matchResult = 0;
  online_.chat.clear();
  online_.chatActive = false;
  online_.chatInput.clear();
  online_.chatKex.reset();
  vichaos_secure_zeroize(online_.chatKey.data(), online_.chatKey.size());
  online_.chatE2EReady = false;
  online_.status = "Connecting to server...";
  online_.searchStart = nowMs();
  std::string err;
  if (!online_.net.connectTo(net::resolveHost(cfg_.host), cfg_.port, err)) {
    online_.phase = OnlineState::Failed;
    online_.err = err;
    return;
  }
  if (!online_.net.beginHandshake()) {
    online_.phase = OnlineState::Failed;
    online_.err = "Key exchange initialization failed.";
    online_.net.close();
    return;
  }
  online_.lastPing = nowMs();
}

void App::onlineLeave(bool forfeit) {
  if (online_.net.connected()) {
    if (forfeit && (online_.phase == OnlineState::Playing)) online_.net.sendLine("QUIT");
    else online_.net.sendLine("LEAVE");
  }
  online_.net.close();
  online_.phase = OnlineState::Idle;
}

void App::onlineTick() {
  if (online_.phase == OnlineState::Idle) return;
  for (const std::string& line : online_.net.readLines()) handleServerLine(line);
  if (online_.net.peerClosed() && online_.phase != OnlineState::Failed &&
      online_.phase != OnlineState::MatchOver && online_.phase != OnlineState::Idle) {
    online_.phase = OnlineState::Failed;
    online_.err = online_.net.authFailed() ? "Encryption authentication failed."
                                           : "Disconnected from server.";
  }
  if (online_.net.connected() && online_.net.encrypted() && nowMs() - online_.lastPing > 15000) {
    online_.net.sendLine("PING");
    online_.lastPing = nowMs();
  }
}

void App::handleServerLine(const std::string& line) {
  const std::vector<std::string> t = net::splitWs(line);
  if (t.empty()) return;
  const std::string& cmd = t[0];

  if (cmd == "__SECURE_READY__") {
    online_.net.sendLine("HELLO " + cfg_.nick);
    return;
  }
  if (cmd == "HELLO_OK") {
    if (online_.game == "tictactoe" || online_.game.empty()) online_.net.sendLine("FIND");
    else online_.net.sendLine("FIND " + online_.game);
    online_.phase = OnlineState::Searching;
    online_.status = "Searching for opponent...";
    online_.searchStart = nowMs();
    return;
  }
  if (cmd == "QUEUE_START") {
    online_.phase = OnlineState::Searching;
    online_.status = "Searching for opponent...";
    return;
  }
  if (cmd == "QUEUE_CANCELLED") {
    online_.phase = OnlineState::Idle;
    return;
  }
  if (cmd == "MATCH_FOUND") {
    online_.oppNick = t.size() > 1 ? t[1] : std::string("Opponent");
    online_.totalRounds = t.size() > 2 ? std::max(1, std::atoi(t[2].c_str())) : 3;
    online_.phase = OnlineState::Playing;
    online_.status = "Opponent found! Preparing board...";
    online_.youScore = 0;
    online_.oppScore = 0;
    online_.roundResult.clear();
    online_.roundOver = false;
    online_.chatE2EReady = false;
    vichaos_secure_zeroize(online_.chatKey.data(), online_.chatKey.size());
    if (online_.chatKex.generate()) {
      online_.net.sendLine("E2E_PUB " + online_.chatKex.publicKeyHex());
    }
    return;
  }
  if (cmd == "ROUND_BEGIN" && t.size() >= 8) {
    online_.roundIdx = std::atoi(t[1].c_str());
    online_.totalRounds = std::max(1, std::atoi(t[2].c_str()));
    const int size = clampInt(std::atoi(t[3].c_str()), 3, 9);
    online_.winLen = std::atoi(t[4].c_str());
    online_.myMark = std::atoi(t[5].c_str()) == 1 ? 1 : 2;
    online_.starter = std::atoi(t[6].c_str()) == 1 ? 1 : 2;
    online_.turn = std::atoi(t[7].c_str()) == 1 ? 1 : 2;
    online_.size = size;
    online_.board.reset(size);
    online_.curR = online_.curC = size / 2;
    online_.lastR = online_.lastC = -1;
    online_.line.clear();
    online_.roundOver = false;
    online_.roundResult.clear();
    online_.phase = OnlineState::Playing;
    online_.status = "Round " + std::to_string(online_.roundIdx) + " started";
    return;
  }
  if (cmd == "C4_BEGIN" && t.size() >= 8) {
    online_.game = "connect4";
    online_.roundIdx = std::atoi(t[1].c_str());
    online_.totalRounds = std::max(1, std::atoi(t[2].c_str()));
    online_.myMark = std::atoi(t[5].c_str()) == 1 ? 1 : 2;
    online_.starter = std::atoi(t[6].c_str()) == 1 ? 1 : 2;
    online_.turn = std::atoi(t[7].c_str()) == 1 ? 1 : 2;
    std::memset(online_.c4, 0, sizeof(online_.c4));
    online_.curR = 0;
    online_.curC = 3;
    online_.lastR = online_.lastC = -1;
    online_.line.clear();
    online_.roundOver = false;
    online_.roundResult.clear();
    online_.phase = OnlineState::Playing;
    online_.status = "Round " + std::to_string(online_.roundIdx) + " started";
    return;
  }
  if (cmd == "OTH_BEGIN" && t.size() >= 3) {
    online_.game = "othello";
    online_.roundIdx = 1;
    online_.totalRounds = 1;
    online_.myMark = std::atoi(t[1].c_str()) == 1 ? 1 : 2;
    online_.turn = std::atoi(t[2].c_str()) == 1 ? 1 : 2;
    online_.curR = 3;
    online_.curC = 3;
    online_.roundOver = false;
    online_.phase = OnlineState::Playing;
    online_.status = "Othello match started";
    return;
  }
  if (cmd == "OTH_STATE" && t.size() >= 5 && t[1].size() == 64) {
    for (int r = 0; r < 8; ++r)
      for (int c = 0; c < 8; ++c)
        online_.oth[r][c] = t[1][static_cast<size_t>(r * 8 + c)] - '0';
    const int s1 = std::atoi(t[2].c_str());
    const int s2 = std::atoi(t[3].c_str());
    online_.youScore = (online_.myMark == 1) ? s1 : s2;
    online_.oppScore = (online_.myMark == 1) ? s2 : s1;
    online_.turn = std::atoi(t[4].c_str());
    return;
  }
  if (cmd == "BS_BEGIN" && t.size() >= 4 && t[3].size() == 64) {
    online_.game = "battleship";
    online_.roundIdx = 1;
    online_.totalRounds = 1;
    online_.myMark = std::atoi(t[1].c_str()) == 1 ? 1 : 2;
    online_.turn = std::atoi(t[2].c_str()) == 1 ? 1 : 2;
    std::memset(online_.bsEnemy, 0, sizeof(online_.bsEnemy));
    for (int r = 0; r < 8; ++r)
      for (int c = 0; c < 8; ++c)
        online_.bsOwn[r][c] = (t[3][static_cast<size_t>(r * 8 + c)] == '1') ? 1 : 0;
    online_.curR = 3;
    online_.curC = 3;
    online_.roundOver = false;
    online_.phase = OnlineState::Playing;
    online_.status = "Fire at enemy radar! (14 ship cells)";
    return;
  }
  if (cmd == "BS_SHOT" && t.size() >= 8) {
    const int shooter = std::atoi(t[1].c_str());
    const int r = std::atoi(t[2].c_str());
    const int c = std::atoi(t[3].c_str());
    const bool hit = (t[4] == "HIT");
    online_.youScore = std::atoi(t[5].c_str());
    online_.oppScore = std::atoi(t[6].c_str());
    online_.turn = std::atoi(t[7].c_str());
    if (r >= 0 && r < 8 && c >= 0 && c < 8) {
      if (shooter == online_.myMark) {
        online_.bsEnemy[r][c] = hit ? 2 : 1;
        online_.status = hit ? "DIRECT HIT!" : "Splash (miss)";
      } else {
        online_.bsOwn[r][c] = hit ? 2 : 3;
        online_.status = hit ? "Enemy hit your ship!" : "Enemy missed!";
      }
    }
    return;
  }
  if (cmd == "DUEL_BEGIN" && t.size() >= 2) {
    online_.game = "2048";
    online_.roundIdx = 1;
    online_.totalRounds = 1;
    online_.duelDurationSec = std::max(10, std::atoi(t[1].c_str()));
    online_.duelStartMs = nowMs();
    online_.duel2048.reset();
    online_.youScore = 0;
    online_.oppScore = 0;
    online_.roundOver = false;
    online_.phase = OnlineState::Playing;
    online_.status = "Race for highest 2048 score!";
    return;
  }
  if (cmd == "OPP_SCORE" && t.size() >= 2) {
    online_.oppScore = std::atoi(t[1].c_str());
    return;
  }
  if (cmd == "MOVE" && t.size() >= 4) {
    const int r = std::atoi(t[1].c_str());
    const int c = std::atoi(t[2].c_str());
    const int mark = std::atoi(t[3].c_str());
    if (online_.game == "connect4") {
      if (r >= 0 && r < 6 && c >= 0 && c < 7) {
        online_.c4[r][c] = mark;
        online_.lastR = r;
        online_.lastC = c;
        online_.turn = (mark == 1) ? 2 : 1;
      }
    } else if (online_.board.place(r, c, mark)) {
      online_.lastR = r;
      online_.lastC = c;
      online_.turn = (mark == 1) ? 2 : 1;
    }
    return;
  }
  if (cmd == "ROUND_END" && t.size() >= 4) {
    online_.roundResult = t[1];
    online_.youScore = std::atoi(t[2].c_str());
    online_.oppScore = std::atoi(t[3].c_str());
    online_.line.clear();
    if (t.size() >= 5) {
      const int cells = std::atoi(t[4].c_str());
      for (int i = 0; i < cells; ++i) {
        const size_t idx = 5 + static_cast<size_t>(i) * 2;
        if (idx + 1 >= t.size()) break;
        online_.line.emplace_back(std::atoi(t[idx].c_str()), std::atoi(t[idx + 1].c_str()));
      }
    }
    online_.roundOver = true;
    online_.status = "Round finished";
    return;
  }
  if (cmd == "MATCH_END" && t.size() >= 4) {
    const std::string res = t[1];
    online_.youScore = std::atoi(t[2].c_str());
    online_.oppScore = std::atoi(t[3].c_str());
    online_.matchResult = (res == "WIN") ? 1 : (res == "LOSE" ? -1 : 0);
    online_.chatActive = false;
    online_.phase = OnlineState::MatchOver;
    applyWinStats(online_.matchResult);
    return;
  }
  if (cmd == "OPP_LEFT") {
    online_.status = "Opponent left the match.";
    return;
  }
  if (cmd == "E2E_PUB" && t.size() >= 2) {
    if (online_.chatKex.valid() && online_.chatKex.derivePeerKey(t[1], online_.chatKey)) {
      online_.chatE2EReady = true;
      online_.chatKex.reset();
    }
    return;
  }
  if (cmd == "E2E_CHAT" && t.size() >= 3) {
    if (!online_.chatE2EReady) return;
    std::string msg;
    if (sec::decryptWithKey(online_.chatKey, "chat", t[2], msg) && !msg.empty()) {
      online_.chat.push_back({t[1], msg, false});
      while (online_.chat.size() > 50) online_.chat.pop_front();
    }
    return;
  }
  if (cmd == "CHAT" && t.size() >= 3) {
    const std::string& sender = t[1];
    size_t pos = line.find("CHAT");
    pos = (pos == std::string::npos) ? line.size() : pos + 4;
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
    pos = line.find(sender, pos);
    if (pos != std::string::npos) pos += sender.size();
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
    const std::string msg = (pos < line.size()) ? line.substr(pos) : std::string();
    if (!msg.empty()) {
      online_.chat.push_back({sender, msg, sender != online_.oppNick});
      while (online_.chat.size() > 50) online_.chat.pop_front();
    }
    return;
  }
  if (cmd == "ERR") {
    std::string msg;
    for (size_t i = 1; i < t.size(); ++i) {
      if (i > 1) msg += ' ';
      msg += t[i];
    }
    if (online_.phase == OnlineState::Searching || online_.phase == OnlineState::Connecting) {
      online_.phase = OnlineState::Failed;
      online_.err = msg;
    } else {
      online_.status = "Server: " + msg;
    }
    return;
  }
  if (cmd == "BYE") {
    if (online_.phase != OnlineState::MatchOver) {
      online_.phase = OnlineState::Failed;
      online_.err = "Server closed the session.";
    }
    return;
  }
  // ignore PONG / other messages
}

bool App::myTurnOnline() const {
  return online_.phase == OnlineState::Playing && !online_.roundOver &&
         online_.turn == online_.myMark && online_.myMark != 0;
}

void App::onlineSendMove(int r, int c) {
  if (!myTurnOnline()) return;
  if (!online_.board.isFree(r, c)) return;
  online_.net.sendLine("MOVE " + std::to_string(r) + " " + std::to_string(c));
}

void App::onlineSendChat(const std::string& text) {
  if (online_.phase != OnlineState::Playing || !online_.net.connected()) return;
  size_t s = 0;
  while (s < text.size() && text[s] == ' ') ++s;
  size_t e = text.size();
  while (e > s && text[e - 1] == ' ') --e;
  if (e <= s) return;
  const std::string clean = text.substr(s, e - s);
  if (online_.chatE2EReady) {
    std::string hex;
    if (sec::encryptWithKey(online_.chatKey, "chat", clean, hex)) {
      online_.net.sendLine("E2E_CHAT " + hex);
      online_.chat.push_back({cfg_.nick, clean, true});
      while (online_.chat.size() > 50) online_.chat.pop_front();
      return;
    }
  }
  online_.net.sendLine("CHAT " + clean);
}

void App::applyWinStats(int result) {
  if (result > 0) cfg_.win++;
  else if (result < 0) cfg_.lose++;
  else cfg_.draw++;
  saveConfig(cfg_);
}

void App::keyOnline(int key) {
  if (online_.phase == OnlineState::Failed) {
    if (key == tui::KEY_ESC || key == tui::KEY_ENTER) {
      online_.net.close();
      online_.phase = OnlineState::Idle;
      screen_ = ScreenId::MainMenu;
    }
    return;
  }
  if (online_.phase == OnlineState::MatchOver) {
    if (key == tui::KEY_ESC || key == tui::KEY_ENTER) {
      online_.net.close();
      online_.phase = OnlineState::Idle;
      screen_ = ScreenId::MainMenu;
    }
    return;
  }
  if (online_.phase == OnlineState::Connecting || online_.phase == OnlineState::Searching) {
    if (key == tui::KEY_ESC) {
      onlineLeave(false);
      screen_ = ScreenId::MainMenu;
    }
    return;
  }
  // Playing
  if (online_.chatActive) {
    if (key == tui::KEY_ESC) {
      online_.chatActive = false;
      online_.chatInput.clear();
      return;
    }
    if (key == tui::KEY_ENTER) {
      if (!online_.chatInput.empty()) onlineSendChat(online_.chatInput);
      online_.chatInput.clear();
      online_.chatActive = false;
      return;
    }
    if (key == tui::KEY_BACKSPACE) {
      if (!online_.chatInput.empty()) {
        size_t cut = online_.chatInput.size() - 1;
        while (cut > 0 && (static_cast<unsigned char>(online_.chatInput[cut]) & 0xC0) == 0x80) --cut;
        online_.chatInput.erase(cut);
      }
      return;
    }
    if (key >= 32 && key < 127 && online_.chatInput.size() < 100) {
      online_.chatInput += static_cast<char>(key);
      return;
    }
    if (key >= 0x80 && key <= 0x10FFFF && online_.chatInput.size() < 100) {
      const int cp = key;
      if (cp < 0x800) {
        online_.chatInput += static_cast<char>(0xC0 | (cp >> 6));
        online_.chatInput += static_cast<char>(0x80 | (cp & 0x3F));
      } else {
        online_.chatInput += static_cast<char>(0xE0 | (cp >> 12));
        online_.chatInput += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        online_.chatInput += static_cast<char>(0x80 | (cp & 0x3F));
      }
      return;
    }
    return;
  }

  if (key == 't' || key == 'T' || key == '/') {
    online_.chatActive = true;
    return;
  }
  if (key == tui::KEY_ESC) {
    onlineLeave(true);
    screen_ = ScreenId::MainMenu;
    return;
  }
  if (online_.game == "2048") {
    const int prevScore = online_.duel2048.score();
    const bool prevOver = online_.duel2048.isOver();
    if (key == tui::KEY_LEFT || key == tui::KEY_RIGHT || key == tui::KEY_UP || key == tui::KEY_DOWN ||
        key == 'w' || key == 'W' || key == 'a' || key == 'A' ||
        key == 's' || key == 'S' || key == 'd' || key == 'D') {
      online_.duel2048.handleKey(key);
      online_.youScore = online_.duel2048.score();
      if (online_.youScore != prevScore || online_.duel2048.isOver() != prevOver) {
        online_.net.sendLine("SCORE " + std::to_string(online_.youScore) + " " +
                             (online_.duel2048.isOver() ? "1" : "0"));
      }
    }
    return;
  }
  if (online_.game == "connect4") {
    if (key == tui::KEY_LEFT || key == 'a' || key == 'A') online_.curC = (online_.curC + 6) % 7;
    else if (key == tui::KEY_RIGHT || key == 'd' || key == 'D') online_.curC = (online_.curC + 1) % 7;
    else if ((key == tui::KEY_ENTER || key == ' ' || key == tui::KEY_DOWN) && myTurnOnline()) {
      online_.net.sendLine("MOVE 0 " + std::to_string(online_.curC));
    }
    return;
  }
  if (online_.game == "othello" || online_.game == "battleship") {
    switch (key) {
      case tui::KEY_UP: case 'w': case 'W': online_.curR = (online_.curR + 7) % 8; break;
      case tui::KEY_DOWN: case 's': case 'S': online_.curR = (online_.curR + 1) % 8; break;
      case tui::KEY_LEFT: case 'a': case 'A': online_.curC = (online_.curC + 7) % 8; break;
      case tui::KEY_RIGHT: case 'd': case 'D': online_.curC = (online_.curC + 1) % 8; break;
      case tui::KEY_ENTER: case ' ':
        if (myTurnOnline()) {
          online_.net.sendLine("MOVE " + std::to_string(online_.curR) + " " +
                               std::to_string(online_.curC));
        }
        break;
      default: break;
    }
    return;
  }

  const int n = online_.board.size();
  switch (key) {
    case tui::KEY_UP: case 'w': case 'W':
      online_.curR = (online_.curR + n - 1) % n;
      break;
    case tui::KEY_DOWN: case 's': case 'S':
      online_.curR = (online_.curR + 1) % n;
      break;
    case tui::KEY_LEFT: case 'a': case 'A':
      online_.curC = (online_.curC + n - 1) % n;
      break;
    case tui::KEY_RIGHT: case 'd': case 'D':
      online_.curC = (online_.curC + 1) % n;
      break;
    case tui::KEY_ENTER: case ' ':
      onlineSendMove(online_.curR, online_.curC);
      break;
    default:
      break;
  }
}

void App::drawOnlineChat(int x, int y, int w, int h) {
  if (w < 18 || h < 6) return;
  ui::panel(scr_, x, y, w, h, online_.chatE2EReady ? " CHAT \u00b7 E2E " : " CHAT ");

  const int innerW = w - 4;
  const int msgRows = h - 4;

  struct Line {
    std::string prefix;
    std::string body;
    bool self = false;
  };
  std::vector<Line> lines;
  for (const auto& m : online_.chat) {
    const std::string tag = m.sender + ": ";
    const int tagW = tui::textWidth(tag);
    std::string rem = m.text;
    bool first = true;
    while (!rem.empty() || first) {
      const int avail = first ? std::max(4, innerW - tagW) : innerW;
      size_t take = rem.size();
      if (static_cast<int>(take) > avail) {
        take = static_cast<size_t>(avail);
        // avoid splitting UTF-8 continuation bytes
        while (take > 0 && (static_cast<unsigned char>(rem[take]) & 0xC0) == 0x80) --take;
        if (take == 0) take = std::min<size_t>(rem.size(), static_cast<size_t>(avail));
      }
      lines.push_back({first ? tag : "", rem.substr(0, take), m.self});
      rem.erase(0, take);
      first = false;
    }
  }

  if (lines.empty()) {
    scr_.textCentered(x + 2, y + 1 + msgRows / 2, innerW, "Press T to chat",
                      tui::Style(theme::FAINT, theme::BG_PANEL).I());
  } else {
    const int total = static_cast<int>(lines.size());
    const int start = std::max(0, total - msgRows);
    for (int i = start; i < total; ++i) {
      const int ry = y + 1 + (i - start);
      const auto& ln = lines[static_cast<size_t>(i)];
      int cx = x + 2;
      if (!ln.prefix.empty()) {
        const int pcol = ln.self ? theme::ACCENT : theme::ACCENT2;
        scr_.put(cx, ry, ln.prefix, tui::Style(pcol, theme::BG_PANEL).B());
        cx += tui::textWidth(ln.prefix);
      }
      scr_.put(cx, ry, ln.body, tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));
    }
  }

  // Divider and input box
  const int divY = y + h - 3;
  scr_.hline(x + 1, divY, w - 2, tui::Style(theme::FAINT, theme::BG_PANEL));
  const int inY = y + h - 2;
  if (online_.chatActive) {
    scr_.fill(x + 2, inY, innerW, 1, tui::Style(theme::TEXT, theme::BG_SEL));
    std::string shown = online_.chatInput;
    const int maxText = std::max(1, innerW - 3);
    if (static_cast<int>(shown.size()) > maxText) {
      size_t cut = shown.size() - static_cast<size_t>(maxText);
      while (cut < shown.size() && (static_cast<unsigned char>(shown[cut]) & 0xC0) == 0x80) ++cut;
      shown = shown.substr(cut);
    }
    scr_.put(x + 2, inY, "> " + shown + "\u2588", tui::Style(theme::GOLD, theme::BG_SEL).B());
  } else {
    const std::string hint = (innerW >= 22) ? "[T] type a message..." : "[T] chat...";
    scr_.put(x + 2, inY, hint, tui::Style(theme::MUTED, theme::BG_PANEL));
  }
}

void App::drawOnline() {
  const std::string hostLabel = net::displayHost(cfg_.host);
  std::string gameTitle = "TicTacToe";
  if (online_.game == "connect4") gameTitle = "Connect Four";
  else if (online_.game == "gomoku") gameTitle = "Gomoku 9x9";
  else if (online_.game == "othello") gameTitle = "Othello 8x8";
  else if (online_.game == "battleship") gameTitle = "Battleship 8x8";
  else if (online_.game == "2048") gameTitle = "2048 Duel";

  std::string right = gameTitle;
  if (online_.phase == OnlineState::Playing) {
    if (online_.game == "2048" && online_.duelStartMs > 0) {
      const int elapsed = static_cast<int>((nowMs() - online_.duelStartMs) / 1000);
      const int rem = std::max(0, online_.duelDurationSec - elapsed);
      right = gameTitle + "  \u00b7  " + std::to_string(rem) + "s";
    } else if (online_.game == "battleship") {
      int ownAlive = 0;
      for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c)
          if (online_.bsOwn[r][c] == 1) ++ownAlive;
      right = gameTitle + "  \u00b7  Fleet " + std::to_string(ownAlive) + "/14";
    } else if (online_.roundIdx > 0 && online_.totalRounds > 1) {
      right = "Round " + std::to_string(online_.roundIdx) + "/" +
              std::to_string(online_.totalRounds) + "  \u00b7  " + gameTitle;
    }
  }
  ui::titleBar(scr_, "TICTACTOE TUI \u00b7 Online", right);

  if (online_.phase == OnlineState::Connecting || online_.phase == OnlineState::Searching ||
      online_.phase == OnlineState::Failed) {
    const int W = std::max(44, std::min(scr_.cols() - 6, 56));
    const int H = 11;
    const int x = centerX(W);
    const int y = std::max(2, (scr_.rows() - H) / 2);
    ui::panel(scr_, x, y, W, H, online_.phase == OnlineState::Failed ? " FAILED " : " MATCHMAKING ");

    if (online_.phase == OnlineState::Failed) {
      scr_.textCentered(x + 1, y + 3, W - 2, "Unable to connect / session ended",
                        tui::Style(theme::BAD, theme::BG_PANEL).B());
      scr_.textCentered(x + 1, y + 5, W - 2, online_.err, tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));
      scr_.textCentered(x + 1, y + 6, W - 2,
                        hostLabel + ":" + std::to_string(cfg_.port),
                        tui::Style(theme::MUTED, theme::BG_PANEL));
      ui::footer(scr_, {{"Esc", "back"}});
      return;
    }

    const std::string dots(static_cast<size_t>((frames_ / 6) % 4), '.');
    const std::string head =
        online_.phase == OnlineState::Connecting ? "Connecting to server" : "Searching (" + gameTitle + ")";
    scr_.textCentered(x + 1, y + 3, W - 2, spin(frames_) + "  " + head + dots,
                      tui::Style(theme::ACCENT, theme::BG_PANEL).B());
    scr_.textCentered(x + 1, y + 5, W - 2,
                      hostLabel + ":" + std::to_string(cfg_.port) + "  \u00b7  " + cfg_.nick,
                      tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));
    scr_.textCentered(x + 1, y + 6, W - 2, "elapsed: " + secsSince(online_.searchStart),
                      tui::Style(theme::MUTED, theme::BG_PANEL));
    scr_.textCentered(x + 1, y + 8, W - 2, "X25519 + ViChaos v3 E2E encrypted match",
                      tui::Style(theme::FAINT, theme::BG_PANEL));
    ui::footer(scr_, {{"Esc", "cancel"}});
    return;
  }

  // Playing / MatchOver: compute board bounding box for active game mode
  int bw = 13, bh = 7;
  if (online_.game == "connect4") {
    bw = 7 * 4 + 1;
    bh = 6 * 2 + 1;
  } else if (online_.game == "othello" || online_.game == "battleship") {
    bw = 8 * 3 + 2;
    bh = 8 * 2 + 1;
  } else if (online_.game == "2048") {
    bw = 4 * 7 + 2;
    bh = 4 * 2 + 5;
  } else {
    bw = ui::boardWidth(online_.board.size());
    bh = ui::boardHeight(online_.board.size());
  }

  const bool sideChat = (scr_.cols() >= 76 && scr_.cols() >= bw + 40);
  const int chatW = sideChat ? std::min(34, std::max(26, scr_.cols() - bw - 18)) : 0;
  const int leftW = sideChat ? (scr_.cols() - chatW - 3) : scr_.cols();
  const bool stackedChat = (!sideChat && scr_.rows() >= bh + 14);

  int ox = 0, oy = 0;
  if (stackedChat) {
    ox = std::max(2, (scr_.cols() - bw) / 2);
    oy = 4;
  } else {
    ox = std::max(2, (leftW - bw) / 2);
    const int avail = scr_.rows() - 5 - (sideChat ? 3 : 4);
    oy = std::max(4, 4 + std::max(0, (avail - bh) / 2));
    if (oy + bh > scr_.rows() - 3) oy = std::max(3, scr_.rows() - 3 - bh);
  }

  const int sy = std::max(2, oy - 2);
  const int youMark = online_.myMark;
  const int oppMark = youMark == 1 ? 2 : 1;
  const std::string L = " " + ui::markGlyph(youMark) + "  You ";
  std::string oppShort = online_.oppNick;
  if (tui::textWidth(oppShort) > 12) oppShort = oppShort.substr(0, 12);
  const std::string R = " " + ui::markGlyph(oppMark) + "  " + oppShort + " ";

  const bool lActive = (online_.game == "2048") ? (online_.phase == OnlineState::Playing) : myTurnOnline();
  const bool rActive = (online_.game == "2048")
                           ? (online_.phase == OnlineState::Playing)
                           : (online_.phase == OnlineState::Playing && !online_.roundOver && !lActive);
  auto pillStyle = [&](bool active, int mark) {
    return tui::Style(active ? theme::TEXT : theme::MUTED, active ? ui::markBg(mark) : theme::BG).B();
  };
  const int maxStripW = std::max(bw, leftW - 2);
  const int stripW = std::min(maxStripW, std::max(bw, tui::textWidth(L) + tui::textWidth(R) + 11));
  const int stripX = std::max(1, ox + (bw - stripW) / 2);
  scr_.put(stripX, sy, L, pillStyle(lActive, youMark));
  scr_.put(stripX + stripW - tui::textWidth(R), sy, R, pillStyle(rActive, oppMark));

  const std::string mid = std::to_string(online_.youScore) + " : " + std::to_string(online_.oppScore);
  scr_.textCentered(stripX, sy, stripW, mid, tui::Style(theme::GOLD, theme::BG).B());

  // Render active online game board
  if (online_.game == "connect4") {
    if (myTurnOnline() && !online_.chatActive) {
      scr_.put(ox + online_.curC * 4 + 2, oy - 1, "\u25bc", tui::Style(theme::GOLD, theme::BG).B());
    }
    auto inWin = [&](int r, int c) {
      for (const auto& p : online_.line)
        if (p.first == r && p.second == c) return true;
      return false;
    };
    const tui::Style bSt(theme::BORDER, theme::BG_PANEL);
    scr_.fill(ox, oy, bw, bh, tui::Style(theme::TEXT, theme::BG_PANEL));
    for (int r = 0; r <= 6; ++r)
      for (int c = 0; c < 7; ++c) scr_.hline(ox + c * 4 + 1, oy + r * 2, 3, bSt);
    for (int c = 0; c <= 7; ++c)
      for (int r = 0; r < 6; ++r) scr_.vline(ox + c * 4, oy + r * 2 + 1, 1, bSt);
    for (int r = 0; r <= 6; ++r)
      for (int c = 0; c <= 7; ++c) {
        std::string g = (r == 0) ? (c == 0 ? "\u250c" : (c == 7 ? "\u2510" : "\u252c"))
                        : (r == 6) ? (c == 0 ? "\u2514" : (c == 7 ? "\u2518" : "\u2534"))
                                   : (c == 0 ? "\u251c" : (c == 7 ? "\u2524" : "\u253c"));
        scr_.put(ox + c * 4, oy + r * 2, g, bSt);
      }
    for (int r = 0; r < 6; ++r) {
      for (int c = 0; c < 7; ++c) {
        const int val = online_.c4[r][c];
        const bool win = inWin(r, c);
        const bool hi = (myTurnOnline() && !online_.chatActive && c == online_.curC && val == 0);
        int bg = win ? theme::BG_WIN : (hi ? theme::BG_SEL : theme::BG_PANEL);
        int fg = win ? theme::GOLD : (val == 1 ? theme::X_COLOR : (val == 2 ? theme::O_COLOR : theme::FAINT));
        tui::Style st(fg, bg);
        if (val != 0) st.bold = true;
        scr_.put(ox + c * 4 + 1, oy + r * 2 + 1, "   ", st);
        if (val != 0) scr_.put(ox + c * 4 + 2, oy + r * 2 + 1, "\u25cf", st);
      }
    }
  } else if (online_.game == "othello") {
    ui::panel(scr_, ox, oy, bw, bh);
    for (int r = 0; r < 8; ++r) {
      for (int c = 0; c < 8; ++c) {
        const int x = ox + 1 + c * 3;
        const int y = oy + 1 + r * 2;
        const int val = online_.oth[r][c];
        const bool cur = (myTurnOnline() && !online_.chatActive && r == online_.curR && c == online_.curC);
        int bg = cur ? theme::BG_FOCUS : theme::BG_PANEL;
        int fg = val == 1 ? theme::X_COLOR : (val == 2 ? theme::O_COLOR : (cur ? theme::ACCENT : theme::FAINT));
        tui::Style st(fg, bg);
        st.bold = (val != 0);
        const std::string sym = (val != 0) ? "\u25cf" : (cur ? "+" : "\u00b7");
        scr_.put(x, y, " " + sym + " ", st);
      }
    }
  } else if (online_.game == "battleship") {
    ui::panel(scr_, ox, oy, bw, bh, " ENEMY RADAR ");
    for (int r = 0; r < 8; ++r) {
      for (int c = 0; c < 8; ++c) {
        const int x = ox + 1 + c * 3;
        const int y = oy + 1 + r * 2;
        const int val = online_.bsEnemy[r][c];
        const bool cur = (myTurnOnline() && !online_.chatActive && r == online_.curR && c == online_.curC);
        int bg = cur ? theme::BG_FOCUS : (val == 2 ? theme::BG_BAD : theme::BG_PANEL);
        int fg = val == 2 ? theme::GOLD : (val == 1 ? theme::MUTED : (cur ? theme::ACCENT : 24));
        tui::Style st(fg, bg);
        st.bold = (val == 2 || cur);
        const std::string sym = (val == 2) ? "X" : (val == 1 ? "\u00b7" : "~");
        scr_.put(x, y, " " + sym + " ", st);
      }
    }
  } else if (online_.game == "2048") {
    ui::panel(scr_, ox, oy, bw, bh, " 2048 DUEL ");
    for (int r = 0; r < 4; ++r) {
      for (int c = 0; c < 4; ++c) {
        const int val = online_.duel2048.cellAt(r, c);
        int fg = theme::FAINT, bg = theme::BG_SEL;
        if (val == 2) { fg = 255; bg = 239; }
        else if (val == 4) { fg = 255; bg = 241; }
        else if (val == 8) { fg = 232; bg = 215; }
        else if (val == 16) { fg = 232; bg = 209; }
        else if (val == 32) { fg = 255; bg = 203; }
        else if (val == 64) { fg = 255; bg = 196; }
        else if (val == 128) { fg = 232; bg = 221; }
        else if (val == 256) { fg = 232; bg = 220; }
        else if (val >= 512) { fg = 232; bg = 48; }
        tui::Style st(fg, bg);
        st.bold = (val != 0);
        const int tx = ox + 2 + c * 7;
        const int ty = oy + 1 + r * 3;
        scr_.fill(tx, ty, 6, 2, st);
        scr_.put(tx, ty, padCenter(val == 0 ? "\u00b7" : std::to_string(val), 6), st);
      }
    }
  } else {
    ui::BoardView v;
    v.curR = online_.curR;
    v.curC = online_.curC;
    v.lastR = online_.lastR;
    v.lastC = online_.lastC;
    v.line = online_.line;
    v.cursor = myTurnOnline() && !online_.chatActive;
    ui::board(scr_, online_.board, ox, oy, v);
  }

  const int statY = std::min(scr_.rows() - 2, oy + bh + 1);
  std::string status;
  int sfg = theme::TEXT_SOFT;
  if (online_.phase == OnlineState::MatchOver) {
    status = "Match finished";
    sfg = theme::MUTED;
  } else if (online_.game == "2048") {
    status = online_.duel2048.isOver() ? "Board locked \u00b7 waiting for timer" : "Slide tiles fast! " + spin(frames_);
    sfg = theme::ACCENT;
  } else if (online_.roundOver) {
    if (online_.roundResult == "WIN") {
      status = "\u2605  ROUND WON (+3 pts)  \u2605";
      sfg = theme::GOOD;
    } else if (online_.roundResult == "DRAW") {
      status = "Round drawn (+1 pt)";
      sfg = theme::WARN;
    } else {
      status = "Round lost \u00b7 keep going!";
      sfg = theme::BAD;
    }
  } else if (myTurnOnline()) {
    status = "Your turn \u00b7 " + spin(frames_);
    sfg = theme::ACCENT;
  } else {
    status = "Waiting for opponent " + spin(frames_);
    sfg = theme::ACCENT2;
  }
  scr_.textCentered(0, statY, leftW, status, tui::Style(sfg, theme::BG).B());
  if (!online_.status.empty() && statY + 1 < scr_.rows() - 1)
    scr_.textCentered(0, statY + 1, leftW, online_.status,
                      tui::Style(theme::MUTED, theme::BG));

  // In-game chat panel (side-by-side on wide screens, stacked below board on portrait/Android)
  if (sideChat) {
    const int chatX = scr_.cols() - chatW - 2;
    const int chatY = 2;
    const int chatH = std::max(8, scr_.rows() - 4);
    drawOnlineChat(chatX, chatY, chatW, chatH);
  } else if (stackedChat) {
    const int stackW = std::max(36, std::min(scr_.cols() - 4, 62));
    const int stackX = centerX(stackW);
    const int stackY = statY + (online_.status.empty() ? 2 : 3);
    const int stackH = (scr_.rows() - 1) - stackY;
    if (stackH >= 6) {
      drawOnlineChat(stackX, stackY, stackW, stackH);
    }
  } else if (online_.chatActive) {
    const int barY = scr_.rows() - 2;
    scr_.fill(0, barY, scr_.cols(), 1, tui::Style(theme::TEXT, theme::BG_SEL));
    std::string shown = online_.chatInput;
    const int maxText = std::max(1, scr_.cols() - 10);
    if (static_cast<int>(shown.size()) > maxText) {
      size_t cut = shown.size() - static_cast<size_t>(maxText);
      while (cut < shown.size() && (static_cast<unsigned char>(shown[cut]) & 0xC0) == 0x80) ++cut;
      shown = shown.substr(cut);
    }
    scr_.put(2, barY, "Chat> " + shown + "\u2588",
             tui::Style(theme::GOLD, theme::BG_SEL).B());
  } else if (!online_.chat.empty()) {
    const int barY = scr_.rows() - 2;
    const auto& last = online_.chat.back();
    scr_.put(2, barY, last.sender + ": " + last.text, tui::Style(theme::TEXT_SOFT, theme::BG));
  }

  // Match result panel
  if (online_.phase == OnlineState::MatchOver) {
    const int W = std::max(40, std::min(scr_.cols() - 8, 50));
    const int H = 11;
    const int x = centerX(W);
    const int y = std::max(2, (scr_.rows() - H) / 2);
    scr_.fill(x, y, W, H, tui::Style(theme::TEXT, theme::BG));
    ui::panel(scr_, x, y, W, H, " MATCH RESULT ");
    const std::string title = online_.matchResult > 0 ? "YOU WIN!"
                              : online_.matchResult < 0 ? "YOU LOSE" : "MATCH DRAW";
    const int color = online_.matchResult > 0 ? theme::GOOD
                      : online_.matchResult < 0 ? theme::BAD : theme::WARN;
    scr_.textCentered(x + 1, y + 3, W - 2, title, tui::Style(color, theme::BG_PANEL).B());
    scr_.textCentered(x + 1, y + 5, W - 2,
                      "Final score: " + std::to_string(online_.youScore) + " - " +
                          std::to_string(online_.oppScore),
                      tui::Style(theme::TEXT, theme::BG_PANEL).B());
    scr_.textCentered(x + 1, y + 6, W - 2, "vs " + online_.oppNick,
                      tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));
    scr_.textCentered(x + 1, y + 8, W - 2, "[Enter] return to menu",
                      tui::Style(theme::MUTED, theme::BG_PANEL));
    ui::footer(scr_, {{"Enter", "menu"}});
    return;
  }

  if (online_.chatActive) {
    ui::footer(scr_, {{"Enter", "send"}, {"Esc", "cancel"}});
  } else {
    ui::footer(scr_, {{"\u2190\u2191\u2193\u2192", "move"}, {"Enter", "place"},
                      {"T", "chat"}, {"Esc", "leave"}});
  }
}

// ---------------------------------------------------------------------------
// PUBLIC CHAT (E2E Sender Keys, zero server storage)
// ---------------------------------------------------------------------------
void App::pubChatLeave() {
  if (pubChat_.net.connected()) {
    if (pubChat_.net.encrypted()) pubChat_.net.sendLine("PUB_LEAVE");
    pubChat_.net.close();
  }
  pubChat_.kex.reset();
  vichaos_secure_zeroize(pubChat_.mySenderKey.data(), pubChat_.mySenderKey.size());
  for (auto& kv : pubChat_.peers) {
    vichaos_secure_zeroize(kv.second.senderKey.data(), kv.second.senderKey.size());
  }
  pubChat_.peers.clear();
  pubChat_.messages.clear();
  pubChat_.input.clear();
  pubChat_.err.clear();
  pubChat_.onlineCount = 1;
  pubChat_.joined = false;
  pubChat_.phase = PublicChatState::Idle;
}

void App::pubChatBeginConnect() {
  pubChatLeave();
  pubChat_.phase = PublicChatState::Connecting;
  pubChat_.connectStart = nowMs();

  if (!pubChat_.kex.generate() ||
      !sec::randomBytes(pubChat_.mySenderKey.data(), pubChat_.mySenderKey.size())) {
    pubChat_.phase = PublicChatState::Failed;
    pubChat_.err = "Failed to initialize E2E encryption keys.";
    return;
  }

  std::string err;
  if (!pubChat_.net.connectTo(net::resolveHost(cfg_.host), cfg_.port, err)) {
    pubChat_.phase = PublicChatState::Failed;
    pubChat_.err = err;
    return;
  }
  if (!pubChat_.net.beginHandshake()) {
    pubChat_.phase = PublicChatState::Failed;
    pubChat_.err = "Key exchange initialization failed.";
    pubChat_.net.close();
    return;
  }
  pubChat_.lastPing = nowMs();
}

void App::pubChatTick() {
  if (pubChat_.phase == PublicChatState::Idle) return;
  for (const std::string& line : pubChat_.net.readLines()) pubChatHandleLine(line);
  if (pubChat_.net.peerClosed() && pubChat_.phase != PublicChatState::Failed &&
      pubChat_.phase != PublicChatState::Idle) {
    pubChat_.phase = PublicChatState::Failed;
    pubChat_.err = pubChat_.net.authFailed() ? "Encryption authentication failed."
                                             : "Disconnected from server.";
  }
  if (pubChat_.net.connected() && pubChat_.net.encrypted() && nowMs() - pubChat_.lastPing > 15000) {
    pubChat_.net.sendLine("PING");
    pubChat_.lastPing = nowMs();
  }
}

void App::pubChatHandleLine(const std::string& line) {
  const auto t = net::splitWs(line);
  if (t.empty()) return;
  const std::string& cmd = t[0];

  if (cmd == "__SECURE_READY__") {
    pubChat_.net.sendLine("HELLO " + cfg_.nick);
    return;
  }
  if (cmd == "HELLO_OK") {
    pubChat_.net.sendLine("PUB_JOIN " + pubChat_.kex.publicKeyHex());
    return;
  }
  if (cmd == "PUB_JOINED" && t.size() >= 2) {
    pubChat_.onlineCount = std::max(1, std::atoi(t[1].c_str()));
    pubChat_.joined = true;
    pubChat_.phase = PublicChatState::Active;
    pubChat_.messages.push_back(
        {"", "Connected (X25519 + ViChaos v3 E2E · zero server storage)", false, true});
    return;
  }
  if (cmd == "PUB_PEER" && t.size() >= 4) {
    const long id = std::atol(t[1].c_str());
    const std::string& nick = t[2];
    const std::string& pubHex = t[3];
    const bool isNew = (pubChat_.peers.find(id) == pubChat_.peers.end());
    auto& peer = pubChat_.peers[id];
    peer.nick = nick;
    peer.pubHex = pubHex;

    // Derive pairwise X25519 key and deliver our ephemeral Sender Key to this peer
    std::array<uint8_t, sec::kKeyLen> pairKey{};
    if (pubChat_.kex.derivePeerKey(pubHex, pairKey)) {
      const std::string keyHex =
          sec::toHex(pubChat_.mySenderKey.data(), pubChat_.mySenderKey.size());
      std::string encKeyHex;
      if (sec::encryptWithKey(pairKey, "pub-key", keyHex, encKeyHex)) {
        pubChat_.net.sendLine("PUB_KEY " + std::to_string(id) + " " + encKeyHex);
      }
      vichaos_secure_zeroize(pairKey.data(), pairKey.size());
    }
    pubChat_.onlineCount = static_cast<int>(pubChat_.peers.size()) + 1;
    if (isNew && pubChat_.joined) {
      pubChat_.messages.push_back({"", nick + " joined the chat", false, true});
      while (pubChat_.messages.size() > 80) pubChat_.messages.pop_front();
    }
    return;
  }
  if (cmd == "PUB_KEY" && t.size() >= 3) {
    const long id = std::atol(t[1].c_str());
    auto it = pubChat_.peers.find(id);
    if (it == pubChat_.peers.end()) return;
    std::array<uint8_t, sec::kKeyLen> pairKey{};
    if (pubChat_.kex.derivePeerKey(it->second.pubHex, pairKey)) {
      std::string keyHex;
      std::vector<uint8_t> raw;
      if (sec::decryptWithKey(pairKey, "pub-key", t[2], keyHex) &&
          sec::fromHex(keyHex, raw) && raw.size() == sec::kKeyLen) {
        std::memcpy(it->second.senderKey.data(), raw.data(), sec::kKeyLen);
        it->second.hasKey = true;
      }
      if (!raw.empty()) vichaos_secure_zeroize(raw.data(), raw.size());
      vichaos_secure_zeroize(pairKey.data(), pairKey.size());
    }
    return;
  }
  if (cmd == "PUB_MSG" && t.size() >= 4) {
    const long id = std::atol(t[1].c_str());
    const std::string& nick = t[2];
    auto it = pubChat_.peers.find(id);
    if (it == pubChat_.peers.end() || !it->second.hasKey) return;
    std::string plain;
    if (sec::decryptWithKey(it->second.senderKey, "pub-msg", t[3], plain) && !plain.empty()) {
      pubChat_.messages.push_back({nick, plain, false, false});
      while (pubChat_.messages.size() > 80) pubChat_.messages.pop_front();
    }
    return;
  }
  if (cmd == "PUB_LEFT" && t.size() >= 3) {
    const long id = std::atol(t[1].c_str());
    const std::string& nick = t[2];
    auto it = pubChat_.peers.find(id);
    if (it != pubChat_.peers.end()) {
      vichaos_secure_zeroize(it->second.senderKey.data(), it->second.senderKey.size());
      pubChat_.peers.erase(it);
    }
    pubChat_.onlineCount = static_cast<int>(pubChat_.peers.size()) + 1;
    pubChat_.messages.push_back({"", nick + " left the chat", false, true});
    while (pubChat_.messages.size() > 80) pubChat_.messages.pop_front();
    return;
  }
  if (cmd == "ERR") {
    std::string msg;
    for (size_t i = 1; i < t.size(); ++i) {
      if (i > 1) msg += ' ';
      msg += t[i];
    }
    if (pubChat_.phase == PublicChatState::Connecting) {
      pubChat_.phase = PublicChatState::Failed;
      pubChat_.err = msg;
    } else {
      pubChat_.messages.push_back({"", "Server: " + msg, false, true});
    }
  }
}

void App::pubChatSend(const std::string& text) {
  if (pubChat_.phase != PublicChatState::Active || !pubChat_.net.connected()) return;
  size_t s = 0;
  while (s < text.size() && text[s] == ' ') ++s;
  size_t e = text.size();
  while (e > s && text[e - 1] == ' ') --e;
  if (e <= s) return;
  const std::string clean = text.substr(s, e - s);

  std::string cipherHex;
  if (sec::encryptWithKey(pubChat_.mySenderKey, "pub-msg", clean, cipherHex)) {
    pubChat_.net.sendLine("PUB_MSG " + cipherHex);
    pubChat_.messages.push_back({cfg_.nick, clean, true, false});
    while (pubChat_.messages.size() > 80) pubChat_.messages.pop_front();
  }
}

void App::keyPublicChat(int key) {
  if (pubChat_.phase == PublicChatState::Failed) {
    if (key == tui::KEY_ESC || key == tui::KEY_ENTER) {
      pubChatLeave();
      screen_ = ScreenId::MainMenu;
    }
    return;
  }
  if (key == tui::KEY_ESC) {
    pubChatLeave();
    screen_ = ScreenId::MainMenu;
    return;
  }
  if (pubChat_.phase != PublicChatState::Active) return;

  if (key == tui::KEY_ENTER) {
    if (!pubChat_.input.empty()) pubChatSend(pubChat_.input);
    pubChat_.input.clear();
    return;
  }
  if (key == tui::KEY_BACKSPACE) {
    if (!pubChat_.input.empty()) {
      size_t cut = pubChat_.input.size() - 1;
      while (cut > 0 && (static_cast<unsigned char>(pubChat_.input[cut]) & 0xC0) == 0x80) --cut;
      pubChat_.input.erase(cut);
    }
    return;
  }
  if (key >= 32 && key < 127 && pubChat_.input.size() < 120) {
    pubChat_.input += static_cast<char>(key);
    return;
  }
  if (key >= 0x80 && key <= 0x10FFFF && pubChat_.input.size() < 120) {
    const int cp = key;
    if (cp < 0x800) {
      pubChat_.input += static_cast<char>(0xC0 | (cp >> 6));
      pubChat_.input += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      pubChat_.input += static_cast<char>(0xE0 | (cp >> 12));
      pubChat_.input += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      pubChat_.input += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
}

void App::drawPublicChat() {
  const std::string hostLabel = net::displayHost(cfg_.host);
  const std::string right =
      pubChat_.phase == PublicChatState::Active
          ? "E2E \u00b7 " + std::to_string(pubChat_.onlineCount) + " online \u00b7 ephemeral"
          : "public chat";
  ui::titleBar(scr_, "TICTACTOE TUI \u00b7 Public Chat", right);

  if (pubChat_.phase == PublicChatState::Connecting || pubChat_.phase == PublicChatState::Failed) {
    const int W = std::max(44, std::min(scr_.cols() - 6, 56));
    const int H = 10;
    const int x = centerX(W);
    const int y = std::max(2, (scr_.rows() - H) / 2);
    ui::panel(scr_, x, y, W, H,
              pubChat_.phase == PublicChatState::Failed ? " FAILED " : " PUBLIC CHAT ");
    if (pubChat_.phase == PublicChatState::Failed) {
      scr_.textCentered(x + 1, y + 3, W - 2, "Unable to connect / session ended",
                        tui::Style(theme::BAD, theme::BG_PANEL).B());
      scr_.textCentered(x + 1, y + 5, W - 2, pubChat_.err,
                        tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));
      scr_.textCentered(x + 1, y + 6, W - 2, hostLabel + ":" + std::to_string(cfg_.port),
                        tui::Style(theme::MUTED, theme::BG_PANEL));
      ui::footer(scr_, {{"Esc", "back"}});
      return;
    }
    const std::string dots(static_cast<size_t>((frames_ / 6) % 4), '.');
    scr_.textCentered(x + 1, y + 3, W - 2, spin(frames_) + "  Establishing E2E channel" + dots,
                      tui::Style(theme::ACCENT, theme::BG_PANEL).B());
    scr_.textCentered(x + 1, y + 5, W - 2,
                      hostLabel + ":" + std::to_string(cfg_.port) + "  \u00b7  " + cfg_.nick,
                      tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));
    scr_.textCentered(x + 1, y + 7, W - 2, "Messages are encrypted and never stored on server",
                      tui::Style(theme::FAINT, theme::BG_PANEL));
    ui::footer(scr_, {{"Esc", "cancel"}});
    return;
  }

  const int W = std::max(44, std::min(scr_.cols() - 4, 78));
  const int H = std::max(10, scr_.rows() - 4);
  const int x = centerX(W);
  const int y = 2;
  ui::panel(scr_, x, y, W, H, " PUBLIC CHAT \u00b7 E2E ");

  const int innerW = W - 4;
  const int msgRows = H - 4;

  struct Line {
    std::string prefix;
    std::string body;
    bool self = false;
    bool system = false;
  };
  std::vector<Line> lines;
  for (const auto& m : pubChat_.messages) {
    if (m.system) {
      lines.push_back({"", "\u00b7 " + m.text, false, true});
      continue;
    }
    const std::string tag = m.sender + ": ";
    const int tagW = tui::textWidth(tag);
    std::string rem = m.text;
    bool first = true;
    while (!rem.empty() || first) {
      const int avail = first ? std::max(6, innerW - tagW) : innerW;
      size_t take = rem.size();
      if (static_cast<int>(take) > avail) {
        take = static_cast<size_t>(avail);
        while (take > 0 && (static_cast<unsigned char>(rem[take]) & 0xC0) == 0x80) --take;
        if (take == 0) take = std::min<size_t>(rem.size(), static_cast<size_t>(avail));
      }
      lines.push_back({first ? tag : "", rem.substr(0, take), m.self, false});
      rem.erase(0, take);
      first = false;
    }
  }

  const int total = static_cast<int>(lines.size());
  const int start = std::max(0, total - msgRows);
  for (int i = start; i < total; ++i) {
    const int ry = y + 1 + (i - start);
    const auto& ln = lines[static_cast<size_t>(i)];
    if (ln.system) {
      scr_.put(x + 2, ry, ln.body, tui::Style(theme::MUTED, theme::BG_PANEL).I());
      continue;
    }
    int cx = x + 2;
    if (!ln.prefix.empty()) {
      const int pcol = ln.self ? theme::ACCENT : theme::ACCENT2;
      scr_.put(cx, ry, ln.prefix, tui::Style(pcol, theme::BG_PANEL).B());
      cx += tui::textWidth(ln.prefix);
    }
    scr_.put(cx, ry, ln.body, tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));
  }

  // Input line
  scr_.hline(x + 1, y + H - 3, W - 2, tui::Style(theme::FAINT, theme::BG_PANEL));
  const int inY = y + H - 2;
  scr_.fill(x + 2, inY, innerW, 1, tui::Style(theme::TEXT, theme::BG_SEL));
  std::string shown = pubChat_.input;
  const int maxText = std::max(1, innerW - 3);
  if (static_cast<int>(shown.size()) > maxText) {
    size_t cut = shown.size() - static_cast<size_t>(maxText);
    while (cut < shown.size() && (static_cast<unsigned char>(shown[cut]) & 0xC0) == 0x80) ++cut;
    shown = shown.substr(cut);
  }
  scr_.put(x + 2, inY, "> " + shown + "\u2588", tui::Style(theme::GOLD, theme::BG_SEL).B());

  ui::footer(scr_, {{"Enter", "send"}, {"Esc", "leave"}, {"Ctrl-C", "quit"}});
}

// ---------------------------------------------------------------------------
// MORE GAMES
// ---------------------------------------------------------------------------
namespace {
const MenuItem kMoreGames[] = {
    {"Connect Four", "7x6 strategy drop \u00b7 player vs bot"},
    {"2048", "4x4 sliding tile puzzle \u00b7 reach 2048"},
    {"Snake", "Classic real-time arcade \u00b7 eat & grow"},
    {"Minesweeper", "9x9 minefield \u00b7 10 mines \u00b7 safe first move"},
    {"Back", "Return to main menu"},
};
const int kMoreGamesCount = static_cast<int>(sizeof(kMoreGames) / sizeof(kMoreGames[0]));
}  // namespace

void App::drawMoreGames() {
  ui::titleBar(scr_, "TICTACTOE TUI \u00b7 More Games", "arcade & puzzles");

  const int W = std::max(44, std::min(scr_.cols() - 6, 58));
  const int H = 17;
  const int x = centerX(W);
  const int y = std::max(2, (scr_.rows() - H) / 2);
  ui::panel(scr_, x, y, W, H, " MORE GAMES ");

  scr_.textCentered(x + 1, y + 2, W - 2, "Select a built-in terminal game",
                    tui::Style(theme::TEXT_SOFT, theme::BG_PANEL));

  for (int i = 0; i < kMoreGamesCount; ++i) {
    const bool sel = (i == moreSel_);
    const int ry = y + 4 + i * 2;
    const int bg = sel ? theme::BG_SEL : theme::BG_PANEL;
    if (sel) scr_.fill(x + 2, ry, W - 4, 1, tui::Style(theme::TEXT, bg));
    scr_.put(x + 3, ry, sel ? "\u25b8" : " ", tui::Style(theme::ACCENT, bg).B());
    scr_.put(x + 5, ry, kMoreGames[i].label,
             tui::Style(sel ? theme::TEXT : theme::TEXT_SOFT, bg).B());
  }

  scr_.textCentered(x + 1, y + H - 2, W - 2, kMoreGames[moreSel_].desc,
                    tui::Style(theme::MUTED, theme::BG_PANEL));
  ui::footer(scr_, {{"\u2191\u2193", "select"}, {"Enter", "play"}, {"Esc", "menu"}});
}

void App::keyMoreGames(int key) {
  if (key == tui::KEY_UP) moreSel_ = (moreSel_ + kMoreGamesCount - 1) % kMoreGamesCount;
  else if (key == tui::KEY_DOWN) moreSel_ = (moreSel_ + 1) % kMoreGamesCount;
  else if (key == tui::KEY_ESC) screen_ = ScreenId::MainMenu;
  else if (key == tui::KEY_ENTER) {
    if (moreSel_ == 4) {
      screen_ = ScreenId::MainMenu;
      return;
    }
    activeMini_ = static_cast<mini::GameId>(moreSel_);
    switch (activeMini_) {
      case mini::GameId::Connect4: c4_.reset(); break;
      case mini::GameId::Game2048: g2048_.reset(); break;
      case mini::GameId::Snake: snake_.reset(nowMs()); break;
      case mini::GameId::Minesweeper: mines_.reset(); break;
      default: break;
    }
    screen_ = ScreenId::MiniGame;
  }
}

void App::drawMiniGame() {
  switch (activeMini_) {
    case mini::GameId::Connect4: c4_.draw(scr_, frames_); break;
    case mini::GameId::Game2048: g2048_.draw(scr_); break;
    case mini::GameId::Snake: snake_.draw(scr_); break;
    case mini::GameId::Minesweeper: mines_.draw(scr_); break;
    default: break;
  }
}

void App::keyMiniGame(int key) {
  if (key == tui::KEY_ESC) {
    screen_ = ScreenId::MoreGames;
    return;
  }
  switch (activeMini_) {
    case mini::GameId::Connect4: c4_.handleKey(key, nowMs()); break;
    case mini::GameId::Game2048: g2048_.handleKey(key); break;
    case mini::GameId::Snake: snake_.handleKey(key, nowMs()); break;
    case mini::GameId::Minesweeper: mines_.handleKey(key); break;
    default: break;
  }
}

// ---------------------------------------------------------------------------
// HELP
// ---------------------------------------------------------------------------
namespace {
const char* kHelp[] = {
    "OBJECTIVE",
    "  Form a straight line of your marks horizontally, vertically, or",
    "  diagonally. Line length: 3x3 = 3 marks, 4x4 = 4, 5x5..8x8 = 4 marks.",
    "",
    "SINGLE PLAYER MODE",
    "  Easy        random moves, frequent blunders",
    "  Medium      takes obvious wins/blocks, otherwise random",
    "  Hard        threat heuristics + 2-ply lookahead",
    "  Impossible  alpha-beta minimax, practically unbeatable",
    "",
    "ONLINE MODE",
    "  Select \"Play Online\" to find an opponent on the server.",
    "  One match = 3 rounds with varying board sizes: 3x3, 4x4, 5x5.",
    "  Scoring: win 3 pts, draw 1 pt, loss 0 pts. Highest total wins.",
    "  Disconnecting or leaving mid-round counts as a forfeit.",
    "  First player alternates each round for fairness.",
    "",
    "CONTROLS",
    "  Arrows / WASD   move cursor",
    "  Enter / Space   place mark",
    "  U               undo (single player)",
    "  R               restart round (single player)",
    "  T / /           in-game chat (online)",
    "  Esc             back / cancel",
    "  Ctrl-C          quit game",
    "",
    "TIPS",
    "  The Impossible bot is tough to beat, though draws are possible on 3x3.",
    "  On larger boards, control the center and create double threats.",
};
const int kHelpCount = static_cast<int>(sizeof(kHelp) / sizeof(kHelp[0]));
}  // namespace

void App::drawHelp() {
  ui::titleBar(scr_, "TICTACTOE TUI \u00b7 How to Play", "help");
  const int W = std::max(44, std::min(scr_.cols() - 6, 76));
  const int H = scr_.rows() - 4;
  const int x = centerX(W);
  const int y = 2;
  ui::panel(scr_, x, y, W, H);
  const int visible = H - 3;
  const int maxScroll = std::max(0, kHelpCount - visible);
  helpScroll_ = clampInt(helpScroll_, 0, maxScroll);
  for (int i = 0; i < visible; ++i) {
    const int idx = helpScroll_ + i;
    if (idx >= kHelpCount) break;
    const std::string line = kHelp[idx];
    const bool isHead = !line.empty() && line[0] != ' ';
    tui::Style st = isHead ? tui::Style(theme::ACCENT, theme::BG_PANEL).B()
                           : tui::Style(theme::TEXT_SOFT, theme::BG_PANEL);
    scr_.put(x + 3, y + 2 + i, line, st);
  }
  ui::footer(scr_, {{"\u2191\u2193", "scroll"}, {"Esc", "back"}});
}

void App::keyHelp(int key) {
  if (key == tui::KEY_UP) helpScroll_ = std::max(0, helpScroll_ - 1);
  else if (key == tui::KEY_DOWN) helpScroll_ = helpScroll_ + 1;
  else if (key == tui::KEY_PGUP) helpScroll_ = std::max(0, helpScroll_ - 8);
  else if (key == tui::KEY_PGDN) helpScroll_ += 8;
  else if (key == tui::KEY_ESC || key == tui::KEY_ENTER) screen_ = ScreenId::MainMenu;
}

// ---------------------------------------------------------------------------
// SETTINGS
// ---------------------------------------------------------------------------
void App::drawSettings() {
  ui::titleBar(scr_, "TICTACTOE TUI \u00b7 Settings", "configuration");
  const int W = std::max(44, std::min(scr_.cols() - 6, 60));
  const int H = 16;
  const int x = centerX(W);
  const int y = std::max(2, (scr_.rows() - H) / 2);
  ui::panel(scr_, x, y, W, H, " SETTINGS ");

  struct Row {
    std::string label;
    std::string value;
  };
  std::vector<Row> rows = {
      {"Nickname", cfg_.nick},
      {"Server", net::displayHost(cfg_.host)},
      {"Port", std::to_string(cfg_.port)},
      {"Stats", "W " + std::to_string(cfg_.win) + " / D " + std::to_string(cfg_.draw) +
                    " / L " + std::to_string(cfg_.lose)},
      {"Back", ""},
  };

  for (size_t i = 0; i < rows.size(); ++i) {
    const int ry = y + 3 + static_cast<int>(i) * 2;
    const bool sel = (static_cast<int>(i) == settingSel_);
    const int bg = sel ? theme::BG_SEL : theme::BG_PANEL;
    if (sel) scr_.fill(x + 2, ry, W - 4, 1, tui::Style(theme::TEXT, bg));
    scr_.put(x + 3, ry, sel ? "\u25b8" : " ", tui::Style(theme::ACCENT, bg).B());
    scr_.put(x + 5, ry, rows[i].label, tui::Style(sel ? theme::TEXT : theme::TEXT_SOFT, bg));
    std::string val = rows[i].value;
    if (editField_ == static_cast<int>(i)) {
      val = editBuf_ + "\u2588";
      scr_.put(x + 24, ry, val, tui::Style(theme::GOLD, bg).B());
    } else if (!val.empty()) {
      scr_.put(x + 24, ry, val, tui::Style(theme::TEXT_SOFT, bg));
    }
  }

  scr_.textCentered(x + 1, y + H - 2, W - 2,
                    editField_ >= 0 ? "Enter save \u00b7 Esc cancel"
                                    : "Enter edit \u00b7 \u2191\u2193 select \u00b7 Esc back",
                    tui::Style(theme::MUTED, theme::BG_PANEL));
  ui::footer(scr_, {{"Enter", "edit/save"}, {"Esc", "back"}});
}

void App::keySettings(int key) {
  const int rowCount = 5;

  if (editField_ >= 0) {
    if (key == tui::KEY_ENTER) {
      if (editField_ == 0) {
        if (!editBuf_.empty()) cfg_.nick = editBuf_;
      } else if (editField_ == 1) {
        cfg_.host = editBuf_.empty() ? "public" : editBuf_;
      } else if (editField_ == 2) {
        cfg_.port = clampInt(std::atoi(editBuf_.c_str()), 1, 65535);
      }
      editField_ = -1;
      saveConfig(cfg_);
      return;
    }
    if (key == tui::KEY_ESC) {
      editField_ = -1;
      return;
    }
    if (key == tui::KEY_BACKSPACE) {
      if (!editBuf_.empty()) {
        // delete 1 UTF-8 character
        size_t cut = editBuf_.size() - 1;
        while (cut > 0 && (static_cast<unsigned char>(editBuf_[cut]) & 0xC0) == 0x80) --cut;
        editBuf_.erase(cut);
      }
      return;
    }
    if (key >= 32 && key < 127 && editBuf_.size() < 40) {
      editBuf_ += static_cast<char>(key);
      return;
    }
    if (key >= 0x80 && key <= 0x10FFFF && editBuf_.size() < 40) {
      // UTF-8 encode
      const int cp = key;
      if (cp < 0x800) {
        editBuf_ += static_cast<char>(0xC0 | (cp >> 6));
        editBuf_ += static_cast<char>(0x80 | (cp & 0x3F));
      } else {
        editBuf_ += static_cast<char>(0xE0 | (cp >> 12));
        editBuf_ += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        editBuf_ += static_cast<char>(0x80 | (cp & 0x3F));
      }
      return;
    }
    return;
  }

  if (key == tui::KEY_UP) settingSel_ = (settingSel_ + rowCount - 1) % rowCount;
  else if (key == tui::KEY_DOWN) settingSel_ = (settingSel_ + 1) % rowCount;
  else if (key == tui::KEY_ESC) {
    saveConfig(cfg_);
    screen_ = ScreenId::MainMenu;
    return;
  } else if (key == tui::KEY_ENTER) {
    if (settingSel_ == 4) {
      saveConfig(cfg_);
      screen_ = ScreenId::MainMenu;
      return;
    }
    if (settingSel_ == 3) {
      cfg_.win = cfg_.lose = cfg_.draw = 0;
      saveConfig(cfg_);
      return;
    }
    editField_ = settingSel_;
    editBuf_ = (settingSel_ == 0)
                   ? cfg_.nick
                   : (settingSel_ == 1 ? (net::isPublicHostAlias(cfg_.host) ? "" : cfg_.host)
                                       : std::to_string(cfg_.port));
  }
}
