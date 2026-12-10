# Web Audio Security Model (`/third_party/blink/renderer/modules/webaudio`)

This module implements the Web Audio API in the sandboxed Renderer process. It
manages real-time and offline audio graphs, runs `AudioWorklet` scripts, and
delegates low-level DSP and audio decoding to
[/third_party/blink/renderer/platform/audio/](/third_party/blink/renderer/platform/audio/).
It communicates with the Browser process over Mojo IPC for audibility
reporting, media-player ducking, output device enumeration, and permission
queries, and acquires output audio streams indirectly through the platform
audio layer. Its core invariant: untrusted graphs and scripts stay inside the
Renderer sandbox, tainted cross-origin media elements output silence, and
Browser code authorizes non-default output devices and blocks prerendered
audio output.

## Scope

This contract covers
[/third_party/blink/renderer/modules/webaudio/](/third_party/blink/renderer/modules/webaudio/)
and its subdirectories (excluding unit tests and test helpers under
[/third_party/blink/renderer/modules/webaudio/testing/](/third_party/blink/renderer/modules/webaudio/testing/)).

## Security Boundaries & Threat Model

### Process type & sandbox

Runs in the strongly sandboxed Renderer process on all Blink platforms. It has
no direct file system, network, or OS audio device access. On Android, Site
Isolation is partial on Chrome and inactive on Android WebView (see
[/docs/security/compromised-renderers.md](/docs/security/compromised-renderers.md)).

- **Exposed contexts:** Most Web Audio interfaces are exposed to DOM `Window`
  contexts; `AudioWorkletGlobalScope` and `AudioWorkletProcessor` are exposed
  only in `AudioWorklet` contexts. Dedicated, Shared, and Service Workers are
  not exposed.
- **Secure contexts:** `AudioWorklet`, output device selection (`sinkId`,
  `onsinkchange`, `setSinkId`), and the `AudioPlaybackStats` interface
  require a secure context.
- **Thread topology & priority isolation:** Runs a 2-thread model by default
  (Main Thread + `AudioDeviceThread`) and expands to a 3-thread model when
  `AudioWorklet` is active (adding a dedicated `AudioWorkletThread` V8
  isolate; see
  [audio_destination_lifetime_threading.md](/third_party/blink/renderer/platform/audio/docs/audio_destination_lifetime_threading.md)
  for audio-thread naming). Outermost main-frame real-time contexts use a
  bounded pool of `RealtimeAudioWorkletThread` instances (falling back to a
  shared thread, with thread priority subject to OS sandbox limits); subframes
  share a lower-priority `SemiRealtimeAudioWorkletThread`; `OfflineAudioContext`
  uses an offline render thread or shared `OfflineAudioWorkletThread` without
  connecting to the Audio Service.
- **DevTools:** Read-only graph metadata and callback timing inspection runs
  through
  [inspector_web_audio_agent.h](/third_party/blink/renderer/modules/webaudio/inspector_web_audio_agent.h)
  without exposing raw PCM samples or mutating graph state.

The rendering and process boundaries follow this topology:

```text
+----------------------------------------------------------------------------+
|                        SANDBOXED RENDERER PROCESS                          |
|                                                                            |
|  +------------------------------------------------------------+            |
|  | Main Thread (DOM / V8 / Oilpan GC)                         +----------+ |
|  |  AudioContext, AudioNode, AudioWorklet (Oilpan heap)       |          | |
|  |  Graph wiring (GraphLock), lifecycle, deferred teardown    |          | |
|  +-----------------------------+------------------------------+          | |
|                                | GraphLock / cross-thread tasks          | |
|                                v                                         | |
|  +------------------------------------------------------------+          | |
|  | Ref-Counted Audio Graph (non-Oilpan)                       |          | |
|  |  DeferredTaskHandler (GraphLock), AudioHandler,            |          | |
|  |  AudioParamHandler, MediaStream/MediaElement bridges       |          | |
|  +---------------+-----------------------------+--------------+          | |
|                  ^                             ^                         | |
|   2-thread mode  | pulls graph   3-thread mode | pulls graph + runs JS   | |
|   (default)      | directly      (AudioWorklet)|                         | |
|  +---------------+-----------+   +-------------+-------------+           | |
|  | AudioDeviceThread         |   | AudioWorkletThread (V8)   |           | |
|  |  AudioDestination         |-->|  Realtime (main frame) /  |   Mojo    | |
|  |  (PushPullFIFO)           |   |  SemiRealtime (subframe)  |   IPC     | |
|  |  RendererWebAudioDevice   |<--|  Untrusted JS/Wasm        | (Main /   | |
|  |  AudioOutputDevice        |   +---------------------------+  IO thr)  | |
|  +-------------+-------------+    top: task/wait; btm: FIFO              | |
|                |                                                         | |
|                |  Note: OfflineAudioContext has no AudioDeviceThread     | |
|                |  or Audio Service; it pulls on an Offline render        | |
|                |  thread or OfflineAudioWorkletThread.                   | |
+----------------|---------------------------------------------------------|-+
                 | Shmem PCM + SyncSocket                                  |
=================|========== PROCESS / TRUST BOUNDARY =====================|==
                 v                                                         v
+----------------------------------+   +-------------------------------------+
| Audio Service / OS Audio         |   | Browser Process (authoritative)     |
|  Authorized output stream only   |<--|  RendererAudioOutputStreamFactory   |
|  (no direct OS access in         |   |  (sinkId auth), AudioContextManager |
|   Renderer; silent sink stays    |   |  (audibility), MediaDevices,        |
|   in-process via NullAudioSink)  |   |  Permissions, MediaPlayerHost       |
+----------------------------------+   +-------------------------------------+
```

