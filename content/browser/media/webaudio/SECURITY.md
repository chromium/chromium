# Browser Web Audio Security Model (`/content/browser/media/webaudio`)

This component hosts the Browser-side Mojo endpoint for Web Audio audibility
and context lifecycle reporting. It receives notifications from sandboxed
Renderer processes, forwards audible playback start and stop events to
`WebContents` observers, and records UMA and UKM metrics. Its core invariant:
every notification is attributed to the frame that bound the receiver, so a
compromised Renderer cannot report audibility for a frame hosted in another
Renderer process. See
[/third_party/blink/renderer/modules/webaudio/SECURITY.md](/third_party/blink/renderer/modules/webaudio/SECURITY.md)
for the Renderer-side Web Audio security model and
[/content/SECURITY.md](/content/SECURITY.md) for the shared `/content` threat
model.

## Scope

This contract covers
[/content/browser/media/webaudio/](/content/browser/media/webaudio/) and its
subdirectories (excluding unit and browser tests).

## Security Boundaries & Threat Model

### Process type & sandbox

Runs in the unsandboxed Browser process on all Blink platforms, with full
profile and OS privilege. Only document frames bind this interface; workers
do not. Receivers run on the Browser UI thread, and binding is deferred during
prerendering.

### Inputs

- **Untrusted:** IPC messages sent by sandboxed Renderer processes over
  [audio_context_manager.mojom](/third_party/blink/public/mojom/webaudio/audio_context_manager.mojom):
  context creation and closure, plus audible playback start and stop, each
  keyed by a Renderer-chosen context ID. The Renderer computes audibility.
- **Trusted:** Frame lifecycle state, Browser-brokered audio output stream
  tracking, and UKM source IDs computed by the Browser process in
  [/content/browser/](/content/browser/).

### Trust relationships

**Defends against a compromised Renderer:** Yes. At the renderer trust
boundary, the Browser process attributes every notification to the frame that
bound the receiver (the interface carries only context IDs). It forwards an
audible playback start only for a context ID created on the same Mojo
connection while that frame is active (not prerendering, in the back/forward
cache, or pending deletion) and has a Browser-brokered audio output stream,
and rejects a repeated start for a context ID that is already audible on that
connection. Stops are forwarded only for contexts with an accepted start,
including after the frame leaves the active state (see
[audio_context_manager_impl.h](/content/browser/media/webaudio/audio_context_manager_impl.h)).

### Rule of Two

This component processes only fixed-width integer context IDs over
schema-validated Mojo IPC and performs no complex parsing or audio decoding in
the Browser process.

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- **Document-scoped receivers:** Each receiver is tied to one document of its
  `RenderFrameHost` and is destroyed on cross-document navigation, frame
  deletion, or Mojo disconnect, so notifications are never attributed to a
  later document in the same frame. Receivers stay alive in the back/forward
  cache, and teardown records pending audible time to UKM without forwarding
  a stop (see
  [document_service.h](/content/public/browser/document_service.h)).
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

- **Ignored notifications for unknown context IDs, inactive frames, or
  over-cap connections**:
  - **Out of scope**: The Browser process silently ignoring, per Mojo
    connection, a context creation that repeats a tracked ID or exceeds the
    tracking cap; an audible playback start, stop, or close for a context ID
    not created (or already closed) on that connection; or an audible playback
    start from a frame that is inactive or has no Browser-brokered audio output
    stream (intended boundary filtering, not an integrity bypass).
  - **In scope**: Browser-process memory-safety issues (such as out-of-bounds
    access or use-after-free) in these handlers, attributing audibility to a
    frame hosted in another Renderer process, or forwarding an audible
    playback start from an inactive document so that it affects an active
    document in a different, cross-site process (see
    [/content/SECURITY.md](/content/SECURITY.md)).

## Design Justifications & Accepted Risks

*(None currently identified.)*

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).

## Further Documentation

- [Compromised renderer threat model](/docs/security/compromised-renderers.md):
  Browser-side defenses expected against a compromised Renderer.
- [Process model and Site Isolation](/docs/process_model_and_site_isolation.md):
  How frames map to Renderer processes, including partial Site Isolation on
  Android.
