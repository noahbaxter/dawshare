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

import json
import re
import secrets
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

PORT = 8080
SFU_BASE = "http://localhost:8889"      # mediamtx WebRTC endpoint
PUBLIC_BASE = f"http://localhost:{PORT}"

LISTENER = Path(__file__).resolve().parent.parent / "listener" / "index.html"

sessions: dict[str, str] = {}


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
        self.rfile.read(length)

        session_id = secrets.token_hex(5)
        stream = f"dawshare-{session_id}"
        sessions[session_id] = stream

        print(f"  session {session_id} -> publish at {SFU_BASE}/{stream}/whip")
        print(f"  listen: {PUBLIC_BASE}/s/{session_id}")

        self._json({
            "whip_url": f"{SFU_BASE}/{stream}/whip",
            "token": "",
            "share_url": f"{PUBLIC_BASE}/s/{session_id}",
        })

    def do_GET(self):
        lookup = re.fullmatch(r"/api/session/([\w-]+)", self.path)
        if lookup:
            stream = sessions.get(lookup.group(1))
            if not stream:
                return self._json({"error": "not found"}, 404)
            return self._json({"whep_url": f"{SFU_BASE}/{stream}/whep"})

        if re.fullmatch(r"/s/[\w-]+", self.path) or self.path == "/":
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
    if not LISTENER.exists():
        raise SystemExit(f"listener page missing: {LISTENER}")

    print(f"dev control plane on {PUBLIC_BASE}")
    print(f"expecting mediamtx WebRTC on {SFU_BASE}")
    print("set the plugin's Server field to " + PUBLIC_BASE)
    HTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
