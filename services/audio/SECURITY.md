# Audio Service Security Model (`/services/audio`)

This service implements Chromium's Audio Service (`audio.mojom.AudioService`)
on top of [/media/audio/](/media/audio/), managing OS audio devices, playback
and capture streams, cross-tab mixing and loopback, server-side audio
processing, and debug recording. Its core invariant: privileged service and
factory interfaces are only given to trusted processes, Browser brokers
authorize devices, sessions, and loopback groups, and Renderer-reachable stream
controls and shared-memory/`SyncSocket` data pipes are treated as untrusted.

## Scope

This contract covers [/services/audio/](/services/audio/) and its
subdirectories, including the trusted C++ client helpers in
[/services/audio/public/cpp/](/services/audio/public/cpp/), and excludes unit
tests, mocks, fakes, and test helpers such as
[/services/audio/test/](/services/audio/test/).

The Browser-side launcher lives in
[/content/browser/audio/](/content/browser/audio/) (see
[/content/browser/audio/SECURITY.md](/content/browser/audio/SECURITY.md)).
Renderer-facing authorization and stream brokers live in
[/content/browser/renderer_host/media/](/content/browser/renderer_host/media/)
and [/content/browser/media/](/content/browser/media/). Low-level OS backends
and client IPC device classes live in [/media/audio/](/media/audio/) (see
[/media/audio/SECURITY.md](/media/audio/SECURITY.md)).

## Security Boundaries & Threat Model

### Process type & sandbox

Hosting and sandboxing vary by platform. For current defaults, check
`kAudioServiceOutOfProcess` and `kAudioServiceSandbox` in
[content_features.cc](/content/public/common/content_features.cc) (checked in
[audio_service.cc](/content/browser/audio/audio_service.cc) and
`ShouldSandboxAudioService()` in
[content_browser_client.cc](/content/public/browser/content_browser_client.cc);
embedders and enterprise policy can also override them). Note that
[/docs/security/process-sandboxes-by-platform.md](/docs/security/process-sandboxes-by-platform.md)
lists `kAudio` as sandboxed without these per-platform differences.

- **Out-of-process utility (`kAudio` sandbox):** Currently Windows and macOS
  (retains OS audio driver/daemon allowances for hardware access).
