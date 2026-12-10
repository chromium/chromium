# Platform Audio Security Model (`/third_party/blink/renderer/platform/audio`)

This component provides low-level audio buffers, DSP primitives, encoded audio
decoding hooks, Rust-backed FFTs, and output sink bridging in the sandboxed
Renderer process. It serves Blink callers including
[/third_party/blink/renderer/modules/webaudio/](/third_party/blink/renderer/modules/webaudio/),
[/third_party/blink/renderer/modules/webcodecs/](/third_party/blink/renderer/modules/webcodecs/),
[/third_party/blink/renderer/platform/mediastream/](/third_party/blink/renderer/platform/mediastream/),
and
[/third_party/blink/renderer/core/html/media/](/third_party/blink/renderer/core/html/media/).
Its core invariant: untrusted audio data and DSP math stay inside the Renderer
sandbox, slice bounds are checked across the C++/Rust FFT bridge, and Browser
code authorizes output devices. See
[audio_destination_lifetime_threading.md](/third_party/blink/renderer/platform/audio/docs/audio_destination_lifetime_threading.md)
for destination ownership and threading details.

## Scope

This contract covers
[/third_party/blink/renderer/platform/audio/](/third_party/blink/renderer/platform/audio/)
and its subdirectories (excluding unit tests).

## Security Boundaries & Threat Model

### Process type & sandbox

Runs in the strongly sandboxed Renderer process on all Blink platforms. It has
no direct file system, network, or OS audio device access. On Android, Site
Isolation is partial on Chrome and inactive on Android WebView (see
[/docs/security/compromised-renderers.md](/docs/security/compromised-renderers.md)).

### Inputs

- **Untrusted:** Encoded audio byte spans for decoding, PCM sample buffers and
  DSP parameters (channel counts, sample rates, FFT sizes) from Blink callers,
  and page-derived sink descriptors.
- **Trusted:** Output device status and hardware buffer parameters returned
  from the Browser process and audio service through `WebAudioDevice` (see
  [audio_destination.h](/third_party/blink/renderer/platform/audio/audio_destination.h)).

### Trust relationships

**Defends against a compromised Renderer:** No. This code runs in the Renderer
process. Authoritative output device authorization and stream creation live in
[/content/browser/renderer_host/media/](/content/browser/renderer_host/media/)
(see
[render_frame_audio_output_stream_factory.h](/content/browser/renderer_host/media/render_frame_audio_output_stream_factory.h)
and
[audio_output_authorization_handler.h](/content/browser/renderer_host/media/audio_output_authorization_handler.h)).

- **Caller responsibility:** This library does not enforce origin, CORS, or
  permission policies. Blink callers must enforce same-origin tainting and
  Permissions Policy before passing media data or sink descriptors here.

### AudioDestination and Multi-Thread Lifecycle

Changes spanning
[audio_destination.h](/third_party/blink/renderer/platform/audio/audio_destination.h),
[renderer_webaudiodevice_impl.h](/content/renderer/media/renderer_webaudiodevice_impl.h)
(`WebAudioDevice`), and
[realtime_audio_destination_handler.h](/third_party/blink/renderer/modules/webaudio/realtime_audio_destination_handler.h)
cross three threads and mixed sync/async transitions.

- **2- or 3-thread intersection:** Main Thread lifecycle calls meet
  `AudioDeviceThread` and, with `AudioWorklet`, a third `AudioWorkletThread`
  (see
  [audio_destination_lifetime_threading.md](/third_party/blink/renderer/platform/audio/docs/audio_destination_lifetime_threading.md)).
- **Mixed sync and async transitions:** Stopping synchronously joins
  `AudioDeviceThread`, while pausing does not. Queued worklet render tasks and
  sink startup, pause, or shutdown IPC finish asynchronously.
- **Required care on changes:** Mutate worklet runners, sink descriptors, and
  channel counts only while stopped. Preserve session invalidation,
  `PushPullFIFO` bounds, and main-thread teardown before releasing shared
  state.

### Rule of Two

