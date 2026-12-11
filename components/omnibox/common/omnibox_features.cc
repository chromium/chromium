// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/common/omnibox_features.h"

#include "base/feature_list.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/feature_map.h"
#include "base/no_destructor.h"
#include "components/omnibox/common/composebox_features.h"  // nogncheck
#include "components/omnibox/common/jni_headers/OmniboxFeatureMap_jni.h"
#endif

namespace omnibox {
namespace {
constexpr bool IS_ANDROID = !!BUILDFLAG(IS_ANDROID);
constexpr bool IS_CHROMEOS = !!BUILDFLAG(IS_CHROMEOS);
constexpr bool IS_IOS = !!BUILDFLAG(IS_IOS);

constexpr base::FeatureState DISABLED = base::FEATURE_DISABLED_BY_DEFAULT;
constexpr base::FeatureState ENABLED = base::FEATURE_ENABLED_BY_DEFAULT;

constexpr base::FeatureState enable_if(bool condition) {
  return condition ? ENABLED : DISABLED;
}
}  // namespace

// Feature to enable showing thumbnail in front of the Omnibox clipboard image
// search suggestion.
BASE_FEATURE(kImageSearchSuggestionThumbnail, enable_if(IS_ANDROID));

// Feature used to allow users to remove suggestions from clipboard.
BASE_FEATURE(kOmniboxRemoveSuggestionsFromClipboard, enable_if(IS_ANDROID));

// When enabled, uses the grouping framework with prefixed suggestions (i.e.
// autocomplete_grouper_sections.h) to limit and group (but not sort) matches.
BASE_FEATURE(kGroupingFrameworkForNonZPS,
             "OmniboxGroupingFrameworkForNonZPS",
             enable_if(IS_ANDROID));

// Feature used to cap max suggestions shown according to the params
// UIMaxAutocompleteMatches and UIMaxAutocompleteMatchesByProvider.
BASE_FEATURE(kUIExperimentMaxAutocompleteMatches,
             "OmniboxUIExperimentMaxAutocompleteMatches",
             DISABLED);

// Feature used to cap max suggestions to a dynamic limit based on how many URLs
// would be shown. E.g., show up to 10 suggestions if doing so would display no
// URLs; else show up to 8 suggestions if doing so would include 1 or more URLs.
BASE_FEATURE(kDynamicMaxAutocomplete,
             "OmniboxDynamicMaxAutocomplete",
             enable_if(!IS_IOS));

// Enables omnibox focus as a trigger for zero-prefix suggestions on web and
// SRP, subject to the same requirements and conditions as on-clobber
// suggestions.
BASE_FEATURE(kFocusTriggersWebAndSRPZeroSuggest,
             "OmniboxFocusTriggersWebAndSRPZeroSuggest",
             ENABLED);

// Enables on-clobber suggestions on iOS.
BASE_FEATURE(kOnClobberSuggestIOS, ENABLED);

// If enabled, contextual suggestion group headers in the Omnibox popup will
// be hidden (e.g. in order to minimize visual clutter in the zero-prefix
// state).
BASE_FEATURE(kHideContextualGroupHeaders, DISABLED);

// If enabled, suggestion group headers in the Omnibox popup will be hidden
// (e.g. in order to minimize visual clutter in the zero-prefix state).
BASE_FEATURE(kHideSuggestionGroupHeaders,
             "OmniboxHideSuggestionGroupHeaders",
             ENABLED);

// Enables showing tabs from other devices in zero-prefix suggest.
BASE_FEATURE(kOmniboxCrossDeviceTabZeroSuggest, DISABLED);
BASE_FEATURE_PARAM(int,
                   kOmniboxCrossDeviceTabZeroSuggestMaxAgeMinutes,
                   &kOmniboxCrossDeviceTabZeroSuggest,
                   5);
BASE_FEATURE_PARAM(
    int,
    kOmniboxCrossDeviceTabZeroSuggestDelayedContinuationMaxAgeMinutes,
    &kOmniboxCrossDeviceTabZeroSuggest,
    720);
BASE_FEATURE_PARAM(
    int,
    kOmniboxCrossDeviceTabZeroSuggestMaxDelayedContinuationUptimeMinutes,
    &kOmniboxCrossDeviceTabZeroSuggest,
    5);

// Enables the use of a request debouncer to throttle the number of ZPS prefetch
// requests initiated over a given period of time (to help minimize the
// performance impact of ZPS prefetching on the remote Suggest service).
BASE_FEATURE(kZeroSuggestPrefetchDebouncing, DISABLED);

// Enables prefetching of the zero prefix suggestions for composebox contexts.
BASE_FEATURE(kZeroSuggestPrefetchingForComposebox, DISABLED);

// Enables fetching NTP action chips as part of the NTP zero-prefix suggest
// prefetch response instead of sending a separate action chips request.
BASE_FEATURE(kZeroSuggestPrefetchActionChips, DISABLED);

// If true, allows the NTP action chips request to trigger the combined
// zero-prefix suggest prefetch early when chips are requested before the page
// finishes loading.
BASE_FEATURE_PARAM(bool,
                   kZeroSuggestPrefetchActionChipsEarlyPrefetch,
                   &kZeroSuggestPrefetchActionChips,
                   true);

// Enables prefetching of the zero prefix suggestions for eligible users on SRP.
BASE_FEATURE(kZeroSuggestPrefetchingOnSRP, enable_if(!IS_ANDROID));

// Enables prefetching of the zero prefix suggestions for eligible users on the
// Web (i.e. non-NTP and non-SRP URLs).
BASE_FEATURE(kZeroSuggestPrefetchingOnWeb, DISABLED);

// Enables triggering zero-suggest prefetch when a page finishes loading on
// Android, aligning with Desktop's page-load and tab-switch behavior.
BASE_FEATURE(kZeroSuggestPrefetchOnPageLoadAndTabSwitch, DISABLED);

// Features to provide head and tail non personalized search suggestion from
// compact on device models. More specifically, feature name with suffix
// Incognito / NonIncognito  will only controls behaviors under incognito /
// non-incognito mode respectively.
BASE_FEATURE(kOnDeviceHeadProviderIncognito,
             "OmniboxOnDeviceHeadProviderIncognito",
             ENABLED);
BASE_FEATURE(kOnDeviceHeadProviderNonIncognito,
             "OmniboxOnDeviceHeadProviderNonIncognito",
             ENABLED);
BASE_FEATURE(kOnDeviceTailModel,
             "OmniboxOnDeviceTailModel",
             enable_if(IS_ANDROID || IS_IOS));
BASE_FEATURE(kOnDeviceTailEnableEnglishModel,
             "OmniboxOnDeviceTailEnableEnglishModel",
             ENABLED);

// Feature used to fetch document suggestions.
BASE_FEATURE(kDocumentProvider, "OmniboxDocumentProvider", enable_if(!IS_IOS));

// If enabled, the authentication requirement for Drive suggestions is based on
// whether the primary account is available, i.e., the user is signed into
// Chrome, rarther than checking if any signed in account is available in the
// cookie jar.
BASE_FEATURE(kDocumentProviderPrimaryAccountRequirement,
             "OmniboxDocumentProviderPrimaryAccountRequirement",
             ENABLED);

// If enabled, the primary account must be subject to enterprise policies in
// order to receive Drive suggestions.
BASE_FEATURE(kDocumentProviderEnterpriseEligibility,
             "OmniboxDocumentProviderEnterpriseEligibility",
             ENABLED);

// If enabled, the enterprise eligibility requirement for Drive suggestions
// is considered met even when the account capability is unknown. Has no effect
// if kDocumentProviderEnterpriseEligibility is disabled.
BASE_FEATURE(kDocumentProviderEnterpriseEligibilityWhenUnknown,
             "OmniboxDocumentProviderEnterpriseEligibilityWhenUnknown",
             DISABLED);

// If enabled, the omnibox popup is not presented until the mouse button is
// released.
BASE_FEATURE(kShowPopupOnMouseReleased,
             "OmniboxShowPopupOnMouseReleased",
             ENABLED);

// If enabled, makes Most Visited Tiles a Horizontal render group.
// Horizontal render group decomposes aggregate suggestions (such as old Most
// Visited Tiles), expecting individual AutocompleteMatch entry for every
// element in the carousel.
BASE_FEATURE(kMostVisitedTilesHorizontalRenderGroup,
             "OmniboxMostVisitedTilesHorizontalRenderGroup",
             enable_if(IS_ANDROID));

// If enabled, expands autocompletion to possibly (depending on params) include
// suggestion titles and non-prefixes as opposed to be restricted to URL
// prefixes. Will also adjust the location bar UI and omnibox text selection to
// accommodate the autocompletions.
BASE_FEATURE(kRichAutocompletion, "OmniboxRichAutocompletion", ENABLED);

// Enables the AIM eligibility diagnostic component extension.
BASE_FEATURE(kAimEligibilityComponentExtension, DISABLED);
const base::FeatureParam<bool> kAimEligibilityUseComponentUpdater{
    &kAimEligibilityComponentExtension, "use_component_updater", true};

// Whether the aim button should dynamically change to portray the submission
// type.
BASE_FEATURE(kDynamicAimSubmit, DISABLED);

const base::FeatureParam<bool> kShowRhsAimHint{&kDynamicAimSubmit,
                                               "Omnibox_ShowRhsAimHint", false};

// When enabled, the multimodal input button is shown in the Omnibox.
BASE_FEATURE(kOmniboxMultimodalInput, ENABLED);

// Enables popup variations (e.g. accordion menu) for mobile Fusebox.
BASE_FEATURE(kOmniboxFuseboxPopupVariations, DISABLED);

// Enables model subtext and popup subtext in the Fusebox popup.
BASE_FEATURE(kOmniboxFuseboxUserEdModelSubtitles, DISABLED);

// Enables the Fusebox guided tour and NTP promo card.
BASE_FEATURE(kOmniboxFuseboxUserEdGuidedTour, DISABLED);

// Disables tab attachments for Canvas requests and disables Canvas if tabs are
// attached.
BASE_FEATURE(kOmniboxDisableTabsForCanvas, ENABLED);

// When enabled, AIM queries submitted from the Omnibox while on a web page open
// in a new tab instead of navigating away from the current page.
BASE_FEATURE(kOmniboxAimOpenInNewTab, DISABLED);

BASE_FEATURE(kMobileContextualSuggestions, DISABLED);

// Enables the AIM entrypoint for third party search engines.
BASE_FEATURE(kAim3pEntrypoint, ENABLED);
const base::FeatureParam<bool> kAim3pEntrypointDebug{
    &kAim3pEntrypoint, "Aim3pEntrypointDebug", false};

// When enabled, AI mode will remove verbatim suggestions from the suggestions
// list.
BASE_FEATURE(kAIMSuppressVerbatimMatch, ENABLED);

// When enabled, the AIM WebUI popup will defer showing until the WebUI has
// painted a clean frame, avoiding the issue of the popup being shown with a
// stale frame.
BASE_FEATURE(kOmniboxAimDeferShowUntilVisualStateReady, ENABLED);
// Consulted instead of `kOmniboxAimDeferShowUntilVisualStateReady` when the
// full WebUI omnibox is enabled, where the deferred show is not needed and only
// adds latency. See `omnibox::ShouldDeferAimShowUntilVisualStateReady()`.
BASE_FEATURE(kOmniboxAimDeferShowUntilVisualStateReadyWithFullWebUI, DISABLED);
// When enabled, the AIM WebUI popup does not create its WebUI content (and so
// its WebContents and renderer) while the browser window is built. Instead, it
// prewarms after the browser window's first presentation (and optionally after
// the active tab's first paint), or creates the content earlier if the popup is
// shown or another caller needs the AIM WebContents. See
// `OmniboxPopupAimPresenter`, `kOmniboxAimPopupCreateOnFirstPresentation`, and
// `kOmniboxAimPopupDeferUntilFirstTabPaint`.
// Enabled on ChromeOS, where session restore at login creates every restored
// window at once.
BASE_FEATURE(kOmniboxAimPopupDeferCreation, enable_if(IS_CHROMEOS));
// When enabled, the WebUI omnibox popup that shows suggestions does not create
// its WebUI content (and so its WebContents and renderer) while the browser
// window is built. Instead, it prewarms after the browser window's first
// presentation (and optionally after the active tab's first paint and/or
// omnibox focus), or creates the content earlier if the popup is shown. See
// `OmniboxPopupPresenter`, `kOmniboxWebUIPopupCreateOnFocus`, and
// `kOmniboxWebUIPopupDeferUntilFirstTabPaint`.
// Enabled on ChromeOS, like `kOmniboxAimPopupDeferCreation`.
BASE_FEATURE(kOmniboxWebUIPopupDeferCreation, enable_if(IS_CHROMEOS));
// When enabled, the Omnibox WebUI popup will defer showing until the WebUI has
// painted a clean frame, avoiding the issue of the popup being shown with a
// stale frame.
BASE_FEATURE(kOmniboxWebUIDeferShowUntilVisualStateReady, DISABLED);
// When enabled, the Omnibox Full WebUI popup will defer showing until the
// WebUI has painted a clean frame, avoiding the issue of the popup being shown
// with a stale frame.
// TODO(b/549125538): Figure out why timeout is consistently being hit.
BASE_FEATURE(kOmniboxFullWebUIDeferShowUntilVisualStateReady, DISABLED);
// When enabled, the Omnibox WebUI popup will debounce auto-resize events.
BASE_FEATURE(kOmniboxWebUIDebounceResize, ENABLED);
// When enabled, the AIM WebUI popup will debounce auto-resize events.
BASE_FEATURE(kOmniboxAimDebounceResize, DISABLED);
// When enabled, the Omnibox Full WebUI popup will debounce auto-resize events.
BASE_FEATURE(kOmniboxFullWebUIDebounceResize, DISABLED);
// When enabled, height workarounds are applied for the Omnibox WebUI popup.
BASE_FEATURE(kOmniboxWebUIHeightWorkarounds, ENABLED);
// When enabled, height workarounds are applied for the AIM WebUI popup.
BASE_FEATURE(kOmniboxAimHeightWorkarounds, ENABLED);
// Consulted instead of `kOmniboxAimHeightWorkarounds` when the full WebUI
// omnibox is enabled, where the workarounds are not needed and cause visible
// resize jank. See `omnibox::ShouldApplyAimHeightWorkarounds()`.
BASE_FEATURE(kOmniboxAimHeightWorkaroundsWithFullWebUI, DISABLED);
// When enabled, height workarounds are applied for the Omnibox Full WebUI popup.
BASE_FEATURE(kOmniboxFullWebUIHeightWorkarounds, DISABLED);
// If enabled, stabilizes the popup showing behavior on startup by forcing
// layout with a 1px height and hiding it initially to avoid visual artifacts.
BASE_FEATURE(kOmniboxWebUIPopupStabilizeStartupShow, ENABLED);
// When enabled, the AIM WebUI popup will detach its web contents when hidden.
BASE_FEATURE(kOmniboxAimDetachWebContentsOnHide, ENABLED);
// When enabled, the Omnibox WebUI popup will detach its web contents when
// hidden.
BASE_FEATURE(kOmniboxWebUIDetachWebContentsOnHide, ENABLED);
// When enabled, the Omnibox Full WebUI popup will detach its web contents
// when hidden.
BASE_FEATURE(kOmniboxFullWebUIDetachWebContentsOnHide, ENABLED);

// When enabled, the Omnibox WebUI popup will evict its saved compositor frame
// when hidden.
BASE_FEATURE(kOmniboxWebUIEvictOnHide, DISABLED);

// When enabled, the AIM WebUI popup will evict its saved compositor frame
// when hidden.
BASE_FEATURE(kOmniboxAimEvictOnHide, DISABLED);

// Consulted instead of `kOmniboxAimEvictOnHide` when the full WebUI omnibox is
// enabled, where evicting the stale frame is needed to avoid showing it on the
// next show. See `omnibox::ShouldAimEvictOnHide()`.
BASE_FEATURE(kOmniboxAimEvictOnHideWithFullWebUI, ENABLED);

// When enabled, the Omnibox Full WebUI popup will evict its saved compositor
// frame when hidden.
BASE_FEATURE(kOmniboxFullWebUIEvictOnHide, ENABLED);

// When enabled, the AIM WebUI popup's drop shadow is painted by the page
// rather than by the Views frame. Only takes effect when both the AIM
// popup and the full WebUI popup are enabled.
BASE_FEATURE(kOmniboxAimWebUIShadow, ENABLED);

// Same as `kOmniboxAimWebUIShadow`, but for the full WebUI popup.
BASE_FEATURE(kOmniboxFullWebUIShadow, ENABLED);

// When enabled, sizes the AIM popup child WebView bounds directly to its
// preferred height in RoundedOmniboxResultsFrame and eliminates transient
// height resets on hide.
BASE_FEATURE(kOmniboxAimSizeWebViewToPreferredHeight, DISABLED);

// When enabled, sizes the Classic WebUI popup child WebView bounds directly to
// its preferred height in RoundedOmniboxResultsFrame and eliminates transient
// height resets on hide.
BASE_FEATURE(kOmniboxWebUISizeWebViewToPreferredHeight, DISABLED);

// When enabled, sizes the Full WebUI popup child WebView bounds directly to its
// preferred height in RoundedOmniboxResultsFrame and eliminates transient
// height resets on hide/tab switch.
BASE_FEATURE(kOmniboxFullWebUISizeWebViewToPreferredHeight, DISABLED);

// When enabled, a WebUI omnibox popup presenter creates its native widget on
// the first `Show()` instead of when the popup is created with the browser
// window. The WebContents is still created and loaded up front. Kill switch.
BASE_FEATURE(kOmniboxWebUIPopupCreateWidgetOnShow, ENABLED);

// When enabled, a WebUI omnibox popup destroys its widget when it is hidden
// and builds a fresh one on the next show, so the new native window has no
// previous compositor content to present. This is applied to every WebUI popup
// presenter, including the AI Mode popup, but only takes effect when the full
// WebUI omnibox is enabled. The WebUI container (and its WebContents) is
// preserved across the swap, so this does not discard the pre-warmed renderer.
BASE_FEATURE(kOmniboxFullWebUIDestroyWidgetOnHide, ENABLED);
// Per-popup counterparts of `kOmniboxFullWebUIDestroyWidgetOnHide` that
// take effect regardless of whether the full WebUI omnibox is enabled.
BASE_FEATURE(kOmniboxAimDestroyWidgetOnHide, ENABLED);
BASE_FEATURE(kOmniboxWebUIDestroyWidgetOnHide, DISABLED);

// When enabled, the browser windows of a profile share their classic and AI
// Mode WebUI popups. A window that needs a popup takes an idle one of the same
// kind from another window instead of loading a new WebContents, and skips
// prewarming one if another window already has one.
BASE_FEATURE(kOmniboxWebUIPopupShareAcrossWindows, DISABLED);

// When enabled, a location bar creates its AI Mode popup (and the WebContents
// behind it) only once the profile is eligible for it, instead of at window
// creation. Ineligible profiles never show the popup, so this saves one
// WebUI document per window. Kill switch.
BASE_FEATURE(kOmniboxAimPopupRequireEligibility, ENABLED);

// When enabled, the WebUI searchbox will bypass OmniboxController and
// OmniboxEditModel.
BASE_FEATURE(kWebUISearchboxWithoutModelController, DISABLED);

// If enabled, debounces soft keyboard show/hide transitions in the Omnibox and
// suppresses the legacy NTP fakebox accessibility focus reset that hides the
// keyboard right after showing it. See crbug.com/534375541.
// Enabled by default; retained as a kill switch.
BASE_FEATURE(kOmniboxDebounceKeyboardVisibility, ENABLED);

// When enabled, skips redundant pre-tab omnibox/location-bar updates during
// `LocationBarView::Init()`, coalesces redundant `LocationBarView::OnChanged()`
// and `LocationIconView::Update()` calls during `LocationBarView::Update()`,
// and avoids the duplicate `TextChanged()` call in `OmniboxView::RevertAll()`.
BASE_FEATURE(kOmniboxSkipRedundantLocationBarUpdates, ENABLED);

// Feature used to default typed navigations to use HTTPS instead of HTTP.
// This only applies to navigations that don't have a scheme such as
// "example.com". Presently, typing "example.com" in a clean browsing profile
// loads http://example.com. When this feature is enabled, it should load
// https://example.com instead, with fallback to http://example.com if
// necessary.
// TODO(crbug.com/375004882): On non-iOS platforms, this feature is now
// superseded by HTTPS-Upgrades and will be removed in the near future.
BASE_FEATURE(kDefaultTypedNavigationsToHttps,
             "OmniboxDefaultTypedNavigationsToHttps",
             enable_if(IS_IOS));

// Parameter name used to look up the delay before falling back to the HTTP URL
// while trying an HTTPS URL. The parameter is treated as a TimeDelta, so the
// unit must be included in the value as well (e.g. 3s for 3 seconds).
// - If the HTTPS load finishes successfully during this time, the timer is
//   cleared and no more work is done.
// - Otherwise, a new navigation to the the fallback HTTP URL is started.
const char kDefaultTypedNavigationsToHttpsTimeoutParam[] = "timeout";

// If enabled, logs Omnibox URL scoring signals to OmniboxEventProto for
// training the ML scoring models.
BASE_FEATURE(kLogUrlScoringSignals, DISABLED);

// If true, enables history scoring signal annotator for populating history
// scoring signals associated with Search suggestions. These signals will be
// empty for Search suggestions otherwise.
BASE_FEATURE(kEnableHistoryScoringSignalsAnnotatorForSearches, DISABLED);

// If enabled, (floating-point) ML model scores are mapped to (integral)
// relevance scores by means of a piecewise function. This allows for the
// integration of URL model scores with search traditional scores.
BASE_FEATURE(kMlUrlPiecewiseMappedSearchBlending, DISABLED);

// If enabled, the ML scoring service will make use of an in-memory ML score
// cache in order to speed up the overall scoring process.
BASE_FEATURE(kMlUrlScoreCaching, enable_if(!IS_ANDROID));

// If enabled, runs the ML scoring model to assign new relevance scores to the
// URL suggestions and reranks them.
BASE_FEATURE(kMlUrlScoring, enable_if(!IS_ANDROID));

// If enabled, specifies how URL model scores integrate with search traditional
// scores.
BASE_FEATURE(kMlUrlSearchBlending, DISABLED);

// If enabled, creates Omnibox autocomplete URL scoring model. Prerequisite for
// `kMlUrlScoring` & `kMlUrlSearchBlending`.
BASE_FEATURE(kUrlScoringModel, enable_if(!IS_ANDROID));

// If enabled, sends a signal when a user touches down on a search suggestion to
// |SearchPrefetchService|. |SearchPrefetchService| will then prefetch
// suggestion iff the SearchNavigationPrefetch feature and "touch_down" param
// are enabled.
BASE_FEATURE(kOmniboxTouchDownTriggerForPrefetch, enable_if(IS_ANDROID));

// If enabled, sets up an off-main-thread (OMT) input receiver on Android to
// trigger prefetch requests immediately on touch down.
BASE_FEATURE(kOmniboxPrefetchSelectedSuggestionsOmtAndroid, DISABLED);

// Enables simultaneous prefetch and navigation on Enter KeyDown in Omnibox.
BASE_FEATURE(kOmniboxSearchPrefetchOnEnterKeyDown, enable_if(IS_ANDROID));

// Enables search prefetch when the soft keyboard (IME) signals a touch-down on
// its Search/Go action key, ahead of the key release.
BASE_FEATURE(kOmniboxSearchPrefetchOnImeActionKeyDown, DISABLED);

// If enabled, surfaces recent tabs, including tabs from other devices, as
// suggestions in the Android Tab Search overlay.
BASE_FEATURE(kAndroidTabSearchRecentTabs, DISABLED);

// If enabled, shows a close button on open tab suggestions in the Android Tab
// Search overlay, allowing users to close tabs directly from the suggestions
// list.
BASE_FEATURE(kAndroidTabSearchCloseTabButton, DISABLED);

// Enables keyword-based site search functionality on Android devices.
BASE_FEATURE(kOmniboxSiteSearch, DISABLED);

// Enables additional site search providers for the Site search Starter Pack.
BASE_FEATURE(kStarterPackExpansion, enable_if(!IS_IOS));

// Enables an informational IPH message at the bottom of the Omnibox directing
// users to certain starter pack engines.
BASE_FEATURE(kStarterPackIPH, DISABLED);

// Enables an '@aimode' starter pack keyword for eligible users only.
BASE_FEATURE(kAiModeStartPack, DISABLED);

// If enabled, |SearchProvider| will not function in Zero Suggest.
BASE_FEATURE(kAblateSearchProviderWarmup, DISABLED);

// If enabled, hl= is reported in search requests (applicable to iOS only).
BASE_FEATURE(kReportApplicationLanguageInSearchRequest, ENABLED);

// When enabled, appends the invocation source parameter to search URLs.
BASE_FEATURE(kOmniboxAppendInvocationSource, DISABLED);

// When enabled, truncates the length of the value attached to the "oq" URL
// parameter of search URLs.
BASE_FEATURE(kTruncateSearchUrlOq, ENABLED);

// When enabled, truncates the length of the value attached to the "q" URL
// parameter of search URLs.
BASE_FEATURE(kTruncateSearchUrlQ, ENABLED);

// When enabled, the Android omnibox suggestions container starts inflating on a
// background thread as soon as AutocompleteCoordinator is created (rather than
// on native initialization), and is never inflated synchronously as a fallback.
BASE_FEATURE(kOmniboxEarlyInflation, DISABLED);

// When enabled, AIM image attachments will be downscaled on load before
// reaching the C++ side.
BASE_FEATURE(kOmniboxAimImageDownscaling, ENABLED);

// Updates various NTP/Omnibox assets and descriptions for visual alignment on
// iOS.
BASE_FEATURE(kOmniboxMobileParityUpdate, ENABLED);

// Updates various NTP/Omnibox assets and descriptions for visual alignment on
// Android and iOS, V2.
BASE_FEATURE(kOmniboxMobileParityUpdateV2, ENABLED);

// Kill switch. If enabled, the Android X-Geo header is dropped when the device
// hands back a precise fix for a site that only holds approximate location
// permission, rather than sending the precise coordinates tagged as coarse.
BASE_FEATURE(kOmniboxXGeoFailClosedOnPreciseLeak, ENABLED);

// Kill switch. If enabled, BaseSearchProvider::SetDeletionURL() validates that
// the deletion URL is valid, uses HTTP or HTTPS, and is same-origin with the
// suggesting TemplateURL's search URL.
BASE_FEATURE(kOmniboxValidateDeletionUrl, ENABLED);

// The features below allow tuning number of suggestions offered to users in
// specific contexts. These features are default enabled and are used to control
// related fieldtrial parameters.
BASE_FEATURE(kNumNtpZpsRecentSearches,
             "OmniboxNumNtpZpsRecentSearches",
             ENABLED);
BASE_FEATURE(kNumNtpZpsTrendingSearches,
             "OmniboxNumNtpZpsTrendingSearches",
             ENABLED);
BASE_FEATURE(kNumWebZpsRecentSearches,
             "OmniboxNumWebZpsRecentSearches",
             ENABLED);
BASE_FEATURE(kNumWebZpsRelatedSearches,
             "OmniboxNumWebZpsRelatedSearches",
             ENABLED);
BASE_FEATURE(kNumWebZpsMostVisitedUrls,
             "OmniboxNumWebZpsMostVisitedUrls",
             ENABLED);
BASE_FEATURE(kNumSrpZpsRecentSearches,
             "OmniboxNumSrpZpsRecentSearches",
             ENABLED);
BASE_FEATURE(kNumSrpZpsRelatedSearches,
             "OmniboxNumSrpZpsRelatedSearches",
             ENABLED);

// If enabled, search aggregators defined by the
// EnterpriseSearchAggregatorSettings policy are saved into prefs and available
// in the TemplateURLService, so that they can be accessed from the Omnibox and
// the Settings page.
BASE_FEATURE(kEnableSearchAggregatorPolicy, ENABLED);

BASE_FEATURE(kUseAgentspace25Logo, ENABLED);

// Enables preconnecting to omnibox suggestions that are not only Search types.
BASE_FEATURE(kPreconnectNonSearchOmniboxSuggestions, ENABLED);

// Controls whether the composebox
BASE_FEATURE(kComposeboxUsesChromeComposeClient, ENABLED);

// Controls whether or not contextual composebox should display suggestions.
BASE_FEATURE(kComposeboxAttachmentsTypedState, DISABLED);

// Whether to enable Google Drive context menu option in the composebox.
BASE_FEATURE(kComposeboxDriveContextMenuOption,
             enable_if(!IS_ANDROID && !IS_IOS));
const base::FeatureParam<bool> kComposeboxDriveIdentityFallback{
    &kComposeboxDriveContextMenuOption, "enable_identity_fallback", true};

// Whether to enable Google Drive context menu option's disclaimer flow in the
// composebox.
BASE_FEATURE(kComposeboxDriveContextMenuOptionDisclaimer,
             enable_if(!IS_ANDROID && !IS_IOS));

// For Workspace AIM, the Flow ID is the ConsentKit frontend identifier
// (CHOICEFLOW_PCONTEXT_WORKSPACE_AIM = 76).
const base::FeatureParam<int> kComposeboxDriveConsentFlowId{
    &kComposeboxDriveContextMenuOptionDisclaimer, "flow_id", 76};

#if BUILDFLAG(IS_IOS)
// For Chrome on iOS:
// - Product ID: Chrome iOS (71720513)
// - Product Surface: SEARCH_AIM (29)
const base::FeatureParam<int> kComposeboxDriveConsentProductId{
    &kComposeboxDriveContextMenuOptionDisclaimer, "product_id", 71720513};
const base::FeatureParam<int> kComposeboxDriveConsentProductSurface{
    &kComposeboxDriveContextMenuOptionDisclaimer, "product_surface", 29};
#elif BUILDFLAG(IS_ANDROID)
// For Chrome on Android:
// - Product ID: Chrome Android (111611457)
// - Product Surface: SEARCH_AIM (29)
const base::FeatureParam<int> kComposeboxDriveConsentProductId{
    &kComposeboxDriveContextMenuOptionDisclaimer, "product_id", 111611457};
const base::FeatureParam<int> kComposeboxDriveConsentProductSurface{
    &kComposeboxDriveContextMenuOptionDisclaimer, "product_surface", 29};
#else
// For Chrome on Desktop:
// - Product ID: Chrome Desktop (67911908)
// - Product Surface: CHROME_DESKTOP_NEW_TAB_PAGE (76)
const base::FeatureParam<int> kComposeboxDriveConsentProductId{
    &kComposeboxDriveContextMenuOptionDisclaimer, "product_id", 67911908};
const base::FeatureParam<int> kComposeboxDriveConsentProductSurface{
    &kComposeboxDriveContextMenuOptionDisclaimer, "product_surface", 76};
#endif
const base::FeatureParam<std::string> kComposeboxDriveConsentEntrypointId{
    &kComposeboxDriveContextMenuOptionDisclaimer, "entrypoint_id", "aim-drive"};

// Whether to enable the signin promo for the Google Drive context menu option.
BASE_FEATURE(kComposeboxDriveContextMenuOptionSigninPromo, DISABLED);

// Whether to force the Google Drive disclaimer to be accepted. This flag is
// only used for testing purposes since dasher accounts are not allowed to
// consent via pContext.
BASE_FEATURE(kForceDriveDisclaimerAccepted,
             DISABLED);

// Whether the composebox should show a verbatim match for context in
// zero-suggest.
BASE_FEATURE(kComposeboxVerbatimMatchZeroSuggest, ENABLED);

// Whether to disable warmup requests for the composebox.
BASE_FEATURE(kDisableComposeboxWarmupRequests, ENABLED);

// Enables passthrough params to be sent to the AIM eligibility service.
BASE_FEATURE(kAimUrlInterceptPassthrough, DISABLED);

BASE_FEATURE(kOmniboxDebugLogs, base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch - Enables voice search coherence across composeboxes in NTP,
// cobrowsing, omnibox by default, unless feature param overrides.
//  - Submit and stop buttons in voice search mode.
//  - New voice recording animation.
//  - New metrics for voice search across composeboxes.
//  - No live transcription below the new recording animation.
BASE_FEATURE(kVoiceSearchCoherenceComposeboxes,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDrivePickerV2Scope, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables voice search coherence (as described above) only for cobrowsing.
// Overrides the default (default was all surfaces enabled).
const base::FeatureParam<bool> kVoiceSearchCoherenceComposeboxCobrowsingOnly{
    &kVoiceSearchCoherenceComposeboxes,
    "VoiceSearchCoherenceComposeboxCobrowsingOnly", false};

// Enables voice search live experiment for NTP searchbox, (arm 1):
//  - Submit and stop buttons in voice search mode.
//  - New voice recording animation.
//  - New metrics for voice search across searchbox.
//  - NO live transcription below the new recording animation.
BASE_FEATURE(kVoiceSearchCoherenceSearchbox, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables voice search live experiment for NTP searchbox, (arm 2):
//  - Submit and stop buttons in voice search mode.
//  - New voice recording animation.
//  - New metrics for voice search for NTP searchbox.
//  - DIFF: adds live transcription below the new recording animation.
const base::FeatureParam<bool>
    kVoiceSearchCoherenceSearchboxWithLiveTranscription{
        &kVoiceSearchCoherenceSearchbox,
        "VoiceSearchCoherenceSearchboxWithLiveTranscription", false};

// Enables 3-second auto-endpointing for NTP Realbox voice search.
// When enabled, voice search automatically submits after 3 seconds of trailing
// silence.
const base::FeatureParam<bool> kVoiceSearchCoherenceRealboxAutoEndpoint{
    &kVoiceSearchCoherenceSearchbox, "VoiceSearchCoherenceRealboxAutoEndpoint",
    false};

// Enables helper text (e.g. "Listening...") in NTP Realbox voice search.
const base::FeatureParam<bool> kVoiceSearchCoherenceRealboxHelperText{
    &kVoiceSearchCoherenceSearchbox, "VoiceSearchCoherenceRealboxHelperText",
    false};

// Keeps the legacy NTP Realbox voice search UI, the one users get with
// kVoiceSearchCoherenceSearchbox disabled. Voice search requests still carry
// the NTP routing params, so only the speech service's recognizer changes.
const base::FeatureParam<bool> kVoiceSearchCoherenceRealboxKeepLegacyUi{
    &kVoiceSearchCoherenceSearchbox, "VoiceSearchCoherenceRealboxKeepLegacyUi",
    false};

#if BUILDFLAG(IS_ANDROID)
// Prevents intermediate AutocompleteResult updates from being sent to Java on
// low-end devices. This aims at eliminating time spent on constructing,
// measuring, and laying out views that are about to be discarded, and reducing
// the volume of JNI jumps.
BASE_FEATURE(kSuppressIntermediateACUpdatesOnLowEndDevices, DISABLED);

// When enabled, delay focusTab to prioritize navigation
// (https://crbug.com/374852568).
BASE_FEATURE(kPostDelayedTaskFocusTab, ENABLED);

// Controls various Omnibox Diagnostics features.
BASE_FEATURE(kDiagnostics, "OmniboxDiagnostics", DISABLED);

// Force the realbox on Android regardless of platform/configuration checks.
BASE_FEATURE(kForceAndroidRealbox, DISABLED);

// If enabled, disables ligatures in the URL bar on Android.
BASE_FEATURE(kUrlBarWithoutLigatures, ENABLED);

// Kill switch: when enabled, the URL bar's stylus handwriting bounds do not
// extend above the URL bar. The Android platform default extends the
// handwriting-initiation area 40dp above an editable TextView, which overlaps
// the tablet tab strip and causes stylus drags on tabs to start handwriting in
// the omnibox instead (b/514550853).
BASE_FEATURE(kUrlBarNoHandwritingBoundsAbove, ENABLED);

// When enabled, the UrlBar switches IME input type between URL entry
// (TYPE_TEXT_VARIATION_URI) for conventional requests and natural text
// composition for AI Mode requests, restarting input on transitions.
BASE_FEATURE(kOmniboxUrlBarAimNaturalTextIme, DISABLED);

// If enabled, OmniboxSuggestionsDropdown will force reset the scroll position
// of the Omnibox suggestion list to the top during any re-layout.
BASE_FEATURE(kResetSuggestionsScroll, DISABLED);

// If enabled, the typed-text autocomplete request is started right after the
// next frame is drawn (i.e. once the location bar has repainted with the new
// character), rather than after a fixed 30ms delay. The fixed delay is the
// single largest component of keystroke-to-suggestions latency
// (b/578525544).
BASE_FEATURE(kOmniboxPostFrameAutocompleteStart, DISABLED);

// Kill switch for special handling for session-less voice search queries
// (e.g. from NTP fakebox). This special case was added to address b/541295247.
BASE_FEATURE(kOmniboxSessionlessVoiceSearch, ENABLED);

// Kill switch for suppressing status icon during HTTP/HTTPS navigation.
BASE_FEATURE(kSuppressStatusIconDuringHttpNavigation, ENABLED);

// Kill switch for displaying security-oriented URLs in Omnibox suggestions.
BASE_FEATURE(kOmniboxSuggestSecureUrls, ENABLED);

// Kill switch for computing and probing alternative navigation matches for
// intranet redirects on Android.
BASE_FEATURE(kOmniboxAndroidIntranetRedirect, ENABLED);

// If enabled, the Omnibox, New Tab Page and toolbar mic buttons delegate voice
// capture and transcription to the Android Google App Voice Plate (via an
// explicit activity intent), and navigate directly upon receiving the
// transcription.
BASE_FEATURE(kOmniboxVoicePlateIntent, DISABLED);

// If enabled, Omnibox suggestion icons are rasterized from the native
// gfx::VectorIcon definitions (shared with desktop) instead of being sourced
// from Android XML drawables.
BASE_FEATURE(kOmniboxNativeVectorIcons, DISABLED);

// If enabled, Fusebox icons identified by IconResourceIds (e.g. tool and model
// icons) are rendered from the native OmniboxIconSource, falling back to the
// bundled Android drawables when an icon is unavailable.
BASE_FEATURE(kOmniboxFuseboxNativeIcons, DISABLED);

// If enabled, the AI Mode button in the desktop omnibox is stateful: it stays
// visible in AI Mode, and turns into a send button once there is something to
// submit.
BASE_FEATURE(kOmniboxStatefulAiModeButton, DISABLED);

namespace android {
static int64_t JNI_OmniboxFeatureMap_GetNativeMap(JNIEnv* env) {
  static const base::Feature* const kFeaturesExposedToJava[] = {
      &kDiagnostics,
      &kForceAndroidRealbox,
      &kOmniboxTouchDownTriggerForPrefetch,
      &kOmniboxPrefetchSelectedSuggestionsOmtAndroid,
      &kOmniboxEarlyInflation,
      &kRichAutocompletion,
      &kUrlBarWithoutLigatures,
      &kUrlBarNoHandwritingBoundsAbove,
      &kOmniboxUrlBarAimNaturalTextIme,
      &kPostDelayedTaskFocusTab,
      &kOmniboxMobileParityUpdateV2,
      &kOmniboxXGeoFailClosedOnPreciseLeak,
      &kPlatformAgnosticXGeo,
      &kInlineLocationSignaling,
      &kOmniboxSiteSearch,
      &kOmniboxMultimodalInput,
      &kOmniboxFuseboxPopupVariations,
      &kOmniboxFuseboxUserEdModelSubtitles,
      &kOmniboxFuseboxUserEdGuidedTour,
      &kAIMSuppressVerbatimMatch,
      &kAim3pEntrypoint,
      &kResetSuggestionsScroll,
      &kOmniboxPostFrameAutocompleteStart,
      &kStarterPackExpansion,
      &kOmniboxSearchPrefetchOnEnterKeyDown,
      &kOmniboxSearchPrefetchOnImeActionKeyDown,
      &kOmniboxAimImageDownscaling,
      &kOmniboxDebounceKeyboardVisibility,
      &kOmniboxDisableTabsForCanvas,
      &kOmniboxAimOpenInNewTab,
      &kMobileContextualSuggestions,
      &kOmniboxSessionlessVoiceSearch,
      &kSuppressStatusIconDuringHttpNavigation,
      &kOmniboxSuggestSecureUrls,
      &kZeroSuggestPrefetchOnPageLoadAndTabSwitch,
      &kAndroidTabSearchCloseTabButton,
      &kOmniboxVoicePlateIntent,
      &kOmniboxNativeVectorIcons,
      &kOmniboxFuseboxNativeIcons,
      &kOmniboxStatefulAiModeButton,
      &kDynamicAimFulfillment,
      &kDynamicAimFulfillmentAndroidOmnibox};
  static base::NoDestructor<base::android::FeatureMap> kFeatureMap(
      kFeaturesExposedToJava);
  return reinterpret_cast<int64_t>(kFeatureMap.get());
}
}  // namespace android
#endif  // BUILDFLAG(IS_ANDROID)

// If enabled, X-Geo headers are sent using the platform-agnostic C++
// implementation. On Android, enabling this flag will disable the legacy Java
// implementation.
BASE_FEATURE(kPlatformAgnosticXGeo, ENABLED);

// If enabled, URL-what-you-typed matches are made the default match instead of
// matches for the same URL with different casing, so verbatim input casing is
// preserved for URL paths, which may be case sensitive.
BASE_FEATURE(kOmniboxPreserveVerbatimUrlCase, ENABLED);

BASE_FEATURE(kShortcutsBackendFastStartup, DISABLED);

// If enabled, Inline Location Signaling is enabled gating all development
// and experimentation for the feature.
BASE_FEATURE(kInlineLocationSignaling, DISABLED);

constexpr base::FeatureParam<InlineLocationSignalingDisplayOrder>::Option
    kInlineLocationSignalingDisplayOrderOptions[] = {
        {InlineLocationSignalingDisplayOrder::kDisplayBelow, "DisplayBelow"},
        {InlineLocationSignalingDisplayOrder::kDisplayAbove, "DisplayAbove"},
};

const base::FeatureParam<InlineLocationSignalingDisplayOrder>
    kInlineLocationSignalingDisplayOrder{
        &kInlineLocationSignaling, "display_order",
        InlineLocationSignalingDisplayOrder::kDisplayBelow,
        &kInlineLocationSignalingDisplayOrderOptions};

constexpr base::FeatureParam<InlineLocationSignalingWording>::Option
    kInlineLocationSignalingWordingOptions[] = {
        {InlineLocationSignalingWording::kUseApproximateLocation,
         "UseApproximateLocation"},
        {InlineLocationSignalingWording::kUseLocation, "UseLocation"},
};

const base::FeatureParam<InlineLocationSignalingWording>
    kInlineLocationSignalingWording{
        &kInlineLocationSignaling, "wording",
        InlineLocationSignalingWording::kUseApproximateLocation,
        &kInlineLocationSignalingWordingOptions};

// If enabled, the "Ask Google about this page" action will route to cobrowse.
BASE_FEATURE(kWebUIOmniboxAskGAboutThisPage, DISABLED);

const base::FeatureParam<bool> kAskGCoBrowse{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGCoBrowse", false};
const base::FeatureParam<bool> kAskGCoBrowseWithVisualSelection{
    &kWebUIOmniboxAskGAboutThisPage,
    "Omnibox_AskGCoBrowseWithVisualSelection", false};
const base::FeatureParam<bool> kAskGComposeBox{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGComposeBox", false};
const base::FeatureParam<bool> kAskGLensChipRoute{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGLensChipRoute", false};
const base::FeatureParam<bool> kAskGSwapIcon{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGSwapIcon", false};
const base::FeatureParam<bool> kAskGSwapSuggestionIcon{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGSwapSuggestionIcon", false};
const base::FeatureParam<bool> kAskGCurrentTabChip{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGCurrentTabChip", false};
const base::FeatureParam<bool> kAskGLensIcon{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGLensIcon", false};
const base::FeatureParam<bool> kAskGLensSearchHintText{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGLensSearchHintText", false};
const base::FeatureParam<bool> kAskGShowFirstDescription{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGShowFirstDescription", false};
const base::FeatureParam<bool> kAskGComposeboxLensChip{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGComposeboxLensChip", false};
const base::FeatureParam<bool> kAskGComposeboxPlaceholder{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGComposeboxPlaceholder", false};
const base::FeatureParam<bool> kAskGBypassPrivacyNotice{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGBypassPrivacyNotice", false};
const base::FeatureParam<bool> kAskGShowChip{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGShowChip", false};
const base::FeatureParam<bool> kAskGSuggestionSidePanelDescription{
    &kWebUIOmniboxAskGAboutThisPage,
    "Omnibox_AskGSuggestionSidePanelDescription", false};
const base::FeatureParam<bool> kAskGLensIconIph{
    &kWebUIOmniboxAskGAboutThisPage, "Omnibox_AskGLensIconIph", false};

// Note: no new flags beyond this point.

namespace flag_descriptions {
const char kOmniboxDebugLogsName[] = "Omnibox debug logs";
const char kOmniboxDebugLogsDescription[] =
    "Enables logging that can be read from an internals page.";
}  // namespace flag_descriptions

}  // namespace omnibox

#if BUILDFLAG(IS_ANDROID)
DEFINE_JNI(OmniboxFeatureMap)
#endif
