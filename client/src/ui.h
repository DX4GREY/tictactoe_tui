// ui.h — high-level widgets shared across screens.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "game.h"
#include "tui.h"

namespace ui {

using Hint = std::pair<std::string, std::string>;  // {key, description}

struct BoardView {
  int curR = 0;
  int curC = 0;
  int lastR = -1;
  int lastC = -1;
  std::vector<std::pair<int, int>> line;
  bool cursor = true;
};

void titleBar(tui::Screen& s, const std::string& title, const std::string& right);
void footer(tui::Screen& s, const std::vector<Hint>& hints);
void panel(tui::Screen& s, int x, int y, int w, int h, const std::string& title = "");

int boardWidth(int n);
int boardHeight(int n);
void board(tui::Screen& s, const Board& b, int ox, int oy, const BoardView& v);

std::string markGlyph(int mark);
int markColor(int mark);
int markBg(int mark);
std::string markName(int mark);

void pill(tui::Screen& s, int x, int y, const std::string& text, int fg, int bg);

}  // namespace ui
