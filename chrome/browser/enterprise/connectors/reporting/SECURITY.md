# Security Model for Enterprise Connectors Reporting (`/chrome/browser/enterprise/connectors/reporting`)

This component routes enterprise security, extension, and browser crash events
from the Chrome Browser process to Chrome reporting servers and, when
feature-enabled, attributes security events to active extensions, Chrome
DevTools Protocol (CDP) sessions, or Gemini in Chrome (Glic) actor tasks. It
runs exclusively in the unsandboxed Browser process on Windows, macOS, Linux,
ChromeOS, and Android, selecting per-browser or per-profile cloud policy clients
and filtering event fields before upload.
Its core security invariant is enforcing profile-scoped policy checks, tenant DM
token selection, and allowlist-based extension telemetry redaction using
Browser-owned state rather than renderer-supplied claims. See
[realtime_reporting_client.h](/chrome/browser/enterprise/connectors/reporting/realtime_reporting_client.h)
and
[reporting_event_router.h](/components/enterprise/connectors/core/reporting_event_router.h)
for the reporting client and shared routing architecture.

## Scope

This security model covers
[/chrome/browser/enterprise/connectors/reporting/](/chrome/browser/enterprise/connectors/reporting/)
and its subdirectories (excluding unit and browser tests).

## Security Boundaries & Threat Model

### Process type & sandbox

Runs exclusively in the unsandboxed Browser process in Chrome on Windows, macOS,
Linux, ChromeOS, and Android (not built on iOS and not used by Android WebView).
Build-system gates in
[BUILD.gn](/chrome/browser/enterprise/connectors/reporting/BUILD.gn) and
[buildflags.gni](/components/enterprise/buildflags/buildflags.gni) include
extension routers and extension actor attribution (gated by
`kEnterpriseExtensionActorAttribution`) where cloud content analysis and core
extensions are enabled, and external CDP actor attribution on macOS (gated by
`kEventReportingCdpAttribution`). In-browser Gemini in Chrome (Glic) actor
attribution is gated by `kEnterpriseGlicActorAttribution`
([event_initiator_utils.h](/chrome/browser/enterprise/connectors/reporting/event_initiator_utils.h)).
Compile-time platform guards gate CrowdStrike device signals on Windows, macOS,
and Linux
([realtime_reporting_client.h](/chrome/browser/enterprise/connectors/reporting/realtime_reporting_client.h))
and local Crashpad polling on non-ChromeOS platforms
([crash_reporting_context.h](/chrome/browser/enterprise/connectors/reporting/crash_reporting_context.h)).

### Inputs

- **Untrusted (web- and extension-influenced event metadata):** URLs, filenames,
  download metadata, Safe Browsing verdicts, extension telemetry signals, and
  tab navigation events originating from web content, downloaded files, or
  installed extensions, forwarded by Browser callers into event routers and
  actor trackers.
- **Untrusted (local tooling on macOS):** External CDP client connections and
  DevTools HTTP target-creation requests observed by the Browser's DevTools
  manager when `kEventReportingCdpAttribution` is enabled
  ([cdp_actor_session_tracker.h](/chrome/browser/enterprise/connectors/reporting/cdp_actor_session_tracker.h)).
- **Trusted (Browser-owned state):** Enterprise Connector policy settings,
  `CloudPolicyClient` instances and DM tokens, `Profile` / `BrowserContext`
  identity, `ExtensionRegistry` metadata, `IdentityManager` account info,
  `ActorKeyedService` active Glic task metadata, device signals from
  `SignalsAggregator`, and local Crashpad database metadata
  ([crash_reporting_context.h](/chrome/browser/enterprise/connectors/reporting/crash_reporting_context.h)).

### Trust relationships

**Defends against a compromised Renderer:** Yes. There is no Renderer-to-Browser
Mojo interface in this directory; when Browser callers report web-triggered
security events, the Browser process derives profile scope, reporting policy
settings, DM token selection, user and profile identity, and extension identity
exclusively from Browser-owned objects while treating renderer-influenced event
payloads as opaque protobuf fields (see
[realtime_reporting_client.h](/chrome/browser/enterprise/connectors/reporting/realtime_reporting_client.h)
and
[extension_telemetry_event_router.h](/chrome/browser/enterprise/connectors/reporting/extension_telemetry_event_router.h)).

Distinct Browser-side contexts carry different reporting authority:

- **Per-browser vs. per-profile cloud policy clients:** Browser-enrolled
  policies report through the browser `CloudPolicyClient`, while profile-level
  policies report through the profile's `CloudPolicyClient` and DM token;
  `RealtimeReportingClientFactory` excludes System profiles and creates
  per-profile instances for Regular, Off-The-Record, Guest, Ash Internals, and
  Isolated Mode profiles
  ([realtime_reporting_client_factory.h](/chrome/browser/enterprise/connectors/reporting/realtime_reporting_client_factory.h)).
- **Browser-level crash reporting:** On non-ChromeOS platforms,
  [browser_crash_event_router.h](/chrome/browser/enterprise/connectors/reporting/browser_crash_event_router.h)
  and
  [crash_reporting_context.h](/chrome/browser/enterprise/connectors/reporting/crash_reporting_context.h)
  register only Regular profiles and upload local Crashpad events exclusively
  under browser-level (non-per-profile) cloud management policies.
