// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GLIC_ENUMS_H_
#define CHROME_BROWSER_GLIC_GLIC_ENUMS_H_

#include <iosfwd>

namespace glic {

// Add here Glic enums that should be visible to external code. If the enum is
// also used in Mojo, it should be defined in ./glic.mojom instead (also visible
// to external code).

// The source of a zoom action (e.g., keyboard shortcut, scroll).
enum class ZoomSource {
  kHotkey,
  kHotkeyWithShift,
  kScroll,
  kMaxValue = kScroll,
};

// Represents the hotkey scope state when the user clears the hotkey in
// settings.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(GlicHotkeyCleared)
enum class GlicHotkeyCleared {
  kDefaultGlobalWithGlobalScope = 0,
  kDefaultGlobalWithLocalScope = 1,
  kDefaultLocalWithGlobalScope = 2,
  kDefaultLocalWithLocalScope = 3,
  kMaxValue = kDefaultLocalWithLocalScope,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicHotkeyCleared)

// Represents hotkey scope changes in settings.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(GlicHotkeyScopeChange)
enum class GlicHotkeyScopeChange {
  kDefaultGlobalToGlobal = 0,
  kDefaultGlobalToLocal = 1,
  kDefaultLocalToGlobal = 2,
  kDefaultLocalToLocal = 3,
  kNotMigrated = 4,
  kMaxValue = kNotMigrated,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicHotkeyScopeChange)

// Records whether the user pressed the default or a custom hotkey.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(HotkeyUsage)
enum class HotkeyUsage {
  kDefault = 0,
  kCustom = 1,
  kMaxValue = kCustom,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicHotkeyUsage)

// Error types for when attempting to extract context from a tab.
// LINT.IfChange(GlicGetContextFromTabError)
enum class GlicGetContextFromTabError {
  kUnknown = 0,
  // Tab context requests when the panel is hidden are now reported as both
  // "hidden" and "error" in Glic.Api.* histograms.
  kPermissionDeniedWindowNotShowing_DEPRECATED = 1,
  kTabNotFound = 2,
  kPermissionDeniedContextPermissionNotEnabled = 3,
  kPermissionDenied = 4,
  kWebContentsChanged = 5,
  kPageContextNotEligible = 6,
  kMaxValue = kPageContextNotEligible,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicGetContextFromTabError)

// Represents the result of country or locale filtering.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(GlicFilteringResult)
enum class GlicFilteringResult {
  kAllowedFilteringDisabled = 0,
  kBlockedInExclusionList = 1,
  kAllowedWildcardInclusion = 2,
  kAllowedInInclusionList = 3,
  kBlockedNotInInclusionList = 4,
  kMaxValue = kBlockedNotInInclusionList,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicFilteringResult)

// LINT.IfChange(CannotActReason)
enum class CannotActReason {
  // Browser can actuate.
  kNone = 0,
  // The enterprise policy disables the actuation feature. Only applicable to
  // managed clients (Profile level, browser level or machine level).
  kDisabledByPolicy = 1,
  // The account is not eligible for the actuation.
  kAccountCapabilityIneligible = 2,
  // The account is not subscribed to one of the required AI subscription
  // tiers.
  kAccountMissingChromeBenefits = 3,
  // An enterprise account is logged in but there is no management to deliver
  // the policy. Actuation is disabled because the policy pref default value
  // is disabled.
  kEnterpriseWithoutManagement = 4,
  // The profile's Glic provider doesn't support actuation (see
  // `GlicProviderSpec::IsActuationSupported()`).
  kProviderUnsupported = 5,
  kMaxValue = kProviderUnsupported,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:ActorTaskCreateFailedReason)

// LINT.IfChange(GlicZoomAction)
enum class GlicZoomAction {
  kZoomIn = 0,
  kZoomOut = 1,
  kReset = 2,
  kZoomInAtMax = 3,
  kZoomOutAtMin = 4,
  kMaxValue = kZoomOutAtMin,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicZoomAction)

// LINT.IfChange(GlicProcessCounterAbuseVerdictResult)
enum class GlicProcessCounterAbuseVerdictResult {
  kSuccess = 0,
  kInvalidVerdict = 1,
  kNoInterstitialRequested = 2,
  kUrlMismatch = 3,
  kUnsupportedThreatType = 4,
  kInterstitialSkippedAllowlist = 5,
  kMaxValue = kInterstitialSkippedAllowlist,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicProcessCounterAbuseVerdictResult)

enum class EmbedderType {
  kUnknown,
  kSidePanel,
  kFloaty,
  kTab,
  kMaxValue = kTab,
};

// Whether the Glic client is usable, as seen by the browser.
//
// This is derived by `Host` rather than reported to it. The client is ready
// exactly when `mojom::WebClientState` says it has come up, so `kReady` and
// the web client state machine cannot disagree in either direction.
// `GlicWebContentsManagerImpl` supplies only the one bit the browser cannot see
// for itself: whether a client that is not up yet is still loading or has
// failed. This lets browser-side code wait on the client without knowing
// anything about its internal state machine.
//
// Responsiveness is a separate axis: a client that is up but unresponsive
// (`WebClientState::kUnresponsive`) is still `kReady` here, because it can
// become responsive again on its own.
// LINT.IfChange(ClientLoadState)
enum class ClientLoadState {
  // The client is being created or is still loading. It cannot be used yet,
  // but may become ready later.
  kLoading,
  // The client has finished loading and can be used.
  kReady,
  // The client failed to load. It will not become ready again unless it is
  // reloaded.
  kError,
};
// LINT.ThenChange(//chrome/browser/glic/service/glic_invoke_handler.cc:ClientLoadStateToDiagnosticString)

std::ostream& operator<<(std::ostream& os, ClientLoadState state);

// What the guest WebContents is showing.
// LINT.IfChange(GuestState)
enum class GuestState {
  // Navigation in progress or waiting for the Glic web client to connect. Also
  // the state while an error panel replaces the guest.
  kLoading,
  // The Glic web client has connected (`WebClientCreated()`), so the guest can
  // be displayed. The client may still be initializing; see
  // `mojom::WebClientState`.
  kReady,
  // Guest is displaying a web login or proxy authentication page.
  kLogin,
  // Guest is displaying an in-page error page (e.g. /sorry/ or CAPTCHA).
  kGuestError,
  // Guest is displaying a security interstitial (e.g. enterprise warning).
  kSecurityInterstitial,
};
// LINT.ThenChange(//tools/metrics/structured/sync/structured.xml,//chrome/browser/glic/service/metrics/glic_invoke_metrics.cc:ToStructuredGuestState)

// Why the Glic client failed to load, i.e. failed to become usable. Scoped to
// failures that prevent the client from reaching a usable state; errors raised
// by a client that is already running are a separate concept.
//
// This describes the *cause* of a failure, not the panel that was shown.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ClientLoadErrorReason)
enum class ClientLoadErrorReason {
  // The cause could not be determined.
  kUnknown = 0,

