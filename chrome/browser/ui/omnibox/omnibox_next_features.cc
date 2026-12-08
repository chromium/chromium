// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_next_features.h"

#include <string>

#include "base/base64.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/ai_mode_button_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/grit/generated_resources.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_tasks/public/features.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/search/search.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "ui/base/l10n/l10n_util.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/ui_features.h"
#endif

namespace {
constexpr base::FeatureState DISABLED = base::FEATURE_DISABLED_BY_DEFAULT;
constexpr base::FeatureState ENABLED = base::FEATURE_ENABLED_BY_DEFAULT;
}  // namespace

namespace omnibox {

namespace internal {

// If enabled, shows the omnibox suggestions in the popup in WebUI.
BASE_FEATURE(kWebUIOmniboxPopup, ENABLED);

// If enabled, Omnibox popup will transition to AI-Mode with the compose-box
// panel taking up the whole of the popup, covering the location bar completely.
BASE_FEATURE(kWebUIOmniboxAimPopup, ENABLED);

// If enabled, the Omnibox Popup will enable a different UI state when on a
// webpage.
BASE_FEATURE(kWebUIOmniboxSimplification, ENABLED);

// If enabled, then both the input row and suggestions dropdown (in the Omnibox)
// will be rendered using the WebUI stack (i.e. the cutout for the location bar
// will be removed).
BASE_FEATURE(kWebUIOmniboxFullPopup, DISABLED);

// Safety guard: if enabled, and a screen reader is detected the first time the
// full WebUI omnibox state is queried (i.e. at startup), the full WebUI omnibox
// popup is not used for the remainder of the session, even if
// `kWebUIOmniboxFullPopup` is enabled.
BASE_FEATURE(kDisableFullWebuiOmniboxForScreenreaderUsers, DISABLED);

bool IsWebUIOmniboxFullPopupEnabled() {
  if (!base::FeatureList::IsEnabled(internal::kWebUIOmniboxFullPopup)) {
    return false;
  }
  if (base::FeatureList::IsEnabled(
          internal::kDisableFullWebuiOmniboxForScreenreaderUsers)) {
    // Latched on first use, so that the full WebUI omnibox state stays
    // consistent for the whole session even if a screen reader is started or
    // stopped later on.
    static const bool kScreenReaderActiveAtStartup =
        ui::AXPlatform::GetInstance().IsScreenReaderActive();
    if (kScreenReaderActiveAtStartup) {
      return false;
    }
  }
  return true;
}

}  // namespace internal

constexpr base::FeatureParam<AddContextButtonVariant>::Option
    kAddContextButtonVariantOptions[] = {
        {AddContextButtonVariant::kBelowResults, "below_results"},
        {AddContextButtonVariant::kInline, "inline"}};

// Configures the placement of the "Add Context" button in the Omnibox popup.
const base::FeatureParam<AddContextButtonVariant>
    kWebUIOmniboxAimPopupAddContextButtonVariantParam{
        &internal::kWebUIOmniboxSimplification,
        "Omnibox_AddContextButtonVariant",
        AddContextButtonVariant::kBelowResults,
        &kAddContextButtonVariantOptions};
// If true, hides the "Add Context" button in the "classic" popup.
const base::FeatureParam<bool> kHideClassicContextButton{
    &internal::kWebUIOmniboxSimplification, "Omnibox_HideClassicContextButton",
    false};

// When enabled, clicking aim button in omnibox always navigates directly to
// g.com/aimode, e.g. instead of opening the AI Mode popup
// (`omnibox::internal::kWebUIOmniboxAimPopup`).
BASE_FEATURE(kAiModeEntryPointAlwaysNavigates, DISABLED);
BASE_FEATURE(kOmniboxEverywhereFre, ENABLED);
// Controls the maximum number of impressions for Stage 1 (Intro Modal) of the
// Omnibox Everywhere First Run Experience.
const base::FeatureParam<int> kOmniboxEverywhereFreMaxIntroImpressionsParam{
    &kOmniboxEverywhereFre, "MaxIntroImpressions", 2};
// Controls the maximum number of impressions for Stage 2 (Shortcut Setup Chin)
// of the Omnibox Everywhere First Run Experience once a hotkey is configured.
const base::FeatureParam<int>
    kOmniboxEverywhereFreMaxShortcutSetupImpressionsParam{
        &kOmniboxEverywhereFre, "MaxShortcutSetupImpressions", 1};
// Controls the maximum number of impressions for Stage 3 (Shortcut Reminder
// Chin) of the Omnibox Everywhere First Run Experience.
const base::FeatureParam<int>
    kOmniboxEverywhereFreMaxShortcutReminderImpressionsParam{
        &kOmniboxEverywhereFre, "MaxShortcutReminderImpressions", 3};
// If enabled, disables caret color animation for the WebUI Omnibox AIM popup.
BASE_FEATURE(kWebUIOmniboxDisableCaretColorAnimation, ENABLED);
// If enabled, there will no longer be animation when opening the WebUI Omnibox
// AIM popup.
BASE_FEATURE(kWebUIOmniboxAimPopupDisableAnimation, DISABLED);
// Enables the double click mechanism of sending selection set by
// passing click events through the WebView.
BASE_FEATURE(kWebUIOmniboxFullPopupDoubleClick, ENABLED);
// If enabled, enables OmniboxEverywhere popup triggered by shortcut.
BASE_FEATURE(kOmniboxEverywhere, DISABLED);
// If enabled, defers creating the Omnibox Everywhere status tray icon and
// context menu during `Profile` initialization until browser startup is
// complete.
BASE_FEATURE(kOmniboxEverywhereDeferStatusIcon, DISABLED);
// If enabled, shows the Send Feedback item in OmniboxEverywhere menus for
// dogfooders/teamfooders (targeted via g/loomnibox-dogfood and
// g/loomnibox-teamfood).
BASE_FEATURE(kOmniboxEverywhereDogfoodFeedback, DISABLED);
// If enabled, Omnibox Everywhere lists the user's open desktop windows for
// smart chips.
BASE_FEATURE(kOmniboxEverywhereSmartChips, DISABLED);
// If enabled, submitting a query with screenshots attached in Omnibox
// Everywhere opens the result in a new browser window aligned with the
// Omnibox Everywhere popup.
BASE_FEATURE(kOmniboxEverywhereScreenshotNewWindow, ENABLED);
// Controls the width of the new browser window opened for screenshot queries in
// Omnibox Everywhere.
const base::FeatureParam<int> kOmniboxEverywhereScreenshotNewWindowWidthParam{
    &kOmniboxEverywhereScreenshotNewWindow, "WindowWidth", 800};
// Controls the height of the new browser window opened for screenshot queries
// in Omnibox Everywhere.
const base::FeatureParam<int> kOmniboxEverywhereScreenshotNewWindowHeightParam{
    &kOmniboxEverywhereScreenshotNewWindow, "WindowHeight", 800};
// Controls the upward vertical offset of the new browser window relative to
// the Omnibox Everywhere popup's top edge.
const base::FeatureParam<int>
    kOmniboxEverywhereScreenshotNewWindowVerticalOffsetParam{
        &kOmniboxEverywhereScreenshotNewWindow, "VerticalOffset", 200};
// If enabled, every query submitted from Omnibox Everywhere opens its result
// in a new browser window, not just queries with screenshots attached.
BASE_FEATURE(kOmniboxEverywhereNewWindowForAllQueries, DISABLED);
// Controls multiline searchbox support in OmniboxEverywhere.
const base::FeatureParam<bool> kOmniboxEverywhereMultilineParam{
    &kOmniboxEverywhere, "Multiline", true};
// Controls keeping the searchbox single line during inline autocomplete in
// OmniboxEverywhere.
const base::FeatureParam<bool>
    kOmniboxEverywhereSingleLineOnInlineAutocompleteParam{
        &kOmniboxEverywhere, "SingleLineOnInlineAutocomplete", true};
// Controls showing the profile picker menu on profile avatar click in
// OmniboxEverywhere.
const base::FeatureParam<bool> kOmniboxEverywhereProfilePickerParam{
    &kOmniboxEverywhere, "ProfilePicker", true};
// Controls whether WebUI menus in OmniboxEverywhere use unbounded dialogs.
const base::FeatureParam<bool> kOmniboxEverywhereUnboundedParam{
    &kOmniboxEverywhere, "OmniboxEverywhereUnbounded", false};
// Controls showing most visited tiles in OmniboxEverywhere.
const base::FeatureParam<bool> kOmniboxEverywhereMostVisitedParam{
    &kOmniboxEverywhere, "MostVisited", true};
// Controls whether small Loomnibox (408px width) is enabled.
const base::FeatureParam<bool> kOmniboxEverywhereSmallLoomniboxParam{
    &kOmniboxEverywhere, "smallLoomnibox", false};
// Controls whether dynamic sizing is enabled for OmniboxEverywhere.
const base::FeatureParam<bool> kOmniboxEverywhereDynamicSizingParam{
    &kOmniboxEverywhere, "DynamicSizing", true};
// Controls the expanded content width (680 or 600) when DynamicSizing is
// enabled.
const base::FeatureParam<int> kOmniboxEverywhereDynamicSizingWidthParam{
    &kOmniboxEverywhere, "DynamicSizingWidth", 680};
// Controls whether small (14px) font size is enabled for OmniboxEverywhere.
const base::FeatureParam<bool> kOmniboxEverywhereSmallFontParam{
    &kOmniboxEverywhere, "SmallFont", true};

// Controls showing titles under most visited tiles in OmniboxEverywhere.
const base::FeatureParam<bool> kOmniboxEverywhereMostVisitedShowTitleParam{
    &kOmniboxEverywhere, "MostVisitedShowTitle", true};
// Controls showing the New Tab Page promo for OmniboxEverywhere.
const base::FeatureParam<bool> kOmniboxEverywhereNtpPromoParam{
    &kOmniboxEverywhere, "NtpPromo", true};
// Controls how long a screen capture session cached by
// `CachedScreenSessionStore` may go unused before it is released.
const base::FeatureParam<base::TimeDelta>
    kOmniboxEverywhereCachedScreenSessionIdleTimeoutParam{
        &kOmniboxEverywhere, "CachedScreenSessionIdleTimeout", base::Hours(8)};
// Enables the WebUI for omnibox suggestions without modifying the popup UI.
BASE_FEATURE(kWebUIOmniboxPopupDebug, DISABLED);
// Enables side-by-side comparison omnibox suggestions in WebUI and Views.
const base::FeatureParam<bool> kWebUIOmniboxPopupDebugSxSParam{
    &kWebUIOmniboxPopupDebug, "SxS", false};
// If enabled, the WebUIOmniboxPopup controls its own selection state instead of
// following that of the OmniboxEditModel.
BASE_FEATURE(kWebUIOmniboxPopupSelectionControl, DISABLED);

// If enabled, animates the caret in the omnibox.
BASE_FEATURE(kOmniboxAnimatedCaret, ENABLED);

// If enabled, enables energy effect in the omnibox.
BASE_FEATURE(kEnergyEffectInOmnibox, ENABLED);

// If enabled, the Ai Mode button will be dynamically shown in the omnibox.
BASE_FEATURE(kWebUIOmniboxDynamicAiModeButton, ENABLED);

// If enabled, prevents closing the AIM popup while file chooser is open.
// Disabled due to focus restoration and popup deactivation issues.
BASE_FEATURE(kOmniboxKeepOpenOnFileSelection, DISABLED);

// Decodes a proto object from its serialized Base64 string representation.
// Returns true if decoding and parsing succeed, false otherwise.
bool ParseProtoFromBase64String(const std::string& input,
                                google::protobuf::MessageLite& output) {
  if (input.empty()) {
    return false;
  }

  std::string decoded_input;
  // Decode the Base64-encoded input string into decoded_input.
  if (!base::Base64Decode(input, &decoded_input)) {
    return false;
  }

  if (decoded_input.empty()) {
    return false;
  }

  // Parse the decoded string into the proto object.
  return output.ParseFromString(decoded_input);
}

namespace {

// Overrides the image upload params in `image_upload` with the values from
// `lens::features::kLensDesktopImageUploadParams` if it is enabled. This is a
// no-op on Android, since the params only apply to Desktop.
void MaybeApplyDesktopImageUploadParams(
    omnibox::NTPComposeboxConfig::Composebox::ImageUpload& image_upload) {
#if !BUILDFLAG(IS_ANDROID)
  if (!lens::features::IsLensDesktopImageUploadParamsEnabled()) {
    return;
  }
  image_upload.set_downscale_max_image_size(
      lens::features::GetLensDesktopImageUploadMaxArea());
  image_upload.set_downscale_max_image_width(
      lens::features::GetLensDesktopImageUploadMaxWidth());
  image_upload.set_downscale_max_image_height(
      lens::features::GetLensDesktopImageUploadMaxHeight());
  image_upload.set_image_compression_quality(
      lens::features::GetLensDesktopImageUploadJpegQuality());
#endif  // !BUILDFLAG(IS_ANDROID)
}

}  // namespace

// Populates and returns the Composebox configuration proto.
omnibox::NTPComposeboxConfig GetNTPComposeboxConfig() {
  // Initialize the default config.
  omnibox::NTPComposeboxConfig default_config;
  default_config.mutable_entry_point()->set_num_page_load_animations(3);

  auto* composebox = default_config.mutable_composebox();

  auto* image_upload = composebox->mutable_image_upload();
  image_upload->set_downscale_max_image_size(1500000);
  image_upload->set_downscale_max_image_width(1600);
  image_upload->set_downscale_max_image_height(1600);
  image_upload->set_image_compression_quality(40);
  image_upload->set_mime_types_allowed(
      "image/avif,image/bmp,image/jpeg,image/png,image/webp,image/heif,image/"
      "heic,.heic,.heif");

  auto* attachment_upload = composebox->mutable_attachment_upload();
  // File upload size limit: 100 MiB.
  attachment_upload->set_max_size_bytes(100 * 1024 * 1024);
  attachment_upload->set_mime_types_allowed(".pdf,application/pdf");

  composebox->set_input_placeholder_text(
      l10n_util::GetStringUTF8(IDS_NTP_COMPOSE_PLACEHOLDER_TEXT));
  composebox->set_is_pdf_upload_enabled(true);

  auto* placeholder_config = composebox->mutable_placeholder_config();
  placeholder_config->set_change_text_animation_interval_ms(4000);
  placeholder_config->set_fade_text_animation_duration_ms(250);

  placeholder_config->add_placeholders(
      omnibox::NTPComposeboxConfig_PlaceholderConfig_Placeholder_ASK);
  placeholder_config->add_placeholders(
      omnibox::NTPComposeboxConfig_PlaceholderConfig_Placeholder_PLAN);
  placeholder_config->add_placeholders(
      omnibox::NTPComposeboxConfig_PlaceholderConfig_Placeholder_COMPARE);
  placeholder_config->add_placeholders(
      omnibox::NTPComposeboxConfig_PlaceholderConfig_Placeholder_RESEARCH);
  placeholder_config->add_placeholders(
      omnibox::NTPComposeboxConfig_PlaceholderConfig_Placeholder_TEACH);
  placeholder_config->add_placeholders(
      omnibox::NTPComposeboxConfig_PlaceholderConfig_Placeholder_WRITE);

  // Attempt to parse the config proto from the feature parameter if it is set.
  omnibox::NTPComposeboxConfig fieldtrial_config;
  if (!kConfigParam.Get().empty()) {
    bool parsed =
        ParseProtoFromBase64String(kConfigParam.Get(), fieldtrial_config);
    contextual_search::ContextualSearchMetricsRecorder::
        RecordConfigParseSuccess(
            contextual_search::ContextualSearchSource::kOmnibox, parsed);
    if (!parsed) {
      MaybeApplyDesktopImageUploadParams(*image_upload);
      return default_config;
    }
    // A present `MimeTypesAllowed` message will clear the image and attachment
    // `mime_types` value.
    if (fieldtrial_config.composebox()
            .image_upload()
            .has_mime_types_allowed()) {
      image_upload->clear_mime_types_allowed();
    }
    if (fieldtrial_config.composebox()
            .attachment_upload()
            .has_mime_types_allowed()) {
      attachment_upload->clear_mime_types_allowed();
    }
  }

  // Merge the fieldtrial config into the default config.
  //
  // Note: The `MergeFrom()` method will append repeated fields from
  // `fieldtrial_config` to `default_config`. Since the intent is to override
  // the values of repeated fields in `default_config` with the values from
  // `fieldtrial_config`, the repeated fields in `default_config` must be
  // cleared before calling `MergeFrom()` iff the repeated fields have been set
  // in `fieldtrial_config`.
  default_config.MergeFrom(fieldtrial_config);

  // Applied after the merge so that the shared Desktop image upload params take
  // precedence over the fieldtrial config.
  MaybeApplyDesktopImageUploadParams(*image_upload);
  return default_config;
}

bool ShouldShowAimContextMenuOption(Profile* profile) {
  const auto* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  const auto* ai_mode_button_service =
      AiModeButtonServiceFactory::GetForProfile(profile);
  const auto* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  const bool is_aim_entrypoint_enabled =
      OmniboxFieldTrial::IsAimOmniboxEntrypointEnabled(aim_eligibility_service,
                                                       ai_mode_button_service,
                                                       template_url_service);

  if (is_aim_entrypoint_enabled) {
    return true;
  }

  const bool is_aim_context_entrypoint_enabled =
      omnibox::IsAimPopupEnabled(profile);

  return is_aim_context_entrypoint_enabled;
}

bool IsWebUIOmniboxPopupEnabled() {
  return base::FeatureList::IsEnabled(internal::kWebUIOmniboxPopup);
}

bool ShouldUseWebUIOmniboxFullHandler() {
  return internal::IsWebUIOmniboxFullPopupEnabled() &&
         base::FeatureList::IsEnabled(
             omnibox::kWebUISearchboxWithoutModelController);
}

bool ShouldHostUnboundedOmniboxInLocationBar() {
#if !BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/584371333): Host the omnibox in `WebUILocationBar` too.
  // Until then it keeps using `OmniboxPopupFullPresenter`, so the page must not
  // use the unbounded layout, unless enabled for development.
  if (features::IsWebUILocationBarEnabled() &&
      !kWebUIOmniboxFullPopupHostUnboundedInWebUILocationBar.Get()) {
    return false;
  }
#endif
  // The page needs HTMLElement.showUnboundedElement() to pop its dropdown out
  // of the location bar. Without it the dropdown would be clipped.
  return internal::IsWebUIOmniboxFullPopupEnabled() &&
         kWebUIOmniboxFullPopupHostUnboundedInLocationBar.Get() &&
         base::FeatureList::IsEnabled(blink::features::kUnboundedElement);
}

bool IsAimPopupFeatureEnabled() {
  return base::FeatureList::IsEnabled(internal::kWebUIOmniboxAimPopup);
}

bool IsWebUIOmniboxDynamicAnimationEnabled() {
  return base::FeatureList::IsEnabled(kWebUIOmniboxDynamicAiModeButton) &&
         kWebUIOmniboxDynamicAnimation.Get();
}

bool IsWebUIOmniboxDynamicColorSchemeEnabled() {
  return base::FeatureList::IsEnabled(kWebUIOmniboxDynamicAiModeButton) &&
         kWebUIOmniboxDynamicColorScheme.Get();
}

bool ShouldDrawAimShadowInWebUI() {
  return internal::IsWebUIOmniboxFullPopupEnabled() &&
         base::FeatureList::IsEnabled(kOmniboxAimWebUIShadow);
}

bool ShouldDrawFullPopupShadowInWebUI() {
  // In the location bar the page fills the location bar, so it reserves no
  // shadow padding. The popped-out dropdown draws its own shadow in CSS.
  return base::FeatureList::IsEnabled(kOmniboxFullWebUIShadow) &&
         !ShouldHostUnboundedOmniboxInLocationBar();
}

bool ShouldDeferAimShowUntilVisualStateReady() {
  return base::FeatureList::IsEnabled(
      internal::IsWebUIOmniboxFullPopupEnabled()
          ? kOmniboxAimDeferShowUntilVisualStateReadyWithFullWebUI
          : kOmniboxAimDeferShowUntilVisualStateReady);
}

bool ShouldApplyAimHeightWorkarounds() {
  return base::FeatureList::IsEnabled(
      internal::IsWebUIOmniboxFullPopupEnabled()
          ? kOmniboxAimHeightWorkaroundsWithFullWebUI
          : kOmniboxAimHeightWorkarounds);
}

bool ShouldAimEvictOnHide() {
  return base::FeatureList::IsEnabled(internal::IsWebUIOmniboxFullPopupEnabled()
                                          ? kOmniboxAimEvictOnHideWithFullWebUI
                                          : kOmniboxAimEvictOnHide);
}

bool IsAimPopupEnabled(Profile* profile) {
  if (!profile) {
    return false;
  }

  if (!IsAimPopupFeatureEnabled()) {
    return false;
  }

  auto* aim_service = AimEligibilityServiceFactory::GetForProfile(profile);
  return aim_service && aim_service->IsAimEligible() &&
         aim_service->IsFuseboxEligible();
}

bool ShouldCreateAimPopupPresenter(Profile* profile) {
  if (!IsAimPopupFeatureEnabled()) {
    return false;
  }
  if (!base::FeatureList::IsEnabled(kOmniboxAimPopupRequireEligibility)) {
    return true;
  }
  return IsAimPopupEnabled(profile);
}

bool IsOmniboxEverywhereEligible(Profile* profile) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  if (!profile || profile->IsOffTheRecord()) {
    return false;
  }

