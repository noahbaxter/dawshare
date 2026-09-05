# DawShare backlog

## Next

- Deploy an SFU (mediamtx on a VPS, or Cloudflare Realtime) and the Worker, then
  measure real end-to-end latency. Everything else is guesswork until this runs.
- Fidelity A/B by ear: 128 / 160 / 256 kbps against the source on material with
  cymbals and long reverb tails. Decides whether a lossless mode is needed at all.
- Host matrix: Reaper, Live, Logic at 44.1 / 48 / 96 kHz, buffers 64 / 128 / 512.
  Confirms no host blocks plugin sockets.

## Known gaps

- **Sessions never explicitly end.** They expire on the Worker's 8h KV TTL.
  Stopping the stream should release the session. The local dev server persists
  them to `.dev-sessions.json` and never prunes.
- **`PUBLISH_KEY` ships inside the plugin binary.** Fine for personal use, wrong
  if this is ever distributed. Would need per-user tokens from the control plane.
- **WHIP sessions are never explicitly deleted.** The `Location` header from the
  WHIP response is ignored, so stopping a stream leaves the resource for the SFU
  to time out rather than releasing it.
- **Nothing has been run against a real SFU.** mediamtx is not installed here, so
  the listener count falls back to 0 and the audio path is unexercised.
- **Resampler is untested.** `OpusStreamEncoder` carries residue between calls so
  it should not drift, but that claim has no test behind it. Sine sweep in,
  THD+N against a reference.
- **No test covers the FIFO under stress.** The drop path at 64-sample buffers
  with a slow consumer is exactly where a bug would hide.

## Feature parity and visual cleanup

The gap is features, not styling.

- **Named listener list with per-person allow/disconnect.** The count is real
  now, but there are no names and no way to kick anyone.
- **Editable session name.** Ours is a random id. It should be something you can
  say out loud on a call.
- **Latency as a user setting.** Currently fixed.
- **Elapsed timecode**, so it is obvious the stream is actually running.

Layout principle: the thing done a hundred times (go live, copy link, watch the
meter) should dominate. The thing done once (server config) stays collapsed.
Primary action at the top, not buried under a settings form.

Lossless output is a headline feature for tools in this category, which is why
the Opus ceiling is a real gap rather than a theoretical one.

## Later

- Lossless mode (FLAC over WebSocket, ~1s latency) if the A/B says Opus is not
  enough. See `docs/design.md`.
- AAX. Copy `guillotine`'s CMake gate, request a wcguid, sign per
  `_plugins/AAX.md`.
- Windows and Linux builds have never been run. CI will say.
