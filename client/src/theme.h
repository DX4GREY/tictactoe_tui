// theme.h — 256-color palette for the TUI.
#pragma once

namespace theme {

// Backgrounds
constexpr int BG        = 234;  // dark blue-black
constexpr int BG_PANEL  = 236;
constexpr int BG_SEL    = 237;
constexpr int BG_FOCUS  = 24;   // dark blue (cursor cell)
constexpr int BG_WIN    = 58;   // dark green (winning line)
constexpr int BG_BAD    = 52;   // dark red

// Borders & text
constexpr int BORDER    = 240;
constexpr int BORDER_HI = 45;   // bright cyan
constexpr int TEXT      = 252;
constexpr int TEXT_SOFT = 246;
constexpr int MUTED     = 243;
constexpr int FAINT     = 239;

// Accents
constexpr int ACCENT    = 51;   // cyan
constexpr int ACCENT2   = 213;  // pink
constexpr int GOOD      = 48;   // green
constexpr int WARN      = 220;  // yellow
constexpr int BAD       = 203;  // red
constexpr int GOLD      = 214;

// Marks
constexpr int X_COLOR   = 209;  // orange
constexpr int O_COLOR   = 45;   // blue-cyan

}  // namespace theme