  if (!base::FeatureList::IsEnabled(kOmniboxEverywhere)) {
    return false;
  }

  return search::DefaultSearchProviderIsGoogle(
      TemplateURLServiceFactory::GetForProfile(profile));
#else
  return false;
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
}

bool IsOmniboxEverywhereEnabled(Profile* profile) {
  if (!IsOmniboxEverywhereEligible(profile)) {
    return false;
  }

  if (g_browser_process && g_browser_process->local_state()) {
    return g_browser_process->local_state()->GetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEnabled);
  }

  return true;
}

bool IsContentSharingEnabled(
    Profile* profile,
    contextual_search::ContextualSearchSessionHandle* session_handle) {
  if (!profile || !session_handle) {
    return false;
  }
  return session_handle->CheckSearchContentSharingSettings(profile->GetPrefs());
}

bool IsCreateImagesEnabled(Profile* profile) {
  if (!profile) {
    return false;
  }

  if (!IsAimPopupFeatureEnabled()) {
    return false;
  }

  AimEligibilityService* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  return kShowToolsAndModels.Get() && aim_eligibility_service &&
         aim_eligibility_service->IsCreateImagesEligible();
}

bool IsDeepSearchEnabled(Profile* profile) {
  if (!profile) {
    return false;
  }

  if (!IsAimPopupFeatureEnabled()) {
    return false;
  }

  AimEligibilityService* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  return kShowToolsAndModels.Get() && aim_eligibility_service &&
         aim_eligibility_service->IsDeepSearchEligible();
}

