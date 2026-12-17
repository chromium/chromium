# Media Audio Security Model (`/media/audio`)

This directory is a **split-process library** shared between Audio Service /
Browser-side OS audio backends (`AudioManager`, OS streams, output
dispatch/resampling, debug writers, and loopback) and client-side IPC, sink,
and codec code. Its core invariant: direct OS audio access stays behind
`AudioManager` in the Audio Service or in-process Browser (apart from narrow
Browser-side helpers such as `AudioDuckerWin`), Renderer-side classes
communicate only through Browser-authorized IPC and bounded shared-memory
pipes, and real-time audio callbacks must not outlive the objects they use.

## Scope

This contract covers [/media/audio/](/media/audio/) and all platform backend
subdirectories (excluding unit tests, fuzzers, mocks, and test helpers).

The Audio Service hosting and sandbox model, Mojo control plane, and
service-side shared-memory endpoints wrapping this directory are documented in
[/services/audio/SECURITY.md](/services/audio/SECURITY.md).

## Security Boundaries & Threat Model

### Process type & sandbox

Because this directory links into multiple process types, the active threat
model depends on which side is executing:

- **Backend side (Audio Service / Browser, OS audio access):**
  [audio_manager.h](/media/audio/audio_manager.h),
  [audio_io.h](/media/audio/audio_io.h), platform OS backend subdirectories,
  output dispatch/resampling, debug writers, and loopback helpers. Hosting and
  sandboxing follow [/services/audio/SECURITY.md](/services/audio/SECURITY.md)
  (including unsandboxed out-of-process and in-process Browser platforms).
- **Client side (sandboxed Renderer, or trusted Browser/utility caller):**
  [audio_output_device.h](/media/audio/audio_output_device.h),
  [audio_input_device.h](/media/audio/audio_input_device.h),
  `AudioDeviceThread`, and silent/clockless sinks. In a Renderer, these run
  inside the strongly sandboxed Renderer process with no direct OS audio
  access. Trusted callers also use `AudioInputDevice` and `AudioDeviceThread`;
  see [/services/audio/SECURITY.md](/services/audio/SECURITY.md) for the
  sandboxed-service-to-Browser direction.
- **Standalone codec and asset handlers:**
  [audio_opus_encoder.h](/media/audio/audio_opus_encoder.h) (`libopus`) encodes
  PCM, including web-supplied PCM, in its caller's process (not always
  sandboxed; see Accepted Risks below).
  [wav_audio_handler.h](/media/audio/wav_audio_handler.h) and
  [flac_audio_handler.h](/media/audio/flac_audio_handler.h) (`libFLAC`) decode
  only bundled resources or developer-only local test files, not web content.

```text
+-----------------------------------------------------------------------------+
| CLIENT SIDE (Renderer sandbox, or trusted Browser/utility caller)           |
|  AudioOutputDevice, AudioInputDevice, AudioDeviceThread, silent sinks       |
+--------------------------------------+--------------------------------------+
                                       | Shmem + SyncSocket + Mojo IPC
=======================================|========= PROCESS BOUNDARY ============
                                       v (via //services/audio & Browser auth)
+-----------------------------------------------------------------------------+
| BACKEND SIDE (Audio Service / Browser; see //services/audio/SECURITY.md)    |
|  AudioManager, stream dispatch/resampling, loopback, OS audio backends      |
+-----------------------------------------------------------------------------+
```

### Inputs

- **Untrusted:** Web-originated PCM and encoder options passed to
  `AudioOpusEncoder` and Renderer sinks; indirectly, Renderer-originated PCM
  (and passthrough bitstreams when enabled) copied out of shared memory by
  `services/audio`, plus validated `AudioParameters`
  ([audio_parameters_mojom_traits.cc](/media/mojo/mojom/audio_parameters_mojom_traits.cc)).
- **Trusted / Semi-trusted:** Audio Service shared-memory and `SyncSocket`
  pipes (length-checked before mapping on the client side), Browser-authorized
  raw OS `device_id`s and debug-recording `base::File` handles, OS audio
  callbacks and device metadata (including from external peripherals such as
  Bluetooth or network audio devices), and bundled resources.

### Trust relationships

**Defends against a compromised Renderer:**

- **Backend side: Yes**, indirectly through `services/audio` and Browser
  brokers. Platform streams must safely handle valid `AudioParameters` and PCM
  clipped per stream by `services/audio` (and, where enabled, length-bounded
  opaque passthrough bitstreams), while trusting `services/audio` and Browser
  brokers for device/loopback authorization and debug file provenance.
- **Client side: No** when running in a Renderer, since a compromised Renderer
  already controls this code. Authoritative checks live in the Browser and
  [/services/audio/](/services/audio/).
- **Caller responsibility:** `media/audio` does not enforce web-origin checks,
  CORS, or Permissions Policy; Blink and Browser callers enforce those.

### Rule of Two

