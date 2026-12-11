# Security Model for Safe Browsing Extension Telemetry (`/chrome/browser/safe_browsing/extension_telemetry`)

Safe Browsing Extension Telemetry runs in the Browser process on desktop
platforms. It serves two roles:

- **Primary role (telemetry):** Collects extension signals and off-store
  extension file data on a best effort basis for Enhanced Safe Browsing (ESB)
  users and managed enterprise profiles.
- **Secondary role (ESB enforcement):** Applies backend verdicts to disable or
  re-enable installed off-store extensions.

Telemetry collection is not a process isolation boundary. This threat model
focuses on Browser process memory safety and off-store verdict enforcement. See
[/extensions/SECURITY.md](/extensions/SECURITY.md) and
[/extensions/docs/security_faq.md](/extensions/docs/security_faq.md) for the
extension security model.

## Scope

This security model covers
[/chrome/browser/safe_browsing/extension_telemetry/](/chrome/browser/safe_browsing/extension_telemetry/)
and its subdirectories (excluding unit and browser tests).

## Security Boundaries & Threat Model

### Process type & sandbox

- Runs in the unsandboxed Browser process on Windows, macOS, Linux, and
  ChromeOS, with access to the user profile, extension directories, and the
  network via the Network Service.
- Signal collection, aggregation, and verdict dispatch run on the UI thread.
  Persistence, off-store file hashing, and command line extension inspection run
  on blocking ThreadPool sequences (see
  [/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_service.h](/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_service.h)).
- Instantiated for regular and Enterprise Isolated Mode profiles; skipped for
  Incognito, Guest, System, and ChromeOS Ash internal profiles (see
  [/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_service_factory.h](/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_service_factory.h)).

### Inputs

- **Untrusted:**
  - Extension network telemetry (normally `http:`, `https:`, `ws:`, `wss:` from
    renderer throttles) over `ExtensionWebRequestReporter`
    ([/components/safe_browsing/content/common/safe_browsing.mojom](/components/safe_browsing/content/common/safe_browsing.mojom)).
  - Renderer Activity Log messages (primarily DOM activity) over
    [/extensions/common/mojom/renderer_host.mojom](/extensions/common/mojom/renderer_host.mojom).
  - Extension arguments (URLs, scripts, cookie queries, declarativeNetRequest
    rules, and JS call stacks) from Browser extension APIs.
  - Off-store extension manifests and `.js`, `.html`, and `.css` files read from
    disk, including `--load-extension` paths.
  - `ExtensionTelemetryReportResponse` payloads returned via the Network
    Service.
  - Cached off-store file metadata in preferences and persisted reports on disk
    (untrusted for Browser memory safety on ingest and read back).
- **Trusted:**
  - Other browser preferences and enterprise policies (ESB opt-in and enterprise
    reporting settings).
  - Browser `ExtensionRegistry` and `ExtensionPrefs` metadata, including Web
    Store and component installation flags.
  - Browser password reuse, Omnibox, and SERP navigation observations (though
    extensions and web content can influence Default Search Engine settings and
    navigations).
  - OAuth tokens for the signed-in primary account (or cookies when no token is
    returned).

### Trust relationships

**Defends against a compromised Renderer:** No. Extension Telemetry is a best
effort detection system, not a process isolation boundary (see
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and
[/docs/security/compromised-renderers.md](/docs/security/compromised-renderers.md)).
Browser process memory safety on all renderer IPC inputs remains in scope.

Caller contexts:

- **Renderer processes (`ExtensionWebRequestReporter`):** Any renderer in a
  browsing profile can bind this interface even when telemetry is unavailable or
  disabled (see
  [/chrome/browser/safe_browsing/extension_telemetry/extension_web_request_reporter_impl.h](/chrome/browser/safe_browsing/extension_telemetry/extension_web_request_reporter_impl.h)).
  The endpoint intentionally skips renderer-to-extension ownership checks, URL
  scheme validation, and `mojo::ReportBadMessage()`. Messages are dropped when
  telemetry is unavailable or disabled, and `ExtensionTelemetryService` discards
  uninstalled extension IDs and retains only the URL host.
- **Activity Log (enterprise only):** [/extensions/](/extensions/) checks
  renderer-to-extension association (terminating the renderer via
  `ReportBadMessage()` on mismatch) before forwarding messages to
  [/chrome/browser/safe_browsing/extension_telemetry/activity_log_ingester.h](/chrome/browser/safe_browsing/extension_telemetry/activity_log_ingester.h),
  while DOM action details remain untrusted and telemetry-only.
- **Enterprise Isolated Mode profiles:** Off-The-Record profiles run one-way
  enterprise reporting only (no Safe Browsing uploader) and intentionally reuse
  parent off-store file data from inherited preferences.

### Rule of Two

Under [/docs/security/rule-of-2.md](/docs/security/rule-of-2.md), this Browser
C++ code avoids complex untrusted parsing:

