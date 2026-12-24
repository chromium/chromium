// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_FEATURES_FEATURES_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_FEATURES_FEATURES_H_

#import "base/feature_list.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"

namespace base {
class TimeDelta;
}  // namespace base

namespace optimization_guide::proto {
class Action;
}  // namespace optimization_guide::proto

class PrefService;

// Feature flag controlling whether enhanced calendar is enabled.
BASE_DECLARE_FEATURE(kEnhancedCalendar);

// Returns true if enhanced calendar is enabled.
bool IsEnhancedCalendarEnabled();

// Page action menu feature flag, used to roll out and toggle in chrome://flags.
BASE_DECLARE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kPageActionMenu);

// Gemini killswitch, used to disable the feature in any locale, including
// launched ones.
BASE_DECLARE_FEATURE(kGeminiKillSwitch);

// Returns true if the page action menu is enabled. Must be called on the main
// sequence.
bool IsPageActionMenuEnabled();

// Feature flag controlling the Ask Gemini auth flow in the Page Action Menu.
BASE_DECLARE_FEATURE(kPageActionMenuAuthFlow);

// Returns true if the Ask Gemini auth flow in the Page Action Menu is enabled.
bool IsPageActionMenuAuthFlowEnabled();

// Feature flag controlling if the Ask Gemini chip should ignore FET and time
// criteria.
BASE_DECLARE_FEATURE(kAskGeminiChipIgnoreCriteria);

// Returns true if the Ask Gemini chip should be shown without checking the FET
// and time criteria.
bool IsAskGeminiChipIgnoreCriteriaEnabled();

// Whether the omnibox entry point opens the BWG overlay immediately, skipping
// the AI hub.
bool IsDirectBWGEntryPoint();
extern const char kPageActionMenuDirectEntryPointParam[];

// Feature flag to enable Explain Gemini in Edit Menu.
BASE_DECLARE_FEATURE(kExplainGeminiEditMenu);

extern const char kExplainGeminiEditMenuParams[];

// Holds the position of Explain Gemini button in the EditMenu.
enum class PositionForExplainGeminiEditMenu {
  kDisabled = 0,
  kAfterEdit = 1,
  kAfterSearch = 2,
  kAdjacent = 3,
};

// Returns the position of Explain Gemini in the EditMenu.
PositionForExplainGeminiEditMenu ExplainGeminiEditMenuPosition();

// Feature flag to enable Precise Location in Gemini Settings Menu.
BASE_DECLARE_FEATURE(kGeminiPreciseLocation);

// Returns true if the precise location setting is enabled.
bool IsGeminiPreciseLocationEnabled();

// Whether the Gemini consent pref should be deleted on account change.
bool ShouldDeleteGeminiConsentPref();

// Feature flag to delete the Gemini consent pref.
BASE_DECLARE_FEATURE(kDeleteGeminiConsentPref);

// Feature flag to enable smart tab grouping.
BASE_DECLARE_FEATURE(kSmartTabGrouping);

// Returns true if smart tab grouping is enabled.
bool IsSmartTabGroupingEnabled();

// Feature parameter determining the storage backend used for persisting tab
// contexts.
extern const char kPersistTabContextStorageParam[];

// Feature parameter detirmining the event(s) that trigger page context
// extraction.
extern const char kPersistTabContextExtractionTimingParam[];

// Feature parameter detirmining what page content data is persisted.
extern const char kPersistTabContextDataParam[];

// Defines the storage backend used for persisting tab contexts.
enum class PersistTabStorageType {
  kFileSystem = 0,
  kSQLite = 1,
};

// Defines the event(s) that trigger page context extraction.
enum class PersistTabExtractionTiming {
  kOnWasHidden = 0,
  kOnWasHiddenAndPageLoad = 1,
};

// Defines what page content data is persisted.
enum class PersistTabDataExtracted {
  kApcAndInnerText = 0,
  kInnerTextOnly = 1,
};

// Returns true if tab context persisting is enabled.
bool IsPersistTabContextEnabled();

// Returns the configured persistent tab context storage type.
PersistTabStorageType GetPersistTabContextStorageType();

// Returns the configured persistent tab context extraction timing.
PersistTabExtractionTiming GetPersistTabContextExtractionTiming();

