#!/usr/bin/env bash
#
# The whole stream path, end to end, in one command. Silent: the listener is a
# script reading samples, nothing plays.
#
#   ./scripts/dev.sh                          # in another shell, then:
#   ./scripts/e2e.sh                          # against http://localhost:8787
#   ./scripts/e2e.sh https://other.example    # against somewhere else
#   ./scripts/e2e.sh -k tone                  # one test (anything else goes to pytest)
#
# Builds the headless broadcaster, subscribes to its room, and checks that a
# tone put in one end comes out the other.
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

RED=$'\033[0;31m'; GREEN=$'\033[0;32m'; YELLOW=$'\033[0;33m'; NC=$'\033[0m'

SERVER="${DAWSHARE_TEST_SERVER:-http://localhost:8787}"

if [[ $# -gt 0 && $1 =~ ^https?:// ]]; then
    SERVER="$1"
    shift
fi

PYTHON="$ROOT/.venv/bin/python"

if [[ ! -x "$PYTHON" ]]; then
    echo "${YELLOW}No .venv found. Run 'venv' in the repo root first.${NC}" >&2
    exit 2
fi

if ! "$PYTHON" -c "import websockets, numpy" 2>/dev/null; then
    echo "${YELLOW}websockets or numpy missing from the venv. Run 'venv --regenerate'.${NC}" >&2
    exit 2
fi

echo "${YELLOW}Building the test broadcaster...${NC}"
BUILD_LOG=$(mktemp)

# Quiet unless it matters: this build is thousands of lines of third_party and
# the interesting output is the test run underneath it.
if ! ./tests/unit/build.sh > "$BUILD_LOG" 2>&1; then
    echo "${RED}Build failed:${NC}"
    grep -E "error:|Error [0-9]" "$BUILD_LOG" | head -20 || tail -30 "$BUILD_LOG"
    echo "  full log: $BUILD_LOG"
    exit 1
fi

rm -f "$BUILD_LOG"
echo "${GREEN}Built.${NC}"
echo "${YELLOW}Testing against $SERVER${NC}"
echo

DAWSHARE_TEST_SERVER="$SERVER" "$PYTHON" -m pytest tests/integration/test_stream_endtoend.py -v -s "$@"