### Inputs

- **Untrusted:** JavaScript arguments, WebIDL audio parameters, `ArrayBuffer`
  decode inputs, `AudioWorklet` module scripts (fetched with the
  `"audioworklet"` destination), serialized `AudioWorkletNodeOptions` and
  `MessagePort` payloads, and cross-origin `HTMLMediaElement` or `MediaStream`
  sources.
- **Trusted:** Mojo replies and browser commands received by `AudioContext`
  over
  [media_devices.mojom](/third_party/blink/public/mojom/mediastream/media_devices.mojom),
  [permission.mojom](/third_party/blink/public/mojom/permissions/permission.mojom),
  and
  [media_player.mojom](/media/mojo/mojom/media_player.mojom)
  (audio ducking volume multiplier only), plus audio stream setup acquired
  indirectly through
  [renderer_audio_output_stream_factory.mojom](/third_party/blink/public/mojom/media/renderer_audio_output_stream_factory.mojom).

### Trust relationships

**Defends against a compromised Renderer:** No. This code runs in the Renderer
process. Authoritative Browser enforcement lives across three boundaries:

- **Audibility, playback state, and ducking:**
  [/content/browser/media/webaudio/](/content/browser/media/webaudio/)
  over
  [audio_context_manager.mojom](/third_party/blink/public/mojom/webaudio/audio_context_manager.mojom)
  (caps tracked contexts per Mojo connection, verifies active frames with
  playing audio, and rejects duplicate active context IDs) and
  [media_web_contents_observer.h](/content/browser/media/media_web_contents_observer.h)
  over
  [media_player.mojom](/media/mojo/mojom/media_player.mojom).
- **Output device authorization and prerendering:**
  [/content/browser/renderer_host/media/](/content/browser/renderer_host/media/)
  via
  [render_frame_audio_output_stream_factory.h](/content/browser/renderer_host/media/render_frame_audio_output_stream_factory.h)
  and
  [audio_output_authorization_handler.h](/content/browser/renderer_host/media/audio_output_authorization_handler.h).
  Browser code authorizes non-default devices via `speaker-selection` or
  `microphone` permission and Permissions Policy, translates per-origin HMAC
  device IDs to raw OS IDs, and blocks audio output during prerendering
  (`kDisallowAudioOutputDuringPrerendering`).
- **Device enumeration and permissions:** Browser `MediaDevices` and
  `PermissionService` hosts enforce origin permissions and HMAC-hash output
  device IDs per origin before returning results to the Renderer.

In an uncompromised Renderer, cross-origin `HTMLMediaElement` inputs fail
closed to silence unless CORS permits access (see
[media_element_audio_source_handler.h](/third_party/blink/renderer/modules/webaudio/media_element_audio_source_handler.h)),
whereas `MediaStreamAudioSourceNode` relies on upstream `MediaStream` capture
and origin checks (see
[media_stream_audio_source_handler.h](/third_party/blink/renderer/modules/webaudio/media_stream_audio_source_handler.h)).
Cross-site isolation relies on Site Isolation and Browser origin checks.

### Hardware FTZ/DAZ, V8, and AudioWorklet