- URL sanitization and host extraction use `GURL` (Rule of Two safe type).
- Network responses and persisted reports use Protobuf (Rule of Two container
  exception).
- Off-store file collection hashes bounded source files with SHA-256 and copies
  `manifest.json` bytes without parsing JSON (see
  [/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_file_processor.h](/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_file_processor.h)).
- Command line `--load-extension` inspection delegates extension loading to
  `extensions::file_util::LoadExtension` in
  [/extensions/common/file_util.h](/extensions/common/file_util.h), which parses
  manifests and locale files via Chromium's Rust JSON parser (with gzipped
  messages disallowed). Passing `--load-extension` also requires local command
  line access, outside Chromium's threat model.

## Security Boundaries & Non-Vulnerabilities

### In scope

- **Browser memory safety and lifetime integrity:** Memory corruption,
  use-after-free, out-of-bounds access, or privilege escalation in the Browser
  process when handling renderer IPC, signals, off-store files, persisted
  reports, or backend responses.
- **Off-store verdict enforcement and scope (ESB):** Valid `MALWARE` verdicts in
  `ExtensionTelemetryReportResponse` are filtered to installed off-store
  extensions in
  `ExtensionTelemetryService::ProcessOffstoreExtensionVerdicts()` (never Chrome
  Web Store or component extensions) and applied via
  [/chrome/browser/extensions/extension_telemetry_service_verdict_handler.h](/chrome/browser/extensions/extension_telemetry_service_verdict_handler.h).
  `NONE` verdicts clear only the telemetry blocklist state (never Safe Browsing
  or Omaha blocklists).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Telemetry false negatives, bounds, and heuristic evasion**:
  - **Out of scope**: Undetected malicious extensions, delayed or fail-open
    uploads, or an extension acting within its granted permissions evading
    heuristics
    ([/chrome/browser/safe_browsing/extension_telemetry/search_hijacking_detector.h](/chrome/browser/safe_browsing/extension_telemetry/search_hijacking_detector.h)),
    exhausting per-extension signal processor caps (where enforced) or flooding
    signals, or exceeding
    [/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_file_processor.h](/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_file_processor.h)
    file bounds.
  - **In scope**: Failing to disable an installed off-store extension after
    receiving a valid `MALWARE` verdict in `ExtensionTelemetryReportResponse`
    (with an uncompromised Network Service), Browser memory corruption or
    privilege escalation, or out-of-permission extension actions.
- **Compromised renderer spoofing or suppressing telemetry**:
  - **Out of scope**: A compromised renderer forging or omitting
    `ExtensionWebRequestReporter` signals within its own profile, or forging or
    omitting DOM activity details for an associated extension in
    `ActivityLogIngester`.
  - **In scope**: Browser memory corruption or privilege escalation, or
    bypassing [/extensions/](/extensions/) attribution checks on
    [/extensions/common/mojom/renderer_host.mojom](/extensions/common/mojom/renderer_host.mojom).
- **Compromised Network Service suppressing uploads or forging off-store
  verdicts**:
  - **Out of scope**: A compromised Network Service dropping or modifying
    uploads, or forging off-store `MALWARE` or `NONE` verdicts (it already
    terminates HTTPS for this component).
  - **In scope**: Browser memory corruption or privilege escalation on response
    handling, disabling a Chrome Web Store or component extension, or clearing a
    Safe Browsing or Omaha blocklist state.

## Design Justifications & Accepted Risks

### Unauthenticated renderer reporting on `ExtensionWebRequestReporter`

Extension content scripts run inside ordinary web renderers, so renderer
throttles report extension network requests over the process-scoped
`ExtensionWebRequestReporter` interface rather than attributing every content
script request in the Browser process (see
[/components/safe_browsing/content/common/safe_browsing.mojom](/components/safe_browsing/content/common/safe_browsing.mojom)
and
[/chrome/browser/safe_browsing/extension_telemetry/extension_web_request_reporter_impl.h](/chrome/browser/safe_browsing/extension_telemetry/extension_web_request_reporter_impl.h)).
Component owners accept that a compromised renderer can spoof or omit these
signals because telemetry grants no execution or extension privileges and is not
a process isolation boundary.

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/faq.md](/docs/security/faq.md).

For historical vulnerabilities, query the
[Chromium issue tracker](https://issues.chromium.org/issues?q=componentid:1456950+type:vulnerability)
(`componentid:1456950 type:vulnerability`, per
[/chrome/browser/safe_browsing/COMMON_METADATA](/chrome/browser/safe_browsing/COMMON_METADATA)).

## Further Documentation

- [/chrome/browser/enterprise/connectors/reporting/extension_telemetry_event_router.h](/chrome/browser/enterprise/connectors/reporting/extension_telemetry_event_router.h):
  Enterprise telemetry redaction and one-way reporting router.
- [/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_uploader.h](/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_uploader.h):
  Safe Browsing CRX telemetry report uploader.
- [/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_persister.h](/chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_persister.h):
  On-disk report persistence in the user profile directory.