Under [/docs/security/rule-of-2.md](/docs/security/rule-of-2.md), backend
resampling and OS streams handle raw PCM (and, where enabled, opaque
length-bounded passthrough bitstreams forwarded to OS audio APIs) rather than
parsing web containers or codecs. Because backends run unsandboxed or
in-process in the Browser on some platforms (see
[/services/audio/SECURITY.md](/services/audio/SECURITY.md)), complex parsing of
untrusted web or network input must not be added here. `AudioOpusEncoder`
inherits its caller's sandbox (see below for the unsandboxed ChromeOS recording
service path), and the WAV and FLAC handlers do not parse web content.

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- **Real-time callback lifetime:** Backends and callers must uphold the stream
  and callback contracts in [audio_io.h](/media/audio/audio_io.h) (output
  `Stop()` is synchronous; input `Stop()` may not take effect immediately) and
  the threading rules in [audio_manager.h](/media/audio/audio_manager.h).
  Callback state must outlive OS stream teardown, including on error and OS
  device-change paths. On the client side, `Stop()` joins `AudioDeviceThread`
  before returning.
- **Buffer sizing and FIFO bounds:** Platform backends and resampler FIFOs must
  handle any valid `AudioParameters` and hardware buffer-size or sample-rate
  changes without out-of-bounds access. Client callbacks must not wrap
  `AudioBus` views past their shared-memory mapping.
- **OS access, loopback, and debug files:** Direct OS audio and loopback access
  stays on the backend side, platform loopback must honor caller-selected
  targets without memory corruption or cross-target leakage, and debug writers
  only write to Browser-opened `base::File` handles they receive.
- **Historical vulnerability queries:** Past vulnerabilities in this component
  can be queried in the
  [Chromium issue tracker](https://issues.chromium.org/issues?q=componentid:1456755+type:vulnerability)
  (`componentid:1456755 type:vulnerability`, per `DIR_METADATA`).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Client-side bypasses within a compromised Renderer:** Bypassing client-side
  checks in `AudioOutputDevice`, `AudioInputDevice`, or silent/clockless sinks
  from within an already-compromised Renderer without crossing a process
  boundary. Authoritative checks live in the Browser and
  [/services/audio/](/services/audio/). Memory-safety bugs in Renderer-side
  classes reachable from web content, or in backend code reachable across a
  process boundary, remain in scope.
- **Direct C++ precondition violations on backend APIs:** Calling
  `AudioManager`, loopback helpers, or platform stream methods directly with
  arbitrary raw `device_id`s, invalid `AudioParameters`, or out-of-order
  lifecycle calls that no production path (web content, a compromised Renderer,
  or OS audio/device events) can produce. Memory corruption or unauthorized
  device/loopback access reachable through a production path remains in scope.
- **Trusted-only asset parsers (`WavAudioHandler` / `FlacAudioHandler`):**
  Malformed WAV or FLAC inputs to `WavAudioHandler` or `FlacAudioHandler`
  requiring attacker control over bundled resources (such as
  `ui::ResourceBundle` assets) or developer-only switches (such as
  `--use-file-for-fake-audio-capture`), unless reachable from untrusted input
  under shipping defaults.

## Design Justifications & Accepted Risks

- **OS audio stack and driver trust boundary:** Platform backends invoke OS
  audio APIs and load system audio libraries/plugins needed for hardware
  access. Attacks that need a locally installed malicious driver, plugin, or
  audio configuration are out of scope. OS audio daemon or driver bugs that web
  content or a compromised Renderer can reach through data Chromium forwards
  (PCM, stream parameters, or passthrough bitstreams) remain reportable.
- **Unsandboxed Opus encoding in the ChromeOS recording service:** The ChromeOS
  recording service runs with `kNoSandbox` and passes captured audio through
  `AudioOpusEncoder` (`libopus`). Mitigated by fixed encoder options and by
  `AudioOpusEncoder` clipping PCM before it reaches `libopus`; memory
  corruption in `libopus` reachable from captured audio remains in scope.
- **ScreenCaptureKit swizzler on macOS < 15:**
  [screen_capture_kit_swizzler.mm](/media/audio/mac/screen_capture_kit_swizzler.mm)
  bypasses an in-process preliminary TCC check so the Audio Service sandbox
  does not need TCC daemon access; system services still enforce TCC
  permissions externally.
- **Lock-free shared-memory wrapping on real-time client threads:** Client
  callbacks wrap shared-memory regions directly into `AudioBus` views and
  synchronize with `services/audio` via `SyncSocket` and atomic flags to avoid
  blocking or allocating on real-time threads. Mitigated by checking mapping
  bounds and alignment at setup while `services/audio` validates and sanitizes
  Renderer-written memory.
- **Idle physical output stream pooling:** Idle physical output streams stay
  open briefly after stop and are reused across clients with matching device
  and format parameters to avoid hardware open/close latency and pops. Physical
  streams pull only freshly provided output data, and teardown stops callbacks
  synchronously before returning a stream to the pool.

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).

## Further Documentation

- [Media Audio README](/media/audio/README.md): Architecture overview, real-time
  thread rules, and platform backend summary.
- [Audio Service Security Model](/services/audio/SECURITY.md): Process and
  sandbox model, Mojo control plane, and shared-memory data pipe boundaries.
- [Blink Platform Audio Security Model](/third_party/blink/renderer/platform/audio/SECURITY.md):
  Renderer-side audio DSP and FFT FFI security contract.
- [Web Audio Security Model](/third_party/blink/renderer/modules/webaudio/SECURITY.md):
  Renderer-side Web Audio API and `AudioWorklet` contract.
- [Browser Web Audio Security Model](/content/browser/media/webaudio/SECURITY.md):
  Browser-side `AudioContextManager` audibility reporting (does not cover
  stream brokers).
