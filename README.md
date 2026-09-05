# DawShare

Stream your DAW's master bus to a browser link. Listeners open a URL and hear
the mix live. Nothing to install on their end.

## How it works

```
DAW master bus
  -> DawShare plugin (VST3 / AU / LV2 / CLAP / Standalone)
       audio thread:  processBlock -> lock-free FIFO
       worker thread: resample 48k -> Opus -> WebRTC
  -> SFU
  -> listener's browser
```

Three pieces:

| | what | where |
|---|---|---|
| Plugin | Captures, encodes, publishes over WHIP | `src/` |
| Control plane | Hands out session links | `server/` |
| Listener page | Pulls the stream over WHEP | `listener/` |

The plugin is a **tap, not an effect**. Audio passes through untouched; the
"stream gain" control trims only what goes out to listeners.

## Building

```bash
git submodule update --init --recursive
./scripts/build.sh
```

Everything links statically, including Mbed TLS and Opus. There is no system
dependency to install.

## Testing locally

No deploy needed. Browsers allow WebRTC over plain http on localhost, so the
whole path runs on one machine. A phone on the LAN needs real TLS, so that part
waits for a deploy.

```bash
brew install mediamtx
cd /path/to/dawshare
./scripts/dev.sh
```

That runs the whole stack: mediamtx, the control plane, and the listener page.
It picks a free port and prints it, reaps anything a previous crashed run left
holding a port, and adopts an already-running mediamtx rather than fighting it.
Stopping the script stops what it started.

`--port 8099` insists on a port and fails rather than falling back, since a
silent fallback would leave the plugin's saved Server URL pointing at nothing.
`--no-sfu` leaves mediamtx alone entirely.

Then load DawShare on your master bus, open Settings, set **Server** to
`http://localhost:8080`, and hit Go Live. Copy the link into a browser tab.

The meter moves as soon as the plugin sees audio, before you go live, so an
idle meter means the plugin is on the wrong bus rather than the stream being
broken. The listener page has its own meter fed from the received audio: if
that one moves, audio genuinely arrived.

Set a password in Settings to gate the link. Leave it blank for an open one.

## Deploying the server

You need an SFU that speaks WHIP in and WHEP out. Both of these work:

- **mediamtx**, a single Go binary on any VPS
- **Cloudflare Realtime**

Then the control plane:

```bash
cd server
wrangler kv namespace create SESSIONS   # put the id in wrangler.toml
wrangler secret put PUBLISH_KEY
wrangler deploy
```

Set `SFU_BASE` and `PUBLIC_BASE` in `wrangler.toml` to your SFU and your public
hostname.

## Using it

1. Put DawShare on your master bus.
2. Open Settings, paste your control plane URL. It saves with the session.
3. Hit **Go Live**, copy the link, send it.

## Latency

Roughly 150-250ms end to end:

| Stage | Typical |
|---|---|
| DAW buffer (128 @ 48k) | 2.7ms |
| FIFO depth | 40ms |
| Opus frame | 20ms |
| Network via SFU | 20-80ms |
| Browser jitter buffer | 50-100ms |

## Known limits

- **Opus only.** WebRTC gives you 256kbps stereo at best. Transparent on most
  material, but not by definition, and lossless is table stakes for this kind of
  tool. A lossless mode over WebSocket is sketched in `docs/design.md`.
- **Dropped blocks are counted, not concealed.** If the worker cannot keep up,
  the audio thread drops a block rather than blocking. The count is in the
  plugin's Settings panel, because a dropout you cannot see is worse than one
  you can.