  // Eligibility gates. The client was never loaded because the profile is not
  // permitted to use Glic.

  // Glic is not available for this profile.
  kUnavailable = 1,

  // The signed-in account lacks the required capabilities.
  kIneligibleAccount = 2,

  // Glic is not available in the user's country.
  kLocationMismatch = 3,

  // Enterprise policy disables Glic. Covers both the plain and
  // learn-more-link variants of the panel, which differ only in presentation.
  kDisabledByAdmin = 4,

  // The browser has no network connection. Covers both the pre-load offline
  // check and the guest failing to load with net::ERR_INTERNET_DISCONNECTED.
  kOffline = 5,

  // The user needs to sign in. Covers both the pre-load auth check and the
  // guest navigating to a login page.
  kSignIn = 6,

  // Resyncing cookies into the guest partition failed, so the client could not
  // be authenticated.
  kCookieSyncFailed = 7,

  // Guest failures. The guest contents itself did not come up.

  // The guest navigation committed a network error page (other than
  // net::ERR_INTERNET_DISCONNECTED, which is reported as kOffline). Before
  // M160, also covered net::ERR_INTERNET_DISCONNECTED and HTTP status codes of
  // 400 or above.
  kGuestLoadFailed = 8,

  // The guest renderer process exited with a normal or abnormal exit code not
  // covered by a more specific kGuestProcess* value below (including foreground
  // renderer terminations on Android, where waitpid() is unavailable and all
  // bound child exits report TERMINATION_STATUS_OOM_PROTECTED). Before M160,
  // also covered all guest process terminations.
  kGuestProcessGone = 9,

