// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/common/omnibox_features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/feature_map.h"
#include "base/no_destructor.h"
#include "components/omnibox/common/composebox_features.h"  // nogncheck
#include "components/omnibox/common/jni_headers/OmniboxFeatureMap_jni.h"
#endif

namespace omnibox {
// Feature to enable showing thumbnail in front of the Omnibox clipboard image
// search suggestion.
BASE_FEATURE(kImageSearchSuggestionThumbnail,
             BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                   : base::FEATURE_DISABLED_BY_DEFAULT);

// Feature used to allow users to remove suggestions from clipboard.
BASE_FEATURE(kOmniboxRemoveSuggestionsFromClipboard,
             BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                   : base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, uses the grouping framework with prefixed suggestions (i.e.
// autocomplete_grouper_sections.h) to limit and group (but not sort) matches.
BASE_FEATURE(kGroupingFrameworkForNonZPS,
             "OmniboxGroupingFrameworkForNonZPS",
             BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                   : base::FEATURE_DISABLED_BY_DEFAULT);

// Feature used to cap max suggestions shown according to the params
// UIMaxAutocompleteMatches and UIMaxAutocompleteMatchesByProvider.
BASE_FEATURE(kUIExperimentMaxAutocompleteMatches,
             "OmniboxUIExperimentMaxAutocompleteMatches",
             base::FEATURE_DISABLED_BY_DEFAULT);

// Feature used to cap max suggestions to a dynamic limit based on how many URLs
// would be shown. E.g., show up to 10 suggestions if doing so would display no
// URLs; else show up to 8 suggestions if doing so would include 1 or more URLs.
BASE_FEATURE(kDynamicMaxAutocomplete,
             "OmniboxDynamicMaxAutocomplete",
             !BUILDFLAG(IS_IOS) ? base::FEATURE_ENABLED_BY_DEFAULT
                                : base::FEATURE_DISABLED_BY_DEFAULT);

// Enables omnibox focus as a trigger for zero-prefix suggestions on web and
// SRP, subject to the same requirements and conditions as on-clobber
// suggestions.
BASE_FEATURE(kFocusTriggersWebAndSRPZeroSuggest,
             "OmniboxFocusTriggersWebAndSRPZeroSuggest",
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables on-clobber suggestions on iOS.
BASE_FEATURE(kOnClobberSuggestIOS, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, contextual suggestion group headers in the Omnibox popup will
// be hidden (e.g. in order to minimize visual clutter in the zero-prefix
// state).
BASE_FEATURE(kHideContextualGroupHeaders, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, suggestion group headers in the Omnibox popup will be hidden
// (e.g. in order to minimize visual clutter in the zero-prefix state).
BASE_FEATURE(kHideSuggestionGroupHeaders,
             "OmniboxHideSuggestionGroupHeaders",
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables showing tabs from other devices in zero-prefix suggest.
BASE_FEATURE(kOmniboxCrossDeviceTabZeroSuggest,
             base::FEATURE_DISABLED_BY_DEFAULT);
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
BASE_FEATURE(kZeroSuggestPrefetchDebouncing, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables prefetching of the zero prefix suggestions for composebox contexts.
BASE_FEATURE(kZeroSuggestPrefetchingForComposebox,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables fetching NTP action chips as part of the NTP zero-prefix suggest
// prefetch response instead of sending a separate action chips request.
BASE_FEATURE(kZeroSuggestPrefetchActionChips,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If true, allows the NTP action chips request to trigger the combined
// zero-prefix suggest prefetch early when chips are requested before the page
// finishes loading.
BASE_FEATURE_PARAM(bool,
                   kZeroSuggestPrefetchActionChipsEarlyPrefetch,
                   &kZeroSuggestPrefetchActionChips,
                   true);

// Enables prefetching of the zero prefix suggestions for eligible users on SRP.
BASE_FEATURE(kZeroSuggestPrefetchingOnSRP,
             !BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                    : base::FEATURE_DISABLED_BY_DEFAULT);

// Enables prefetching of the zero prefix suggestions for eligible users on the
// Web (i.e. non-NTP and non-SRP URLs).
BASE_FEATURE(kZeroSuggestPrefetchingOnWeb, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables triggering zero-suggest prefetch when a page finishes loading on
// Android, aligning with Desktop's page-load and tab-switch behavior.
BASE_FEATURE(kZeroSuggestPrefetchOnPageLoadAndTabSwitch,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Features to provide head and tail non personalized search suggestion from
// compact on device models. More specifically, feature name with suffix
// Incognito / NonIncognito  will only controls behaviors under incognito /
// non-incognito mode respectively.
BASE_FEATURE(kOnDeviceHeadProviderIncognito,
             "OmniboxOnDeviceHeadProviderIncognito",
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kOnDeviceHeadProviderNonIncognito,
             "OmniboxOnDeviceHeadProviderNonIncognito",
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kOnDeviceTailModel,
             "OmniboxOnDeviceTailModel",
             BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
                 ? base::FEATURE_ENABLED_BY_DEFAULT
                 : base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kOnDeviceTailEnableEnglishModel,
             "OmniboxOnDeviceTailEnableEnglishModel",
             base::FEATURE_ENABLED_BY_DEFAULT);

// Feature used to fetch document suggestions.
BASE_FEATURE(kDocumentProvider,
             "OmniboxDocumentProvider",
             !BUILDFLAG(IS_IOS) ? base::FEATURE_ENABLED_BY_DEFAULT
                                : base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the authentication requirement for Drive suggestions is based on
// whether the primary account is available, i.e., the user is signed into
// Chrome, rarther than checking if any signed in account is available in the
// cookie jar.
BASE_FEATURE(kDocumentProviderPrimaryAccountRequirement,
             "OmniboxDocumentProviderPrimaryAccountRequirement",
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the primary account must be subject to enterprise policies in
// order to receive Drive suggestions.
BASE_FEATURE(kDocumentProviderEnterpriseEligibility,
             "OmniboxDocumentProviderEnterpriseEligibility",
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the enterprise eligibility requirement for Drive suggestions
// is considered met even when the account capability is unknown. Has no effect
// if kDocumentProviderEnterpriseEligibility is disabled.
BASE_FEATURE(kDocumentProviderEnterpriseEligibilityWhenUnknown,
             "OmniboxDocumentProviderEnterpriseEligibilityWhenUnknown",
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the omnibox popup is not presented until the mouse button is
// released.
BASE_FEATURE(kShowPopupOnMouseReleased,
             "OmniboxShowPopupOnMouseReleased",
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, makes Most Visited Tiles a Horizontal render group.
// Horizontal render group decomposes aggregate suggestions (such as old Most
// Visited Tiles), expecting individual AutocompleteMatch entry for every
// element in the carousel.
BASE_FEATURE(kMostVisitedTilesHorizontalRenderGroup,
             "OmniboxMostVisitedTilesHorizontalRenderGroup",
             BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                   : base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, expands autocompletion to possibly (depending on params) include
// suggestion titles and non-prefixes as opposed to be restricted to URL
// prefixes. Will also adjust the location bar UI and omnibox text selection to
// accommodate the autocompletions.
BASE_FEATURE(kRichAutocompletion,
             "OmniboxRichAutocompletion",
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the AIM eligibility diagnostic component extension.
BASE_FEATURE(kAimEligibilityComponentExtension,
             base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kAimEligibilityUseComponentUpdater{
    &kAimEligibilityComponentExtension, "use_component_updater", true};

// Whether the aim button should dynamically change to portray the submission
// type.
BASE_FEATURE(kDynamicAimSubmit, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<bool> kShowRhsAimHint{&kDynamicAimSubmit,
                                               "Omnibox_ShowRhsAimHint", false};

// When enabled, the multimodal input button is shown in the Omnibox.
BASE_FEATURE(kOmniboxMultimodalInput, base::FEATURE_ENABLED_BY_DEFAULT);
// Whether the composeplate button on the NTP focuses the omnibox in AI Mode.
BASE_FEATURE_PARAM(bool,
                   kRedirectComposeplateButton,
                   &kOmniboxMultimodalInput,
                   "redirect_composeplate_button",
                   false);
// A necessary but not sufficient condition to show the current tab button.
BASE_FEATURE_PARAM(bool,
                   kAllowCurrentTab,
                   &kOmniboxMultimodalInput,
                   "allow_current_tab",
                   true);
// Whether the bottom sheet popup should be shown for multimodal input.
BASE_FEATURE_PARAM(bool,
                   kMultimodalShowBottomSheetPopup,
                   &kOmniboxMultimodalInput,
                   "show_bottom_sheet_popup",
                   false);
// Whether to use the "Ask" hint text in the omnibox on mobile.
BASE_FEATURE_PARAM(bool,
                   kUseAskHintForNtp,
                   &kOmniboxMultimodalInput,
                   "use_ask_hint_for_ntp",
                   false);
// Whether to show the plus button in the search box of the NTP.
BASE_FEATURE_PARAM(bool,
                   kShowNtpPlusButton,
                   &kOmniboxMultimodalInput,
                   "show_ntp_plus_button",
                   true);
// Whether the plus button in the search box of the NTP focuses the omnibox.
BASE_FEATURE_PARAM(bool,
                   kFocusFuseboxFromNtpPlusButton,
                   &kOmniboxMultimodalInput,
                   "focus_fusebox_from_ntp_plus_button",
                   false);

// Enables popup variations (e.g. accordion menu) for mobile Fusebox.
BASE_FEATURE(kOmniboxFuseboxPopupVariations, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables model subtext and popup subtext in the Fusebox popup.
BASE_FEATURE(kOmniboxFuseboxUserEdModelSubtitles,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the Fusebox guided tour and NTP promo card.
BASE_FEATURE(kOmniboxFuseboxUserEdGuidedTour,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, AIM queries submitted from the Omnibox while on a web page open
// in a new tab instead of navigating away from the current page.
BASE_FEATURE(kOmniboxAimOpenInNewTab, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kMobileContextualSuggestions, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the AIM entrypoint for third party search engines.
BASE_FEATURE(kAim3pEntrypoint, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<bool> kAim3pEntrypointDebug{
    &kAim3pEntrypoint, "Aim3pEntrypointDebug", false};

// When enabled, the AIM WebUI popup will defer showing until the WebUI has
// painted a clean frame, avoiding the issue of the popup being shown with a
// stale frame.
BASE_FEATURE(kOmniboxAimDeferShowUntilVisualStateReady,
             base::FEATURE_ENABLED_BY_DEFAULT);
// Consulted instead of `kOmniboxAimDeferShowUntilVisualStateReady` when the
// full WebUI omnibox is enabled, where the deferred show is not needed and only
// adds latency. See `omnibox::ShouldDeferAimShowUntilVisualStateReady()`.
BASE_FEATURE(kOmniboxAimDeferShowUntilVisualStateReadyWithFullWebUI,
             base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, the AIM WebUI popup does not create its WebUI content (and so
// its WebContents and renderer) while the browser window is built. Instead, it
// prewarms after the browser window's first presentation (and optionally after
// the active tab's first paint), or creates the content earlier if the popup is
// shown or another caller needs the AIM WebContents. See
// `OmniboxPopupAimPresenter`, `kOmniboxAimPopupCreateOnFirstPresentation`, and
// `kOmniboxAimPopupDeferUntilFirstTabPaint`.
// Enabled on ChromeOS, where session restore at login creates every restored
// window at once.
BASE_FEATURE(kOmniboxAimPopupDeferCreation,
             BUILDFLAG(IS_CHROMEOS) ? base::FEATURE_ENABLED_BY_DEFAULT
                                    : base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, the WebUI omnibox popup that shows suggestions does not create
// its WebUI content (and so its WebContents and renderer) while the browser
// window is built. Instead, it prewarms after the browser window's first
// presentation (and optionally after the active tab's first paint and/or
// omnibox focus), or creates the content earlier if the popup is shown. See
// `OmniboxPopupPresenter`, `kOmniboxWebUIPopupCreateOnFocus`, and
// `kOmniboxWebUIPopupDeferUntilFirstTabPaint`.
// Enabled on ChromeOS, like `kOmniboxAimPopupDeferCreation`.
BASE_FEATURE(kOmniboxWebUIPopupDeferCreation,
             BUILDFLAG(IS_CHROMEOS) ? base::FEATURE_ENABLED_BY_DEFAULT
                                    : base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, the Omnibox WebUI popup will defer showing until the WebUI has
// painted a clean frame, avoiding the issue of the popup being shown with a
// stale frame.
BASE_FEATURE(kOmniboxWebUIDeferShowUntilVisualStateReady,
             base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, the Omnibox Full WebUI popup will defer showing until the
// WebUI has painted a clean frame, avoiding the issue of the popup being shown
// with a stale frame.
// TODO(b/549125538): Figure out why timeout is consistently being hit.
BASE_FEATURE(kOmniboxFullWebUIDeferShowUntilVisualStateReady,
             base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, the Omnibox WebUI popup will debounce auto-resize events.
BASE_FEATURE(kOmniboxWebUIDebounceResize, base::FEATURE_ENABLED_BY_DEFAULT);
// When enabled, the AIM WebUI popup will debounce auto-resize events.
BASE_FEATURE(kOmniboxAimDebounceResize, base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, the Omnibox Full WebUI popup will debounce auto-resize events.
BASE_FEATURE(kOmniboxFullWebUIDebounceResize,
             base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, height workarounds are applied for the Omnibox WebUI popup.
BASE_FEATURE(kOmniboxWebUIHeightWorkarounds, base::FEATURE_ENABLED_BY_DEFAULT);
// When enabled, height workarounds are applied for the AIM WebUI popup.
BASE_FEATURE(kOmniboxAimHeightWorkarounds, base::FEATURE_ENABLED_BY_DEFAULT);
// Consulted instead of `kOmniboxAimHeightWorkarounds` when the full WebUI
// omnibox is enabled, where the workarounds are not needed and cause visible
// resize jank. See `omnibox::ShouldApplyAimHeightWorkarounds()`.
BASE_FEATURE(kOmniboxAimHeightWorkaroundsWithFullWebUI,
             base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, height workarounds are applied for the Omnibox Full WebUI popup.
BASE_FEATURE(kOmniboxFullWebUIHeightWorkarounds,
             base::FEATURE_DISABLED_BY_DEFAULT);
// If enabled, stabilizes the popup showing behavior on startup by forcing
// layout with a 1px height and hiding it initially to avoid visual artifacts.
BASE_FEATURE(kOmniboxWebUIPopupStabilizeStartupShow,
             base::FEATURE_ENABLED_BY_DEFAULT);
// When enabled, the AIM WebUI popup will detach its web contents when hidden.
BASE_FEATURE(kOmniboxAimDetachWebContentsOnHide,
             base::FEATURE_ENABLED_BY_DEFAULT);
// When enabled, the Omnibox WebUI popup will detach its web contents when
// hidden.
BASE_FEATURE(kOmniboxWebUIDetachWebContentsOnHide,
             base::FEATURE_ENABLED_BY_DEFAULT);
// When enabled, the Omnibox Full WebUI popup will detach its web contents
// when hidden.
BASE_FEATURE(kOmniboxFullWebUIDetachWebContentsOnHide,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the Omnibox WebUI popup will evict its saved compositor frame
// when hidden.
BASE_FEATURE(kOmniboxWebUIEvictOnHide, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the AIM WebUI popup will evict its saved compositor frame
// when hidden.
BASE_FEATURE(kOmniboxAimEvictOnHide, base::FEATURE_DISABLED_BY_DEFAULT);

// Consulted instead of `kOmniboxAimEvictOnHide` when the full WebUI omnibox is
// enabled, where evicting the stale frame is needed to avoid showing it on the
// next show. See `omnibox::ShouldAimEvictOnHide()`.
BASE_FEATURE(kOmniboxAimEvictOnHideWithFullWebUI,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the Omnibox Full WebUI popup will evict its saved compositor
// frame when hidden.
BASE_FEATURE(kOmniboxFullWebUIEvictOnHide, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the AIM WebUI popup's drop shadow is painted by the page
// rather than by the Views frame. Only takes effect when both the AIM
// popup and the full WebUI popup are enabled.
BASE_FEATURE(kOmniboxAimWebUIShadow, base::FEATURE_ENABLED_BY_DEFAULT);

// Same as `kOmniboxAimWebUIShadow`, but for the full WebUI popup.
BASE_FEATURE(kOmniboxFullWebUIShadow, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, sizes the AIM popup child WebView bounds directly to its
// preferred height in RoundedOmniboxResultsFrame and eliminates transient
// height resets on hide.
BASE_FEATURE(kOmniboxAimSizeWebViewToPreferredHeight,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, sizes the Classic WebUI popup child WebView bounds directly to
// its preferred height in RoundedOmniboxResultsFrame and eliminates transient
// height resets on hide.
BASE_FEATURE(kOmniboxWebUISizeWebViewToPreferredHeight,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, sizes the Full WebUI popup child WebView bounds directly to its
// preferred height in RoundedOmniboxResultsFrame and eliminates transient
// height resets on hide/tab switch.
BASE_FEATURE(kOmniboxFullWebUISizeWebViewToPreferredHeight,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, a WebUI omnibox popup presenter creates its native widget on
// the first `Show()` instead of when the popup is created with the browser
// window. The WebContents is still created and loaded up front. Kill switch.
BASE_FEATURE(kOmniboxWebUIPopupCreateWidgetOnShow,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, a WebUI omnibox popup destroys its widget when it is hidden
// and builds a fresh one on the next show, so the new native window has no
// previous compositor content to present. This is applied to every WebUI popup
// presenter, including the AI Mode popup, but only takes effect when the full
// WebUI omnibox is enabled. The WebUI container (and its WebContents) is
// preserved across the swap, so this does not discard the pre-warmed renderer.
BASE_FEATURE(kOmniboxFullWebUIDestroyWidgetOnHide,
             base::FEATURE_ENABLED_BY_DEFAULT);
// Per-popup counterparts of `kOmniboxFullWebUIDestroyWidgetOnHide` that
// take effect regardless of whether the full WebUI omnibox is enabled.
BASE_FEATURE(kOmniboxAimDestroyWidgetOnHide, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kOmniboxWebUIDestroyWidgetOnHide,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the browser windows of a profile share their classic and AI
// Mode WebUI popups. A window that needs a popup takes an idle one of the same
// kind from another window instead of loading a new WebContents, and skips
// prewarming one if another window already has one.
BASE_FEATURE(kOmniboxWebUIPopupShareAcrossWindows,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, a location bar creates its AI Mode popup (and the WebContents
// behind it) only once the profile is eligible for it, instead of at window
// creation. Ineligible profiles never show the popup, so this saves one
// WebUI document per window. Kill switch.
BASE_FEATURE(kOmniboxAimPopupRequireEligibility,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the WebUI searchbox will bypass OmniboxController and
// OmniboxEditModel.
BASE_FEATURE(kWebUISearchboxWithoutModelController,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, suppresses the legacy NTP fakebox accessibility focus reset that
// hides the keyboard right after showing it, and optionally debounces soft
// keyboard visibility transitions in UrlBarCoordinator (controlled by the
// `debounce_url_bar` boolean param, default false). See crbug.com/534375541.
// Enabled by default; retained as a kill switch.
BASE_FEATURE(kOmniboxDebounceKeyboardVisibility,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, skips redundant pre-tab omnibox/location-bar updates during
// `LocationBarView::Init()`, coalesces redundant `LocationBarView::OnChanged()`
// and `LocationIconView::Update()` calls during `LocationBarView::Update()`,
// and avoids the duplicate `TextChanged()` call in `OmniboxView::RevertAll()`.
BASE_FEATURE(kOmniboxSkipRedundantLocationBarUpdates,
             base::FEATURE_ENABLED_BY_DEFAULT);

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
             BUILDFLAG(IS_IOS) ? base::FEATURE_ENABLED_BY_DEFAULT
                               : base::FEATURE_DISABLED_BY_DEFAULT);

// Parameter name used to look up the delay before falling back to the HTTP URL
// while trying an HTTPS URL. The parameter is treated as a TimeDelta, so the
// unit must be included in the value as well (e.g. 3s for 3 seconds).
// - If the HTTPS load finishes successfully during this time, the timer is
//   cleared and no more work is done.
// - Otherwise, a new navigation to the the fallback HTTP URL is started.
const char kDefaultTypedNavigationsToHttpsTimeoutParam[] = "timeout";

// If enabled, logs Omnibox URL scoring signals to OmniboxEventProto for
// training the ML scoring models.
BASE_FEATURE(kLogUrlScoringSignals, base::FEATURE_DISABLED_BY_DEFAULT);

// If true, enables history scoring signal annotator for populating history
// scoring signals associated with Search suggestions. These signals will be
// empty for Search suggestions otherwise.
BASE_FEATURE(kEnableHistoryScoringSignalsAnnotatorForSearches,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, (floating-point) ML model scores are mapped to (integral)
// relevance scores by means of a piecewise function. This allows for the
// integration of URL model scores with search traditional scores.
BASE_FEATURE(kMlUrlPiecewiseMappedSearchBlending,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the ML scoring service will make use of an in-memory ML score
// cache in order to speed up the overall scoring process.
BASE_FEATURE(kMlUrlScoreCaching,
             !BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                    : base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, runs the ML scoring model to assign new relevance scores to the
// URL suggestions and reranks them.
BASE_FEATURE(kMlUrlScoring,
             !BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                    : base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, specifies how URL model scores integrate with search traditional
// scores.
BASE_FEATURE(kMlUrlSearchBlending, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, creates Omnibox autocomplete URL scoring model. Prerequisite for
// `kMlUrlScoring` & `kMlUrlSearchBlending`.
BASE_FEATURE(kUrlScoringModel,
             !BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                    : base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, sends a signal when a user touches down on a search suggestion to
// |SearchPrefetchService|. |SearchPrefetchService| will then prefetch
// suggestion iff the SearchNavigationPrefetch feature and "touch_down" param
// are enabled.
BASE_FEATURE(kOmniboxTouchDownTriggerForPrefetch,
             BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                   : base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(int,
                   kTouchDownTriggerForPrefetchMaxPrefetchesPerOmniboxSession,
                   &kOmniboxTouchDownTriggerForPrefetch,
                   "max_prefetches_per_omnibox_session",
                   5);

// If enabled, sets up an off-main-thread (OMT) input receiver on Android to
// trigger prefetch requests immediately on touch down.
BASE_FEATURE(kOmniboxPrefetchSelectedSuggestionsOmtAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables simultaneous prefetch and navigation on Enter KeyDown in Omnibox.
BASE_FEATURE(kOmniboxSearchPrefetchOnEnterKeyDown,
             BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                   : base::FEATURE_DISABLED_BY_DEFAULT);

// Enables search prefetch when the soft keyboard (IME) signals a touch-down on
// its Search/Go action key, ahead of the key release.
BASE_FEATURE(kOmniboxSearchPrefetchOnImeActionKeyDown,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, surfaces recent tabs, including tabs from other devices, as
// suggestions in the Android Tab Search overlay.
BASE_FEATURE(kAndroidTabSearchRecentTabs, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, shows a close button on open tab suggestions in the Android Tab
// Search overlay, allowing users to close tabs directly from the suggestions
// list.
BASE_FEATURE(kAndroidTabSearchCloseTabButton,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables keyword-based site search functionality on Android devices.
BASE_FEATURE(kOmniboxSiteSearch, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables additional site search providers for the Site search Starter Pack.
BASE_FEATURE(kStarterPackExpansion,
             !BUILDFLAG(IS_IOS) ? base::FEATURE_ENABLED_BY_DEFAULT
                                : base::FEATURE_DISABLED_BY_DEFAULT);

// Enables an informational IPH message at the bottom of the Omnibox directing
// users to certain starter pack engines.
BASE_FEATURE(kStarterPackIPH, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables an '@aimode' starter pack keyword for eligible users only.
BASE_FEATURE(kAiModeStartPack, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables '@'-discovery in FeaturedSearchProvider for agent-marked
// OMNIBOX_API_EXTENSION keywords.
BASE_FEATURE(kFeaturedAgentExtensionSearch, base::FEATURE_DISABLED_BY_DEFAULT);

// Ranks the shared featured agent pool (@gemini and featured agent extensions)
// in FeaturedSearchProvider by exponentially decayed usage frecency.
BASE_FEATURE(kFeaturedAgentFrecencyRanking, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, |SearchProvider| will not function in Zero Suggest.
BASE_FEATURE(kAblateSearchProviderWarmup, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, hl= is reported in search requests (applicable to iOS only).
BASE_FEATURE(kReportApplicationLanguageInSearchRequest,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, appends the invocation source parameter to search URLs.
BASE_FEATURE(kOmniboxAppendInvocationSource, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, truncates the length of the value attached to the "oq" URL
// parameter of search URLs.
BASE_FEATURE(kTruncateSearchUrlOq, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, truncates the length of the value attached to the "q" URL
// parameter of search URLs.
BASE_FEATURE(kTruncateSearchUrlQ, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the Android omnibox suggestions container starts inflating on a
// background thread as soon as AutocompleteCoordinator is created (rather than
// on native initialization), and is never inflated synchronously as a fallback.
BASE_FEATURE(kOmniboxEarlyInflation, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, AIM image attachments will be downscaled on load before
// reaching the C++ side.
BASE_FEATURE(kOmniboxAimImageDownscaling, base::FEATURE_ENABLED_BY_DEFAULT);

// Updates various NTP/Omnibox assets and descriptions for visual alignment on
// iOS.
BASE_FEATURE(kOmniboxMobileParityUpdate, base::FEATURE_ENABLED_BY_DEFAULT);

// Updates various NTP/Omnibox assets and descriptions for visual alignment on
// Android and iOS, V2.
BASE_FEATURE(kOmniboxMobileParityUpdateV2, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch. If enabled, BaseSearchProvider::SetDeletionURL() validates that
// the deletion URL is valid, uses HTTP or HTTPS, and is same-origin with the
// suggesting TemplateURL's search URL.
BASE_FEATURE(kOmniboxValidateDeletionUrl, base::FEATURE_ENABLED_BY_DEFAULT);

// The features below allow tuning number of suggestions offered to users in
// specific contexts. These features are default enabled and are used to control
// related fieldtrial parameters.
BASE_FEATURE(kNumNtpZpsRecentSearches,
             "OmniboxNumNtpZpsRecentSearches",
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNumNtpZpsTrendingSearches,
             "OmniboxNumNtpZpsTrendingSearches",
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNumWebZpsRecentSearches,
             "OmniboxNumWebZpsRecentSearches",
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNumWebZpsRelatedSearches,
             "OmniboxNumWebZpsRelatedSearches",
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNumWebZpsMostVisitedUrls,
             "OmniboxNumWebZpsMostVisitedUrls",
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNumSrpZpsRecentSearches,
             "OmniboxNumSrpZpsRecentSearches",
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNumSrpZpsRelatedSearches,
             "OmniboxNumSrpZpsRelatedSearches",
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, search aggregators defined by the
// EnterpriseSearchAggregatorSettings policy are saved into prefs and available
// in the TemplateURLService, so that they can be accessed from the Omnibox and
// the Settings page.
BASE_FEATURE(kEnableSearchAggregatorPolicy, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseAgentspace25Logo, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables preconnecting to omnibox suggestions that are not only Search types.
BASE_FEATURE(kPreconnectNonSearchOmniboxSuggestions,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether the composebox
BASE_FEATURE(kComposeboxUsesChromeComposeClient,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether or not contextual composebox should display suggestions.
BASE_FEATURE(kComposeboxAttachmentsTypedState,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Whether to enable Google Drive context menu option in the composebox.
BASE_FEATURE(kComposeboxDriveContextMenuOption,
             !BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                    : base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kComposeboxDriveIdentityFallback{
    &kComposeboxDriveContextMenuOption, "enable_identity_fallback", true};

// Whether to enable Google Drive context menu option's disclaimer flow in the
// composebox.
BASE_FEATURE(kComposeboxDriveContextMenuOptionDisclaimer,
             !BUILDFLAG(IS_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT
                                    : base::FEATURE_DISABLED_BY_DEFAULT);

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
BASE_FEATURE(kComposeboxDriveContextMenuOptionSigninPromo,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Whether to force the Google Drive disclaimer to be accepted. This flag is
// only used for testing purposes since dasher accounts are not allowed to
// consent via pContext.
BASE_FEATURE(kForceDriveDisclaimerAccepted, base::FEATURE_DISABLED_BY_DEFAULT);

// Whether the composebox should show a verbatim match for context in
// zero-suggest.
BASE_FEATURE(kComposeboxVerbatimMatchZeroSuggest,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Whether to disable warmup requests for the composebox.
BASE_FEATURE(kDisableComposeboxWarmupRequests,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables passthrough params to be sent to the AIM eligibility service.
BASE_FEATURE(kAimUrlInterceptPassthrough, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOmniboxDebugLogs, base::FEATURE_DISABLED_BY_DEFAULT);

// Controls the network RequestPriority used for interactive Omnibox Suggest
// requests (RemoteRequestType::kSearch and RemoteRequestType::kZeroSuggest).
BASE_FEATURE(kOmniboxSuggestRequestPriority, base::FEATURE_DISABLED_BY_DEFAULT);

namespace {
constexpr base::FeatureParam<SuggestRequestPriority>::Option
    kOmniboxSuggestRequestPriorityOptions[] = {
        {SuggestRequestPriority::kMedium, "medium"},
        {SuggestRequestPriority::kHighest, "highest"},
};
}  // namespace

BASE_FEATURE_ENUM_PARAM(SuggestRequestPriority,
                        kOmniboxSuggestRequestPriorityLevel,
                        &kOmniboxSuggestRequestPriority,
                        SuggestRequestPriority::kHighest,
                        &kOmniboxSuggestRequestPriorityOptions);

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
BASE_FEATURE(kSuppressIntermediateACUpdatesOnLowEndDevices,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls various Omnibox Diagnostics features.
BASE_FEATURE(kDiagnostics,
             "OmniboxDiagnostics",
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kAndroidDiagInputConnection,
                   &kDiagnostics,
                   "omnibox_diag_input_connection",
                   false);

// Force the realbox on Android regardless of platform/configuration checks.
BASE_FEATURE(kForceAndroidRealbox, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the UrlBar switches IME input type between URL entry
// (TYPE_TEXT_VARIATION_URI) for conventional requests and natural text
// composition for AI Mode requests, restarting input on transitions.
BASE_FEATURE(kOmniboxUrlBarAimNaturalTextIme,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, OmniboxSuggestionsDropdown will force reset the scroll position
// of the Omnibox suggestion list to the top during any re-layout.
BASE_FEATURE(kResetSuggestionsScroll, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the typed-text autocomplete request is started right after the
// next frame is drawn (i.e. once the location bar has repainted with the new
// character), rather than after a fixed 30ms delay. The fixed delay is the
// single largest component of keystroke-to-suggestions latency
// (b/578525544).
BASE_FEATURE(kOmniboxPostFrameAutocompleteStart,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, skips the duplicate focus-time zero-suggest prefetch in
// LocationBarMediator#onUrlFocusChange when the on-focus zero-suggest request
// is already running (b/580965524).
BASE_FEATURE(kOmniboxSkipDuplicateZpsPrefetch,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for displaying security-oriented URLs in Omnibox suggestions.
BASE_FEATURE(kOmniboxSuggestSecureUrls, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for computing and probing alternative navigation matches for
// intranet redirects on Android.
BASE_FEATURE(kOmniboxAndroidIntranetRedirect, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the Omnibox, New Tab Page and toolbar mic buttons delegate voice
// capture and transcription to the Android Google App Voice Plate (via an
// explicit activity intent), and navigate directly upon receiving the
// transcription.
BASE_FEATURE(kOmniboxVoicePlateIntent, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, Omnibox suggestion icons are rasterized from the native
// gfx::VectorIcon definitions (shared with desktop) instead of being sourced
// from Android XML drawables.
BASE_FEATURE(kOmniboxNativeVectorIcons, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, Fusebox icons identified by IconResourceIds (e.g. tool and model
// icons) are rendered from the native OmniboxIconSource, falling back to the
// bundled Android drawables when an icon is unavailable.
BASE_FEATURE(kOmniboxFuseboxNativeIcons, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the AI Mode button in the desktop omnibox is stateful: it stays
// visible in AI Mode, and turns into a send button once there is something to
// submit.
BASE_FEATURE(kOmniboxStatefulAiModeButton, base::FEATURE_DISABLED_BY_DEFAULT);

namespace android {
static int64_t JNI_OmniboxFeatureMap_GetNativeMap() {
  static const base::Feature* const kFeaturesExposedToJava[] = {
      &kDiagnostics,
      &kForceAndroidRealbox,
      &kOmniboxTouchDownTriggerForPrefetch,
      &kOmniboxPrefetchSelectedSuggestionsOmtAndroid,
      &kOmniboxEarlyInflation,
      &kRichAutocompletion,
      &kOmniboxUrlBarAimNaturalTextIme,
      &kOmniboxMobileParityUpdateV2,
      &kPlatformAgnosticXGeo,
      &kInlineLocationSignaling,
      &kOmniboxSiteSearch,
      &kOmniboxMultimodalInput,
      &kOmniboxFuseboxPopupVariations,
      &kOmniboxFuseboxUserEdModelSubtitles,
      &kOmniboxFuseboxUserEdGuidedTour,
      &kAim3pEntrypoint,
      &kResetSuggestionsScroll,
      &kOmniboxPostFrameAutocompleteStart,
      &kOmniboxSkipDuplicateZpsPrefetch,
      &kStarterPackExpansion,
      &kOmniboxSearchPrefetchOnEnterKeyDown,
      &kOmniboxSearchPrefetchOnImeActionKeyDown,
      &kOmniboxAimImageDownscaling,
      &kOmniboxDebounceKeyboardVisibility,
      &kOmniboxAimOpenInNewTab,
      &kMobileContextualSuggestions,
      &kOmniboxSuggestSecureUrls,
      &kZeroSuggestPrefetchOnPageLoadAndTabSwitch,
      &kAndroidTabSearchCloseTabButton,
      &kOmniboxVoicePlateIntent,
      &kOmniboxNativeVectorIcons,
      &kOmniboxFuseboxNativeIcons,
      &kOmniboxStatefulAiModeButton,
      &kDynamicAimFulfillment,
      &kDynamicAimFulfillmentAndroidOmnibox};
  static const base::FeatureParam<bool>* const kBooleanParamsExposedToJava[] = {
      &kAllowCurrentTab,
      &kAndroidDiagInputConnection,
      &kFocusFuseboxFromNtpPlusButton,
      &kMultimodalShowBottomSheetPopup,
      &kRedirectComposeplateButton,
      &kShowNtpPlusButton,
      &kUseAskHintForNtp};
  static const base::FeatureParam<int>* const kIntParamsExposedToJava[] = {
      &kTouchDownTriggerForPrefetchMaxPrefetchesPerOmniboxSession};
  static base::NoDestructor<base::android::FeatureMap> kFeatureMap(
      kFeaturesExposedToJava, kBooleanParamsExposedToJava,
      kIntParamsExposedToJava);
  return reinterpret_cast<int64_t>(kFeatureMap.get());
}
}  // namespace android
#endif  // BUILDFLAG(IS_ANDROID)

// If enabled, X-Geo headers are sent using the platform-agnostic C++
// implementation. On Android, enabling this flag will disable the legacy Java
// implementation.
BASE_FEATURE(kPlatformAgnosticXGeo, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, URL-what-you-typed matches are made the default match instead of
// matches for the same URL with different casing, so verbatim input casing is
// preserved for URL paths, which may be case sensitive.
BASE_FEATURE(kOmniboxPreserveVerbatimUrlCase, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kShortcutsBackendFastStartup, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, Inline Location Signaling is enabled gating all development
// and experimentation for the feature.
BASE_FEATURE(kInlineLocationSignaling, base::FEATURE_DISABLED_BY_DEFAULT);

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
BASE_FEATURE(kWebUIOmniboxAskGAboutThisPage, base::FEATURE_DISABLED_BY_DEFAULT);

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
