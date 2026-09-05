#!/usr/bin/env bash
# Runs the local test stack: mediamtx, control plane, listener page.
#
#   ./scripts/dev.sh              # picks a free port
#   ./scripts/dev.sh --port 8099  # insists on one
#
# Exists so nobody has to think about which python to use. The server itself
# needs only the standard library, so a venv is used if one happens to be
# present and plain python3 otherwise.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

if [[ -x "$ROOT/.venv/bin/python" ]]; then
    PYTHON="$ROOT/.venv/bin/python"
elif command -v python3 >/dev/null 2>&1; then
    PYTHON="python3"
else
    echo "python3 not found. Install it, or create a venv at $ROOT/.venv" >&2
    exit 1
fi

if ! command -v mediamtx >/dev/null 2>&1; then
    echo "mediamtx not found. Install it with: brew install mediamtx" >&2
    echo "(or pass --no-sfu to run without it)" >&2
fi

exec "$PYTHON" "$ROOT/scripts/dev-server.py" "$@"