- **Out-of-process utility (unsandboxed by default):** Currently Linux
  ([crbug.com/40579955](https://crbug.com/40579955)).
- **In-process in the unsandboxed Browser:** Platforms where out-of-process
  hosting is disabled (currently Android, ChromeOS, Fuchsia, and Blink-based
  iOS).
- **Shared across all origins:** A single instance serves all Renderers and
  tabs on every platform. Compromising it exposes cross-origin audio and OS
  devices everywhere, and yields unsandboxed or Browser-process execution on
  non-sandboxed platforms.

```text
+-----------------------------------+   +-------------------------------------+
| SANDBOXED RENDERER(S) (UNTRUSTED) |   | BROWSER PROCESS (AUTHORITATIVE)     |
|                                   |   |                                     |
|  Audio client (//media/audio)     |-->|  Origin, permission & session auth  |
|                                   |<--|  Device-ID hashing & stream brokers |
|  Forwarded stream endpoints only: |   |                                     |
|   - Stream & processor controls   |   |  Privileged endpoints only:         |
|   - Shared memory + SyncSocket    |   |   - AudioService & sub-interfaces   |
|     data pipe (per stream)        |   |   - AudioStreamFactory*             |
+-----------------+-----------------+   |   - Muting, switching, observer &   |
                  |                     |     log pipes                       |
                  | Shmem + SyncSocket  +------------------+------------------+
                  | + forwarded Mojo                       | Privileged Mojo
==================|======= PROCESS / TRUST BOUNDARY =======|===================
                  v                                        v
+-----------------------------------------------------------------------------+
| AUDIO SERVICE (sandboxed/unsandboxed OOP or in-process Browser; shared)     |
|                                                                             |
|  Mojo service & stream endpoints, loopback, mixing & audio processing       |
|                               |                                             |
|                               v                                             |
|             media::AudioManager & OS Audio APIs (//media/audio)             |
+-----------------------------------------------------------------------------+
* The Browser also passes AudioStreamFactory to select kPrivilegedUtility
  callers (or wraps it when restricting a utility to output-only streams).
```

### Inputs

- **Untrusted (from Renderers directly, or forwarded by Browser brokers):**
  - Shared-memory audio buffers and `CancelableSyncSocket` signals
    ([audio_data_pipe.mojom](/media/mojo/mojom/audio_data_pipe.mojom)),
    carrying output PCM, passthrough bitstream payloads when enabled, and
    buffer read confirmations.
  - Forwarded stream and processor controls:
    [audio_output_stream.mojom](/media/mojo/mojom/audio_output_stream.mojom)
    (`AudioOutputStream`),
    [audio_input_stream.mojom](/media/mojo/mojom/audio_input_stream.mojom)
    (`AudioInputStream`), and
    [audio_processing.mojom](/media/mojo/mojom/audio_processing.mojom)
    (`AudioProcessorControls`).
  - Renderer-originated creation parameters forwarded by Browser brokers:
    `AudioParameters` (validated in
    [audio_parameters_mojom_traits.cc](/media/mojo/mojom/audio_parameters_mojom_traits.cc)),
    buffer segment counts, and audio-processing settings.
- **Trusted:**
  - Browser calls over
    [audio_service.mojom](/services/audio/public/mojom/audio_service.mojom) and
    sub-interfaces in
    [/services/audio/public/mojom/](/services/audio/public/mojom/), including
    Browser-opened debug-recording `base::File` handles and read-only ML models
    from Optimization Guide.
  - [audio_stream_factory.mojom](/media/mojo/mojom/audio_stream_factory.mojom)
    calls from the Browser and `kPrivilegedUtility` callers it grants an
    unwrapped factory to, carrying Browser-authorized raw `device_id`s
    (including OS loopback targets) and Browser-minted `UnguessableToken`
    `group_id`s.
  - Bundled `ui::ResourceBundle` system sounds decoded in the Browser by
    [/services/audio/public/cpp/sounds/](/services/audio/public/cpp/sounds/),
    and OS audio callbacks and device state from [/media/audio/](/media/audio/).

### Trust relationships

**Defends against a compromised Renderer:** Yes, on all Renderer-reachable
interfaces, forwarded creation parameters, and data pipes. A compromised
Renderer must not corrupt Audio Service (or in-process Browser) memory, access
unauthorized devices or sessions, or read or mute another tab's audio.

- **Browser-enforced authorization:** This service has no concept of web
  origins, frames, or user permissions. Browser brokers enforce device
  permissions, HMAC device-ID translation, and capture sessions, mint
  `group_id`s for loopback and muting isolation, tie stream lifetime to its
  frame or session, and keep muting, switching, observer, and log pipes in the
  Browser.
- **Sandboxed service to Browser:** Where the service runs sandboxed, the
  Browser is more privileged and must not trust the service's Mojo messages or
  shared memory for memory safety.
- **Per-stream data pipes:** Each stream gets its own
  `UnsafeSharedMemoryRegion` and `CancelableSyncSocket`; shared memory is never
  shared between Renderers.
- **Trusted C++ client helpers:** Helpers in
  [/services/audio/public/cpp/](/services/audio/public/cpp/) run in the
  caller's process and call privileged service interfaces without per-origin
  authorization; they must never be used from untrusted Renderers.

### Rule of Two

Under [/docs/security/rule-of-2.md](/docs/security/rule-of-2.md), web container
demuxing and audio decoding happen before audio reaches this service. Untrusted
audio arrives as fixed-layout PCM plus validated `AudioParameters` (or, on
builds with `ENABLE_PASSTHROUGH_AUDIO_CODECS`, opaque length-bounded bitstreams
forwarded to OS audio APIs without decoding here). Server-side audio processing
(WebRTC APM and TFLite inference) operates only on fixed-layout PCM with
trusted Optimization Guide models, and bundled sounds do not come from web
content. Because this service runs unsandboxed or in-process in the Browser on
some platforms, complex parsing of untrusted web or network input must not be
added here.

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- **Privileged interfaces stay out of Renderers:** `AudioService`,
  `AudioStreamFactory`, and management sub-interfaces must never be exposed to
  Renderers. An unwrapped `AudioStreamFactory` is an unrestricted capability;
  only the Browser binds `AudioService` and decides which `kPrivilegedUtility`
  callers receive a factory (and may wrap it for utilities that only need a
  subset of operations). Most `.mojom` interfaces here carry build-time
  `RequireContext` / `AllowedContext` annotations documenting intended callers.
- **Untrusted data pipes and controls:** Shared-memory and `SyncSocket`
  endpoints must tolerate concurrent Renderer writes (TOCTOU / double-fetch),
  malformed headers or bitstream lengths, forged read confirmations, and
  stalled or out-of-order signals without memory corruption. Invalid
  `AudioParameters` fail deserialization in
  [audio_parameters_mojom_traits.cc](/media/mojo/mojom/audio_parameters_mojom_traits.cc);
  invalid stream controls (such as invalid volume or disallowed voice
  isolation) are rejected with `ReportBadMessage()` or clamped. No
  Renderer-supplied parameter or control may cause memory corruption, disclose
  or inject audio across streams, or mute another group.
- **Loopback and muting isolation:** In-service loopback and muting are scoped
  by Browser-minted `group_id`s, and OS system/application loopback is selected
  by Browser-authorized device IDs (or used internally as a system-wide
  echo-cancellation reference when a stream's processing settings request it).
  Cross-group audio disclosure or unauthorized muting reachable from a
  compromised Renderer is in scope.
- **Real-time callback teardown:** Real-time OS, mixer, loopback, and
  audio-processing callbacks must stop before the streams, handlers, or
  shared-memory wrappers they use are destroyed, including on error and OS
  device-change paths.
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

- **Missing origin or permission checks inside `services/audio`:** Calling
  `AudioService`, `AudioStreamFactory`, management sub-interfaces, or
  `public/cpp/` helpers directly without origin, permission, or device-ID
  checks. Authoritative authorization runs in the Browser under
  [/content/browser/renderer_host/media/](/content/browser/renderer_host/media/)
  and [/content/browser/media/](/content/browser/media/). Exposing these
  interfaces to a Renderer or bypassing Browser authorization remains in scope.
- **Privileged-caller inputs and bundled sounds:** Exploits assuming a
  compromised Browser (supplying malicious ML models, debug-recording handles,
  or unauthorized `device_id`/`group_id` values), assuming a compromised
  `kPrivilegedUtility` `AudioStreamFactory` caller without showing how
  untrusted input compromises it, or assuming attacker control over bundled
  `ui::ResourceBundle` system sounds decoded under
  [/services/audio/public/cpp/sounds/](/services/audio/public/cpp/sounds/).
- **Self-stream shared-memory races and expected recovery:** A compromised
  Renderer tearing or writing invalid data (such as `NaN`/`Infinity` or
  oversized bitstream metadata) into its own `ReadWriteAudioDataPipe`, or
  desynchronizing its own `SyncSocket` signaling, so that its own stream clips,
  outputs silence, drops frames, or glitches. Failing stream creation as an
  availability outcome when parameter or stream limits are exceeded is intended
  behavior, and availability effects on other streams (such as glitches,
  starvation on a shared device, or safe termination of the shared service) are
  denial of service. Memory corruption, uninitialized or stale memory
  disclosure, and cross-stream or cross-origin audio disclosure, injection,
  unauthorized muting, or information leaks remain in scope.

## Design Justifications & Accepted Risks

- **Shared-memory and `SyncSocket` data pipes:** Used instead of per-buffer
  Mojo IPC to meet real-time deadlines without allocations or scheduling
  jitter. Input pipes also use `UnsafeSharedMemoryRegion` so the client can
  mark buffer segments read. Mitigated by per-stream point-to-point regions,
  checked sizing, PCM clipping, and bounded buffering.
- **Single shared Audio Service across all origins:** Needed for unified OS
  device management, tab loopback, mixing, and Chrome-wide echo cancellation.
  Echo cancellation feeds mixed playback (or system-wide loopback when a
  stream's processing settings request it) into the canceller as a reference.
  Residual effects on captured audio and echo metrics (`GetStats()`) are an
  accepted trade-off of shared echo cancellation for an authorized capture
  session; reference audio becoming recoverable from a capture pipe (other than
  by acoustic pickup) remains in scope. Mitigated by per-stream data pipes,
  `group_id` scoping, and Browser authorization.
- **Platform hosting and sandboxing asymmetry:** Not all platforms run the
  service out-of-process or sandboxed yet (for example, Linux sandboxing is
  tracked in [crbug.com/40579955](https://crbug.com/40579955)). Mitigated by
  keeping untrusted container and codec parsing out of this service and
  defending all Renderer-reachable inputs as if targeting an unsandboxed
  process.

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).

## Further Documentation

- [Audio Service README](/services/audio/README.md): Service overview and client
  entry points.
- [Media Audio Security Model](/media/audio/SECURITY.md): Split-process security
  contract for `AudioManager`, platform backends, and client devices.
- [Blink Platform Audio Security Model](/third_party/blink/renderer/platform/audio/SECURITY.md):
  Renderer-side audio DSP and FFT FFI security contract.
- [Web Audio Security Model](/third_party/blink/renderer/modules/webaudio/SECURITY.md):
  Renderer-side Web Audio API and `AudioWorklet` contract.
- [Browser Web Audio Security Model](/content/browser/media/webaudio/SECURITY.md):
  Browser-side `AudioContextManager` audibility reporting (does not cover
  stream brokers).
