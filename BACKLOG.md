# Backlog

## Next Up

- Windows and Linux builds. Neither has been built. IXWebSocket looks for Mbed
  TLS on Windows and OpenSSL on Linux through `find_package`, and nothing here
  provides either yet. macOS uses the system's own TLS.
- Host matrix: Reaper, Live, Logic at 44.1 / 48 / 96 kHz, buffers 64 / 128 / 512.
- Real Safari and an iPhone. The browser tests cover WebKit, which is Safari's
  engine but not Safari.

## Ideas

- Opus over the same socket for slow connections (WebCodecs or a WASM decoder
  in the page).
- Regenerate link (forget the stored secret).
- Latency chosen by the broadcaster, not only the listener.
- Toggle to apply stream gain to the host's audio too. Today it only trims the
  stream.
- Limiter after the listener's boost, so +12 dB on a loud mix cannot distort.
- Named listener list with per-person disconnect.
- Elapsed timecode.
- AAX. Copy `guillotine`'s CMake gate, request a wcguid, sign per
  `_plugins/AAX.md`.
- Capture a specific app's audio in the standalone instead of asking people to
  install a loopback driver. No portable path exists: macOS needs Core Audio
  process taps (14.2+), Windows needs WASAPI process loopback (10 2004+), Linux
  is easy on PipeWire.

## Known Issues

- A dropout has been reported once in the first second after a listener
  presses Listen, on Firefox. Not reproduced in the browser tests.
- A stalled listener is never dropped by the relay. Workers do not expose a
  socket's send backlog, so a frozen client buffers in the Durable Object until
  TCP gives up on it.
- The resampler path (hosts not at 48 kHz) has a frame-count test but no
  quality test. Sine sweep in, THD+N against a reference.
- No test covers the FIFO under stress. The drop path at 64-sample buffers with
  a slow consumer is where a bug would hide.
- The pedalboard integration tests need the plugin installed and were not run
  during the rebuild.