bool AreContextualTasksEligible(Profile* profile) {
#if !BUILDFLAG(IS_ANDROID)
  return profile && contextual_tasks::IsContextualTasksUIEnabled();
#else
  return false;
#endif
}

std::unique_ptr<
    contextual_search::ContextualSearchContextController::ConfigParams>
CreateQueryControllerConfigParams() {
  auto config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  config_params->send_lns_surface = true;
  config_params->enable_viewport_images = true;
  config_params->attach_page_title_and_url_to_suggest_requests = false;
  return config_params;
}

const base::FeatureParam<std::string>
    kConfigParam(&internal::kWebUIOmniboxAimPopup, "Omnibox_ConfigParam", "");
const base::FeatureParam<int> kContextMenuMaxTabSuggestions(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ContextMenuMaxTabSuggestions",
    3);
const base::FeatureParam<bool> kShowComposeboxImageSuggestions(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ShowComposeboxImageSuggestions",
    true);
const base::FeatureParam<bool> kShowComposeboxTypedSuggest(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ShowComposeboxTypedSuggest",
    true);
const base::FeatureParam<bool> kShowComposeboxZps(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ShowComposeboxZps",
    true);
const base::FeatureParam<bool> kShowContextMenu(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ShowContextMenu",
    true);
const base::FeatureParam<bool> kShowContextMenuDescription(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ShowContextMenuDescription",
    false);
