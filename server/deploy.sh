#!/usr/bin/env bash
#
# Deploys the relay to a Cloudflare account. Workers and SQLite-backed Durable
# Objects are both on the free plan, and nothing else is used.
#
#   ./deploy.sh
#
# A fork without the domain in wrangler.toml deletes its [[routes]] block
# first and uses the workers.dev URL this prints.
#
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")"

command -v npx >/dev/null || { echo "npx not found. Install Node.js first."; exit 1; }

wrangler() { npx --yes wrangler@latest "$@"; }

wrangler whoami >/dev/null 2>&1 || wrangler login
wrangler deploy
