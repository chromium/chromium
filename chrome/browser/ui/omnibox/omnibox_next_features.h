// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_NEXT_FEATURES_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_NEXT_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "components/contextual_search/contextual_search_context_controller.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "third_party/omnibox_proto/ntp_composebox_config.pb.h"

class Profile;

namespace omnibox {

namespace internal {
// The `internal` namespace contains implementation details for omnibox
// features. It is exposed only for use by about_flags.cc and in unit tests.
//
// DO NOT USE THESE FEATURE FLAGS DIRECTLY.
//
// These flags are placed in `internal` to signify that they often require
// specific initialization sequences
// (e.g., in `chrome/browser/chrome_browser_interface_binders_webui_parts.h`)
// or have lifecycle-sensitive dependencies that could lead to crashes if
// checked improperly.
//
// USE THE APPROPRIATE HELPER:
// - Use the feature-specific `...FeatureEnabled()` function when you only
//   need to check the raw feature state (appropriate for lifecycle-sensitive
//   code).
// - Use the profile-based `...Enabled(profile)` function for standard UI
//   logic (e.g., `IsAimPopupEnabled(profile)`), as it handles necessary
//   eligibility and initialization checks.
//
// If you are adding a new feature that does not have these complex lifecycle
// dependencies, you may define it in the main `omnibox` namespace.

BASE_DECLARE_FEATURE(kWebUIOmniboxPopup);
BASE_DECLARE_FEATURE(kWebUIOmniboxAimPopup);
// TODO(crbug.com/521521553): Remove this feature flag once the
// feature flag is fully rolled out.
BASE_DECLARE_FEATURE(kWebUIOmniboxSimplification);
BASE_DECLARE_FEATURE(kWebUIOmniboxFullPopup);
// Safety guard on `kWebUIOmniboxFullPopup`. When enabled, the full WebUI
// omnibox popup is not used if a screen reader is detected at startup.
BASE_DECLARE_FEATURE(kDisableFullWebuiOmniboxForScreenreaderUsers);

// Returns true if `kWebUIOmniboxFullPopup` is enabled, and it has not been
// suppressed by `kDisableFullWebuiOmniboxForScreenreaderUsers` because a screen
// reader was active the first time this was queried (i.e. at startup). The
// screen reader state is latched on first query for the rest of the session.
// UI and model callers must instead query:
// - `OmniboxPopupPresenterDelegate::is_full_webui_omnibox()`
// - `OmniboxView::IsFullWebUIOmnibox()`
// - `OmniboxViewViews::IsFullWebUIOmniboxReady()`
bool IsWebUIOmniboxFullPopupEnabled();

}  // namespace internal

enum class AddContextButtonVariant {
  // Variant 1.
  kBelowResults = 1,
  // Variant 2.
  kInline = 2,
};

extern const base::FeatureParam<AddContextButtonVariant>
    kWebUIOmniboxAimPopupAddContextButtonVariantParam;
extern const base::FeatureParam<bool> kHideClassicContextButton;
BASE_DECLARE_FEATURE(kAiModeEntryPointAlwaysNavigates);
BASE_DECLARE_FEATURE(kOmniboxEverywhereFre);
extern const base::FeatureParam<int>
    kOmniboxEverywhereFreMaxIntroImpressionsParam;
extern const base::FeatureParam<int>
    kOmniboxEverywhereFreMaxShortcutSetupImpressionsParam;
extern const base::FeatureParam<int>
    kOmniboxEverywhereFreMaxShortcutReminderImpressionsParam;
BASE_DECLARE_FEATURE(kWebUIOmniboxDisableCaretColorAnimation);
BASE_DECLARE_FEATURE(kWebUIOmniboxAimPopupDisableAnimation);
BASE_DECLARE_FEATURE(kWebUIOmniboxFullPopupDoubleClick);
BASE_DECLARE_FEATURE(kOmniboxEverywhere);
BASE_DECLARE_FEATURE(kOmniboxEverywhereDeferStatusIcon);
BASE_DECLARE_FEATURE(kOmniboxEverywhereDogfoodFeedback);
BASE_DECLARE_FEATURE(kOmniboxEverywhereSmartChips);
BASE_DECLARE_FEATURE(kOmniboxEverywhereScreenshotNewWindow);
BASE_DECLARE_FEATURE(kOmniboxEverywhereNewWindowForAllQueries);
extern const base::FeatureParam<int>
    kOmniboxEverywhereScreenshotNewWindowWidthParam;
extern const base::FeatureParam<int>
    kOmniboxEverywhereScreenshotNewWindowHeightParam;
extern const base::FeatureParam<int>
    kOmniboxEverywhereScreenshotNewWindowVerticalOffsetParam;
BASE_DECLARE_FEATURE(kWebUIOmniboxPopupDebug);
BASE_DECLARE_FEATURE(kWebUIOmniboxPopupSelectionControl);
// Renders the add context ("+") menu of the WebUI omnibox popups
// in WebUI, reusing the NTP composebox menu, instead of as a native menu.
BASE_DECLARE_FEATURE(kWebUIOmniboxPopupWebUIContextMenu);
// Caret animation for omnibox
BASE_DECLARE_FEATURE(kOmniboxAnimatedCaret);
// Enables energy effect in the omnibox.
BASE_DECLARE_FEATURE(kEnergyEffectInOmnibox);
BASE_DECLARE_FEATURE(kWebUIOmniboxDynamicAiModeButton);
// Prevents closing popup while file chooser is open.
BASE_DECLARE_FEATURE(kOmniboxKeepOpenOnFileSelection);

extern const base::FeatureParam<bool> kWebUIOmniboxPopupDebugSxSParam;
extern const base::FeatureParam<bool> kOmniboxEverywhereProfilePickerParam;
extern const base::FeatureParam<bool> kOmniboxEverywhereUnboundedParam;
extern const base::FeatureParam<bool> kOmniboxEverywhereMultilineParam;
extern const base::FeatureParam<bool>
    kOmniboxEverywhereSingleLineOnInlineAutocompleteParam;

// The serialized base64 encoded `omnibox::NTPComposeboxConfig`.
extern const base::FeatureParam<std::string> kConfigParam;
// The maximum number of tab suggestions to show in the composebox context menu.
extern const base::FeatureParam<int> kContextMenuMaxTabSuggestions;
// Whether to show image suggestions under the composebox.
extern const base::FeatureParam<bool> kShowComposeboxImageSuggestions;
// Whether to show typed suggestions under the composebox.
extern const base::FeatureParam<bool> kShowComposeboxTypedSuggest;
// Whether to show zps suggestions under the composebox.
extern const base::FeatureParam<bool> kShowComposeboxZps;
// Whether to show the + entrypoint and contextual input menu in the realbox and
// composebox.
extern const base::FeatureParam<bool> kShowContextMenu;
// Controls showing most visited tiles in OmniboxEverywhere.
extern const base::FeatureParam<bool> kOmniboxEverywhereMostVisitedParam;
// Controls whether small Loomnibox (408px width) is enabled.
extern const base::FeatureParam<bool> kOmniboxEverywhereSmallLoomniboxParam;
// Controls whether dynamic sizing is enabled for OmniboxEverywhere.
extern const base::FeatureParam<bool> kOmniboxEverywhereDynamicSizingParam;
// Controls the expanded content width (680 or 600) when DynamicSizing is
// enabled.
extern const base::FeatureParam<int> kOmniboxEverywhereDynamicSizingWidthParam;
// Controls whether small (14px) font size is enabled for OmniboxEverywhere.
extern const base::FeatureParam<bool> kOmniboxEverywhereSmallFontParam;

// Controls showing titles under most visited tiles in OmniboxEverywhere.
extern const base::FeatureParam<bool>
    kOmniboxEverywhereMostVisitedShowTitleParam;
// Controls showing the New Tab Page promo for OmniboxEverywhere.
extern const base::FeatureParam<bool> kOmniboxEverywhereNtpPromoParam;
// Controls how long a screen capture session cached by
// `CachedScreenSessionStore` may go unused before it is released.
extern const base::FeatureParam<base::TimeDelta>
    kOmniboxEverywhereCachedScreenSessionIdleTimeoutParam;
// Whether or not to show a description in the context menu entrypoint, or just
// the icon.
// TODO (crbug.com/509939902): Remove this when finch experiment reference
// is removed.
extern const base::FeatureParam<bool> kShowContextMenuDescription;
// Whether to show tab previews on hover for the composebox context menu.
extern const base::FeatureParam<bool> kShowContextMenuTabPreviews;
// Whether to show the lens search chip in the composebox.
extern const base::FeatureParam<bool> kShowLensSearchChip;
// Whether to show the smart compose in the composebox.
extern const base::FeatureParam<bool> kShowSmartCompose;
// Whether to show section headers in the context menu.
extern const base::FeatureParam<bool> kShowContextMenuHeaders;
// Whether to use the grey oblong background for context menu entrypoint.
extern const base::FeatureParam<bool> kContextButtonHasBackground;
// Whether the button should be an oblong shape vs circular.
extern const base::FeatureParam<bool> kContextButtonShapeIsOblong;
// Whether to show the "Ask about tabs" label for the context menu entrypoint.
extern const base::FeatureParam<bool> kContextButtonShowSuggestionLabel;
// If enabled, then LocationBarView hosts the Full WebUI Omnibox in a WebView
// in place of its text field, and the page pops its dropdown out of the
// toolbar with the Unbounded Element API.
extern const base::FeatureParam<bool>
    kWebUIOmniboxFullPopupHostUnboundedInLocationBar;
// For development only: also use the unbounded omnibox with the WebUI location
// bar, which doesn't host the omnibox yet (crbug.com/584371333). Has no effect
// unless `kWebUIOmniboxFullPopupHostUnboundedInLocationBar` is enabled too.
extern const base::FeatureParam<bool>
    kWebUIOmniboxFullPopupHostUnboundedInWebUILocationBar;
extern const base::FeatureParam<bool> kWebUIOmniboxFullPopupMultiline;
// If enabled, the Full WebUI Omnibox shows a button in the input that opens a
// form to file dogfood feedback.
extern const base::FeatureParam<bool> kWebUIOmniboxFullPopupDogfoodFeedback;
// The maximum number of autocomplete result snapshots cached for stale match
// activation.
extern const base::FeatureParam<int> kWebUIOmniboxFullPopupSnapshotCacheSize;
// Whether to enable dynamic animation for the WebUI Omnibox.
extern const base::FeatureParam<bool> kWebUIOmniboxDynamicAnimation;
// Whether to enable dynamic color scheme for the WebUI Omnibox.
extern const base::FeatureParam<bool> kWebUIOmniboxDynamicColorScheme;

// Returns true if `kWebUIOmniboxPopup` is enabled.
bool IsWebUIOmniboxPopupEnabled();

// Returns true if the webui omnibox should use the WebuiOmniboxFullHandler
bool ShouldUseWebUIOmniboxFullHandler();

// Returns true if `kWebUIOmniboxFullPopupHostUnboundedInLocationBar` is
// enabled, Blink's `kUnboundedElement` feature is on, and the WebUI location
// bar is off (only `LocationBarView` can host the omnibox), unless
// `kWebUIOmniboxFullPopupHostUnboundedInWebUILocationBar` is enabled.
bool ShouldHostUnboundedOmniboxInLocationBar();

// Returns true if Omnibox Everywhere WebUI menus use unbounded dialogs (both
// `kOmniboxEverywhereUnboundedParam` and Blink's `kUnboundedElement`
// kill-switch are enabled).
bool IsOmniboxEverywhereUnboundedEnabled();

// Returns true if `kWebUIOmniboxDynamicAiModeButton` is enabled and its
// `kWebUIOmniboxDynamicAnimation` param is true. Use these rather than reading
// the params directly, since a FeatureParam returns its (true) default value
// even when the feature is disabled.
bool IsWebUIOmniboxDynamicAnimationEnabled();
// Returns true if `kWebUIOmniboxDynamicAiModeButton` is enabled and its
// `kWebUIOmniboxDynamicColorScheme` param is true.
bool IsWebUIOmniboxDynamicColorSchemeEnabled();

// Returns true if the `kWebUIOmniboxAimPopup` base::Feature is enabled.
// This does NOT include user eligibility checks. Most UI code should use the
// profile-based `IsAimPopupEnabled()` function below instead.
bool IsAimPopupFeatureEnabled();

// Whether the page, rather than the Views frame, paints the popup's drop
// shadow. The Views layer and the page must agree exactly: if they disagree
// the shadow margin is either reserved twice or not at all. Call these from
// both sides rather than recombining the underlying flags.
bool ShouldDrawAimShadowInWebUI();
bool ShouldDrawFullPopupShadowInWebUI();

// Enables the use of separate flags for pre/post Full WebUI Omnibox. There
// are new flicker issues with AIM + Full WebUI and these functions will allow
// us to control the fixes independently of if Full WebUI is enabled.
bool ShouldDeferAimShowUntilVisualStateReady();
bool ShouldApplyAimHeightWorkarounds();
bool ShouldAimEvictOnHide();

// Returns true if the AIM Popup feature is fully enabled for the given
// `profile`. This is the correct function for external code to use, as it
// checks both the base::Feature flag and all other requirements like user
// eligibility.
bool IsAimPopupEnabled(Profile* profile);
bool ShouldShowAimContextMenuOption(Profile* profile);

// Returns true if a location bar for `profile` should create its AI Mode popup
// presenter now. Returns false when the feature is off, or while the profile is
// not eligible; in the latter case callers should check again when
// `AimEligibilityService` reports an eligibility change.
bool ShouldCreateAimPopupPresenter(Profile* profile);

// Returns true if the Omnibox Everywhere feature is eligible for the given
// `profile`. This checks the base::Feature flag and that the profile is valid
// and not off-the-record.
bool IsOmniboxEverywhereEligible(Profile* profile);

// Returns true if the Omnibox Everywhere feature is fully enabled for the given
// `profile`. This checks that the profile is eligible and that the feature has
// not been disabled by user preference.
bool IsOmniboxEverywhereEnabled(Profile* profile);

// Returns true if search content sharing is permitted by enterprise policy.
bool IsContentSharingEnabled(
    Profile* profile,
    contextual_search::ContextualSearchSessionHandle* session_handle);

// Returns true on non-Android platforms if `profile` is non-null and
// Contextual Tasks UI is enabled.
bool AreContextualTasksEligible(Profile* profile);

// Helper to create a QueryControllerConfigParams object from the feature
// params.
std::unique_ptr<
    contextual_search::ContextualSearchContextController::ConfigParams>
CreateQueryControllerConfigParams();

class FeatureConfig : public omnibox_feature_configs::Config<FeatureConfig> {
 public:
  // The configuration proto for the feature.
  omnibox::NTPComposeboxConfig config;

  FeatureConfig(const FeatureConfig&);
  FeatureConfig(FeatureConfig&&);
  FeatureConfig& operator=(const FeatureConfig&);
  FeatureConfig& operator=(FeatureConfig&&);
  ~FeatureConfig();

 private:
  friend class omnibox_feature_configs::Config<FeatureConfig>;
  friend class omnibox_feature_configs::ScopedConfigForTesting<FeatureConfig>;
  FeatureConfig();
};

using ScopedFeatureConfigForTesting =
    omnibox_feature_configs::ScopedConfigForTesting<FeatureConfig>;

}  // namespace omnibox

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_NEXT_FEATURES_H_
