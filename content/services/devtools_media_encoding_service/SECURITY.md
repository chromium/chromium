# DevTools Media Encoding Service Security

`//content/services/devtools_media_encoding_service/` runs in a dedicated sandboxed Utility process (`Sandbox::kUtility`) with no direct filesystem or network access to encode captured video and audio for DevTools, defending the Browser process against untrusted media content and compromised renderers. It inherits [Content Security Guidance](/content/SECURITY.md), the [CDP Security Framework](/third_party/blink/public/devtools_protocol/SECURITY.md), and [Security for Agents](/docs/security/security-for-agents.md).

## Security Boundaries

*   **Browser-only binding and `Sandbox::kUtility` containment:** Only Browser-process DevTools handlers (such as media recording and tracing capture) launch and call the service (never exposed to renderers), all video/audio encoding and container muxing runs inside `Sandbox::kUtility` with invalid recording option combinations rejected, and Browser clients treat returned encoded output as opaque bytes.

## Local Non-Bugs

*   **Safe Utility-process crashes and unmediated synthetic IPC inputs:** Safe `CHECK` or OOM terminations inside `Sandbox::kUtility` without memory corruption or Browser impact, and unit-test harnesses feeding synthetic Mojo calls or malformed media buffers that Browser-process DevTools callers (such as media recording and tracing handlers) cannot produce.
