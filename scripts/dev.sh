#!/usr/bin/env bash
# Runs the relay and listener page locally, the same worker that gets deployed.
#
#   ./scripts/dev.sh              # http://localhost:8787
#   ./scripts/dev.sh --port 8099
#
# Point the plugin's Server field at the address it prints.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

command -v npx >/dev/null || { echo "npx not found. Install Node.js first." >&2; exit 1; }

cd "$ROOT/server"
exec npx --yes wrangler dev --local "$@"