Real-time and offline C++ DSP rendering runs under `DenormalDisabler`, which
enables hardware flush-to-zero / denormals-are-zero (FTZ/DAZ) on x86 and ARM to
prevent subnormal slowdowns (see
[denormal_disabler.h](/third_party/blink/renderer/platform/audio/denormal_disabler.h)).
V8 requires strict IEEE-754 floating-point semantics, including subnormal
values, so entering V8 with FTZ/DAZ active violates V8 invariants.

- **Sole V8 entry inside `DenormalDisabler`:** `AudioWorkletProcessor` is the
  only V8 execution path reachable inside audio-thread DSP rendering (see
  [audio_worklet_processor.h](/third_party/blink/renderer/modules/webaudio/audio_worklet_processor.h)
  and
  [audio_worklet_global_scope.h](/third_party/blink/renderer/modules/webaudio/audio_worklet_global_scope.h)).
  It runs on a dedicated worklet V8 isolate, wraps JS/Wasm render callbacks
  with `DenormalEnabler` (restoring IEEE-754 denormal handling on entry and
  FTZ/DAZ on exit), suppresses microtasks during render callbacks, and copies
  PCM samples through V8 `Float32Array` buffers inside frozen port and
  parameter containers (never aliasing internal `AudioBus` memory) with
  detachment checks before copy-back.
- **Other JS callbacks stay outside FTZ/DAZ:** `ScriptProcessorNode` events,
  `decodeAudioData` callbacks, promise resolutions, and DOM events dispatch on
  the Main Thread outside `DenormalDisabler` (see
  [script_processor_handler.h](/third_party/blink/renderer/modules/webaudio/script_processor_handler.h)).
  Posted worklet control tasks (such as `MessagePort` delivery and processor
  setup) also run outside `DenormalDisabler`.
- **Defensive invariant:** Any V8-reentrant path reachable from audio-thread
  DSP rendering must restore IEEE-754 denormal handling before entering V8.
  FTZ/DAZ state leaks into V8 are in-scope security boundaries, not
  out-of-scope numerical artifacts.

### Rule of Two

Complex C++ audio graph processing and `AudioWorklet` script execution on
untrusted web input run inside the strongly sandboxed Renderer process,
satisfying the Rule of Two via sandboxing. Low-level DSP, encoded audio
decoding, and Rust FFT FFI live in
[/third_party/blink/renderer/platform/audio/](/third_party/blink/renderer/platform/audio/).

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- **Cross-origin media tainting:** Zeroes audio from `HTMLMediaElement` sources
  that fail CORS checks and fails closed on source changes so uncompromised
  scripts cannot read cross-origin samples (see
  [media_element_audio_source_handler.h](/third_party/blink/renderer/modules/webaudio/media_element_audio_source_handler.h)).
  `MediaStreamAudioSourceNode` relies on upstream `MediaStream` capture
  authorization and tainting.
- **Secure context and Permissions Policy:** Gates `AudioWorklet` and output
  device selection on secure contexts, checks `speaker-selection` in
  `setSinkId()`, and enforces `media-playback-while-not-visible` to interrupt
  hidden frames (see
  [audio_context.h](/third_party/blink/renderer/modules/webaudio/audio_context.h)
  and
  [audio_worklet.h](/third_party/blink/renderer/modules/webaudio/audio_worklet.h)).
  Authoritative device authorization and prerender blocking run in the Browser
  process.
- **AudioWorklet script, buffer, and FPU isolation:** Isolates user
  `AudioWorkletProcessor` JS/Wasm on a dedicated worklet V8 isolate with copied
  PCM buffers, suppressed microtasks, detachment checks, and `DenormalEnabler`
  FPU restoration around V8 entry (detailed under
  `Hardware FTZ/DAZ, V8, and AudioWorklet` above; see
  [audio_worklet_processor.h](/third_party/blink/renderer/modules/webaudio/audio_worklet_processor.h)).
- **Oilpan GC and audio-thread ownership separation:** Keeps DOM node wrappers
  on the Main Thread Oilpan heap while rendering threads traverse thread-safe
  ref-counted `AudioHandler` graphs synchronized by a graph lock,
  double-buffered routing snapshots, and deferred main-thread orphan teardown
  (see
  [audio_handler.h](/third_party/blink/renderer/modules/webaudio/audio_handler.h)
  and
  [deferred_task_handler.h](/third_party/blink/renderer/modules/webaudio/deferred_task_handler.h)).
  Audio-thread references back to `BaseAudioContext` and worklet-heap
  `AudioWorkletProcessor` objects are bounded by stopping rendering and
  clearing orphan references on main-thread teardown. `MediaStream` bridges
  decouple push-driven tracks from pull-driven graph teardown via a locked
  source FIFO (see
  [media_stream_audio_source_handler.h](/third_party/blink/renderer/modules/webaudio/media_stream_audio_source_handler.h)
  and
  [webaudio_media_stream_audio_sink.h](/third_party/blink/renderer/modules/mediastream/webaudio_media_stream_audio_sink.h))
  and a detachable destination consumer proxy (see
  [media_stream_audio_destination_handler.h](/third_party/blink/renderer/modules/webaudio/media_stream_audio_destination_handler.h)
  and
  [webaudio_media_stream_source.h](/third_party/blink/renderer/platform/mediastream/webaudio_media_stream_source.h)).
