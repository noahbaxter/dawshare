"""End to end: a real broadcaster, a real listener, and a tone that must survive.

Runs tests/integration/publish_host (the plugin's own StreamPublisher with a
sine generator where the master bus would be), takes the share link it prints,
subscribes to that room the way the listener page does, and checks that what
comes out is the tone that went in.

Nobody clicks anything, and nothing plays out loud. Needs a relay:

    cd server && wrangler dev          # then, in another shell:
    DAWSHARE_TEST_SERVER=http://localhost:8787 pytest tests/integration

Without that variable every test here skips, so the suite stays runnable
offline. The binary comes from tests/unit/build.sh.
"""

import os
import struct
import subprocess
import threading
import time
import uuid
from pathlib import Path

import pytest

np = pytest.importorskip("numpy")
ws_client = pytest.importorskip("websockets.sync.client")

REPO = Path(__file__).resolve().parents[2]
BINARY = REPO / "tests" / "unit" / "build" / "unit_tests_artefacts" / "Release" / "publish_host"

SERVER = os.environ.get("DAWSHARE_TEST_SERVER", "").rstrip("/")
TONE_HZ = 440.0
RATE = 48000
HEADER = struct.Struct("<IBBH")  # sequence, format, channels, sample rate

pytestmark = [
    pytest.mark.skipif(not SERVER, reason="set DAWSHARE_TEST_SERVER to run"),
    pytest.mark.skipif(not BINARY.exists(),
                       reason="publish_host not built; run tests/unit/build.sh"),
]


class Broadcaster:
    """publish_host as a context manager."""

    def __init__(self, seconds=20, tone=TONE_HZ, secret=None):
        self.secret = secret or uuid.uuid4().hex
        self.args = ["--server", SERVER, "--secret", self.secret,
                     "--seconds", str(seconds), "--tone", str(tone)]
        self.process = None
        self.share_url = None
        self.errors = []
        self.ready = threading.Event()

    def __enter__(self):
        self.process = subprocess.Popen(
            [str(BINARY)] + self.args,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
        threading.Thread(target=self._pump, daemon=True).start()
        return self

    def _pump(self):
        # Drained on its own thread: readline() has no timeout, and the
        # interesting case is the one where the broadcaster goes quiet.
        for line in self.process.stdout:
            line = line.strip()
            print("  publish_host: " + line)

            if line.startswith("SHARE "):
                self.share_url = line[6:]
            elif line.startswith("ERROR "):
                self.errors.append(line[6:])
            elif line == "READY":
                self.ready.set()
            elif line == "DONE":
                break

        self.ready.set()  # Unblock the waiter on an early exit.

    def wait_ready(self, timeout=30):
        self.ready.wait(timeout)
        return bool(self.share_url and self.process.poll() is None)

    def __exit__(self, *_):
        if self.process and self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.process.kill()


def subscribe_url(share_url):
    room = share_url.rstrip("/").rsplit("/", 1)[1]
    return SERVER.replace("http", "ws", 1) + "/sub/" + room


def listen(share_url, seconds):
    """Returns (headers, samples) for everything received in `seconds`."""
    headers, chunks = [], []

    with ws_client.connect(subscribe_url(share_url)) as socket:
        deadline = time.monotonic() + seconds

        while time.monotonic() < deadline:
            try:
                message = socket.recv(timeout=2)
            except TimeoutError:
                break

            if isinstance(message, str):
                continue

            headers.append(HEADER.unpack_from(message))
            chunks.append(np.frombuffer(message, dtype="<i2", offset=HEADER.size))

    samples = np.concatenate(chunks) if chunks else np.zeros(0, dtype="<i2")
    return headers, samples


def dominant_frequency(mono):
    spectrum = np.abs(np.fft.rfft(mono * np.hanning(len(mono))))
    return np.argmax(spectrum) * RATE / len(mono)


def test_tone_survives_the_relay():
    with Broadcaster() as broadcaster:
        assert broadcaster.wait_ready(), f"never went live: {broadcaster.errors}"

        headers, samples = listen(broadcaster.share_url, seconds=4)

    assert len(headers) > 100, f"only {len(headers)} frames in 4s, expected about 200"

    for _, fmt, channels, rate in headers:
        assert (fmt, channels, rate) == (1, 2, RATE)

    # TCP does not lose or reorder, so any gap is the publisher dropping audio.
    sequences = [h[0] for h in headers]
    assert sequences == list(range(sequences[0], sequences[0] + len(sequences)))

    left = samples[0::2].astype(np.float64) / 32768
    right = samples[1::2].astype(np.float64) / 32768

    assert abs(dominant_frequency(left) - TONE_HZ) < 2.0
    assert abs(dominant_frequency(right) - TONE_HZ) < 2.0

    # publish_host sends the tone at 0.5. Dither moves that by an LSB at most.
    assert abs(np.max(np.abs(left)) - 0.5) < 0.01

    # A dropped or repeated sample shows up as a step far larger than a
    # 440 Hz sine at this level ever takes between neighbours (about 0.029).
    assert np.max(np.abs(np.diff(left))) < 0.035


def test_same_secret_keeps_the_same_link():
    secret = uuid.uuid4().hex

    with Broadcaster(seconds=6, secret=secret) as first:
        assert first.wait_ready()
        link = first.share_url

    with Broadcaster(seconds=6, secret=secret) as second:
        assert second.wait_ready()
        assert second.share_url == link