// Returns the configured persistent tab context data extracted.
PersistTabDataExtracted GetPersistTabContextDataExtracted();

// Feature flag to persist tab context.
BASE_DECLARE_FEATURE(kPersistTabContext);

// Returns the effective Time-To-Live (TTL) for persisted tab contexts.
// This is the minimum of the `ttl_days` Finch parameter (with a default
// fallback if it is invalid) and the TTL defined by the Inactive Tabs feature.
base::TimeDelta GetPersistedContextEffectiveTTL(PrefService* prefs);

// Acts as a killswitch (enabled by default) for the
// PersistTabContextBrowserAgent.
BASE_DECLARE_FEATURE(kCleanupPersistedTabContexts);

// Returns true if persisted tab contexts cleanup is enabled.
bool IsCleanupPersistedTabContextsEnabled();

// Feature flag to enable zero-state suggestions.
BASE_DECLARE_FEATURE(kZeroStateSuggestions);

// Returns true if zero-state suggestions are enabled.
bool IsZeroStateSuggestionsEnabled();

// Feature flag to enable the 'What can Gemini do' static chip.
BASE_DECLARE_FEATURE(kZeroStateSuggestionsWCGD);

// Returns true if the 'What can Gemini do' static chip is enabled.
bool IsZeroStateSuggestionsWCGDEnabled();

// Feature flag to enable centralization of zero-state suggestions.
// Deprecated: no-op pending removal from Finch studies.
BASE_DECLARE_FEATURE(kZeroStateSuggestionsCentralization);

// Feature flag for enabling the Gemini eligibility ablation experiment.
BASE_DECLARE_FEATURE(kGeminiEligibilityAblation);
bool IsGeminiEligibilityAblationEnabled();

// Feature flag for Gemini Live.
BASE_DECLARE_FEATURE(kGeminiLive);

// Feature flag to allow Gemini Live when `kIOSGeminiBottomSheetMigration` is
// enabled. This is useful for running Gemini Live experiments excluding
// `kIOSGeminiBottomSheetMigration` users, or experiments that combine
// `kIOSGeminiBottomSheetMigration` and Gemini Live.
BASE_DECLARE_FEATURE(kEnableGeminiLiveInBottomSheet);

// Returns true if Gemini Live is enabled.
bool IsGeminiLiveEnabled();

// Parameter to skip the Gemini Live FRE intro.
inline constexpr char kGeminiLiveSkipIntroParam[] = "skip_intro";

// Returns true if the Gemini Live FRE intro should be skipped.
bool ShouldSkipGeminiLiveIntro();

// Parameter to disable the Gemini Live IPH and New badge.
inline constexpr char kGeminiLiveDisableIPHParam[] = "disable_iph";

// Returns true if the Gemini Live IPH and New badge are disabled.
bool IsGeminiLiveIPHDisabled();

// Feature flag for Gemini Live Dormant Reasons.
BASE_DECLARE_FEATURE(kGeminiLiveDormantReasons);
bool IsGeminiLiveDormantReasonsEnabled();

// Feature flag for Gemini configurable parameters.
BASE_DECLARE_FEATURE(kGeminiConfigParams);

// The threshold interval for displaying the response ready state in seconds.
extern const char kGeminiResponseReadyInterval[];
double GetGeminiResponseReadyInterval();

// The Gemini session validity duration in minutes.
base::TimeDelta GetGeminiSessionValidityDuration();
extern const char kGeminiSessionValidityDuration[];

// Feature flag for Actor tools.
BASE_DECLARE_FEATURE(kActorTools);
bool IsActorEnabled();
extern const char kActorToolsPageStabilityParam[];
bool IsPageStabilityEnabled();
base::TimeDelta GetActorObservationDelayTimeout();
// Used to configure how long the PageStabilityMonitor in Chrome for iOS waits.
base::TimeDelta GetActorPageStabilityMinWait();
base::TimeDelta GetActorPageStabilityTimeout();
// The maximum number of mutations allowed within a post-interaction observation
// window for the page to be considered stable.
int GetActorPageStabilityMutationCap();
// The post-interaction observation window duration for page stability checking.
base::TimeDelta GetActorPageStabilityWindowDuration();
// The amount of time to wait for LCP if it hasn't occurred yet.
//
// Based on the Desktop equivalent at
// https://source.chromium.org/chromium/chromium/src/+/main:chrome/common/chrome_features.cc;l=422;drc=9c4f58fb857251ee67e9d98abcfcacef0500e51d.
base::TimeDelta GetActorPageStabilityLcpDelay();

