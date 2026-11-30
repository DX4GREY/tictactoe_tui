# TicTacToe TUI

A lightweight Tic-Tac-Toe game for the terminal written in C++17. It includes a custom ANSI/termios TUI client with a 4-level AI opponent, an authoritative multi-round TCP matchmaking server, and end-to-end authenticated encryption powered by **ViChaos v3** (AES-256-GCM AEAD + PBKDF2-HMAC-SHA256) with **X25519** ephemeral key exchange.

## Previews

| Main Menu | Match Setup |
| :---: | :---: |
| ![Main Menu](assets/main-menu.png) | ![Match Setup](assets/match-setup.png) |

| Single Player (5x5 vs Hard Bot) | Online Match (Multi-Round TCP) |
| :---: | :---: |
| ![Single Player](assets/single-player.png) | ![Online Match](assets/online-match.png) |

## Features

- **Minimal Dependencies**: Custom ANSI/termios TUI engine (no `ncurses`), with OpenSSL (`libcrypto`) powering the vendored [ViChaos v3](https://github.com/DX4GREY/vichaos) encryption library and X25519 key exchange.
- **End-to-End Encrypted Communications & Anti-Tamper Local Storage**:
  - **Transport Security (Client <-> Server)**: Ephemeral X25519 ECDH key delivery + HKDF-SHA256 directional keys + ViChaos v3 AES-256-GCM AEAD with monotonic 64-bit sequence AAD (prevents eavesdropping, tampering, replay, and plaintext downgrade).
  - **End-to-End In-Game Chat (Player <-> Player)**: Independent match-ephemeral X25519 key exchange (`E2E_PUB` / `E2E_CHAT`) relayed through the server so even the server cannot read or alter chat messages.
  - **Encrypted Public Chat (Zero Server Storage)**: Global lobby chat accessible from the Main Menu using ephemeral X25519 pairwise Sender Key delivery (`PUB_JOIN` / `PUB_KEY`) and ViChaos v3 AES-256-GCM (`PUB_MSG`). Messages are relayed strictly in real time and are never stored or logged on the server.
  - **Encrypted Local Config (`config.dat`)**: Local settings and W/D/L statistics are encrypted on disk with ViChaos v3 (`PBKDF2-HMAC-SHA256` + `AES-256-GCM`), automatically rejecting tampered files.
- **Custom Flicker-Free TUI Engine**: Alternate screen buffer, 256-color palette, per-row diff rendering, synchronized terminal output (`DEC 2026`), UTF-8 glyph width handling, and automatic terminal resize detection (`SIGWINCH`).
- **Single Player Mode**:
  - Configurable board dimensions from `3x3` up to `8x8`.
  - Four AI difficulty levels ranging from casual random play to alpha-beta negamax search.
  - Move undo (`U`), quick round restart (`R`), and persistent win/draw/loss statistics.
- **More Games (Built-in Arcade & Puzzles)**:
  - **Connect Four**: 7x6 strategy drop game against a heuristic bot.
  - **2048**: 4x4 sliding tile puzzle with distinct 256-color tiles and best-score tracking.
  - **Snake**: Real-time arcade snake with progressive speed and pause support.
  - **Minesweeper**: 9x9 minefield (10 mines) with safe first click, flood-fill reveal, and flagging (`F` or `U`).
- **Online Multiplayer Modes (6 Games, 1v1 Authoritative Server)**:
  - **TicTacToe**: 3-round match across escalating board sizes (`3x3`, `4x4`, `5x5`) with alternating starters.
  - **Connect Four**: 3-round `7x6` strategy drop duel.
  - **Gomoku 9x9**: First to 5-in-a-row on a `9x9` board.
  - **Othello / Reversi**: Classic `8x8` disc-flipping match with automatic legal-move validation and auto-pass.
  - **Battleship 8x8**: Cheat-proof naval radar duel (private server-side ship layouts, 14 ship cells).
  - **2048 Duel**: 90-second real-time score race.
  - Connects to the built-in Public Server by default (address stored obfuscated in binary; can be overridden to any custom server in Settings).
  - Real-time E2E in-game chat (`T` or `/`) across all online modes, plus keep-alive pings and disconnect/forfeit handling.
- **Persistent Configuration**: Saves nickname, server host/port, last board settings, and lifetime statistics to `~/.config/tictactoe_tui/config.txt`.

## Requirements

- Linux / POSIX-compatible operating system
- `gcc` / `g++` with C11 and C++17 support
- `make`
- OpenSSL development library (`libssl-dev` / `openssl` providing `-lcrypto`)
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
| `make android-client` | Cross-compile and package `bin/android.apk` (and `./android.apk`) for Android `arm64-v8a` |
| `make test` | Build and run the ViChaos v3 + X25519 security and protocol test suite |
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

Client settings and statistics are stored encrypted in ViChaos v3 binary format (`PBKDF2-HMAC-SHA256` + `AES-256-GCM` AEAD) at:

```text
~/.config/tictactoe_tui/config.dat
```

If an older plaintext `config.txt` exists, it is migrated once to encrypted `config.dat` and removed. Any manual modification to `config.dat` fails GCM authentication and is rejected to prevent score/config manipulation.

Decrypted payload fields:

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

Communication between client and server uses a newline-delimited (`\n`) protocol over TCP protected by X25519 key exchange and ViChaos v3 AES-256-GCM AEAD.

### Transport Handshake

1. Client generates an ephemeral X25519 keypair and sends `KEYX <client_pub_hex_64>`.
2. Server generates an ephemeral X25519 keypair, derives directional 256-bit keys (`c2s`, `s2c`) via HKDF-SHA256, and replies `KEYX_OK <server_pub_hex_64>`.
3. All subsequent lines in both directions MUST be encrypted frames: `ENC <hex(seq_be64 || iv_12 || ciphertext || tag_16)>`. Plaintext commands before `KEYX` or unencrypted/replayed/tampered frames after `KEYX_OK` are rejected.

### Client to Server (Inside Encrypted Channel)

| Command | Description |
| :--- | :--- |
| `HELLO <nick>` | Register session nickname. Server responds with `HELLO_OK <id>`. |
| `PING` | Keep-alive check. Server responds with `PONG`. |
| `FIND` | Enter the matchmaking queue. |
| `CANCEL` | Leave the matchmaking queue. Server responds with `QUEUE_CANCELLED`. |
| `MOVE <r> <c>` | Submit a move at 0-indexed row `r` and column `c`. |
| `E2E_PUB <pub_hex_64>` | Publish match-ephemeral X25519 public key to opponent for P2P E2E chat. |
| `E2E_CHAT <cipher_hex>` | Relay ViChaos AES-256-GCM encrypted chat payload to opponent. |
| `PUB_JOIN <pub_hex_64>` | Join the stateless E2E public chat lobby with an ephemeral X25519 public key. |
| `PUB_KEY <target_id> <enc_key_hex>` | Deliver an encrypted ephemeral Sender Key to a specific public chat peer. |
| `PUB_MSG <cipher_hex>` | Relay a ViChaos AES-256-GCM encrypted public chat message (never stored on server). |
| `PUB_LEAVE` | Leave the public chat lobby. Server responds with `PUB_LEFT_OK`. |
| `CHAT <message>` | Send a room chat message (max 120 printable chars). |
| `LEAVE` | Leave queue or active match cleanly. Server responds with `BYE`. |
| `QUIT` | Forfeit active match (if any) and close session. Server responds with `BYE`. |

### Server to Client (Inside Encrypted Channel)

| Message | Description |
| :--- | :--- |
| `HELLO_OK <session_id>` | Session handshake accepted. |
| `PONG` | Reply to `PING`. |
| `QUEUE_CANCELLED` | Confirmation that player left the matchmaking queue. |
| `MATCH_FOUND <opp_nick> <total_rounds>` | Match created with opponent. |
| `ROUND_BEGIN <round> <total> <size> <win_len> <your_mark> <starter> <turn>` | Round initialized (`mark`: `1`=X, `2`=O). |
| `MOVE <r> <c> <mark>` | Authoritative move broadcast to both players. |
| `E2E_PUB <opp_pub_hex_64>` | Relayed opponent X25519 public key for P2P E2E chat. |
| `E2E_CHAT <sender> <cipher_hex>` | Relayed end-to-end encrypted chat payload from opponent. |
| `PUB_JOINED <online_count>` | Confirmation of joining public chat with current active peer count. |
| `PUB_PEER <id> <nick> <pub_hex_64>` | Notification of an active or newly joined public chat peer's X25519 public key. |
| `PUB_KEY <sender_id> <enc_key_hex>` | Relayed encrypted Sender Key from a public chat peer. |
| `PUB_MSG <sender_id> <nick> <cipher_hex>` | Relayed E2E encrypted public chat message. |
| `PUB_LEFT <id> <nick>` | Notification that a peer left the public chat lobby. |
| `CHAT <sender> <message>` | Room chat message broadcast to both players. |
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
├── common/
│   ├── crypto.h / crypto.cpp # X25519 ECDH, HKDF-SHA256, ViChaos channel & local storage
│   └── vichaos/              # Vendored ViChaos v3 AES-256-GCM library (MIT)
├── server/
│   └── src/
│       ├── main.cpp          # Server entry point and CLI argument parser
│       ├── server.h / .cpp   # TCP server, X25519/ViChaos sessions, matchmaking, rooms
│       └── game.h / game.cpp # Authoritative server-side board validation
└── tests/
    ├── security_test.cpp     # Crypto, anti-tamper/replay, and encrypted protocol tests
    └── protocol_test.sh      # Test runner wrapper
```

## Testing

Run the full security and end-to-end encrypted protocol test suite:

```bash
make test
```

Or via the test runner script (with an optional custom port):

```bash
bash tests/protocol_test.sh 19200
```

The test suite verifies:

1. ViChaos v3 local storage encryption (`ViChaos\x03` header, round-trip decryption, ciphertext and header tamper rejection)
2. X25519 key delivery, HKDF-SHA256 key agreement, strict sequence anti-replay, and GCM tamper detection
3. Live server enforcement (plaintext downgrade rejection, encrypted handshake, matchmaking, player-to-player E2E chat, move validation, full round 1 scoring, automatic round 2 transition, and clean exit)