const base::FeatureParam<bool> kShowContextMenuTabPreviews(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ShowContextMenuTabPreviews",
    true);
const base::FeatureParam<bool> kShowLensSearchChip(
    &internal::kWebUIOmniboxSimplification,
    "Omnibox_ShowLensSearchChip",
    false);
const base::FeatureParam<bool> kShowSmartCompose(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ShowSmartCompose",
    true);
const base::FeatureParam<bool> kShowToolsAndModels(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ShowToolsAndModels",
    true);
const base::FeatureParam<bool> kShowContextMenuHeaders(
    &internal::kWebUIOmniboxAimPopup,
    "Omnibox_ShowContextMenuHeaders",
    true);
const base::FeatureParam<bool> kContextButtonHasBackground{
    &internal::kWebUIOmniboxSimplification,
    "Omnibox_ContextButtonHasBackground", true};
const base::FeatureParam<bool> kContextButtonShapeIsOblong{
    &internal::kWebUIOmniboxSimplification,
    "Omnibox_ContextButtonShapeIsOblong", true};
const base::FeatureParam<bool> kContextButtonShowSuggestionLabel{
    &internal::kWebUIOmniboxSimplification,
    "Omnibox_ContextButtonShowSuggestionLabel", false};
const base::FeatureParam<bool> kWebUIOmniboxFullPopupHostUnboundedInLocationBar{
    &internal::kWebUIOmniboxFullPopup, "Omnibox_HostUnboundedInLocationBar",
    false};
