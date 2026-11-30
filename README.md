# TicTacToe TUI

A lightweight, zero-dependency Tic-Tac-Toe game for the terminal written in C++17. It includes a custom ANSI/termios TUI client with a 4-level AI opponent and an authoritative TCP matchmaking server supporting multi-round online play.

## Previews

| Main Menu | Match Setup |
| :---: | :---: |
| ![Main Menu](assets/main-menu.png) | ![Match Setup](assets/match-setup.png) |

| Single Player (5x5 vs Hard Bot) | Online Match (Multi-Round TCP) |
| :---: | :---: |
| ![Single Player](assets/single-player.png) | ![Online Match](assets/online-match.png) |

## Features

- **Zero External Dependencies**: Built purely with standard C++17 and POSIX APIs (`termios`, sockets, `poll`, `pthread`). No `ncurses` or third-party libraries required.
- **Custom Flicker-Free TUI Engine**: Alternate screen buffer, 256-color palette, per-row diff rendering, synchronized terminal output (`DEC 2026`), UTF-8 glyph width handling, and automatic terminal resize detection (`SIGWINCH`).
- **Single Player Mode**:
  - Configurable board dimensions from `3x3` up to `8x8`.
  - Four AI difficulty levels ranging from casual random play to alpha-beta negamax search.
  - Move undo (`U`), quick round restart (`R`), and persistent win/draw/loss statistics.
- **Online Multiplayer Mode**:
  - Built-in authoritative TCP server (`tictactoe-server`) with FIFO matchmaking queue.
  - Connects to the built-in Public Server by default (address stored obfuscated in binary; can be overridden to any custom server in Settings).
  - 3-round match format across escalating board sizes (`3x3`, `4x4`, `5x5`) with alternating first-move turns.
  - Real-time in-game chat panel (`T` or `/`) during online matches.
  - Server-side move validation, automatic round transitions, keep-alive pings, and disconnect/forfeit handling.
- **Persistent Configuration**: Saves nickname, server host/port, last board settings, and lifetime statistics to `~/.config/tictactoe_tui/config.txt`.

## Requirements

- Linux / POSIX-compatible operating system
- `g++` (or any C++17-capable compiler)
- `make`
- POSIX threads (`-pthread`)
- Interactive terminal with 256-color support (minimum size: `46 columns x 16 rows`)

## Building

Build both client and server binaries from the repository root:

```bash
make
```

This produces:

- `bin/tictactoe` — TUI game client
- `bin/tictactoe-server` — TCP matchmaking server

### Makefile Targets

| Target | Description |
| :--- | :--- |
| `make` / `make all` | Build both `bin/tictactoe` and `bin/tictactoe-server` |
| `make client` | Build only the TUI client |
| `make server` | Build only the TCP server |
| `make run-client` | Build and launch the client |
| `make run-server` | Build and launch the server on default port `7070` |
| `make check` | Build both binaries and verify output |
| `make clean` | Remove `build/` and `bin/` directories |
| `make help` | Print Makefile usage summary |

Compiler flags can be overridden on the command line (e.g., `make CXX=clang++ OPT=-O3`).

## Usage

### Running the Client

```bash
./bin/tictactoe
```

Or via Make:

```bash
make run-client
```

### Running the Server

```bash
./bin/tictactoe-server [options]
```

Or via Make:

```bash
make run-server
```

#### Server CLI Options

| Option | Default | Description |
| :--- | :--- | :--- |
| `-p`, `--port N` | `7070` | TCP listening port (`1` to `65535`) |
| `-b`, `--bind ADDR` | `0.0.0.0` | IPv4 bind address |
| `-v`, `--verbose` | enabled | Enable verbose connection and room logs |
| `-q`, `--quiet` | disabled | Disable verbose logging |
| `-h`, `--help` | — | Display usage information and exit |

Example starting the server bound to localhost on port `8080`:

```bash
./bin/tictactoe-server --bind 127.0.0.1 --port 8080
```

To connect the client to your local server, open **Settings** from the Main Menu and update **Server** (`127.0.0.1`) and **Port** (`8080`).

## Game Rules

### Win Conditions

Form a contiguous straight line of your mark (`X` or `O`) horizontally, vertically, or diagonally:

| Board Size | Required Line Length |
| :--- | :--- |
| `3x3` | 3 in a row |
| `4x4` | 4 in a row |
| `5x5` to `8x8` | 4 in a row |

### Bot Difficulty Levels

| Level | Strategy |
| :--- | :--- |
| **Easy** | Takes immediate wins, 25% chance to block immediate losses, otherwise plays randomly. |
| **Medium** | Takes immediate wins and blocks immediate losses; favors center or adjacent cells randomly. |
| **Hard** | Uses threat-pattern board evaluation with 1-ply opponent reply lookahead (`2-ply` total). |
| **Impossible** | Uses alpha-beta negamax search with candidate move ordering, node budget, and time limit (`depth 8` on `3x3`, `6` on `4x4`, `5` on `5x5`, `4` on `6x6+`). |

### Online Match Format & Scoring

- Each online match consists of **3 rounds** with board sizes `3x3`, `4x4`, and `5x5`.
- The starting player alternates every round for fairness.
- Points awarded per round:
  - **Win**: `3` points
  - **Draw**: `1` point
  - **Loss**: `0` points
- After each round finishes, the server automatically starts the next round after a short transition pause (~2.6 seconds).
- Disconnecting or leaving mid-match forfeits all remaining rounds (including the active round) to the opponent.

## Controls

| Screen | Key | Action |
| :--- | :--- | :--- |
| **Main Menu** | `Up` / `Down` | Navigate menu items |
| | `Enter` | Open selected screen |
| | `Esc` / `Q` / `Ctrl-C` | Quit game |
| **Match Setup** | `Up` / `Down` / `Tab` | Switch between Difficulty, Board Size, and Start |
| | `Left` / `Right` / `H` / `L` | Change selected value |
| | `Enter` | Start match |
| | `Esc` | Return to Main Menu |
| **Gameplay** | `Arrow Keys` / `W A S D` | Move board cursor |
| | `Enter` / `Space` | Place mark on selected cell |
| | `U` | Undo last turn (Single Player only) |
| | `R` | Restart round (Single Player only) |
| | `T` / `/` | Open in-game chat input (Online mode) |
| | `Esc` | Return to Main Menu (or cancel chat input) |
| **How to Play** | `Up` / `Down` / `PgUp` / `PgDn` | Scroll help text |
| | `Esc` / `Enter` | Return to Main Menu |
| **Settings** | `Up` / `Down` | Select field |
| | `Enter` | Edit field / save edit / reset stats (on Stats row) |
| | `Esc` | Cancel edit / return to Main Menu |
| **Global** | `Ctrl-C` | Exit immediately |

## Configuration

Client settings are stored in plain `key=value` format at:

```text
~/.config/tictactoe_tui/config.txt
```

Example:

```ini
nick=Player
host=public
port=7070
mode=2
size=3
win=5
lose=1
draw=2
```

| Key | Description |
| :--- | :--- |
| `nick` | Player display name (sanitized to ASCII, max 16 chars on server) |
| `host` | Server hostname or IP (`public` or empty uses the built-in public server) |
| `port` | Online server TCP port (`1`-`65535`) |
| `mode` | Last selected bot difficulty (`0`=Easy, `1`=Medium, `2`=Hard, `3`=Impossible) |
| `size` | Last selected single-player board size (`3`-`8`) |
| `win`, `lose`, `draw` | Cumulative match statistics |

## Network Protocol

Communication between client and server uses a newline-delimited (`\n`) ASCII text protocol over TCP.

### Client to Server