// Returns true if the specified tool is disabled via the "DisabledTools"
// feature parameter of the `kActorTools` feature.
bool IsToolDisabled(optimization_guide::proto::Action::ActionCase tool);

// Feature parameter for `kActorTools` controlling whether input views are
// suppressed during Actor actuation.
extern const char kActorToolsDisableInputDuringActuationParam[];

// Returns true if input views (the software keyboard, input accessory views,
// and tablet shortcut bar) should be suppressed during Actor actuation.
bool ActorDisablesInputDuringActuation();

// Feature parameter for `kActorTools` controlling whether enterprise users can
// act on the web when the `GeminiActOnWebSettings` policy is unset.
extern const char kActorToolsEnabledByDefaultForEnterpriseParam[];

// Returns whether enterprise users can act on the web when the
// `GeminiActOnWebSettings` policy is unset. Does not affect non-enterprise
// users.
bool IsActorEnabledByDefaultForEnterprise();

// Feature parameter for `kActorTools` that force-disables enterprise web
// actuation, overriding both `kActorToolsEnabledByDefaultForEnterpriseParam`
// and an explicit admin `GeminiActOnWebSettings` enable policy without
// affecting unmanaged consumer accounts.
extern const char kActorToolsForceDisabledForEnterpriseParam[];

// Returns whether enterprise web actuation is force-disabled via feature
// parameter.
bool IsActorForceDisabledForEnterprise();

// Feature parameter for `kActorTools` controlling whether time-of-use
// (TOCTOU) validation runs before executing Actor tools.
inline constexpr char kActorToolsTimeOfUseValidationParam[] =
    "TimeOfUseValidationEnabled";

// Returns true if time-of-use (TOCTOU) validation is enabled for Actor tools.
bool IsActorTimeOfUseValidationEnabled();

// Feature flag controlling Actor origin gating.
BASE_DECLARE_FEATURE(kActorOriginGating);

// Feature parameter controlling whether uncached navigation responses prompt
// the user for confirmation directly.
extern const char kActorOriginGatingPromptUserForNavigationToNewOriginsParam[];
BASE_DECLARE_FEATURE_PARAM(
    bool,
    kActorOriginGatingPromptUserForNavigationToNewOrigins);

// Returns true if Actor origin gating is enabled.
bool IsActorOriginGatingEnabled();

// Returns true if uncached navigations to new origins should prompt the user
// for confirmation.
bool ShouldPromptUserForActorNavigationToNewOrigins();

extern const char kActorOriginGatingExplicitParam[];
extern const char kActorOriginGatingImplicitParam[];

// Returns true if origin gating is enabled for explicit navigations.
bool IsActorOriginGatingForExplicitNavigationEnabled();

// Returns true if origin gating is enabled for implicit navigations.
bool IsActorOriginGatingForImplicitNavigationEnabled();

// Feature flag controlling whether mid-task sensitive-site confirmation prompts
// are auto-approved for domains the user already accepted on the Start Task
// plan card.
BASE_DECLARE_FEATURE(kActorSkipPreapprovedSensitiveSiteConfirmation);

// Returns true if pre-approved sensitive sites from the Start Task plan card
// should skip mid-task confirmation prompts.
bool IsActorSkipPreapprovedSensitiveSiteConfirmationEnabled();

// Feature flag for suppressing disruptive UI and auto-rejecting
// permission-gated web API requests while an actor task is actuating the tab,
// controlled via per-category feature parameters.
//
// Mirrors the Desktop equivalent at
// https://source.chromium.org/chromium/chromium/src/+/main:components/permissions/features.cc;l=92.
BASE_DECLARE_FEATURE(kActorSuppressDialogs);

// Returns true if actor dialog suppression is enabled.
bool IsActorSuppressDialogsEnabled();

// Feature parameter for `kActorSuppressDialogs` controlling whether
// permission-gated web API requests (such as camera, microphone, and
// geolocation) are automatically denied while actuating.
inline constexpr char kActorSuppressDialogsPermissionsParam[] = "permissions";
BASE_DECLARE_FEATURE_PARAM(bool, kActorSuppressDialogsPermissionsFeatureParam);

