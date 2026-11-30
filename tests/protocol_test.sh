#!/usr/bin/env bash
# ============================================================================
#  protocol_test.sh — end-to-end TicTacToe server protocol test.
#  Uses bash built-in /dev/tcp (no nc/python required).
#
#  Usage:  bash tests/protocol_test.sh [port]
# ============================================================================
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SERVER="$ROOT/bin/tictactoe-server"
PORT="${1:-9155}"

PASS=0
FAIL=0
SRV_PID=""
FDS=()

cleanup() {
  for fd in "${FDS[@]:-}"; do
    [[ -n "$fd" ]] && exec {fd}>&- 2>/dev/null || true
  done
  if [[ -n "$SRV_PID" ]] && kill -0 "$SRV_PID" 2>/dev/null; then
    kill "$SRV_PID" 2>/dev/null
    wait "$SRV_PID" 2>/dev/null
  fi
}
trap cleanup EXIT

ok()   { PASS=$((PASS+1)); printf '  \033[32mPASS\033[0m %s\n' "$1"; }
bad()  { FAIL=$((FAIL+1)); printf '  \033[31mFAIL\033[0m %s\n' "$1"; }

# ---- connections -----------------------------------------------------------
# open_conn <name>  -> stores fd in global associative array CONN
declare -A CONN
open_conn() {
  local name="$1" fd
  exec {fd}<>"/dev/tcp/127.0.0.1/$PORT" || { echo "failed to connect"; exit 1; }
  CONN[$name]=$fd
  FDS+=("$fd")
}
send() {  # send <name> <text>
  local fd=${CONN[$1]}
  printf '%s\n' "$2" >&"$fd"
}

LAST=""
recv() {  # recv <name>  -> populates LAST, returns 0 if a line was read
  local fd=${CONN[$1]}
  LAST=""
  IFS= read -r -t 6 LAST <&"$fd"
}

# expect <name> <prefix> <label>
expect() {
  local name="$1" pfx="$2" label="$3"
  recv "$name"
  if [[ "$LAST" == "$pfx"* ]]; then
    ok "$label  [$(printf '%q' "$LAST")]"
  else
    bad "$label  (expected '${pfx}*', got '${LAST}')"
  fi
}

# ============================================================================
#  Start server
# ============================================================================
if [[ ! -x "$SERVER" ]]; then
  echo "Binary $SERVER not found. Run 'make' first." >&2
  exit 1
fi

echo "== Starting server on port $PORT =="
"$SERVER" -p "$PORT" --quiet >/dev/null 2>&1 &
SRV_PID=$!
sleep 0.4
if ! kill -0 "$SRV_PID" 2>/dev/null; then
  echo "Server failed to start (is port $PORT in use?)." >&2
  exit 1
fi

# ============================================================================
#  Test 1 — basic session: HELLO / PING / QUIT
# ============================================================================
echo "== Test 1: basic session =="
open_conn solo
send solo "HELLO tester"
expect solo "HELLO_OK " "HELLO replied with HELLO_OK"
send solo "PING"
expect solo "PONG" "PING replied with PONG"
send solo "QUIT"
expect solo "BYE" "QUIT replied with BYE"
exec {CONN[solo]}>&-
unset 'CONN[solo]'

# ============================================================================
#  Test 2 — two-player matchmaking
# ============================================================================
echo "== Test 2: matchmaking =="
open_conn A
open_conn B
send A "HELLO carol"
expect A "HELLO_OK " "A HELLO"
send B "HELLO dave"
expect B "HELLO_OK " "B HELLO"

send A "FIND"
# Give the server time to process A's FIND first, ensuring A becomes
# player 1 (starter) and turn order in subsequent tests is deterministic.
sleep 0.3
send B "FIND"

# Both players receive MATCH_FOUND <opponent> 3
expect A "MATCH_FOUND dave 3" "A received MATCH_FOUND"
expect B "MATCH_FOUND carol 3" "B received MATCH_FOUND"

