# DawShare

[DRAFT]

Stream your DAW's master bus to a browser link. Listeners open a URL and hear
the mix live, lossless. Nothing to install on their end.

Plugin (VST3 / AU / LV2 / CLAP) and standalone desktop app.

## How it works

```
DAW master bus
  -> DawShare (plugin or standalone)
       audio thread:  processBlock -> lock-free FIFO
       worker thread: resample to 48k -> 16-bit PCM -> one outbound WebSocket
  -> relay (Cloudflare Worker, one Durable Object per room)
  -> each listener's browser (WebSocket -> AudioWorklet buffer)
```

The plugin sends one copy of the audio. The relay fans it out, so your uplink
carries about 1.5 Mbps however many people listen. Nothing has to be reachable
at your end: no port forwarding, no tunnel.

The plugin is a tap, not an effect. Audio passes through untouched. Stream gain
trims only what listeners receive.

| | what | where |
|---|---|---|
| Plugin | Captures, packs, publishes | `src/` |
| Relay | Fans audio out, serves the listener page | `server/` |
| Listener page | Buffers and plays the stream | `listener/` |

## Using it

1. Put DawShare on your master bus, or run the standalone and pick an input.
2. Hit **START**, copy the link, send it.

The link belongs to the project: stop and start, or close and reopen, and it
stays the same. A project saved while live starts streaming again when it is
reopened. Set a password in Settings to lock the link.

Listeners pick their own latency (0.1 to 2 s) and volume. Higher latency rides
out worse connections.

## Building

```bash
git submodule update --init --recursive
./scripts/build.sh
```

## Testing

```bash
./scripts/test.sh           # unit + integration + compliance
./scripts/dev.sh            # relay + listener page on http://localhost:8787
./scripts/e2e.sh            # headless broadcaster -> relay -> sample check
./scripts/browser-test.sh   # same stream played in Chromium, Firefox, WebKit
```

None of them make sound. To run the plugin against the local relay, launch the
host with `DAWSHARE_SERVER=http://localhost:8787` in its environment.

## Running your own relay

```bash
cd server
./deploy.sh
```

Then build the plugin with `cmake -DDAWSHARE_RELAY_URL=https://...`.

## Known limits

- 16-bit 48 kHz stereo PCM only. No compressed option for slow connections.
- macOS is the only platform built and run so far.
- The page corrects clock drift with a short crossfaded jump, not resampling.

## License

MIT