// Feature parameter for `kActorSuppressDialogs` controlling whether
// pre-existing blocking web dialogs are dismissed when a tab enters actuation.
inline constexpr char kActorSuppressDialogsPreExistingDialogsParam[] =
    "pre_existing_dialogs";
BASE_DECLARE_FEATURE_PARAM(bool,
                           kActorSuppressDialogsPreExistingDialogsFeatureParam);

// Feature parameter for `kActorSuppressDialogs` controlling whether JavaScript
// dialogs (alerts, confirms, and prompts) triggered during actuation are
// automatically canceled.
inline constexpr char kActorSuppressDialogsJsDialogsParam[] = "js_dialogs";
BASE_DECLARE_FEATURE_PARAM(bool, kActorSuppressDialogsJsDialogsFeatureParam);

// Feature flag for the sustained page mode of tabs controlled by
// the actor.
BASE_DECLARE_FEATURE(kActorSustainedPageMode);

// Returns whether the sustained page mode is enabled for the
// actor (requires `web::features::kSustainedPageMode`,
// `kActorTools`, and `kActorSustainedPageMode`).
bool IsActorSustainedPageModeEnabled();

// Parameter name and values controlling when an already-open controlled tab
// enters sustained page mode.
inline constexpr char kActorSustainedPageModeEntryTimingParam[] =
    "entry_timing";
inline constexpr char kActorSustainedPageModeEntryTimingOnSceneBackground[] =
    "on_scene_background";
inline constexpr char kActorSustainedPageModeEntryTimingNever[] = "never";

// When an already-open controlled tab in `kDefault` mode is reloaded into the
// sustained page mode.
enum class ActorSustainedPageModeEntryTiming {
  kOnSceneBackground,
  kNever,
};

// Returns when an already-open controlled tab is reloaded into the sustained
// page mode, or `kNever` when the feature is disabled.
ActorSustainedPageModeEntryTiming GetActorSustainedPageModeEntryTiming();

// Feature flag for Model based page classification experiment.
BASE_DECLARE_FEATURE(kModelBasedPageClassification);

// Returns true if Model based page classification is enabled.
bool IsModelBasedPageClassificationEnabled();

// Returns the execution rate (0-100) for the classification experiment.
int GetModelBasedPageClassificationExecutionRate();

extern const char kModelBasedPageClassificationExecutionRateParam[];

// Enables the PageActionMenuIcon feature.
BASE_DECLARE_FEATURE(kPageActionMenuIcon);

// Param for the page action menu icon variations.
extern const char kPageActionMenuIconParams[];

// Icon to use for the page action menu entry point.
enum class PageActionMenuIconVariations {
  kDefault = 0,
  kSparkles1 = 1,
  kSparkles2 = 2,
};

PageActionMenuIconVariations GetPageActionMenuIcon();

// Feature flag for enabling Project Aureus (quota enforcement and usage
// limits).
BASE_DECLARE_FEATURE(kGeminiAureus);
bool IsGeminiAureusEnabled();

// Parameter to enable or disable refreshing Gemini quota when the app enters
// the foreground.
inline constexpr char kGeminiAureusForegroundQuotaRefreshParam[] =
    "foreground_quota_refresh_enabled";

// Returns true if Project Aureus is enabled and refreshing quota on foreground
// is enabled.
bool IsGeminiAureusForegroundQuotaRefreshEnabled();

// Feature flag for enabling Gemini actor.
BASE_DECLARE_FEATURE(kGeminiActor);

// Feature flag for enabling Gemini actor on all form factors (including iPad
// and iPhone Duo).
BASE_DECLARE_FEATURE(kGeminiActorAllFormFactors);

// Returns true if the device's form factor supports Gemini actor (non-Duo
// iPhone by default, or all form factors when `kGeminiActorAllFormFactors` is
// enabled).
bool IsGeminiActorFormFactorSupported();

// Returns true if Gemini actor is enabled.
bool IsGeminiActorEnabled();

// Parameter to enable or disable backgrounding in Gemini Actor.
extern const char kGeminiActorBackgroundingParam[];