# ============================================================================
#  Test 3 — round 1 begins
# ============================================================================
echo "== Test 3: round 1 =="
expect A "ROUND_BEGIN 1 3 3" "A round 1 3x3"
expect B "ROUND_BEGIN 1 3 3" "B round 1 3x3"

# ============================================================================
#  Test 4 — move validation & in-game chat
# ============================================================================
echo "== Test 4: validation & chat =="
# B tries to move first (not their turn; round 1 starter = A)
send B "MOVE 0 0"
expect B "ERR not your turn" "B out-of-turn move rejected"
# A moves out of bounds
send A "MOVE 9 9"
expect A "ERR invalid move" "A move 9 9 rejected"
# Empty chat is rejected
send A "CHAT   "
expect A "ERR empty chat message" "A empty CHAT rejected"
# Valid chat is broadcast to both players with spaces preserved
send A "CHAT good luck have fun!"
expect A "CHAT carol good luck have fun!" "A receives own CHAT"
expect B "CHAT carol good luck have fun!" "B receives A CHAT"
send B "CHAT thanks, you too"
expect A "CHAT dave thanks, you too" "A receives B CHAT"
expect B "CHAT dave thanks, you too" "B receives own CHAT"

# ============================================================================
#  Test 5 — carol wins 3-in-a-row in round 1
#  Sequence: A(0,0) B(1,0) A(0,1) B(1,1) A(0,2) -> A wins row 0
# ============================================================================
echo "== Test 5: full round 1 game =="
send A "MOVE 0 0"; expect A "MOVE 0 0 1" "A MOVE 0 0"; expect B "MOVE 0 0 1" "B sees MOVE 0 0"
send B "MOVE 1 0"; expect A "MOVE 1 0 2" "A sees MOVE 1 0"; expect B "MOVE 1 0 2" "B MOVE 1 0"
send A "MOVE 0 1"; expect A "MOVE 0 1 1" "A MOVE 0 1"; expect B "MOVE 0 1 1" "B sees MOVE 0 1"
send B "MOVE 1 1"; expect A "MOVE 1 1 2" "A sees MOVE 1 1"; expect B "MOVE 1 1 2" "B MOVE 1 1"
send A "MOVE 0 2"; expect A "MOVE 0 2 1" "A MOVE 0 2 (winning)"
# Final move is still broadcast to both players before ROUND_END
expect B "MOVE 0 2 1" "B sees MOVE 0 2"
# Score (3 for winner, 0 for loser) is included in ROUND_END
expect A "ROUND_END WIN 3 0" "A wins round 1 (score 3-0)"
expect B "ROUND_END LOSE 0 3" "B loses round 1 (score 0-3)"

# ============================================================================
#  Test 6 — automatic round 2 (4x4) after pause
# ============================================================================
echo "== Test 6: round 2 (wait for transition) =="
# server waits ~2.6s then starts the next round
if IFS= read -r -t 6 LAST <&"${CONN[A]}" && [[ "$LAST" == "ROUND_BEGIN 2 3 4"* ]]; then
  ok "A received ROUND_BEGIN round 2 4x4  [$LAST]"
else
  bad "A received ROUND_BEGIN round 2 4x4  (got '$LAST')"
fi
if IFS= read -r -t 6 LAST <&"${CONN[B]}" && [[ "$LAST" == "ROUND_BEGIN 2 3 4"* ]]; then
  ok "B received ROUND_BEGIN round 2 4x4  [$LAST]"
else
  bad "B received ROUND_BEGIN round 2 4x4  (got '$LAST')"
fi

# ============================================================================
#  Test 7 — QUIT from match
# ============================================================================
echo "== Test 7: quit =="
send A "QUIT"
expect A "BYE" "A QUIT replied with BYE"
exec {CONN[A]}>&- 2>/dev/null || true
exec {CONN[B]}>&- 2>/dev/null || true

# ============================================================================
#  Summary
# ============================================================================
echo
echo "======================================"
printf 'Result: \033[32m%d PASS\033[0m, \033[31m%d FAIL\033[0m\n' "$PASS" "$FAIL"
echo "======================================"
[[ "$FAIL" -eq 0 ]]