  // The web client loaded but reported a fatal error.
  kClientError = 10,

  // Timeouts when waiting for the web client to connect or become ready, owned
  // by `GlicWebContentsManagerImpl`.

  // Timed out while waiting for the web client to connect before a guest
  // navigation started (or when no more specific timeout stage applies). Before
  // M160, also covered all guest load timeouts.
  kClientLoadTimeout = 11,

  // A warmed client never became ready after the panel was shown.
  kWarmedTimeout = 12,

  // More guest failures (see kGuestLoadFailed). Both were reported as
  // kGuestLoadFailed before M158.

  // The guest navigation was cancelled because its origin is not an allowed
  // guest origin, e.g. a redirect to a host that is not on the list. Before
  // M160, also covered the kGuestOriginBlocked* values below.
  kGuestOriginBlocked = 13,

  // The guest navigation committed a regular page, but on an origin that is
  // not allowed to use the Glic API, so the web client can never connect.
  kGuestApiNotAllowed = 14,

  // The configured provider differs from the one latched for the profile.
  kPendingProviderChange = 15,

  // More guest failures (see kGuestLoadFailed), reported as kGuestLoadFailed
  // before M160.

  // The guest navigation committed an HTTP 4xx response.
  kGuestHttpClientError = 16,

  // The guest navigation committed an HTTP 5xx response.
  kGuestHttpServerError = 17,

  // More guest process termination causes (see kGuestProcessGone), reported as
  // kGuestProcessGone before M160.

  // The guest renderer process crashed (e.g. segmentation fault or CHECK
  // failure).
  kGuestProcessCrashed = 18,

  // The guest renderer process was killed by a signal or task manager.
  kGuestProcessKilled = 19,

  // The guest renderer process was terminated due to out-of-memory.
  kGuestProcessOom = 20,

  // The guest renderer process failed to launch.
  kGuestProcessLaunchFailed = 21,

  // The guest renderer process was terminated due to a code integrity failure.
  kGuestProcessIntegrityFailure = 22,

  // More specific client load timeout stages (see kClientLoadTimeout), reported
  // as kClientLoadTimeout before M160.

  // Timed out while a guest primary-main-frame navigation was still in
  // progress (started, not yet committed or finished).
  kClientLoadTimeoutNavigationInProgress = 23,

  // Timed out after the most recent guest primary-main-frame navigation
  // finished without committing (for example HTTP 204, download, or aborted
  // navigation).
  kClientLoadTimeoutNavigationNotCommitted = 24,

  // Timed out after a regular API-allowed guest page committed, before its
  // primary main frame completed onload.
  kClientLoadTimeoutBeforeOnload = 25,

  // Timed out after a regular API-allowed guest page committed and completed
  // onload, before creating the web client.
  kClientLoadTimeoutAfterOnload = 26,

  // The provider was switched for the user since they last used Glic, and the
  // notice telling them about it is shown instead of the client.
  kProviderSwitchNotice = 27,

  // More specific blocked guest navigation targets (see kGuestOriginBlocked),
  // reported as kGuestOriginBlocked before M160. kGuestOriginBlocked itself now
  // only covers blocked HTTP(S) navigations to third-party origins.

  // The blocked navigation targeted the configured guest origin itself, which
  // the PrivilegedWebContents policy rejected (for example a non-HTTPS guest
  // URL without --glic-dev), so the client can never load.
  kGuestOriginBlockedGuestOrigin = 28,

  // The blocked navigation targeted a non-HTTP(S) URL such as about:blank or a
  // chrome:// page (for example "Go back" from a security interstitial).
  kGuestOriginBlockedNonHttp = 29,

  // The blocked navigation targeted a Google-associated domain that is not an
  // allowed guest origin (for example a sign-in redirect hop or a help link
  // followed from an inline login page).
  kGuestOriginBlockedGoogleDomain = 30,

  // The guest committed the provider's own in-page error document
  // (GuestState::kGuestError, e.g. the /sorry/ abuse or CAPTCHA challenge),
  // which is shown directly so the user can resolve it. No web client can
  // connect from such a page. Reported as kUnknown before M161.
  kGuestErrorPage = 31,

  // The user can choose whether to switch to Gemini Enterprise, and the prompt
  // asking them is shown instead of the client.
  kAssistantChoicePrompt = 32,

