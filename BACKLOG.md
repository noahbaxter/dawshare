# DawShare backlog

## Next

- Deploy an SFU (mediamtx on a VPS, or Cloudflare Realtime) and the Worker, then
  measure real end-to-end latency. Everything else is guesswork until this runs.
- Fidelity A/B by ear: 128 / 160 / 256 kbps against the source on material with
  cymbals and long reverb tails. Decides whether a lossless mode is needed at all.
- Host matrix: Reaper, Live, Logic at 44.1 / 48 / 96 kHz, buffers 64 / 128 / 512.
  Confirms no host blocks plugin sockets.

## Known gaps

- **Listener count is a placeholder.** `WhipPublisher::listeners` is never
  updated; it needs the SFU's stats API. The UI already displays it.
- **No reconnect.** A dropped connection stays dropped until Go Live is pressed
  again. Needs exponential backoff in the worker.
- **Sessions never explicitly end.** They expire on the Worker's 8h KV TTL.
  Stopping the stream should release the session.
- **`PUBLISH_KEY` ships inside the plugin binary.** Fine for personal use, wrong
  if this is ever distributed. Would need per-user tokens from the control plane.
- **Resampler is untested.** `OpusStreamEncoder` carries residue between calls so
  it should not drift, but that claim has no test behind it. Sine sweep in,
  THD+N against a reference.
- **No test covers the FIFO under stress.** The drop path at 64-sample buffers
  with a slow consumer is exactly where a bug would hide.

## Feature parity and visual cleanup

The gap is features, not styling.

- **Level meters.** The first thing the eye should land on, and we have none.
  Without one you cannot tell "not live" from "live but sending silence", which
  is the most likely thing to go wrong mid-call.
- **Named listener list with per-person allow/disconnect.** We show an integer
  that nothing updates.
- **Editable session name.** Ours is a random id. It should be something you can
  say out loud on a call.
- **Session password / approval gate.** Ours is a link anyone holding it can open.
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