const base::FeatureParam<bool>
    kWebUIOmniboxFullPopupHostUnboundedInWebUILocationBar{
        &internal::kWebUIOmniboxFullPopup,
        "Omnibox_HostUnboundedInWebUILocationBar", false};
const base::FeatureParam<bool> kWebUIOmniboxFullPopupMultiline{
    &internal::kWebUIOmniboxFullPopup, "Omnibox_Multiline", false};
const base::FeatureParam<bool> kWebUIOmniboxFullPopupDogfoodFeedback{
    &internal::kWebUIOmniboxFullPopup, "Omnibox_DogfoodFeedback", false};
const base::FeatureParam<int> kWebUIOmniboxFullPopupSnapshotCacheSize{
    &internal::kWebUIOmniboxFullPopup, "Omnibox_SnapshotCacheSize", 10};
const base::FeatureParam<bool> kWebUIOmniboxDynamicAnimation{
    &kWebUIOmniboxDynamicAiModeButton, "Omnibox_DynamicAnimation", true};
const base::FeatureParam<bool> kWebUIOmniboxDynamicColorScheme{
    &kWebUIOmniboxDynamicAiModeButton, "Omnibox_DynamicColorScheme", true};

FeatureConfig::FeatureConfig() : config(GetNTPComposeboxConfig()) {}

FeatureConfig::FeatureConfig(const FeatureConfig&) = default;
FeatureConfig::FeatureConfig(FeatureConfig&&) = default;
FeatureConfig& FeatureConfig::operator=(const FeatureConfig&) = default;
FeatureConfig& FeatureConfig::operator=(FeatureConfig&&) = default;
FeatureConfig::~FeatureConfig() = default;
}  // namespace omnibox