// Returns true if backgrounding for Gemini Actor is enabled; this is always
// false before iOS 27 because pages in a backgrounded scene can only be kept
// rendering and produce screenshots on iOS 27 and later.
bool IsGeminiActorBackgroundingEnabled();

// Parameter for the interval between JS heartbeat pings that keep controlled
// WebState WebContent processes alive in the background. The default, 400ms,
// was found to be the sweet spot for keeping renderer processes alive and
// accepting IPC messages (otherwise they drop their keep-alive assertions after
// about 1 second of inactivity).
extern const char
    kGeminiActorBackgroundWebStateKeepAliveHeartbeatIntervalParam[];

// Returns the interval between JS heartbeat pings that keep controlled WebState
// WebContent processes alive in the background.
base::TimeDelta GetGeminiActorBackgroundWebStateKeepAliveHeartbeatInterval();

// Parameter for the interval of the system progress heartbeat of the actor's
// background tasks. Zero disables the heartbeat.
extern const char kGeminiActorBackgroundProgressHeartbeatIntervalParam[];

// Returns the interval of the system progress heartbeat of the actor's
// background tasks.
base::TimeDelta GetGeminiActorBackgroundProgressHeartbeatInterval();

// The timeout for Page Context extraction during an Actor tab observation,
// the "ActorTabObservationPageContextTimeout" parameter of `kGeminiActor`.
base::TimeDelta GetActorTabObservationPageContextTimeout();

// Kill switch. When enabled together with
// `kPageContextScreenshotIframeInfoForAllFrames`, Actor tab observations graft
// cross-site frames, like desktop, instead of redacting them. Disabling either
// switch restores the same-site-only observation config.
BASE_DECLARE_FEATURE(kActorTabObservationIncludeCrossSiteFrames);

// Returns true if `kActorTabObservationIncludeCrossSiteFrames` is enabled.
// Also requires `kPageContextScreenshotIframeInfoForAllFrames`, so that
// `ScreenshotInfo.iframe_info` lists the grafted cross-site frames.
bool IsActorTabObservationIncludeCrossSiteFramesEnabled();

// Enables the GeminiUnaryMigration feature.
BASE_DECLARE_FEATURE(kGeminiUnaryMigration);

// Returns true if the GeminiUnaryMigration feature is enabled.
bool IsGeminiUnaryMigrationEnabled();

// Enables the GeminiBinaryMigration feature.
BASE_DECLARE_FEATURE(kGeminiBinaryMigration);

// Returns true if the GeminiBinaryMigration feature is enabled.
bool IsGeminiBinaryMigrationEnabled();

// Enables the PageContextActionableOptimization feature.
BASE_DECLARE_FEATURE(kPageContextActionableOptimization);

// Returns true if the PageContextActionableOptimization feature is enabled.
bool IsPageContextActionableOptimizationEnabled();

// Enables the PageContextPdf feature. This allows PDFs to be used as context
// for prompts for Gemini only. Other providers would have separate flags.
BASE_DECLARE_FEATURE(kPageContextPdf);

// Returns true if the PageContextPdf feature is enabled.
bool IsPageContextPDFEnabled();

// Enables the GeminiMultiTabContext feature.
BASE_DECLARE_FEATURE(kGeminiMultiTabContext);

// Returns true if the GeminiMultiTabContext feature is enabled.
bool IsGeminiMultiTabContextEnabled();

// Feature flag controlling the generalized Gemini entry flow outside of the
// Page Action Menu.
BASE_DECLARE_FEATURE(kGeneralizedGeminiEntryFlow);

// Returns true if the generalized Gemini entry flow is enabled.
bool IsGeneralizedGeminiEntryFlowEnabled();

// Feature flag controlling Gemini Luminous.
BASE_DECLARE_FEATURE(kGeminiLuminous);

// Returns true if Gemini Luminous is enabled.
bool IsGeminiLuminousEnabled();

// Feature flag controlling App Switcher AI summarization.
BASE_DECLARE_FEATURE(kAppSwitcherAISummarization);

// Returns true if App Switcher AI summarization is enabled.
bool IsAppSwitcherAISummarizationEnabled();

// Feature flag controlling App Switcher AI summarization v2.
BASE_DECLARE_FEATURE(kAppSwitcherAISummarizationV2);

