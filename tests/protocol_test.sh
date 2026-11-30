#!/usr/bin/env bash
# ============================================================================
#  protocol_test.sh — builds and runs the end-to-end ViChaos v3 + X25519
#  encrypted protocol and local anti-tamper security test suite.
#
#  Usage:  bash tests/protocol_test.sh [port]
# ============================================================================
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PORT="${1:-19155}"

cd "$ROOT"
make -s all bin/security-test
exec "$ROOT/bin/security-test" "$PORT"
