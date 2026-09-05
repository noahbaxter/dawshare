#!/usr/bin/env python3
"""The whole local test stack: SFU, control plane and listener page.

Starts mediamtx for you, stands in for the Cloudflare Worker, and serves the
listener page. Browsers allow WebRTC over plain http on localhost only, so this
is a same-machine harness: testing from a phone needs real TLS.

    brew install mediamtx
    ./scripts/dev-server.py

Then set the plugin's Server field to the URL it prints.

An already-running mediamtx is reused rather than fought with. Pass --no-sfu to
manage it yourself.
"""

import argparse
import atexit
import errno
import os
import json
import re
import secrets
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from hmac import compare_digest
from urllib.parse import parse_qs
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

SFU_BASE = "http://localhost:8889"      # mediamtx WebRTC endpoint
SFU_API = "http://localhost:9997"       # mediamtx control API
SFU_CONFIG = Path(__file__).resolve().parent.parent / "mediamtx.yml"
PIDFILE = Path(__file__).resolve().parent.parent / ".dev-server.pid"
PORT_SEARCH = range(8080, 8180)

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


def alive(pid: int) -> bool:
    try:
        os.kill(pid, 0)
    except OSError as err:
        return err.errno == errno.EPERM
    return True


def terminate(pid: int, label: str) -> None:
    if pid <= 0 or pid == os.getpid() or not alive(pid):
        return

    print(f"  cleaning up stale {label} (pid {pid})")
    try:
        os.kill(pid, signal.SIGTERM)
    except OSError:
        return

    for _ in range(20):
        if not alive(pid):
            return
        time.sleep(0.1)

    try:
        os.kill(pid, signal.SIGKILL)
    except OSError:
        pass


def cleanup_previous() -> None:
    """Reap whatever a previous run left behind.

    A crashed or Ctrl-C'd run can leave mediamtx holding :8889 and an old
    control plane holding its port, which then present as confusing failures
    rather than as leftovers. Matching is deliberately narrow: only this script
    and a mediamtx launched with this repo's config are ever signalled.
    """
    if PIDFILE.exists():
        try:
            record = json.loads(PIDFILE.read_text())
            terminate(int(record.get("sfu", 0)), "mediamtx")
            terminate(int(record.get("server", 0)), "control plane")
        except (OSError, ValueError, TypeError):
            pass
        PIDFILE.unlink(missing_ok=True)

    # The pid file is missing after a hard kill, so also sweep by command line.
    for pattern, label in ((str(SFU_CONFIG), "mediamtx"),
                           (str(Path(__file__).resolve()), "control plane")):
        try:
            found = subprocess.run(["pgrep", "-f", pattern],
                                   capture_output=True, text=True, timeout=5)
        except (OSError, subprocess.SubprocessError):
            continue

        for line in found.stdout.split():
            try:
                terminate(int(line), label)
            except ValueError:
                pass


def write_pidfile(sfu: subprocess.Popen | None) -> None:
    try:
        PIDFILE.write_text(json.dumps({
            "server": os.getpid(),
            "sfu": sfu.pid if sfu else 0,
        }))
    except OSError:
        pass


def port_open(port: int) -> bool:
    with socket.socket() as probe:
        probe.settimeout(0.3)
        return probe.connect_ex(("127.0.0.1", port)) == 0


def api_ready() -> bool:
    try:
        with urllib.request.urlopen(f"{SFU_API}/v3/paths/list", timeout=0.5):
            return True
    except (urllib.error.URLError, OSError):
        return False


def pump_output(stream) -> None:
    for line in stream:
        line = line.rstrip()
        # mediamtx logs one line per WebRTC session, which is exactly the noise
        # you want when something is failing and nothing but noise when it works.
        if line:
            print(f"  [sfu] {line}")