| Command | Description |
| :--- | :--- |
| `HELLO <nick>` | Register session nickname. Server responds with `HELLO_OK <id>`. |
| `PING` | Keep-alive check. Server responds with `PONG`. |
| `FIND` | Enter the matchmaking queue. |
| `CANCEL` | Leave the matchmaking queue. Server responds with `QUEUE_CANCELLED`. |
| `MOVE <r> <c>` | Submit a move at 0-indexed row `r` and column `c`. |
| `CHAT <message>` | Send an in-game chat message (max 120 printable chars) to the active room. |
| `LEAVE` | Leave queue or active match cleanly. Server responds with `BYE`. |
| `QUIT` | Forfeit active match (if any) and close session. Server responds with `BYE`. |

### Server to Client

| Message | Description |
| :--- | :--- |
| `HELLO_OK <session_id>` | Session handshake accepted. |
| `PONG` | Reply to `PING`. |
| `QUEUE_CANCELLED` | Confirmation that player left the matchmaking queue. |
| `MATCH_FOUND <opp_nick> <total_rounds>` | Match created with opponent. |
| `ROUND_BEGIN <round> <total> <size> <win_len> <your_mark> <starter> <turn>` | Round initialized (`mark`: `1`=X, `2`=O). |
| `MOVE <r> <c> <mark>` | Authoritative move broadcast to both players. |
| `CHAT <sender> <message>` | In-game chat message broadcast to both players in the room. |
| `ROUND_END <WIN\|LOSE\|DRAW> <your_score> <opp_score> [count r1 c1 ...]` | Round result, updated scores, and optional winning line coordinates. |
| `MATCH_END <WIN\|LOSE\|DRAW> <your_score> <opp_score>` | Final match outcome and scores. |
| `OPP_LEFT` | Notification that the opponent disconnected or quit. |
| `ERR <message>` | Error response (e.g., `ERR not your turn`, `ERR invalid move`). |
| `BYE` | Session closing confirmation. |

## Project Structure

```text
tictactoe_tui/
├── Makefile                  # Root build configuration for client and server
├── assets/                   # Terminal preview screenshots
│   ├── main-menu.png
│   ├── match-setup.png
│   ├── single-player.png
│   └── online-match.png
├── client/
│   └── src/
│       ├── main.cpp          # Client entry point
│       ├── app.h / app.cpp   # Application state machine, screens, config I/O
│       ├── game.h / game.cpp # N x N board logic and 4-level AI bot
│       ├── net.h / net.cpp   # Non-blocking TCP line client
│       ├── tui.h / tui.cpp   # ANSI/termios framebuffer TUI engine
│       ├── ui.h / ui.cpp     # High-level UI widgets (board, panels, bars)
│       └── theme.h           # 256-color palette definitions
├── server/
│   └── src/
│       ├── main.cpp          # Server entry point and CLI argument parser
│       ├── server.h / .cpp   # TCP server, session threads, matchmaking, rooms
│       └── game.h / game.cpp # Authoritative server-side board validation
└── tests/
    └── protocol_test.sh      # End-to-end bash protocol test suite
```

## Testing

An end-to-end protocol test suite is provided in `tests/protocol_test.sh`. It uses Bash's built-in `/dev/tcp` sockets (no `nc` or Python required) to verify:

1. Basic session handshake (`HELLO`, `PING`, `QUIT`)
2. Two-player matchmaking (`FIND`, `MATCH_FOUND`)
3. Round 1 initialization (`ROUND_BEGIN`)
4. Authoritative move validation (out-of-turn and out-of-bounds rejection)
5. Complete round gameplay, move broadcasting, and scoring (`ROUND_END`)
6. Automatic transition to Round 2 (`4x4` board)
7. Clean match exit (`QUIT`, `BYE`)

Run the test suite after building:

```bash
make
bash tests/protocol_test.sh
```

Optionally pass a custom port as the first argument:

```bash
bash tests/protocol_test.sh 9200
```
