#!/usr/bin/env bash
#
# Plays a stream in Chromium, Firefox and WebKit (Safari's engine) and checks
# each one hears the test tone cleanly. Silent: the page's speaker output is
# cut before it loads.
#
#   ./scripts/browser-test.sh                      # local relay, started here
#   ./scripts/browser-test.sh https://your.relay   # a deployed one
#
# Runs twice: an open link, then one behind a password.
# Needs tests/unit/build.sh to have built publish_host.
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
HOST="$ROOT/tests/unit/build/unit_tests_artefacts/Release/publish_host"
SERVER="${1:-}"
# A file, not an array: broadcast() runs inside $(...), and a subshell's
# variables never reach the trap.
PIDFILE=$(mktemp)

cleanup() {
    while read -r pid; do kill "$pid" 2>/dev/null || true; done < "$PIDFILE"
    rm -f "$PIDFILE"
}
trap cleanup EXIT

[[ -x "$HOST" ]] || { echo "publish_host not built. Run ./tests/unit/build.sh first." >&2; exit 2; }

cd "$ROOT/tests/browser"
[[ -d node_modules/playwright ]] || npm install --silent
npx playwright install chromium firefox webkit >/dev/null

if [[ -z "$SERVER" ]]; then
    SERVER="http://localhost:8787"
    (cd "$ROOT/server" && exec npx --yes wrangler dev --local --port 8787 >/dev/null 2>&1) &
    echo $! >> "$PIDFILE"

    for _ in $(seq 1 30); do
        curl -s -o /dev/null "$SERVER/s/ready" && break
        sleep 1
    done
fi

# Starts a broadcaster and prints its share link once it is live.
broadcast() {
    local log
    log=$(mktemp)
    "$HOST" --server "$SERVER" --secret "browsertest-$RANDOM$RANDOM" --seconds 240 "$@" > "$log" 2>&1 &
    echo $! >> "$PIDFILE"

    for _ in $(seq 1 30); do
        grep -q "^READY" "$log" && break
        sleep 0.5
    done

    grep "^SHARE" "$log" | tail -1 | cut -d' ' -f2
}

status=0

echo "open link"
node listen.mjs "$(broadcast)" || status=1

echo "password"
node listen.mjs "$(broadcast --password "test pass")" --password "test pass" || status=1

exit $status