- **Device-level CDP attribution eligibility:** On macOS,
  [cdp_actor_session_tracker.h](/chrome/browser/enterprise/connectors/reporting/cdp_actor_session_tracker.h)
  and
  [event_initiator_utils.h](/chrome/browser/enterprise/connectors/reporting/event_initiator_utils.h)
  gate external CDP tracking and OS process-tree attribution behind a
  non-Off-The-Record, non-System profile on a browser-enrolled device whose
  reporting policy scope allows device information, preventing unaffiliated
  profile-only administrators from receiving local host process metadata.

### Rule of Two

This component assembles and serializes protobuf event reports from
Browser-supplied values and local Crashpad report IDs and creation timestamps
rather than parsing arbitrary untrusted binary formats from web content.
Untrusted URLs and strings from web or extension events are treated as opaque
data fields inside protobuf messages, satisfying the Rule of Two in the Browser
process. On macOS, OS process-tree inspection for external CDP clients is
delegated to
[/components/enterprise/connectors/core/process_extractor.h](/components/enterprise/connectors/core/process_extractor.h)
on a background sequence (outside this directory's scope).

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- Enforces enterprise reporting policy settings and selects the matching browser
  or profile `CloudPolicyClient` and DM token before uploading events (see
  [realtime_reporting_client.h](/chrome/browser/enterprise/connectors/reporting/realtime_reporting_client.h)).
- Reports extension install and telemetry events only when enabled by enterprise
  policy, copies only allowlisted fields when redacting extension telemetry
  reports, and restricts extension telemetry to Regular and Ash Internals
  original profiles plus Isolated Mode profiles gated by
  `kEnterpriseIsolatedModeExtensionTelemetry` (see
  [extension_install_event_router.h](/chrome/browser/enterprise/connectors/reporting/extension_install_event_router.h),
  [extension_telemetry_event_router.h](/chrome/browser/enterprise/connectors/reporting/extension_telemetry_event_router.h),
  and
  [extension_telemetry_event_router_factory.h](/chrome/browser/enterprise/connectors/reporting/extension_telemetry_event_router_factory.h)).
- Enforces profile eligibility and bounded per-tab state across actor
  attribution trackers:
  [cdp_actor_session_tracker.h](/chrome/browser/enterprise/connectors/reporting/cdp_actor_session_tracker.h)
  and
  [tab_cdp_actor_tracker.h](/chrome/browser/enterprise/connectors/reporting/tab_cdp_actor_tracker.h)
  skip all Off-The-Record and System profiles, require browser-enrolled device
  attribution eligibility, and bound per-tab CDP actor buffers and background
  process-tree extraction queues;
  [extension_actor_tracker.h](/chrome/browser/enterprise/connectors/reporting/extension_actor_tracker.h)
  bounds per-tab pending download attribution records and delegates profile
  eligibility to `ConnectorsService` (excluding System and standard Incognito
  profiles while allowing Guest and Isolated Mode profiles when enabled); and
  [event_initiator_utils.h](/chrome/browser/enterprise/connectors/reporting/event_initiator_utils.h)
  attributes active Gemini in Chrome (Glic) tasks (`task_id` and optional
  Gemini `conversation_id`) only from Browser-owned `ActorKeyedService` state
  (skipping Off-The-Record profiles and paused or finished tasks) as a
  lowest-precedence fallback after extension and CDP attribution, without
  requiring device-level policy scope.
- **Historical vulnerability queries:** Historical vulnerabilities in this
  component can be queried in the
  [Chromium issue tracker](https://issues.chromium.org/issues?q=componentid:1456572+type:vulnerability)
  (`componentid:1456572 type:vulnerability`).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Expected feature disablement**:
  - **Out of scope**: Dropping or not uploading enterprise security, extension,
    or browser crash events when `OnSecurityEventEnterpriseConnector` or the
    corresponding reporting policy is unset, disabled, or lacks a valid cloud
    policy DM token.
  - **In scope**: Uploading events under the wrong tenant or profile DM token,
    leaking events from excluded profiles (such as System profiles or Isolated
    Mode profiles when extension telemetry is disabled), bypassing extension
    telemetry redaction, or memory corruption during event assembly or upload.
- **Heuristic actor misattribution**:
  - **Out of scope**: A reported event initiator naming an actor that did not
    cause the event, such as a page-initiated action attributed to the extension
    that most recently acted on the tab
    ([extension_actor_tracker.h](/chrome/browser/enterprise/connectors/reporting/extension_actor_tracker.h))
    or to an external CDP client whose last handled command on the tab is within
    the idle TTL
    ([tab_cdp_actor_tracker.h](/chrome/browser/enterprise/connectors/reporting/tab_cdp_actor_tracker.h)).
  - **In scope**: Reporting CDP attribution for an Off-The-Record or System
    profile, or device-level CDP process metadata under a reporting policy
    scope that does not allow device information.

## Design Justifications & Accepted Risks

*(None currently identified.)*

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).

## Further Documentation

- [Shared reporting event router](/components/enterprise/connectors/core/reporting_event_router.h):
  Cross-platform event routing and policy evaluation consumed by this directory.
- [Enterprise Connectors feature flags](/components/enterprise/connectors/core/features.h):
  Feature declarations governing extension, CDP, and Glic actor attribution.
- [Isolated Mode feature flags](/components/enterprise/isolated_mode/isolated_mode_features.h):
  Feature declaration governing Isolated Mode extension telemetry.
