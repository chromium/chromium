// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OMNIBOX_COMMON_OMNIBOX_FEATURES_H_
#define COMPONENTS_OMNIBOX_COMMON_OMNIBOX_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"

namespace omnibox {

// Please do not add more features to this "big blob" list.
// Instead, use the categorized and alphabetized lists below this "big blob".
// You can create a new category if none of the existing ones fit.
BASE_DECLARE_FEATURE(kImageSearchSuggestionThumbnail);
BASE_DECLARE_FEATURE(kOmniboxRemoveSuggestionsFromClipboard);

// Features that affect the "twiddle" step of AutocompleteController, e.g.,
// deduping or `SortAndCull()`.
BASE_DECLARE_FEATURE(kGroupingFrameworkForNonZPS);

// Features below this line should be sorted alphabetically by their comments.

// Num suggestions - these affect how many suggestions are shown based on e.g.
// focus, page context, provider, or URL v non-URL.

BASE_DECLARE_FEATURE(kUIExperimentMaxAutocompleteMatches);
BASE_DECLARE_FEATURE(kDynamicMaxAutocomplete);

// Local history zero-prefix (aka zero-suggest) and prefix suggestions.
BASE_DECLARE_FEATURE(kFocusTriggersWebAndSRPZeroSuggest);
BASE_DECLARE_FEATURE(kOmniboxCrossDeviceTabZeroSuggest);
BASE_DECLARE_FEATURE_PARAM(int, kOmniboxCrossDeviceTabZeroSuggestMaxAgeMinutes);
BASE_DECLARE_FEATURE_PARAM(
    int,
    kOmniboxCrossDeviceTabZeroSuggestDelayedContinuationMaxAgeMinutes);
BASE_DECLARE_FEATURE_PARAM(
    int,
    kOmniboxCrossDeviceTabZeroSuggestMaxDelayedContinuationUptimeMinutes);
BASE_DECLARE_FEATURE(kOnClobberSuggestIOS);
BASE_DECLARE_FEATURE(kHideContextualGroupHeaders);
BASE_DECLARE_FEATURE(kHideSuggestionGroupHeaders);
BASE_DECLARE_FEATURE(kZeroSuggestPrefetchDebouncing);
BASE_DECLARE_FEATURE(kZeroSuggestPrefetchingForComposebox);
BASE_DECLARE_FEATURE(kZeroSuggestPrefetchActionChips);
BASE_DECLARE_FEATURE_PARAM(bool, kZeroSuggestPrefetchActionChipsEarlyPrefetch);
BASE_DECLARE_FEATURE(kZeroSuggestPrefetchingOnSRP);
BASE_DECLARE_FEATURE(kZeroSuggestPrefetchingOnWeb);
// Enables triggering zero-suggest prefetch when a page finishes loading on
// Android, aligning with Desktop's page-load and tab-switch behavior.
BASE_DECLARE_FEATURE(kZeroSuggestPrefetchOnPageLoadAndTabSwitch);

// On Device Suggest.
BASE_DECLARE_FEATURE(kOnDeviceHeadProviderIncognito);
BASE_DECLARE_FEATURE(kOnDeviceHeadProviderNonIncognito);
BASE_DECLARE_FEATURE(kOnDeviceTailModel);
BASE_DECLARE_FEATURE(kOnDeviceTailEnableEnglishModel);

// Document provider and domain suggestions
BASE_DECLARE_FEATURE(kDocumentProvider);
BASE_DECLARE_FEATURE(kDocumentProviderPrimaryAccountRequirement);
BASE_DECLARE_FEATURE(kDocumentProviderEnterpriseEligibility);
BASE_DECLARE_FEATURE(kDocumentProviderEnterpriseEligibilityWhenUnknown);
BASE_DECLARE_FEATURE(kDrivePickerV2Scope);

// Suggestions UI - these affect the UI or function of the suggestions popup.
BASE_DECLARE_FEATURE(kShowPopupOnMouseReleased);
BASE_DECLARE_FEATURE(kMostVisitedTilesHorizontalRenderGroup);
BASE_DECLARE_FEATURE(kRichAutocompletion);
BASE_DECLARE_FEATURE(kOmniboxAimDeferShowUntilVisualStateReady);
inline constexpr base::FeatureParam<int>
    kOmniboxAimDeferShowUntilVisualStateReadyTimeoutMs{
        &kOmniboxAimDeferShowUntilVisualStateReady,
        "omnibox_aim_defer_show_until_visual_state_ready_timeout_ms", 250};
BASE_DECLARE_FEATURE(kOmniboxWebUIDeferShowUntilVisualStateReady);
inline constexpr base::FeatureParam<int>
    kOmniboxWebUIDeferShowUntilVisualStateReadyTimeoutMs{
        &kOmniboxWebUIDeferShowUntilVisualStateReady,
        "omnibox_webui_defer_show_until_visual_state_ready_timeout_ms", 250};
BASE_DECLARE_FEATURE(kOmniboxFullWebUIDeferShowUntilVisualStateReady);
inline constexpr base::FeatureParam<int>
    kOmniboxFullWebUIDeferShowUntilVisualStateReadyTimeoutMs{
        &kOmniboxFullWebUIDeferShowUntilVisualStateReady,
        "omnibox_full_webui_defer_show_until_visual_state_ready_timeout_ms",
        250};
BASE_DECLARE_FEATURE(kOmniboxAimDeferShowUntilVisualStateReadyWithFullWebUI);
BASE_DECLARE_FEATURE(kOmniboxAimPopupDeferCreation);
// When false, the deferred AIM popup content is not created after the browser
// window's first presentation, only when something needs it (showing the popup,
// the classic popup's context menu, a location bar action), so windows that
// never open AI Mode never create its WebContents.
inline constexpr base::FeatureParam<bool>
    kOmniboxAimPopupCreateOnFirstPresentation{
        &kOmniboxAimPopupDeferCreation, "create_on_first_presentation", true};
// Only applies when `kOmniboxAimPopupCreateOnFirstPresentation` is true. When
// true, creating the AIM popup content also waits for the active tab's first
// visually non-empty paint, as `kOmniboxWebUIPopupDeferUntilFirstTabPaint`
// does for the suggestion popup.
inline constexpr base::FeatureParam<bool>
    kOmniboxAimPopupDeferUntilFirstTabPaint{
        &kOmniboxAimPopupDeferCreation, "defer_until_first_tab_paint", false};
BASE_DECLARE_FEATURE(kOmniboxWebUIPopupDeferCreation);
// When true, the deferred suggestion popup content is not created after every
// browser window's first presentation, only once the omnibox has been focused
// and the window has presented (or when the popup opens), so windows whose
// omnibox is never focused never create it.
inline constexpr base::FeatureParam<bool> kOmniboxWebUIPopupCreateOnFocus{
    &kOmniboxWebUIPopupDeferCreation, "create_on_focus", false};
// When true, deferred suggestion popup prewarming also waits for the active
// tab's first visually non-empty paint, so creating the popup WebUI does not
// compete with the active tab's initial render. With
// `kOmniboxWebUIPopupCreateOnFocus`, prewarming waits for both omnibox focus
// and that first tab paint.
inline constexpr base::FeatureParam<bool>
    kOmniboxWebUIPopupDeferUntilFirstTabPaint{
        &kOmniboxWebUIPopupDeferCreation, "defer_until_first_tab_paint", false};
BASE_DECLARE_FEATURE(kOmniboxWebUIDebounceResize);
BASE_DECLARE_FEATURE(kOmniboxAimDebounceResize);
BASE_DECLARE_FEATURE(kOmniboxFullWebUIDebounceResize);
BASE_DECLARE_FEATURE(kOmniboxWebUIHeightWorkarounds);
BASE_DECLARE_FEATURE(kOmniboxAimHeightWorkarounds);
BASE_DECLARE_FEATURE(kOmniboxAimHeightWorkaroundsWithFullWebUI);
BASE_DECLARE_FEATURE(kOmniboxFullWebUIHeightWorkarounds);
BASE_DECLARE_FEATURE(kOmniboxWebUIPopupStabilizeStartupShow);
BASE_DECLARE_FEATURE(kOmniboxAimDetachWebContentsOnHide);
BASE_DECLARE_FEATURE(kOmniboxWebUIDetachWebContentsOnHide);
BASE_DECLARE_FEATURE(kOmniboxFullWebUIDetachWebContentsOnHide);
BASE_DECLARE_FEATURE(kOmniboxWebUIEvictOnHide);
BASE_DECLARE_FEATURE(kOmniboxAimEvictOnHide);
BASE_DECLARE_FEATURE(kOmniboxAimEvictOnHideWithFullWebUI);
BASE_DECLARE_FEATURE(kOmniboxFullWebUIEvictOnHide);
BASE_DECLARE_FEATURE(kOmniboxAimWebUIShadow);
BASE_DECLARE_FEATURE(kOmniboxFullWebUIShadow);
BASE_DECLARE_FEATURE(kOmniboxAimSizeWebViewToPreferredHeight);
BASE_DECLARE_FEATURE(kOmniboxWebUISizeWebViewToPreferredHeight);
BASE_DECLARE_FEATURE(kOmniboxFullWebUISizeWebViewToPreferredHeight);
BASE_DECLARE_FEATURE(kOmniboxWebUIPopupCreateWidgetOnShow);
BASE_DECLARE_FEATURE(kOmniboxFullWebUIDestroyWidgetOnHide);
BASE_DECLARE_FEATURE(kOmniboxAimDestroyWidgetOnHide);
BASE_DECLARE_FEATURE(kOmniboxWebUIDestroyWidgetOnHide);
BASE_DECLARE_FEATURE(kOmniboxWebUIPopupShareAcrossWindows);
// When true, memory pressure destroys the shared popups that are idle, so
// the popup renderer process can exit while no popup is in use. On by default
// on ChromeOS, where most devices have little memory.
inline constexpr base::FeatureParam<bool>
    kOmniboxWebUIPopupShareDropIdleOnMemoryPressure{
        &kOmniboxWebUIPopupShareAcrossWindows, "drop_idle_on_memory_pressure",
        BUILDFLAG(IS_CHROMEOS)};
// When true, idle shared popups are destroyed from moderate memory pressure
// on, not only under critical pressure.
inline constexpr base::FeatureParam<bool>
    kOmniboxWebUIPopupShareDropIdleOnModeratePressure{
        &kOmniboxWebUIPopupShareAcrossWindows, "drop_idle_on_moderate_pressure",
        false};
// How long the idle classic or full popup of the browser window that was
// activated last must have been hidden before memory pressure may drop it.
// ChromeOS frees it after a minute; elsewhere it's kept, since the user is
// likely to open it again.
inline constexpr base::FeatureParam<base::TimeDelta>
    kOmniboxWebUIPopupShareActiveWindowPopupIdleTimeout{
        &kOmniboxWebUIPopupShareAcrossWindows,
        "active_window_popup_idle_timeout",
        BUILDFLAG(IS_CHROMEOS) ? base::Seconds(60) : base::TimeDelta::Max()};
// When true, a closing browser window's idle popup is parked in the profile's
// pool for the next window instead of destroyed. Off by default on ChromeOS to
// reclaim memory.
inline constexpr base::FeatureParam<bool> kOmniboxWebUIPopupShareParkOnClose{
    &kOmniboxWebUIPopupShareAcrossWindows, "park_on_close",
    !BUILDFLAG(IS_CHROMEOS)};
// When true, the pool preloads a detached spare popup when no popup of a
// registered kind is idle, keeping first use warm across windows. Off by
// default on ChromeOS to save memory.
inline constexpr base::FeatureParam<bool> kOmniboxWebUIPopupShareSparePopup{
    &kOmniboxWebUIPopupShareAcrossWindows, "spare_popup",
    !BUILDFLAG(IS_CHROMEOS)};
BASE_DECLARE_FEATURE(kOmniboxAimPopupRequireEligibility);
BASE_DECLARE_FEATURE(kWebUISearchboxWithoutModelController);

// Omnibox UI - these affect the UI or function of the location bar (not the
// popup).
BASE_DECLARE_FEATURE(kAimEligibilityComponentExtension);
extern const base::FeatureParam<bool> kAimEligibilityUseComponentUpdater;
BASE_DECLARE_FEATURE(kDynamicAimSubmit);
extern const base::FeatureParam<bool> kShowRhsAimHint;
BASE_DECLARE_FEATURE(kOmniboxMultimodalInput);
BASE_DECLARE_FEATURE_PARAM(bool, kRedirectComposeplateButton);
BASE_DECLARE_FEATURE_PARAM(bool, kAllowCurrentTab);
BASE_DECLARE_FEATURE_PARAM(bool, kMultimodalShowBottomSheetPopup);
BASE_DECLARE_FEATURE_PARAM(bool, kUseAskHintForNtp);
BASE_DECLARE_FEATURE_PARAM(bool, kShowNtpPlusButton);
BASE_DECLARE_FEATURE_PARAM(bool, kFocusFuseboxFromNtpPlusButton);
BASE_DECLARE_FEATURE(kOmniboxDebounceKeyboardVisibility);
BASE_DECLARE_FEATURE(kOmniboxUrlBarAimNaturalTextIme);
BASE_DECLARE_FEATURE(kOmniboxSkipRedundantLocationBarUpdates);
BASE_DECLARE_FEATURE(kOmniboxAimOpenInNewTab);

// Enables contextual suggestions about the current page in the mobile omnibox:
// suppresses Most Visited tiles on web zero-suggest and configures contextual
// suggestions and the Ask Google shortcut. See
// `omnibox_feature_configs::MobileContextualSuggestions` for the arms.
BASE_DECLARE_FEATURE(kMobileContextualSuggestions);
BASE_DECLARE_FEATURE(kAim3pEntrypoint);
extern const base::FeatureParam<bool> kAim3pEntrypointDebug;

// Enables popup variations (e.g. accordion menu) for mobile Fusebox.
BASE_DECLARE_FEATURE(kOmniboxFuseboxPopupVariations);

// Enables Fusebox user education features on Android.
BASE_DECLARE_FEATURE(kOmniboxFuseboxUserEdModelSubtitles);
BASE_DECLARE_FEATURE(kOmniboxFuseboxUserEdGuidedTour);

// Navigation experiments.
BASE_DECLARE_FEATURE(kDefaultTypedNavigationsToHttps);
extern const char kDefaultTypedNavigationsToHttpsTimeoutParam[];

// Omnibox ML scoring.
BASE_DECLARE_FEATURE(kLogUrlScoringSignals);
BASE_DECLARE_FEATURE(kEnableHistoryScoringSignalsAnnotatorForSearches);
BASE_DECLARE_FEATURE(kMlUrlPiecewiseMappedSearchBlending);
BASE_DECLARE_FEATURE(kMlUrlScoreCaching);
BASE_DECLARE_FEATURE(kMlUrlScoring);
BASE_DECLARE_FEATURE(kMlUrlSearchBlending);
BASE_DECLARE_FEATURE(kUrlScoringModel);

// Allows for touch down events to send a signal to |SearchPrefetchService| to
// start prefetching the suggestion. The feature only applies to search
// suggestions and only controls whether the signal is sent.
BASE_DECLARE_FEATURE(kOmniboxTouchDownTriggerForPrefetch);
// The maximum number of prefetches triggered by touch down events per omnibox
// session.
BASE_DECLARE_FEATURE_PARAM(
    int,
    kTouchDownTriggerForPrefetchMaxPrefetchesPerOmniboxSession);

// Allows for off-main-thread (OMT) prefetch of search suggestions upon touch
// down on Android.
BASE_DECLARE_FEATURE(kOmniboxPrefetchSelectedSuggestionsOmtAndroid);

// Enables simultaneous prefetch and navigation on Enter KeyDown in Omnibox.
BASE_DECLARE_FEATURE(kOmniboxSearchPrefetchOnEnterKeyDown);

// Enables search prefetch when the soft keyboard (IME) signals a touch-down on
// its Search/Go action key, ahead of the key release.
BASE_DECLARE_FEATURE(kOmniboxSearchPrefetchOnImeActionKeyDown);

// Surfaces recent tabs, including tabs from other devices, as suggestions in
// the Android Tab Search overlay.
BASE_DECLARE_FEATURE(kAndroidTabSearchRecentTabs);

// Shows a close button on open tab suggestions in the Android Tab Search
// overlay, allowing users to close tabs directly from the suggestions list.
BASE_DECLARE_FEATURE(kAndroidTabSearchCloseTabButton);

// Site search/Keyword mode related features.
BASE_DECLARE_FEATURE(kOmniboxSiteSearch);
BASE_DECLARE_FEATURE(kStarterPackExpansion);
BASE_DECLARE_FEATURE(kStarterPackIPH);
BASE_DECLARE_FEATURE(kAiModeStartPack);
BASE_DECLARE_FEATURE(kFeaturedAgentExtensionSearch);
BASE_DECLARE_FEATURE(kFeaturedAgentFrecencyRanking);
inline constexpr base::FeatureParam<int> kFeaturedAgentFrecencyHalfLifeDays{
    &kFeaturedAgentFrecencyRanking, "half_life_days", 7};

// Search and Suggest requests and params.
BASE_DECLARE_FEATURE(kAblateSearchProviderWarmup);
BASE_DECLARE_FEATURE(kReportApplicationLanguageInSearchRequest);
BASE_DECLARE_FEATURE(kOmniboxAppendInvocationSource);
BASE_DECLARE_FEATURE(kTruncateSearchUrlOq);
inline constexpr base::FeatureParam<int> kTruncateSearchUrlOqLength{
    &kTruncateSearchUrlOq, "truncate_search_url_oq_length", 1024};
BASE_DECLARE_FEATURE(kTruncateSearchUrlQ);
inline constexpr base::FeatureParam<int> kTruncateSearchUrlQLength{
    &kTruncateSearchUrlQ, "truncate_search_url_q_length", 52224};

BASE_DECLARE_FEATURE(kOmniboxEarlyInflation);

BASE_DECLARE_FEATURE(kOmniboxMobileParityUpdate);
BASE_DECLARE_FEATURE(kOmniboxMobileParityUpdateV2);
BASE_DECLARE_FEATURE(kOmniboxValidateDeletionUrl);
BASE_DECLARE_FEATURE(kOmniboxAimImageDownscaling);

// Omnibox suggestions tuning
BASE_DECLARE_FEATURE(kNumNtpZpsRecentSearches);
BASE_DECLARE_FEATURE(kNumNtpZpsTrendingSearches);
BASE_DECLARE_FEATURE(kNumWebZpsRecentSearches);
BASE_DECLARE_FEATURE(kNumWebZpsRelatedSearches);
BASE_DECLARE_FEATURE(kNumWebZpsMostVisitedUrls);
BASE_DECLARE_FEATURE(kNumSrpZpsRecentSearches);
BASE_DECLARE_FEATURE(kNumSrpZpsRelatedSearches);

// Enterprise search aggregators features.
BASE_DECLARE_FEATURE(kEnableSearchAggregatorPolicy);
BASE_DECLARE_FEATURE(kUseAgentspace25Logo);

// Preconnect/prerender behavior for suggestions
BASE_DECLARE_FEATURE(kPreconnectNonSearchOmniboxSuggestions);

// Whether the composebox should use the new `chrome-compose` client.
BASE_DECLARE_FEATURE(kComposeboxUsesChromeComposeClient);
inline constexpr base::FeatureParam<std::string> kComposeboxClientOverride{
    &kComposeboxUsesChromeComposeClient, "composebox_client_name_override",
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
    "chrome-mobile-aim"
#else
    "chrome-compose"
#endif
};

// Controls whether or not contextual composebox should display suggestions.
BASE_DECLARE_FEATURE(kComposeboxAttachmentsTypedState);

// Whether to enable Google Drive context menu option in the composebox.
BASE_DECLARE_FEATURE(kComposeboxDriveContextMenuOption);
extern const base::FeatureParam<bool> kComposeboxDriveIdentityFallback;

// Whether to enable Google Drive context menu option's disclaimer flow in the
// composebox.
BASE_DECLARE_FEATURE(kComposeboxDriveContextMenuOptionDisclaimer);
extern const base::FeatureParam<int> kComposeboxDriveConsentFlowId;
extern const base::FeatureParam<int> kComposeboxDriveConsentProductId;
extern const base::FeatureParam<int> kComposeboxDriveConsentProductSurface;
extern const base::FeatureParam<std::string>
    kComposeboxDriveConsentEntrypointId;

// Whether to enable the signin promo for the Google Drive context menu option.
BASE_DECLARE_FEATURE(kComposeboxDriveContextMenuOptionSigninPromo);

// Whether to force the Google Drive disclaimer to be accepted.
BASE_DECLARE_FEATURE(kForceDriveDisclaimerAccepted);

// Whether the composebox should show a verbatim match for context in
// zero-suggest.
BASE_DECLARE_FEATURE(kComposeboxVerbatimMatchZeroSuggest);

// Whether to disable warmup requests for the composebox.
BASE_DECLARE_FEATURE(kDisableComposeboxWarmupRequests);

// A flag that allows params from experiment configs to be passed through to
// the AIM eligibility service to control aspects of URL interception.
BASE_DECLARE_FEATURE(kAimUrlInterceptPassthrough);
inline constexpr base::FeatureParam<std::string> kAimUrlInterceptionParams{
    &kAimUrlInterceptPassthrough, "aim_url_interception_params", ""};

// Enable debug logs that can be read from an internals page.
BASE_DECLARE_FEATURE(kOmniboxDebugLogs);

BASE_DECLARE_FEATURE(kVoiceSearchCoherenceComposeboxes);
extern const base::FeatureParam<bool>
    kVoiceSearchCoherenceComposeboxCobrowsingOnly;

BASE_DECLARE_FEATURE(kVoiceSearchCoherenceSearchbox);
extern const base::FeatureParam<bool>
    kVoiceSearchCoherenceSearchboxWithLiveTranscription;
extern const base::FeatureParam<bool> kVoiceSearchCoherenceRealboxAutoEndpoint;
extern const base::FeatureParam<bool> kVoiceSearchCoherenceRealboxHelperText;
extern const base::FeatureParam<bool> kVoiceSearchCoherenceRealboxKeepLegacyUi;

// Controls the network RequestPriority used for interactive Omnibox Suggest
// requests (RemoteRequestType::kSearch and RemoteRequestType::kZeroSuggest).
// All other request types (warmup, prefetch, images, deletion, document, and
// enterprise search aggregator) remain at net::IDLE.
BASE_DECLARE_FEATURE(kOmniboxSuggestRequestPriority);

enum class SuggestRequestPriority {
  kMedium,
  kHighest,
};

BASE_DECLARE_FEATURE_PARAM(SuggestRequestPriority,
                           kOmniboxSuggestRequestPriorityLevel);

#if BUILDFLAG(IS_ANDROID)
BASE_DECLARE_FEATURE(kDiagnostics);
// Whether to log the calls to the input connection of the omnibox.
BASE_DECLARE_FEATURE_PARAM(bool, kAndroidDiagInputConnection);
BASE_DECLARE_FEATURE(kForceAndroidRealbox);
BASE_DECLARE_FEATURE(kSuppressIntermediateACUpdatesOnLowEndDevices);
BASE_DECLARE_FEATURE(kResetSuggestionsScroll);
// If enabled, typed-text autocomplete requests are started right after the
// next frame is drawn, instead of after a fixed 30ms delay.
BASE_DECLARE_FEATURE(kOmniboxPostFrameAutocompleteStart);
// If enabled, skips the duplicate focus-time zero-suggest prefetch when the
// on-focus zero-suggest request is already running.
BASE_DECLARE_FEATURE(kOmniboxSkipDuplicateZpsPrefetch);
BASE_DECLARE_FEATURE(kOmniboxSuggestSecureUrls);
BASE_DECLARE_FEATURE(kOmniboxAndroidIntranetRedirect);
// If enabled, the Omnibox, New Tab Page and toolbar mic buttons delegate voice
// capture and transcription to the Android Google App Voice Plate.
BASE_DECLARE_FEATURE(kOmniboxVoicePlateIntent);
// If enabled, Omnibox suggestion icons are rasterized from the native
// gfx::VectorIcon definitions (shared with desktop) instead of being sourced
// from Android XML drawables.
BASE_DECLARE_FEATURE(kOmniboxNativeVectorIcons);
// If enabled, Fusebox icons identified by IconResourceIds (e.g. tool and model
// icons) are rendered from the native OmniboxIconSource, falling back to the
// bundled Android drawables when an icon is unavailable.
BASE_DECLARE_FEATURE(kOmniboxFuseboxNativeIcons);
// If enabled, the AI Mode button in the desktop omnibox is stateful: it stays
// visible in AI Mode, and turns into a send button once there is something to
// submit.
BASE_DECLARE_FEATURE(kOmniboxStatefulAiModeButton);
#endif  // BUILDFLAG(IS_ANDROID)

// If enabled, X-Geo headers are sent for all search navigations on all
// platforms.
BASE_DECLARE_FEATURE(kPlatformAgnosticXGeo);

// If enabled, URL-what-you-typed matches are made the default match instead of
// matches for the same URL with different casing, so verbatim input casing is
// preserved for URL paths, which may be case sensitive.
BASE_DECLARE_FEATURE(kOmniboxPreserveVerbatimUrlCase);

// If enabled, `ShortcutsBackend` uses `USER_VISIBLE` task priority instead of
// `BEST_EFFORT` for its database task runner; and enables database loading
// optimizations during startup.
BASE_DECLARE_FEATURE(kShortcutsBackendFastStartup);

// If enabled, Inline Location Signaling is enabled gating all development
// and experimentation for the feature.
BASE_DECLARE_FEATURE(kInlineLocationSignaling);

enum class InlineLocationSignalingDisplayOrder {
  kDisplayBelow = 0,
  kDisplayAbove = 1,
};

enum class InlineLocationSignalingWording {
  kUseApproximateLocation = 0,
  kUseLocation = 1,
};

extern const base::FeatureParam<InlineLocationSignalingDisplayOrder>
    kInlineLocationSignalingDisplayOrder;

extern const base::FeatureParam<InlineLocationSignalingWording>
    kInlineLocationSignalingWording;

// If enabled, the "Ask Google about this page" action will route to cobrowse.
BASE_DECLARE_FEATURE(kWebUIOmniboxAskGAboutThisPage);
// Whether to open the next panel with cobrowse.
extern const base::FeatureParam<bool> kAskGCoBrowse;
// Whether to open the next panel with cobrowse and visual selection.
extern const base::FeatureParam<bool> kAskGCoBrowseWithVisualSelection;
// Whether to open the composebox for AskG.
extern const base::FeatureParam<bool> kAskGComposeBox;
// Determines how to route the lens chip.
extern const base::FeatureParam<bool> kAskGLensChipRoute;
// Whether to swap the icon to spark loupe for the AskG button.
extern const base::FeatureParam<bool> kAskGSwapIcon;
// Whether to swap the icon to spark loupe for the contextual suggestions.
extern const base::FeatureParam<bool> kAskGSwapSuggestionIcon;
// Whether to show the current tab chip.
extern const base::FeatureParam<bool> kAskGCurrentTabChip;
// Whether to show the Lens icon.
extern const base::FeatureParam<bool> kAskGLensIcon;
// Whether to use alternate text for Lens chip.
extern const base::FeatureParam<bool> kAskGLensSearchHintText;
// Whether to show the description for the first contextual suggestion when
// header is hidden.
extern const base::FeatureParam<bool> kAskGShowFirstDescription;
// Whether to show the lens chip in omnibox composebox.
extern const base::FeatureParam<bool> kAskGComposeboxLensChip;
// Whether to use "Ask about this page" placeholder text in omnibox composebox.
extern const base::FeatureParam<bool> kAskGComposeboxPlaceholder;
// Whether to bypass the Lens privacy notice.
extern const base::FeatureParam<bool> kAskGBypassPrivacyNotice;
// Whether to show a chip instead of action for Ask G.
extern const base::FeatureParam<bool> kAskGShowChip;
// Whether the AskG entrypoint match and the contextual suggestions should use
// an "Opens in side panel" description (with a side panel icon) instead of the
// page host / "Ask Google about this page", when AskG opens the cobrowse side
// panel.
// Note that this parameter is created for a follow-up iteration of the current
// Ask G LE. This may be moved to another base param in the future.
extern const base::FeatureParam<bool> kAskGSuggestionSidePanelDescription;
// Whether to show an in-product help bubble on the Lens icon (see
// `kAskGLensIcon`) in the omnibox popup.
// Note that this parameter is created for a follow-up iteration of the current
// Ask G LE. This may be moved to another base param in the future.
extern const base::FeatureParam<bool> kAskGLensIconIph;
// Note: no new flags beyond this point.

namespace flag_descriptions {
extern const char kOmniboxDebugLogsName[];
extern const char kOmniboxDebugLogsDescription[];
}  // namespace flag_descriptions

}  // namespace omnibox

#endif  // COMPONENTS_OMNIBOX_COMMON_OMNIBOX_FEATURES_H_