// Returns true if App Switcher AI summarization v2 is enabled.
bool IsAppSwitcherAISummarizationV2Enabled();

#pragma mark - Debugging Features

// Holds the variations of the BWG Promo Consent flow for debugging.
enum class BWGPromoConsentVariations {
  kDisabled = 0,
  kSinglePage = 1,
  kDoublePage = 2,
  kSkipConsent = 3,
  kForceFRE = 4,
  kSkipNewUserDelay = 5,
  kForceLiveFRE = 6,
};
extern const char kBWGPromoConsentParams[];

// Returns the variation of the BWG Promo Consent flow.
BWGPromoConsentVariations BWGPromoConsentVariationsParam();

// Returns YES if the Gemini Live FRE should be forced.
bool ShouldForceGeminiLiveFRE();

// Returns YES if the Chrome FRE recency check should be skipped when evaluating
// whether to show the Gemini on-navigation promo.
bool ShouldSkipBWGPromoNewUserDelay();

// Feature flag to enable BWG Promo Consent for debugging.
BASE_DECLARE_FEATURE(kBWGPromoConsent);

// Feature flag to enable the ActorServiceLogging feature for debugging.
BASE_DECLARE_FEATURE(kActorServiceLogging);
bool IsActorServiceLoggingEnabled();

// Feature flag to force showing the Gemini Actor First Run Experience (FRE)
// regardless of prior consent, for debugging and testing.
BASE_DECLARE_FEATURE(kForceGeminiActorFRE);

// Returns true if the Gemini Actor FRE should be forced regardless of prior
// consent.
bool ShouldForceGeminiActorFRE();

// Feature flag to enable the iOS bottom sheet migration.
BASE_DECLARE_FEATURE(kIOSGeminiBottomSheetMigration);

// Controls when `kIOSGeminiBottomSheetMigration` focuses the input plate on
// initial container invocation.
enum class GeminiBottomSheetInitialInputPlateFocus {
  // Never focuses the input plate on initial invocation (default).
  kNever,
  // Focuses the input plate on initial invocation whenever the container starts
  // expanded with a visible input plate (not minimized, e.g. auto-submit, or
  // hidden, e.g. actuation).
  kAlways,
  // Focuses the input plate on initial invocation only when starting with an
  // existing conversation ID and a visible input plate in an expanded
  // container.
  kWithConversation,
  // Focuses the input plate on initial invocation only when starting in zero
  // state (without an existing conversation ID) and a visible input plate in an
  // expanded container.
  kZeroStateOnly,
};

// Parameter name and values for `kIOSGeminiBottomSheetMigration` controlling
// initial input plate focus behavior.
inline constexpr char
    kIOSGeminiBottomSheetMigrationInitialInputPlateFocusParam[] =
        "initial_input_plate_focus";
inline constexpr char
    kIOSGeminiBottomSheetMigrationInitialInputPlateFocusNever[] = "never";
inline constexpr char
    kIOSGeminiBottomSheetMigrationInitialInputPlateFocusAlways[] = "always";
inline constexpr char
    kIOSGeminiBottomSheetMigrationInitialInputPlateFocusWithConversation[] =
        "with_conversation";
inline constexpr char
    kIOSGeminiBottomSheetMigrationInitialInputPlateFocusZeroStateOnly[] =
        "zero_state_only";

// Helper function to check if `kIOSGeminiBottomSheetMigration` is enabled.
bool IsIOSGeminiBottomSheetMigrationEnabled();

// Returns the initial input plate focus mode configured for
// `kIOSGeminiBottomSheetMigration`. Returns `kNever` when
// `IsIOSGeminiBottomSheetMigrationEnabled()` is false (including when
// `kAssistantContainer` is disabled) or when the parameter is unset or
// unrecognized.
GeminiBottomSheetInitialInputPlateFocus
GetIOSGeminiBottomSheetInitialInputPlateFocus();

// Enables the GeminiQuizzes feature.
BASE_DECLARE_FEATURE(kGeminiQuizzes);

// Returns true if the GeminiQuizzes feature is enabled.
bool IsGeminiQuizzesEnabled();

// Parameter on GeminiQuizzes to open quizzes in a new tab instead of the Gemini
// web modal.
inline constexpr char kGeminiQuizzesOpenInNewTabParam[] =
    "gemini_quizzes_open_in_new_tab";