- **Sandboxed C++ DSP and decoding:** Complex C++ DSP and in-renderer audio
  demuxing/decoding (`FFmpegGlue` with Symphonia, Opus, and FFmpeg decoders,
  through
  [audio_bus.h](/third_party/blink/renderer/platform/audio/audio_bus.h),
  [audio_decoder.h](/content/renderer/media/audio_decoder.h), and
  [audio_file_reader.h](/media/filters/audio_file_reader.h)) run inside the
  sandboxed Renderer process.
- **Rust FFT FFI boundary:** FFTs delegate to
  [/third_party/rust/rustfft/](/third_party/rust/rustfft/) through the CXX shim
  in [rustfft_ffi.rs](/third_party/blink/renderer/platform/audio/rustfft_ffi.rs)
  (called by
  [fft_frame.h](/third_party/blink/renderer/platform/audio/fft_frame.h)). Both
  sides validate slice lengths; the `unsafe` slice casts in
  [rustfft_ffi.rs](/third_party/blink/renderer/platform/audio/rustfft_ffi.rs)
  and any FFI soundness issues are in scope.

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- **Rust FFT FFI soundness:** Validates input and output slice lengths on both
  sides of the CXX bridge between
  [fft_frame.h](/third_party/blink/renderer/platform/audio/fft_frame.h) and
  [rustfft_ffi.rs](/third_party/blink/renderer/platform/audio/rustfft_ffi.rs);
  soundness issues in the shim or its `unsafe` casts remain in scope.
- **Bounded allocation and decode:** Validates channel counts and FFT sizes
  before allocating buffers or decoding audio (see
  [audio_bus.h](/third_party/blink/renderer/platform/audio/audio_bus.h) and
  [fft_frame.h](/third_party/blink/renderer/platform/audio/fft_frame.h)).
- **Cross-thread destination and FIFO bounds:** Enforces `PushPullFIFO` bounds
  and session invalidation across main-thread and audio-thread transitions
  (see
  [audio_destination.h](/third_party/blink/renderer/platform/audio/audio_destination.h)
  and
  [push_pull_fifo.h](/third_party/blink/renderer/platform/audio/push_pull_fifo.h)),
  and passes `LocalFrameToken` sink descriptors to
  [renderer_webaudiodevice_impl.h](/content/renderer/media/renderer_webaudiodevice_impl.h)
  for safe frame lookups.
- **Historical vulnerability queries:** Historical vulnerabilities in this
  component can be queried in the
  [Chromium issue tracker](https://issues.chromium.org/issues?q=componentid:1456672+type:vulnerability)
  (`componentid:1456672 type:vulnerability`, per `DIR_METADATA`).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Caller-enforced policy bypass from a compromised Renderer**:
  - **Out of scope**: Bypassing Blink caller CORS or `speaker-selection` checks
    from within the same already-compromised Renderer process, without crossing
    a process boundary. Authoritative output device authorization lives in
    [/content/browser/renderer_host/media/](/content/browser/renderer_host/media/).
  - **In scope**: Memory-safety issues in `platform/audio` or
    [rustfft_ffi.rs](/third_party/blink/renderer/platform/audio/rustfft_ffi.rs),
    cross-process or Browser authorization bypasses, and Site Isolation
    bypasses.
- **Graceful decode or allocation failure**:
  - **Out of scope**: Returning null buffers or rejecting malformed encoded
    audio when allocation limits are exceeded or audio demuxing/decoding fails
    (intended error recovery, not an integrity bypass).
  - **In scope**: Out-of-bounds accesses, integer overflows causing memory
    corruption, use-after-frees, or uninitialized memory disclosure on these
    paths.
- **Intentional silence or dropped renders on state changes**:
  - **Out of scope**: Returning silence, zeroing partial FIFO pulls, or
    discarding stale queued worklet tasks during pause, stop, sink switch, or
    underrun (intended real-time recovery, not an integrity bypass).
  - **In scope**: Memory-safety issues or cross-thread lifetime errors across
    [audio_destination.h](/third_party/blink/renderer/platform/audio/audio_destination.h),
    [push_pull_fifo.h](/third_party/blink/renderer/platform/audio/push_pull_fifo.h),
    and
    [renderer_webaudiodevice_impl.h](/content/renderer/media/renderer_webaudiodevice_impl.h).

## Design Justifications & Accepted Risks

*(None currently identified.)*

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).