def start_sfu() -> subprocess.Popen | None:
    """Launch mediamtx, or adopt one that is already listening."""
    if port_open(8889):
        print("mediamtx already running on :8889, reusing it")
        if not api_ready():
            print("  WARNING: its control API is not reachable on :9997.")
            print("  Listener counts will read 0. Restart it with mediamtx.yml.")
        return None

    if shutil.which("mediamtx") is None:
        sys.exit("mediamtx not found on PATH. Install it with: brew install mediamtx")

    if not SFU_CONFIG.exists():
        sys.exit(f"missing SFU config: {SFU_CONFIG}")

    print(f"starting mediamtx with {SFU_CONFIG.name}")
    proc = subprocess.Popen(
        ["mediamtx", str(SFU_CONFIG)],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        bufsize=1,
    )

    threading.Thread(target=pump_output, args=(proc.stdout,), daemon=True).start()

    # Wait for the API rather than a fixed sleep, so a config error surfaces as
    # a clear failure here instead of a confusing 400 later.
    for _ in range(60):
        if proc.poll() is not None:
            sys.exit(f"mediamtx exited immediately (code {proc.returncode})")
        if api_ready():
            print("mediamtx ready")
            return proc
        time.sleep(0.25)

    proc.terminate()
    sys.exit("mediamtx did not come up within 15s")


def stop_sfu(proc: subprocess.Popen | None) -> None:
    if proc is None or proc.poll() is not None:
        return
    print("\nstopping mediamtx")
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()


def count_readers(stream: str) -> int:
    """Ask mediamtx how many clients are actually pulling this path.

    Anything other than a clean answer counts as zero rather than raising: a
    listener tally is a nicety, and it must never take down the control plane
    that the stream itself depends on.
    """
    # Deliberately /paths/list rather than /paths/get/<name>. Before a stream is
    # published the latter 404s, and mediamtx logs every one of those at ERR,
    # once a second, burying the events you actually need while debugging.
    try:
        with urllib.request.urlopen(f"{SFU_API}/v3/paths/list", timeout=1) as response:
            for item in json.load(response).get("items", []):
                if item.get("name") == stream:
                    return len(item.get("readers", []))
        return 0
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
    # Interleaved with mediamtx's own output, so block buffering would reorder
    # the two streams and hide startup status whenever this is piped to a log.
    sys.stdout.reconfigure(line_buffering=True)

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=None,
                        help="default: first free port from 8080")
    parser.add_argument("--no-sfu", action="store_true",
                        help="do not start or adopt mediamtx")
    args = parser.parse_args()

    if not LISTENER.exists():
        raise SystemExit(f"listener page missing: {LISTENER}")

    print("checking for leftovers from a previous run")
    cleanup_previous()

    if args.port is not None:
        # An explicit port is a request, not a hint: fall back silently and the
        # plugin's saved Server URL quietly points at nothing.
        try:
            server = HTTPServer(("127.0.0.1", args.port), Handler)
        except OSError as err:
            sys.exit(
                f"cannot bind port {args.port}: {err}\n"
                f"something else is already listening. Free it, or omit --port "
                f"to pick a free one automatically."
            )
    else:
        server = None
        for candidate in PORT_SEARCH:
            try:
                server = HTTPServer(("127.0.0.1", candidate), Handler)
                break
            except OSError:
                continue

        if server is None:
            sys.exit(f"no free port in {PORT_SEARCH.start}-{PORT_SEARCH.stop - 1}")

    sfu = None if args.no_sfu else start_sfu()
    # Registered before serve_forever so an unhandled error still reaps the child.
    atexit.register(stop_sfu, sfu)
    atexit.register(lambda: PIDFILE.unlink(missing_ok=True))
    write_pidfile(sfu)

    def shutdown(*_):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, shutdown)

    if sessions:
        print(f"recovered {len(sessions)} session(s) from {STORE.name}")

    server.public_base = f"http://localhost:{server.server_address[1]}"
    print()
    print(f"  set the plugin's Server field to  {server.public_base}")
    print()

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        stop_sfu(sfu)