// Returns true if quizzes should open in a new tab instead of the Gemini web
// modal.
bool ShouldOpenGeminiQuizzesInNewTab();

// Feature flag to control the Gemini coordinator teardown crash fix.
BASE_DECLARE_FEATURE(kGeminiCoordinatorTeardownFix);

// Returns true if the Gemini coordinator teardown crash fix is enabled.
bool IsGeminiCoordinatorTeardownFixEnabled();

// Feature flag for Gemini Experimental Guided Onboarding.
// Meant for experiments only.
BASE_DECLARE_FEATURE(kGeminiExperimentalGuidedOnboarding);

// Feature parameter to force Gemini Experimental Guided Onboarding for
// debugging.
extern const char kGeminiExperimentalGuidedOnboardingForceParam[];

// Returns true if Gemini Experimental Guided Onboarding is enabled.
bool IsGeminiExperimentalGuidedOnboardingEnabled();

// Returns true if Gemini Experimental Guided Onboarding should be forced for
// debugging.
bool ShouldForceGeminiExperimentalGuidedOnboarding();

// Controls whether blacked out bounding boxes for sensitive payment fields are
// applied to the screenshot in `PageContext`. Matches Blink's
// `kGlicScreenshotSensitivePaymentRedaction`.
// Note: When enabled, this feature enforces screenshot payment redactions on
// `PageContext` extractions that use rich extraction, overriding any local
// `PageContextWrapperConfig` setting. It has no effect on light extractions.
BASE_DECLARE_FEATURE(kPageContextScreenshotSensitivePaymentRedaction);

// Returns true if `kPageContextScreenshotSensitivePaymentRedaction` is enabled.
bool IsPageContextScreenshotSensitivePaymentRedactionEnabled();

// Controls whether Autofill credit card redactions are applied to clear
// sensitive field values in the `AnnotatedPageContent` (APC) proto. Matches
// Blink's `kAnnotatedPageContentAutofillCreditCardRedactions`.
// Note: When enabled, this feature enforces field value redactions on
// `PageContext` extractions that use rich extraction, overriding any local
// `PageContextWrapperConfig` setting. It has no effect on light extractions.
BASE_DECLARE_FEATURE(kPageContextAutofillCreditCardRedactions);

// Returns true if `kPageContextAutofillCreditCardRedactions` is
// enabled.
bool IsPageContextAutofillCreditCardRedactionsEnabled();

// Controls whether Autofill OTP redactions are applied to clear sensitive
// field values in the APC proto and screenshot. Matches Blink's
// `kAnnotatedPageContentAutofillOtpRedactions`.
// Note: When enabled, this feature enforces redactions on
// `PageContext` extractions that use rich extraction, overriding any local
// `PageContextWrapperConfig` setting. It has no effect on light extractions.
BASE_DECLARE_FEATURE(kPageContextAutofillOtpRedactions);

// Returns true if `kPageContextAutofillOtpRedactions` is enabled.
bool IsPageContextAutofillOtpRedactionsEnabled();

// Controls whether blacked out bounding boxes for password fields are applied
// to the screenshot in `PageContext`. Matches Blink's
// `kGlicScreenshotPasswordRedaction` behavior.
// Note: When enabled, this feature enforces screenshot password redactions on
// `PageContext` extractions that use rich extraction, overriding any local
// `PageContextWrapperConfig` setting. It has no effect on light extractions.
BASE_DECLARE_FEATURE(kPageContextScreenshotPasswordRedaction);

// Returns true if `kPageContextScreenshotPasswordRedaction` is enabled.
bool IsPageContextScreenshotPasswordRedactionEnabled();

// Kill switch. When enabled, `ScreenshotInfo.iframe_info` in `PageContext`
// lists every iframe node with a visible box, not only redacted cross-site
// iframe placeholders. Aligns with desktop's `PageContextFetcher`, which lists
// every visible iframe. When disabled, extractions that take a tab screenshot
// list only the redacted placeholders again. In both states, `screenshot_info`
// is sent only with a tab screenshot, like desktop.
// Non-actionable callers (Gemini tab helper, Composebox, non-actionable AI
// prototyping) get IFRAME boxes from the JS extractor only while a screenshot
// redaction is on (`shouldExtractGeometryForRedaction()`). Of those flags, only
// `kPageContextScreenshotPasswordRedaction` is enabled by default.
BASE_DECLARE_FEATURE(kPageContextScreenshotIframeInfoForAllFrames);