- **Untrusted decode buffer transfer and WebIDL bounds:** Detaches and
  transfers the caller's `ArrayBuffer` before off-thread sandboxed decoding in
  `decodeAudioData` to prevent concurrent JS mutation (see
  [base_audio_context.h](/third_party/blink/renderer/modules/webaudio/base_audio_context.h)).
  WebIDL bindings reject `SharedArrayBuffer`-backed views and non-finite scalar
  parameters across the module.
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

- **Renderer-side policy bypass from a compromised Renderer**:
  - **Out of scope**: Bypassing renderer-side autoplay gating,
    `speaker-selection` or `media-playback-while-not-visible` checks, or
    `MediaElementAudioSource` CORS silencing from within the same
    already-compromised Renderer process, without crossing a process boundary.
    Authoritative Browser device and audibility checks live in
    [/content/browser/renderer_host/media/](/content/browser/renderer_host/media/)
    and [/content/browser/media/webaudio/](/content/browser/media/webaudio/).
  - **In scope**: Bypassing these checks from uncompromised web content,
    cross-process or Browser authorization bypasses, CORP/ORB bypasses, and
    Site Isolation bypasses.
- **Intentional silence or fallback on tainting, contention, or detachment**:
  - **Out of scope**: Outputting silence, using default parameter values,
    deferring graph updates by one quantum, or clearing or recreating buffers
    inside the Renderer when a cross-origin media element is tainted, a
    real-time audio callback hits try-lock contention or FIFO underrun, an
    `AudioWorklet` processor throws or fails setup, or page script detaches an
    active `ArrayBuffer` (intended error recovery, not an integrity bypass).
  - **In scope**: Memory-safety issues, use-after-free, out-of-bounds access,
    uninitialized memory disclosure, or non-zero cross-origin sample leaks on
    these paths.
- **Expected feature disablement under policy**:
  - **Out of scope**: Rejecting `setSinkId`, interrupting playback, deferring
    `resume()`, or keeping an `AudioContext` suspended when
    `speaker-selection`, `media-playback-while-not-visible`, prerendering, or
    autoplay policy disallows playback.
  - **In scope**: Selecting an unauthorized output device, bypassing Browser
    device authorization or prerendering blocks, or bypassing policy checks
    from uncompromised web content.
- **Spec-allowed numerical artifacts and non-corrupting sample races**:
  - **Out of scope**: Unstable `IIRFilterNode` or `BiquadFilterNode` feedback
    producing non-finite (`NaN` or `Infinity`) audio samples, or audio sample
    tearing caused by same-context script mutating an active `AudioBuffer` or
    reading lock-free `AnalyserNode` snapshots without triggering a memory
    error.
  - **In scope**: Out-of-bounds indexing, non-finite-to-integer clamping
    vulnerabilities, V8 execution under hardware FTZ/DAZ, use-after-free,
    uninitialized memory exposure, or memory corruption triggered by non-finite
    samples or concurrent buffer writes.

## Design Justifications & Accepted Risks

*(None currently identified.)*

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).

## Further Documentation

- [AudioDestination lifetime and threading](/third_party/blink/renderer/platform/audio/docs/audio_destination_lifetime_threading.md):
  Audio-thread ownership, `LocalFrameToken` handling, and single- vs.
  dual-audio-thread models.
- [AudioContextManager Mojo interface](/third_party/blink/public/mojom/webaudio/audio_context_manager.mojom):
  Renderer-to-Browser audibility and context lifecycle notifications.
- [RendererAudioOutputStreamFactory Mojo interface](/third_party/blink/public/mojom/media/renderer_audio_output_stream_factory.mojom):
  Browser-authorized audio output stream acquisition.
- [MediaPlayer Mojo interface](/media/mojo/mojom/media_player.mojom):
  Browser-to-Renderer playback observation and audio ducking control.