  kMaxValue = kAssistantChoicePrompt,
};
// LINT.ThenChange(//tools/metrics/structured/sync/structured.xml,//chrome/browser/glic/service/metrics/glic_structured_metrics_conversions.cc:ToStructuredClientLoadErrorReason,//chrome/browser/glic/service/glic_invoke_handler.cc:ClientLoadErrorReasonToDiagnosticString)

// Coarse category of a blocked Google-associated domain when a guest navigation
// fails with ClientLoadErrorReason::kGuestOriginBlockedGoogleDomain. Identifies
// which Google host family was rejected by IsGuestOriginAllowed() without
// recording URLs or hostnames.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(BlockedGoogleDomain)
enum class BlockedGoogleDomain {
  // Any Google-associated domain that does not match a specific bucket below.
  kOther = 0,
  // Regional Google Accounts or cross-domain Gaia auth hops (e.g.
  // accounts.google.<ccTLD>, accounts.youtube.com).
  kAccounts = 1,
  // Consent or Google Data Sharing redirects (e.g. consent.google.*,
  // consent.youtube.com, gds.google.com).
  kConsentOrDataSharing = 2,
  // Account, activity, family, or subscription pages (e.g.
  // myaccount.google.com, myactivity.google.com, families.google.com,
  // one.google.com, payments.google.com, pay.google.com).
  kAccountOrBilling = 3,
  // Help, policy, or safety links (e.g. support.google.com,
  // policies.google.com, safety.google).
  kSupportOrPolicies = 4,
  // Known Gemini Enterprise production or pre-production host that differs from
  // the profile's configured guest origin (e.g. a cross-host redirect to
  // enterprise.gemini.google.com or business.gemini.google).
  kGeminiEnterpriseHost = 5,
  // A BYOID Workforce Auth Portal host (e.g. auth.cloud.google,
  // auth.business.gemini.google) not paired with the configured guest URL.
  kWorkforceAuthPortal = 6,
  // Regional or non-www.google.com Google Search / /sorry/ hosts (e.g.
  // www.google.<ccTLD>, google.<tld>, ipv4.google.com, ipv6.google.com).
  kGoogleSearchOrSorry = 7,
  // Other Google Cloud, Workspace, or Gemini .google hosts (e.g.
  // *.cloud.google, console.cloud.google.com, workspace.google.com,
  // docs.google.com, drive.google.com, mail.google.com, admin.google.com,
  // gemini.google).
  kCloudOrWorkspace = 8,
  kMaxValue = kCloudOrWorkspace,
};
// LINT.ThenChange(//tools/metrics/structured/sync/structured.xml,//chrome/browser/glic/service/metrics/glic_structured_metrics_conversions.cc:ToStructuredBlockedGoogleDomain)

// Why a Glic instance was removed. Invocations still running on the instance
// fail with the matching GlicInvokeError::kInstanceDestroyed* value.
enum class InstanceRemovalReason {
  // The panel of an instance without a conversation was closed, so the blank
  // instance was cleaned up.
  kBlankInstanceClosed,

  // Nothing kept the instance alive anymore: it had no bound tabs, tab group
  // or pinned tabs left, e.g. because its last tab was closed, unpinned or
  // bound to another conversation.
  kUnbound,

  // The user manually deleted the instance.
  kArchived,

  // The user signed out of the primary account.
  kSignedOut,

  // The profile is shutting down.
  kShutdown,
};

// Why a Glic instance was hibernated.
// LINT.IfChange(GlicHibernationReason)
enum class GlicHibernationReason {
  // Opening or waking an instance would exceed the awake instance limit, or
  // a memory release without memory pressure.
  kAwakeLimit,
  // Memory pressure below critical (when stateful memory pressure is enabled,
  // which lowers the awake instance limit).
  kModeratePressure,
  // Critical memory pressure.
  kCriticalPressure,
  // The instance stayed inactive for the 23-hour inactivity timeout.
  kInactivity,
  // The web client stayed disconnected (e.g. load failure, error, or
  // disconnect) while hidden until the hibernation timer expired.
  kDisconnectedClient,
  // Entered locked fullscreen mode.
  kLockedFullscreen,
  // The instance had no bound UI embedders until the embedderless hibernation
  // grace period expired.
  kEmbedderless,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/histograms.xml:GlicHibernationReason)

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_GLIC_ENUMS_H_