// Returns true if `kPageContextScreenshotIframeInfoForAllFrames` is enabled.
bool IsPageContextScreenshotIframeInfoForAllFramesEnabled();

// Kill switch. When enabled, rich `PageContext` extraction emits rendered
// whitespace, `<br>` elements as `"\n"`, `TextStyle.preserves_whitespace`, and
// `AnnotatedPageContent.emits_rendered_whitespace`, matching Blink's
// `AIPageContentPreserveRenderedWhitespace` behavior.
BASE_DECLARE_FEATURE(kPageContextPreserveRenderedWhitespace);

// Returns true if `kPageContextPreserveRenderedWhitespace` is enabled.
bool IsPageContextPreserveRenderedWhitespaceEnabled();

// When enabled, the "Get insights with Gemini chip" is disabled.
BASE_DECLARE_FEATURE(kGeminiInsightsChipAblation);

// Returns true if the `GeminiInsightsChipAblation` feature is enabled.
bool IsGeminiInsightsChipAblationEnabled();

// Feature flag gating passing Chrome iOS active Finch GWS variation IDs to the
// embedded Gemini iOS SDK (`hostExperimentIDs`).
BASE_DECLARE_FEATURE(kGeminiHostExperimentIDs);

// Returns true if `kGeminiHostExperimentIDs` is enabled.
bool IsGeminiHostExperimentIDsEnabled();

// Feature flag to replace the Gemini SDK header with the Chrome native header.
BASE_DECLARE_FEATURE(kGeminiNativeHeader);

// Returns true if both `kGeminiNativeHeader` and
// `kIOSGeminiBottomSheetMigration` are enabled.
bool IsGeminiNativeHeaderEnabled();

// Passes the Model Quality Logging Service (MQLS) client ID to the embedded
// Gemini iOS SDK for donated logs.
BASE_DECLARE_FEATURE(kGeminiModelQualityClientID);

// Returns true if `kGeminiModelQualityClientID` is enabled.
bool IsGeminiModelQualityClientIDEnabled();

// Killswitch (enabled by default) controlling Tink AEAD encryption of
// mid-actuation screenshots sent to the Gemini backend.
BASE_DECLARE_FEATURE(kGeminiActuationScreenshotEncryption);

// Returns true if `kGeminiActuationScreenshotEncryption` is enabled.
bool IsGeminiActuationScreenshotEncryptionEnabled();

// Feature flag gating Chrome on iOS BrowserActuator / StreamTransport
// integration so iOS can roll out independently from other platforms'
// `kBrowserActuator`.
BASE_DECLARE_FEATURE(kIOSBrowserActuator);

// Returns true if both `kIOSBrowserActuator` and
// `browser_actuator::kBrowserActuator` are enabled.
bool IsIOSBrowserActuatorEnabled();

// Killswitch (enabled by default) controlling JPEG encoding of actor tab
// observation screenshots, as desktop does. When disabled, they are PNG.
BASE_DECLARE_FEATURE(kActorTabObservationScreenshotJpeg);

// Returns true if `kActorTabObservationScreenshotJpeg` is enabled.
bool IsActorTabObservationScreenshotJpegEnabled();

// Feature flag to hide the Gemini container on dismissal without ending the
// session.
BASE_DECLARE_FEATURE(kGeminiHideContainerOnDismiss);

// Returns true if both `kGeminiHideContainerOnDismiss` and
// `kIOSGeminiBottomSheetMigration` are enabled.
bool IsGeminiHideContainerOnDismissEnabled();

// Feature flag to display Gemini zero-state suggestion chips in an alternative
// borderless style with a leading arrow icon.
BASE_DECLARE_FEATURE(kGeminiZeroStateAlternativeChips);

// Returns true if both `kGeminiZeroStateAlternativeChips` and
// `kIOSGeminiBottomSheetMigration` are enabled.
bool IsGeminiZeroStateAlternativeChipsEnabled();

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_FEATURES_FEATURES_H_
