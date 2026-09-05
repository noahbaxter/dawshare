#!/usr/bin/env python3
"""Local stand-in for the Cloudflare Worker, for testing without deploying.

Serves the listener page and hands out sessions pointing at a local mediamtx.
Browsers allow WebRTC over plain http on localhost only, so this is a
same-machine harness: testing from a phone needs real TLS.

    brew install mediamtx
    mediamtx &
    ./scripts/dev-server.py

Then set the plugin's Server field to http://localhost:8080
"""

import argparse
import json
import re
import secrets
import sys
import urllib.error
import urllib.request
from hmac import compare_digest
from urllib.parse import parse_qs
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

SFU_BASE = "http://localhost:8889"      # mediamtx WebRTC endpoint
SFU_API = "http://localhost:9997"       # mediamtx control API

LISTENER = Path(__file__).resolve().parent.parent / "listener" / "index.html"

# Sessions outlive the process on purpose. Holding them in memory meant every
# restart silently invalidated links already handed out, and the listener page
# reported that as "this stream has ended", which points at the stream rather
# than at the server that forgot it.
STORE = Path(__file__).resolve().parent.parent / ".dev-sessions.json"


def load_sessions() -> dict:
    try:
        return json.loads(STORE.read_text())
    except (OSError, ValueError):
        return {}


def save_sessions() -> None:
    try:
        STORE.write_text(json.dumps(sessions, indent=2))
    except OSError:
        # Losing persistence is not worth failing a broadcast over.
        pass


# session id -> {"stream": str, "password": str}
sessions: dict[str, dict] = load_sessions()


def count_readers(stream: str) -> int:
    """Ask mediamtx how many clients are actually pulling this path.

    Anything other than a clean answer counts as zero rather than raising: a
    listener tally is a nicety, and it must never take down the control plane
    that the stream itself depends on.
    """
    try:
        with urllib.request.urlopen(f"{SFU_API}/v3/paths/get/{stream}", timeout=1) as response:
            return len(json.load(response).get("readers", []))
    except (urllib.error.URLError, OSError, ValueError, KeyError):
        return 0


class Handler(BaseHTTPRequestHandler):
    def _json(self, payload, status=200):
        body = json.dumps(payload).encode()
        self.send_response(status)
        self.send_header("content-type", "application/json")
        self.send_header("access-control-allow-origin", "*")
        self.send_header("content-length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_OPTIONS(self):
        self.send_response(204)
        self.send_header("access-control-allow-origin", "*")
        self.send_header("access-control-allow-methods", "GET, POST, OPTIONS")
        self.send_header("access-control-allow-headers", "content-type, authorization")
        self.end_headers()

    def do_POST(self):
        if self.path != "/session":
            return self._json({"error": "not found"}, 404)

        length = int(self.headers.get("content-length", 0))
        try:
            body = json.loads(self.rfile.read(length) or "{}")
        except ValueError:
            body = {}

        session_id = secrets.token_hex(5)
        stream = f"dawshare-{session_id}"
        sessions[session_id] = {
            "stream": stream,
            "password": str(body.get("password") or ""),
        }
        save_sessions()

        print(f"  session {session_id} -> publish at {SFU_BASE}/{stream}/whip")
        print(f"  listen: {self.server.public_base}/s/{session_id}")

        self._json({
            "whip_url": f"{SFU_BASE}/{stream}/whip",
            "token": "",
            "share_url": f"{self.server.public_base}/s/{session_id}",
        })

    def do_GET(self):
        path, _, query = self.path.partition("?")

        listeners = re.fullmatch(r"/api/session/([\w-]+)/listeners", path)
        if listeners:
            entry = sessions.get(listeners.group(1))
            if not entry:
                return self._json({"error": "not found"}, 404)
            return self._json({"count": count_readers(entry["stream"])})

        lookup = re.fullmatch(r"/api/session/([\w-]+)", path)
        if lookup:
            entry = sessions.get(lookup.group(1))
            if not entry:
                return self._json({"error": "not found"}, 404)

            if entry["password"]:
                supplied = parse_qs(query).get("p", [""])[0]
                if not compare_digest(supplied, entry["password"]):
                    # 401 rather than 404: the page needs to know to prompt,
                    # and the link itself is not the secret here.
                    return self._json({"error": "password required"}, 401)

            return self._json({"whep_url": f"{SFU_BASE}/{entry['stream']}/whep"})

        if re.fullmatch(r"/s/[\w-]+", path) or path == "/":
            body = LISTENER.read_bytes()
            self.send_response(200)
            self.send_header("content-type", "text/html; charset=utf-8")
            self.send_header("content-length", str(len(body)))
            self.end_headers()
            return self.wfile.write(body)

        self._json({"error": "not found"}, 404)

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8080)
    args = parser.parse_args()

    if not LISTENER.exists():
        raise SystemExit(f"listener page missing: {LISTENER}")

    try:
        server = HTTPServer(("127.0.0.1", args.port), Handler)
    except OSError as err:
        # Binding failure used to be near invisible: the port's existing owner
        # answered every request with its own 404s, which reads like a broken
        # control plane rather than a busy port.
        sys.exit(
            f"cannot bind port {args.port}: {err}\n"
            f"something else is already listening. Free it, or pass --port 8081 "
            f"and use that URL in the plugin."
        )

    server.public_base = f"http://localhost:{args.port}"
    if sessions:
        print(f"recovered {len(sessions)} session(s) from {STORE.name}")

    print(f"dev control plane on {server.public_base}")
    print(f"expecting mediamtx WebRTC on {SFU_BASE}")
    print(f"set the plugin's Server field to {server.public_base}")
    server.serve_forever()
