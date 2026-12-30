// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/base64url.h"
#include "base/check_op.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "build/branding_buildflags.h"
#include "build/buildflag.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/preloading/autocomplete_dictionary_preload_service.h"
#include "chrome/browser/preloading/autocomplete_dictionary_preload_service_factory.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service.h"
#include "chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_service_factory.h"
#include "chrome/browser/preloading/search_preload/search_preload_service.h"
#include "chrome/browser/preloading/search_preload/search_preload_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/aim_eligibility_service_features.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_controller_emitter.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/contextual_search_provider.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/omnibox_metrics_constants.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/omnibox_text_util.h"
#include "components/omnibox/browser/searchbox_utils.h"
#include "components/omnibox/browser/suggest_template_info_mojo_utils.h"
#include "components/omnibox/browser/vector_icons.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/webui/web_ui_util.h"
#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "extensions/common/extension_features.h"
#endif
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/search/ntp_features.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/security_state/core/security_state.h"
#include "components/strings/grit/components_strings.h"
#include "components/variations/variations_client.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "net/cert/cert_status_flags.h"
#include "skia/ext/image_operations.h"
#include "third_party/omnibox_proto/chrome_searchbox_stats.pb.h"
#include "third_party/omnibox_proto/formatted_string.pb.h"
#include "third_party/omnibox_proto/groups.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/rule_set.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/suggest_template_info.pb.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/new_tab_page/new_tab_page_util.h"  // nogncheck
#include "chrome/browser/ui/tabs/tab_strip_model.h"         // nogncheck
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/constants.h"  // nogncheck
#endif                                    // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

namespace {

std::u16string GetSmartTabSharingMegaplusString() {
  switch (contextual_tasks::kSmartTabSharingMegaplusStringOption.Get()) {
    case contextual_tasks::SmartTabSharingMegaplusStringOption::kMegaplusV1:
      return l10n_util::GetStringUTF16(
          IDS_STS_MEGAPLUS_SHARE_RELEVANT_OPEN_TABS);
    case contextual_tasks::SmartTabSharingMegaplusStringOption::kMegaplusV2:
      return l10n_util::GetStringUTF16(
          IDS_STS_MEGAPLUS_SHARE_RELEVANT_OPEN_TABS_V2);
    case contextual_tasks::SmartTabSharingMegaplusStringOption::kMegaplusV3:
      return l10n_util::GetStringUTF16(
          IDS_STS_MEGAPLUS_SHARE_RELEVANT_OPEN_TABS_V3);
    default:
      return l10n_util::GetStringUTF16(
          IDS_STS_MEGAPLUS_SHARE_RELEVANT_OPEN_TABS);
  }
}

constexpr int kPromptHeightBuffer = 40;
constexpr int kPromptWidthBuffer = 40;

constexpr char kAnswerCurrencyIconResourceName[] =
    "//resources/cr_components/searchbox/icons/currency_cr23.svg";
constexpr char kAnswerDefaultIconResourceName[] =
    "//resources/cr_components/searchbox/icons/default.svg";
constexpr char kAnswerDictionaryIconResourceName[] =
    "//resources/cr_components/searchbox/icons/definition_cr23.svg";
constexpr char kAnswerFinanceIconResourceName[] =
    "//resources/cr_components/searchbox/icons/finance_cr23.svg";
constexpr char kAnswerSunriseIconResourceName[] =
    "//resources/cr_components/searchbox/icons/sunrise_cr23.svg";
constexpr char kAnswerTranslationIconResourceName[] =
    "//resources/cr_components/searchbox/icons/translation_cr23.svg";
constexpr char kBookmarkIconResourceName[] =
    "//resources/cr_components/searchbox/icons/bookmark_cr23.svg";
constexpr char kCalculatorIconResourceName[] =
    "//resources/cr_components/searchbox/icons/calculator_cr23.svg";
constexpr char kDinoIconResourceName[] =
    "//resources/cr_components/searchbox/icons/dino_cr23.svg";
constexpr char kDriveDocsIconResourceName[] =
    "//resources/cr_components/searchbox/icons/drive_docs_custom.svg";
constexpr char kDriveFolderIconResourceName[] =
    "//resources/cr_components/searchbox/icons/drive_folder_custom.svg";
constexpr char kDriveFormIconResourceName[] =
    "//resources/cr_components/searchbox/icons/drive_form_custom.svg";
constexpr char kDriveImageIconResourceName[] =
    "//resources/cr_components/searchbox/icons/drive_image_custom.svg";
constexpr char kDriveLogoIconResourceName[] =
    "//resources/cr_components/searchbox/icons/drive_logo.svg";
constexpr char kDrivePdfIconResourceName[] =
    "//resources/cr_components/searchbox/icons/drive_pdf_custom.svg";
constexpr char kDriveSheetsIconResourceName[] =
    "//resources/cr_components/searchbox/icons/drive_sheets_custom.svg";
constexpr char kDriveSlidesIconResourceName[] =
    "//resources/cr_components/searchbox/icons/drive_slides_custom.svg";
constexpr char kDriveVideoIconResourceName[] =
    "//resources/cr_components/searchbox/icons/drive_video_custom.svg";
constexpr char kEnterpriseIconResourceName[] =
    "//resources/cr_components/searchbox/icons/enterprise.svg";
constexpr char kExtensionAppIconResourceName[] =
    "//resources/cr_components/searchbox/icons/extension_app.svg";
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
constexpr char kGoogleCalendarIconResourceName[] =
    "//resources/cr_components/searchbox/icons/calendar.svg";
constexpr char kGoogleAgentspaceIconResourceName[] =
    "//resources/cr_components/searchbox/icons/google_agentspace_logo.svg";
constexpr char kGoogleAgentspace25IconResourceName[] =
    "//resources/cr_components/searchbox/icons/google_agentspace_logo_25.svg";
constexpr char kGoogleGIconResourceName[] =
    "//resources/cr_components/searchbox/icons/google_g_cr23.svg";
constexpr char kGoogleKeepNoteIconResourceName[] =
    "//resources/cr_components/searchbox/icons/note_custom.svg";
constexpr char kGoogleSitesIconResourceName[] =
    "//resources/cr_components/searchbox/icons/sites.svg";
constexpr char kGoogleLensMonochromeLogoIcon[] =
    "//resources/cr_components/searchbox/icons/camera.svg";
constexpr char kGoogleAgentspaceMonochromeLogoIcon[] =
    "//resources/cr_components/searchbox/icons/"
    "google_agentspace_monochrome_logo.svg";
constexpr char kGoogleAgentspaceMonochromeLogo25Icon[] =
    "//resources/cr_components/searchbox/icons/"
    "google_agentspace_monochrome_logo_25.svg";
#endif
constexpr char kHistoryIconResourceName[] =
    "//resources/cr_components/searchbox/icons/history_cr23.svg";
constexpr char kIncognitoIconResourceName[] =
    "//resources/cr_components/searchbox/icons/incognito_cr23.svg";
constexpr char kJourneysIconResourceName[] =
    "//resources/cr_components/searchbox/icons/journeys_cr23.svg";
constexpr char kNotesSparkIconResourceName[] =
    "//resources/cr_components/searchbox/icons/notes_spark.svg";
constexpr char kPageIconResourceName[] =
    "//resources/cr_components/searchbox/icons/page_cr23.svg";
constexpr char kPedalsIconResourceName[] =
    "//resources/cr_components/searchbox/icons/chrome_product_cr23.svg";
constexpr char kPromptSuggestionIconResourceName[] =
    "//resources/cr_components/searchbox/icons/prompt_suggestion.svg";
constexpr char kSearchIconResourceName[] =
    "//resources/cr_components/searchbox/icons/search_cr23.svg";
constexpr char kSearchOldIconResourceName[] =
    "//resources/cr_components/searchbox/icons/search_cr23_old.svg";
constexpr char kSparkIconResourceName[] =
    "//resources/cr_components/searchbox/icons/spark.svg";
constexpr char kStarActiveIconResourceName[] =
    "//resources/cr_components/searchbox/icons/star_active.svg";
constexpr char kSubdirectoryArrowRightResourceName[] =
    "//resources/cr_components/searchbox/icons/subdirectory_arrow_right.svg";
constexpr char kTabIconResourceName[] =
    "//resources/cr_components/searchbox/icons/tab_cr23.svg";
constexpr char kTrendingUpIconResourceName[] =
    "//resources/cr_components/searchbox/icons/trending_up_cr23.svg";

bool MatchHasSideTypeAndRenderType(
    const AutocompleteMatch& match,
    omnibox::GroupConfig_SideType side_type,
    omnibox::GroupConfig_RenderType render_type,
    const omnibox::GroupConfigMap& suggestion_groups_map) {
  omnibox::GroupId group_id =
      match.suggestion_group_id.value_or(omnibox::GROUP_INVALID);
  return suggestion_groups_map.contains(group_id) &&
         suggestion_groups_map.at(group_id).side_type() == side_type &&
         suggestion_groups_map.at(group_id).render_type() == render_type;
}

// The switches below map each groups.proto value to its searchbox.mojom value.
// If an omnibox_proto roll adds a SideType or RenderType value, -Wswitch breaks
// the build here: add the value to searchbox.mojom and map it below.
searchbox::mojom::SideType ToMojomSideType(
    omnibox::GroupConfig::SideType side_type) {
  switch (side_type) {
    case omnibox::GroupConfig::DEFAULT_PRIMARY:
      return searchbox::mojom::SideType::kDefaultPrimary;
    case omnibox::GroupConfig::SECONDARY:
      return searchbox::mojom::SideType::kSecondary;
  }
  NOTREACHED();
}

searchbox::mojom::RenderType ToMojomRenderType(
    omnibox::GroupConfig::RenderType render_type) {
  switch (render_type) {
    case omnibox::GroupConfig::DEFAULT_VERTICAL:
      return searchbox::mojom::RenderType::kDefaultVertical;
    case omnibox::GroupConfig::HORIZONTAL:
      return searchbox::mojom::RenderType::kHorizontal;
    case omnibox::GroupConfig::GRID:
      return searchbox::mojom::RenderType::kGrid;
  }
  NOTREACHED();
}

// Returns whether the secondary text of `match` has the URL classification.
// The secondary text is the description, or the contents if they're swapped.
bool SecondaryTextIsUrl(const AutocompleteMatch& match) {
  const bool swap = match.swap_contents_and_description;
  if ((swap ? match.contents : match.description).empty()) {
    return false;
  }
  return std::ranges::any_of(
      swap ? match.contents_class : match.description_class,
      [](const ACMatchClassification& classification) {
        return (classification.style & ACMatchClassification::URL) != 0;
      });
}

std::string GetBase64UrlVariations(Profile* profile) {
  variations::VariationsClient* provider = profile->GetVariationsClient();

  variations::mojom::VariationsHeadersPtr headers =
      provider->GetVariationsHeaders();
  if (headers.is_null()) {
    return std::string();
  }
  const std::string variations_base64 = headers->headers_map.at(
      variations::mojom::GoogleWebVisibility::FIRST_PARTY);

  // Variations headers are base64 encoded, however, we're attaching the value
  // to a URL query parameter so they need to be base64url encoded.
  std::string variations_decoded;
  base::Base64Decode(variations_base64, &variations_decoded);

  return base::Base64UrlEncode(variations_decoded,
                               base::Base64UrlEncodePolicy::OMIT_PADDING);
}

BASE_FEATURE(kDropMismatchedSelections, base::FEATURE_ENABLED_BY_DEFAULT);

// Returns the text to narrate for `match` in its a11y labels. Like the classic
// omnibox, that's `fill_into_edit`, unless the server sent accessibility text
// for the SuggestTemplateInfo primary text (e.g. for text with symbols that
// screen readers don't read well). That text is only used as long as `contents`
// still equals the primary text, since it describes that exact text.
std::u16string GetNarratedMatchText(const AutocompleteMatch& match) {
  if (match.suggest_template.has_value()) {
    const omnibox::FormattedString& primary_text =
        match.suggest_template->primary_text();
    if (!primary_text.a11y_text().empty() &&
        match.contents == base::UTF8ToUTF16(primary_text.text())) {
      return base::UTF8ToUTF16(primary_text.a11y_text());
    }
  }
  return match.fill_into_edit;
}

// Returns a PNG data URL for `template_url`'s extension icon, or an empty
// string if `client` is null, `template_url` is not an omnibox API extension,
// or no 1x PNG icon is available.
std::string GetExtensionIconDataUrl(const OmniboxClient* client,
                                    const TemplateURL* template_url) {
  if (!client || !template_url ||
      template_url->type() != TemplateURL::OMNIBOX_API_EXTENSION) {
    return std::string();
  }
  gfx::Image extension_icon = client->GetExtensionIcon(template_url);
  if (extension_icon.IsEmpty()) {
    return std::string();
  }
  scoped_refptr<base::RefCountedMemory> png_bytes =
      extension_icon.As1xPNGBytes();
  return png_bytes->size() > 0 ? webui::GetPngDataUrl(*png_bytes)
                               : std::string();
}

// Returns a cached PNG data URL for the colored @gemini starter pack icon, or
// an empty GURL when unavailable (for example, on unbranded builds, Android,
// or when the gating features are disabled).
const GURL& GetGeminiStarterPackIconDataUrl() {
  gfx::Image gemini_icon = OmniboxEditModel::GetGeminiStarterPackIcon();
  if (gemini_icon.IsEmpty()) {
    return GURL::EmptyGURL();
  }
  static const base::NoDestructor<GURL> kGeminiIconDataUrl([&]() {
    // Downscale once from the 128x128 resource to 40x40 (2x for 20px WebUI
    // icons) to avoid serializing a ~10 KB data URL over Mojo on every update.
    constexpr int kWebUiGeminiIconSizePx = 40;
    const SkBitmap resized = skia::ImageOperations::Resize(
        gemini_icon.AsBitmap(), skia::ImageOperations::RESIZE_BEST,
        kWebUiGeminiIconSizePx, kWebUiGeminiIconSizePx);
    scoped_refptr<base::RefCountedMemory> png_bytes =
        gfx::Image::CreateFrom1xBitmap(resized).As1xPNGBytes();
    return png_bytes && png_bytes->size() > 0
               ? GURL(webui::GetPngDataUrl(*png_bytes))
               : GURL();
  }());
  return *kGeminiIconDataUrl;
}

}  // namespace

// static
base::DictValue SearchboxHandler::GetWebUIDataSourceDict(Profile* profile) {
  return GetWebUIDataSourceDict(profile, WebUIDataSourceOptions{});
}

// Static:
// Returns if all voice search coherence composeboxes are enabled (the default),
// and there is no override (cobrowsing only composebox is enabled) for voice
// coherence.
bool SearchboxHandler::GetAllVoiceSearchCoherenceComposeboxesEnabled() {
  return base::FeatureList::IsEnabled(
             omnibox::kVoiceSearchCoherenceComposeboxes) &&
         !omnibox::kVoiceSearchCoherenceComposeboxCobrowsingOnly.Get();
}

// Static:
// Returns if cobrowsing voice coherence is enabled, regardless of the other
// surfaces.
bool SearchboxHandler::GetVoiceSearchCoherenceCobrowsingComposeboxEnabled() {
  return base::FeatureList::IsEnabled(
             omnibox::kVoiceSearchCoherenceComposeboxes) ||
         omnibox::kVoiceSearchCoherenceComposeboxCobrowsingOnly.Get();
}

// Static:
// Returns if the new voice search animation/metrics/stop button are enabled,
// regardless of transcription.
bool SearchboxHandler::GetVoiceSearchCoherenceAnySearchboxExperimentEnabled() {
  if (omnibox::kVoiceSearchCoherenceRealboxKeepLegacyUi.Get()) {
    return false;
  }
  return base::FeatureList::IsEnabled(
             omnibox::kVoiceSearchCoherenceSearchbox) ||
         omnibox::kVoiceSearchCoherenceSearchboxWithLiveTranscription.Get();
}

// static
base::DictValue SearchboxHandler::GetWebUIDataSourceDict(
    Profile* profile,
    WebUIDataSourceOptions options) {
  base::DictValue dict = GetProfileIndependentWebUIDataSourceDict(
      {.enable_voice_search = options.enable_voice_search,
       .enable_lens_search = options.enable_lens_search});
  dict.Merge(GetProfileDependentWebUIDataSourceDict(
      profile,
      {.session_allows_drag_and_drop = options.session_allows_drag_and_drop,
       .is_lens = options.is_lens}));
  return dict;
}

// static
base::DictValue SearchboxHandler::GetProfileIndependentWebUIDataSourceDict(
    ProfileIndependentWebUIDataSourceOptions options) {
  base::DictValue dict;

  // The WebUI Omnibox code will override this to `true` to adjust various
  // color and layout options.
  dict.Set("isTopChromeSearchbox", false);
  // The lens searchboxes overrides this to true to adjust various color and
  // layout options.
  dict.Set("isLensSearchbox", false);

  dict.Set("reportMetrics", false);
  dict.Set("charTypedToPaintMetricName", "");
  dict.Set("resultChangedToPaintMetricName", "");

  dict.Set("forceHideEllipsis", false);
  dict.Set("enableThumbnailSizingTweaks", false);
  dict.Set("enableCsbMotionTweaks", false);

  // Returns if ALL composeboxe surfaces' voice coherence is not gated. Includes
  // new metrics, new animation, new submit/stop buttons, no live transcription.
  // Will be false if "voice search coherence only for cobrowsing" is enabled.
  dict.Set("voiceSearchCoherenceComposeboxesEnabled",
           GetAllVoiceSearchCoherenceComposeboxesEnabled());

  // Returns if cobrowsing composebox voice coherence is not gated.
  // Coherence includes new metrics, new animation, new submit/stop buttons,
  // no live transcription. Other surfaces can also be not gated if this is
  // true.
  dict.Set("voiceSearchCoherenceCobrowsingComposeboxEnabled",
           GetVoiceSearchCoherenceCobrowsingComposeboxEnabled());

  // Enables if voice search ntp searchbox live experiment is on. Includes new
  // metrics, new animation, new submit/stop buttons, live transcription.
  dict.Set("voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled",
           omnibox::kVoiceSearchCoherenceSearchboxWithLiveTranscription.Get());

  // Enables 3-second auto-endpointing for NTP Realbox voice search.
  dict.Set("voiceSearchCoherenceRealboxAutoEndpointEnabled",
           omnibox::kVoiceSearchCoherenceRealboxAutoEndpoint.Get());

  // Enables helper text (e.g. "Listening...") in NTP Realbox voice search.
  dict.Set("voiceSearchCoherenceRealboxHelperTextEnabled",
           omnibox::kVoiceSearchCoherenceRealboxHelperText.Get());

  // Enables if either arm of the voice search ntp searchbox live experiment
  // is on.
  dict.Set("voiceSearchCoherenceAnySearchboxExperimentEnabled",
           GetVoiceSearchCoherenceAnySearchboxExperimentEnabled());

  static constexpr webui::LocalizedString kStrings[] = {
      {"lensSearchButtonLabel", IDS_TOOLTIP_LENS_SEARCH},
      {"searchboxSeparator", IDS_AUTOCOMPLETE_MATCH_DESCRIPTION_SEPARATOR},
      {"removeSuggestion", IDS_OMNIBOX_REMOVE_SUGGESTION},
      {"searchBoxHint", IDS_GOOGLE_SEARCH_BOX_EMPTY_HINT_MD},
      {"searchBoxHintMultimodal", IDS_GOOGLE_SEARCH_BOX_EMPTY_HINT_MULTIMODAL},
      {"searchboxThumbnailLabel",
       IDS_GOOGLE_SEARCH_BOX_MULTIMODAL_IMAGE_THUMBNAIL},
      {"voiceSearchButtonLabel", IDS_TOOLTIP_MIC_SEARCH},

      // Composebox.
      {"addContext", IDS_NTP_COMPOSE_ADD_CONTEXTS},
      {"addContextTitle", IDS_NTP_COMPOSE_ADD_CONTEXT_TITLE},
      {"addImage", IDS_NTP_COMPOSE_ADD_IMAGE},
      {"addDriveFile", IDS_NTP_COMPOSE_ADD_DRIVE},
      {"addTab", IDS_NTP_COMPOSEBOX_TAB_PICKER_ADD_TABS_TITLE},
      {"tabsHeader", IDS_OMNIBOX_NAVATTACH_TABS},
      {"shareTabs", IDS_COMPOSE_ADD_TABS},
      {"sharingTabsWithGoogle", IDS_COMPOSE_SHARING_TABS_WITH_GOOGLE},
      {"addOpenTabsToAskAnything", IDS_COMPOSE_ADD_OPEN_TABS_TO_ASK_ANYTHING},
      {"stsMegaplusAutomaticallyAddTabsHeader",
       IDS_STS_MEGAPLUS_AUTOMATICALLY_ADD_TABS_HEADER},
      {"stsMegaplusManuallyAddTabsHeader",
       IDS_STS_MEGAPLUS_MANUALLY_ADD_TABS_HEADER},
      {"stsMegaplusCheckedA11yLabel", IDS_STS_MEGAPLUS_CHECKED_A11Y_LABEL},
      {"stsMegaplusTurnOffSharingHint", IDS_STS_MEGAPLUS_TURN_OFF_SHARING_HINT},
      {"stsMegaplusTurnOnSharingHint", IDS_STS_MEGAPLUS_TURN_ON_SHARING_HINT},
      {"dismissButton", IDS_NTP_DISMISS},
      {"searchboxComposeButtonText", IDS_NTP_COMPOSE_ENTRYPOINT},
      {"searchboxComposeButtonTitle", IDS_NTP_COMPOSE_ENTRYPOINT_A11Y_LABEL},
      {"searchboxComposeButtonA11yLabel",
       IDS_NTP_COMPOSE_ENTRYPOINT_A11Y_LABEL},
      {"composeboxCancelButtonTitle", IDS_NTP_COMPOSE_CANCEL_BUTTON_A11Y_LABEL},
      {"composeboxCancelButtonTitleInput",
       IDS_NTP_COMPOSE_CANCEL_BUTTON_A11Y_LABEL_INPUT},
      {"composeboxImageUploadButtonTitle",
       IDS_NTP_COMPOSE_IMAGE_UPLOAD_BUTTON_A11Y_LABEL},
      {"composeboxPdfUploadButtonTitle",
       IDS_NTP_COMPOSE_PDF_UPLOAD_BUTTON_A11Y_LABEL},
      {"composeboxPlaceholderText", IDS_NTP_COMPOSE_PLACEHOLDER_TEXT},
      {"searchboxSrpComposePlaceholder",
       IDS_NTP_SEARCH_BOX_DYNAMIC_PLACEHOLDER_ASK_GOOGLE},
      {"composeboxSmartComposeTabTitle", IDS_NTP_COMPOSE_SMART_COMPOSE_TAB},
      {"composeboxSmartComposeTitle", IDS_NTP_COMPOSE_SMART_COMPOSE_A11Y_LABEL},
      {"composeboxSubmitButtonTitle", IDS_NTP_COMPOSE_SUBMIT_BUTTON_A11Y_LABEL},
      {"composeboxAimButtonExitTitle", IDS_NTP_COMPOSE_EXIT_A11Y_LABEL},
      {"composeboxAimButtonSendTitle", IDS_NTP_COMPOSE_SEND_A11Y_LABEL},
      {"composeboxDeleteFileTitle", IDS_NTP_COMPOSE_DELETE_FILE_A11Y_LABEL},
      {"composeboxFileUploadStartedText",
       IDS_NTP_COMPOSE_FILE_UPLOAD_STARTED_A11Y_TEXT},
      {"composeboxFileUploadCompleteText",
       IDS_NTP_COMPOSE_FILE_UPLOAD_COMPLETE_A11Y_TEXT},
      {"composeboxFileUploadInvalidEmptySize",
       IDS_NTP_COMPOSE_FILE_UPLOAD_INVALID_EMPTY_SIZE},
      {"composeboxFileUploadInvalidTooLarge",
       IDS_NTP_COMPOSE_FILE_UPLOAD_INVALID_TOO_LARGE},
      {"composeboxFileUploadImageProcessingError",
       IDS_NTP_COMPOSE_FILE_UPLOAD_IMAGE_PROCESSING_ERROR},
      {"composeboxFileUploadValidationFailed",
       IDS_NTP_COMPOSE_FILE_UPLOAD_VALIDATION_FAILED},
      {"composeboxFileUploadFailed", IDS_NTP_COMPOSE_FILE_UPLOAD_FAILED},
      {"composeboxFileUploadExpired", IDS_NTP_COMPOSE_FILE_UPLOAD_EXPIRED},
      {"composeboxFileUploadNotAllowed",
       IDS_NTP_COMPOSE_FILE_UPLOAD_NOT_ALLOWED},
      {"menu", IDS_MENU},
      {"uploadFile", IDS_NTP_COMPOSE_ADD_FILE},
      {"deepSearch", IDS_NTP_COMPOSE_DEEP_SEARCH},
      {"createImages", IDS_NTP_COMPOSE_CREATE_IMAGES},
      {"composeDeepSearchPlaceholder", IDS_COMPOSE_DEEP_SEARCH_PLACEHOLDER},
      {"composeCreateImagePlaceholder", IDS_COMPOSE_CREATE_IMAGE_PLACEHOLDER},
      {"askAboutThisPage", IDS_WEBUI_OMNIBOX_COMPOSE_ASK_ABOUT_THIS_PAGE},
      {"askAboutThisPageAriaLabel",
       IDS_WEBUI_OMNIBOX_COMPOSE_ASK_ABOUT_THIS_PAGE_ARIA_LABEL},
      {"askAboutTab", IDS_GOOGLE_SEARCH_BOX_EMPTY_HINT_CONTEXTUAL},
      {"askAboutTabAriaLabel",
       IDS_WEBUI_OMNIBOX_COMPOSE_ASK_ABOUT_THIS_PAGE_ARIA_LABEL},
      {"removeToolChipAriaLabel", IDS_COMPOSE_REMOVE_TOOL_CHIP_A11Y_LABEL},
      {"composeFileTypesAllowedError",
       IDS_NTP_COMPOSE_FILE_TYPE_NOT_ALLOWED_ERROR},
      {"voiceClose", IDS_NEW_TAB_VOICE_CLOSE_TOOLTIP},
      {"voiceStop", IDS_FUSEBOX_VOICE_SEARCH_STOP_TITLE},
      {"voiceDetails", IDS_NEW_TAB_VOICE_DETAILS},
      {"voiceListening", IDS_NEW_TAB_VOICE_LISTENING},
      {"voiceWaiting", IDS_NEW_TAB_VOICE_WAITING},
      {"voicePermissionError", IDS_NEW_TAB_VOICE_PERMISSION_ERROR},
      {"audioError", IDS_NEW_TAB_VOICE_AUDIO_ERROR},
      {"languageError", IDS_NEW_TAB_VOICE_LANGUAGE_ERROR},
      {"networkError", IDS_NEW_TAB_VOICE_NETWORK_ERROR},
      {"noTranslation", IDS_NEW_TAB_VOICE_NO_TRANSLATION},
      {"noVoice", IDS_NEW_TAB_VOICE_NO_VOICE},
      {"otherError", IDS_NEW_TAB_VOICE_OTHER_ERROR},
      {"tryAgain", IDS_NEW_TAB_VOICE_TRY_AGAIN},
      {"composeboxContextMenuMostRecentTabs",
       IDS_CONTEXTUAL_TASKS_CONTEXT_MENU_MOST_RECENT_TABS},
      {"composeboxContextMenuGeminiModels",
       IDS_CONTEXTUAL_TASKS_CONTEXT_MENU_GEMINI_MODELS},
      {"canvas", IDS_NTP_COMPOSE_CANVAS},
      {"geminiModelAuto", IDS_NTP_COMPOSE_AUTO_MODEL},
      {"geminiModelThinking", IDS_NTP_COMPOSE_THINKING_3_PRO},
      {"composeboxHintTextAskAboutThese",
       IDS_COMPOSE_HINT_TEXT_ASK_ABOUT_THESE},
      {"composeboxHintTextAskAboutThisImage",
       IDS_COMPOSE_HINT_TEXT_ASK_ABOUT_THIS_IMAGE},
      {"composeboxHintTextAskAboutThisTab",
       IDS_COMPOSE_HINT_TEXT_ASK_ABOUT_THIS_TAB},
      {"composeboxHintTextAskAboutThisDoc",
       IDS_COMPOSE_HINT_TEXT_ASK_ABOUT_THIS_DOC},
  };
  for (const auto& entry : kStrings) {
    dict.Set(entry.name, l10n_util::GetStringUTF16(entry.id));
  }

  int lens_search_hint_id = IDS_GOOGLE_SEARCH_BOX_EMPTY_HINT_CONTEXTUAL;
  if (base::FeatureList::IsEnabled(omnibox::kWebUIOmniboxAskGAboutThisPage) &&
      omnibox::kAskGLensSearchHintText.Get()) {
    lens_search_hint_id = IDS_TIPS_NOTIFICATIONS_GOOGLE_LENS_TITLE;
  }
  dict.Set("lensSearchHint", l10n_util::GetStringUTF16(lens_search_hint_id));

  dict.Set("searchboxComposePlaceholder", ntp_composebox::FeatureConfig::Get()
                                              .config.composebox()
                                              .input_placeholder_text());
  dict.Set(
      "suggestionActivityLink",
      l10n_util::GetStringFUTF16(IDS_NTP_COMPOSE_SUGGESTIONS_INFO,
                                 u"https://myactivity.google.com/"
                                 u"activitycontrols?settings=search&utm_source="
                                 u"aim&utm_campaign=aim_str"));
  dict.Set("searchboxDefaultIcon", features::IsWebUIRoundedIconsEnabled()
                                       ? kSearchIconResourceName
                                       : kSearchOldIconResourceName);

  dict.Set("searchboxVoiceSearch", options.enable_voice_search);
  dict.Set("searchboxLensSearch", options.enable_lens_search);
  dict.Set("searchboxCr23Theming",
           base::FeatureList::IsEnabled(ntp_features::kRealboxCr23Theming));
  dict.Set("searchboxCr23SteadyStateShadow",
           ntp_features::kNtpRealboxCr23SteadyStateShadow.Get());

  dict.Set(
      "useSearchboxConfigIconIds",
      base::FeatureList::IsEnabled(omnibox::kAimUseSearchboxConfigIconIds));
  dict.Set("ShowContextMenuHeaders",
           ntp_composebox::kShowContextMenuHeaders.Get());
  dict.Set("composeboxTabsHeaderEnabled",
           omnibox::kContextManagementInComposeboxTabsHeader.Get());
  dict.Set("composeboxSingleTabMenuItemEnabled",
           omnibox::IsSingleTabMenuItemInComposeboxEnabled());
  dict.Set("composeboxTabStateUnificationEnabled",
           omnibox::IsTabStateUnificationInComposeboxEnabled());
  dict.Set("stsMegaplusShareRelevantOpenTabs",
           GetSmartTabSharingMegaplusString());
  dict.Set("composeboxImageMaxSize",
           base::FeatureList::IsEnabled(omnibox::kComposeboxImageFileSizeLimit)
               ? omnibox::kComposeboxImageMaxSizeBytes.Get()
               : 0);
  dict.Set("composeboxLimitAllImages",
           omnibox::kComposeboxLimitAllImages.Get());

  return dict;
}

// static
base::DictValue SearchboxHandler::GetProfileDependentWebUIDataSourceDict(
    Profile* profile,
    ProfileDependentWebUIDataSourceOptions options) {
  base::DictValue dict;
  dict.Set("keywordSpaceTriggeringEnabled",
           profile && profile->GetPrefs()
               ? profile->GetPrefs()->GetBoolean(
                     omnibox::kKeywordSpaceTriggeringEnabled)
               : true);
  dict.Set("searchboxLensVariations", GetBase64UrlVariations(profile));

  int max_files = omnibox::kDefaultMaxTotalInputs;
  int max_images = max_files;
  int max_pdfs = max_files;
  AimEligibilityService* service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  const omnibox::SearchboxConfig* config =
      service ? service->GetSearchboxConfig() : nullptr;
  if (config && config->has_rule_set()) {
    if (config->rule_set().has_max_total_inputs()) {
      max_files = config->rule_set().max_total_inputs();
      max_images = max_files;
      max_pdfs = max_files;
    }
    for (const auto& rule : config->rule_set().input_type_rules()) {
      if (!rule.has_max_instance()) {
        continue;
      }
      if (rule.input_type() == omnibox::INPUT_TYPE_LENS_IMAGE) {
        max_images = rule.max_instance();
      } else if (rule.input_type() == omnibox::INPUT_TYPE_LENS_FILE) {
        max_pdfs = rule.max_instance();
      }
    }
  }
  dict.Set("composeboxFileMaxCount", max_files);
  dict.Set("composeboxDragAndDropHint",
           l10n_util::GetPluralStringFUTF16(IDS_NTP_COMPOSE_DRAG_AND_DROP_HINT,
                                            max_files));
  dict.Set("maxFilesReachedError",
           l10n_util::GetPluralStringFUTF16(
               IDS_NTP_COMPOSE_MAX_FILES_REACHED_ERROR, max_files));
  dict.Set("maxImagesReachedError",
           l10n_util::GetPluralStringFUTF16(
               IDS_NTP_COMPOSE_MAX_IMAGES_REACHED_ERROR, max_images));
  dict.Set("maxPdfsReachedError",
           l10n_util::GetPluralStringFUTF16(
               IDS_NTP_COMPOSE_MAX_PDFS_REACHED_ERROR, max_pdfs));

  // Callers set this from the contextual search settings of the profile.
  dict.Set("composeboxContextDragAndDropEnabled",
           options.session_allows_drag_and_drop);

#if !BUILDFLAG(IS_ANDROID)
  const auto& composebox_config = ntp_composebox::FeatureConfig::Get().config;
  dict.Set("searchboxShowComposeAnimation",
           profile->GetPrefs()->GetInteger(
               prefs::kNtpComposeButtonShownCountPrefName) <
               composebox_config.entry_point().num_page_load_animations());
#else
  // TODO(b/509722915): Implement NTP compose button shown count pref on
  // Android.
  dict.Set("searchboxShowComposeAnimation", false);
#endif
  dict.Set("composeboxSmartTabSharingVisible",
           options.is_lens ? false
                           : contextual_tasks::ContextualTasksContextService::
                                 GetIsSmartTabSharingEnabled(profile));

  return dict;
}

// static
std::string SearchboxHandler::VectorIconToResourceName(
    const gfx::VectorIcon& icon) {
  if (icon.is_empty()) {
    // Dropdown rows render blank for an empty resource name, while the
    // searchbox input falls back to its default icon.
    return "";
  }

  // Keep sorted alphabetically by `if` predicate. E.g.
  // - `omnibox::kA`
  // - `omnibox::kB`
  // - `vector_icons::kA`

  std::string resource_name;
  if (icon.name == (features::IsRoundedIconsEnabled()
                        ? omnibox::kAutorenewIcon.name
                        : omnibox::kAnswerCurrencyChromeRefreshOldIcon.name)) {
    resource_name = kAnswerCurrencyIconResourceName;
  } else if (icon.name == omnibox::kAnswerDefaultIcon.name) {
    resource_name = kAnswerDefaultIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? omnibox::kBookIcon.name
                  : omnibox::kAnswerDictionaryChromeRefreshOldIcon.name)) {
    resource_name = kAnswerDictionaryIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? omnibox::kSwapVertIcon.name
                  : omnibox::kAnswerFinanceChromeRefreshOldIcon.name)) {
    resource_name = kAnswerFinanceIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? omnibox::kWbSunnyIcon.name
                  : omnibox::kAnswerSunriseChromeRefreshOldIcon.name)) {
    resource_name = kAnswerSunriseIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? omnibox::kTranslateIcon.name
                  : omnibox::kAnswerTranslationChromeRefreshOldIcon.name)) {
    resource_name = kAnswerTranslationIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kStarIcon.name
                               : omnibox::kBookmarkChromeRefreshOldIcon.name)) {
    resource_name = kBookmarkIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? omnibox::kEqualIcon.name
                  : omnibox::kCalculatorChromeRefreshOldIcon.name)) {
    resource_name = kCalculatorIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kOfflineDinoIcon.name
                               : omnibox::kDinoCr2023OldIcon.name)) {
    resource_name = kDinoIconResourceName;
  } else if (icon.name == omnibox::kDriveDocsCustomIcon.name) {
    resource_name = kDriveDocsIconResourceName;
  } else if (icon.name == omnibox::kDriveFolderCustomIcon.name) {
    resource_name = kDriveFolderIconResourceName;
  } else if (icon.name == omnibox::kDriveFormsCustomIcon.name) {
    resource_name = kDriveFormIconResourceName;
  } else if (icon.name == omnibox::kDriveImageCustomIcon.name) {
    resource_name = kDriveImageIconResourceName;
  } else if (icon.name == omnibox::kDriveLogoCustomIcon.name) {
    resource_name = kDriveLogoIconResourceName;
  } else if (icon.name == omnibox::kDrivePdfCustomIcon.name) {
    resource_name = kDrivePdfIconResourceName;
  } else if (icon.name == omnibox::kDriveSheetsCustomIcon.name) {
    resource_name = kDriveSheetsIconResourceName;
  } else if (icon.name == omnibox::kDriveSlidesCustomIcon.name) {
    resource_name = kDriveSlidesIconResourceName;
  } else if (icon.name == omnibox::kDriveVideoCustomIcon.name) {
    resource_name = kDriveVideoIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kDomainIcon.name
                               : omnibox::kEnterpriseOldIcon.name)) {
    resource_name = kEnterpriseIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kExtensionFilledIcon.name
                               : omnibox::kExtensionAppOldIcon.name)) {
    resource_name = kExtensionAppIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kIncognitoIcon.name
                               : omnibox::kIncognitoCr2023OldIcon.name)) {
    resource_name = kIncognitoIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kConversionPathIcon.name
                               : omnibox::kJourneysChromeRefreshOldIcon.name)) {
    resource_name = kJourneysIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kNotesSparkIcon.name
                               : omnibox::kNotesSparkOldIcon.name)) {
    resource_name = kNotesSparkIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kPublicIcon.name
                               : omnibox::kPageChromeRefreshOldIcon.name)) {
    resource_name = kPageIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kChromeProductIcon.name
                               : omnibox::kProductChromeRefreshOldIcon.name)) {
    resource_name = kPedalsIconResourceName;
  } else if (icon.name == omnibox::kPromptSuggestionIcon.name) {
    resource_name = kPromptSuggestionIconResourceName;
  } else if (icon.name == omnibox::kReplyRotated180CustomIcon.name) {
    resource_name = searchbox_internal::kReplyRotated180IconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kSearchSparkIcon.name
                               : omnibox::kSearchSparkOldIcon.name)) {
    resource_name = searchbox_internal::kSearchSparkIconResourceName;
  } else if (icon.name == omnibox::kSparkIcon.name) {
    resource_name = kSparkIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? omnibox::kStarFilledIcon.name
                  : omnibox::kStarActiveChromeRefreshOldIcon.name)) {
    resource_name = kStarActiveIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? omnibox::kSubdirectoryArrowRightIcon.name
                  : omnibox::kSubdirectoryArrowRightOldIcon.name)) {
    resource_name = kSubdirectoryArrowRightResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? omnibox::kTabIcon.name
                               : omnibox::kSwitchCr2023OldIcon.name)) {
    resource_name = kTabIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? omnibox::kTrendingUpIcon.name
                  : omnibox::kTrendingUpChromeRefreshOldIcon.name)) {
    resource_name = kTrendingUpIconResourceName;
  } else if (icon.name == (features::IsRoundedIconsEnabled()
                               ? vector_icons::kDevicesIcon.name
                               : vector_icons::kDevicesOldIcon.name)) {
    resource_name = kTabIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? vector_icons::kHistoryIcon.name
                  : vector_icons::kHistoryChromeRefreshOldIcon.name)) {
    resource_name = kHistoryIconResourceName;
  } else if (icon.name ==
             (features::IsRoundedIconsEnabled()
                  ? vector_icons::kSearchIcon.name
                  : vector_icons::kSearchChromeRefreshOldIcon.name)) {
    resource_name = kSearchIconResourceName;
  }

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  if (icon.name == vector_icons::kGoogleAgentspaceMonochromeLogoIcon.name) {
    resource_name = kGoogleAgentspaceMonochromeLogoIcon;
  } else if (icon.name ==
             vector_icons::kGoogleAgentspaceMonochromeLogo25Icon.name) {
    resource_name = kGoogleAgentspaceMonochromeLogo25Icon;
  } else if (icon.name == vector_icons::kGoogleCalendarIcon.name) {
    resource_name = kGoogleCalendarIconResourceName;
  } else if (icon.name == vector_icons::kGoogleGLogoMonochromeIcon.name) {
    resource_name = kGoogleGIconResourceName;
  } else if (icon.name == vector_icons::kGoogleKeepNoteIcon.name) {
    resource_name = kGoogleKeepNoteIconResourceName;
  } else if (icon.name == vector_icons::kGoogleLensLogoIcon.name ||
             icon.name == vector_icons::kGoogleLensMonochromeLogoIcon.name) {
    // TODO(crbug.com/446957004): Temporarily use the monochrome logo.
    resource_name = kGoogleLensMonochromeLogoIcon;
  } else if (icon.name == vector_icons::kGoogleSitesIcon.name) {
    resource_name = kGoogleSitesIconResourceName;
  }
#endif

  if (resource_name.empty()) {
    DUMP_WILL_BE_NOTREACHED()
        << "Every autocomplete icon must have an equivalent SVG "
           "resource for the NTP Realbox. icon.name: '"
        << icon.name << "'";
    return "";
  }

  if (!features::IsWebUIRoundedIconsEnabled()) {
    static constexpr auto kNoOldVersionIcons =
        base::MakeFixedFlatSet<std::string_view>({
            kDriveLogoIconResourceName,
            kEnterpriseIconResourceName,
            kPromptSuggestionIconResourceName,
            searchbox_internal::kReplyRotated180IconResourceName,
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
            kGoogleAgentspaceMonochromeLogoIcon,
            kGoogleAgentspaceMonochromeLogo25Icon,
            kGoogleCalendarIconResourceName,
            kGoogleGIconResourceName,
            kGoogleLensMonochromeLogoIcon,
            kGoogleSitesIconResourceName,
#endif
        });

    if (!kNoOldVersionIcons.contains(resource_name)) {
      base::ReplaceSubstringsAfterOffset(&resource_name, 0, ".svg", "_old.svg");
    }
  }

  return resource_name;
}

std::string SearchboxHandler::AutocompleteIconToResourceName(
    const gfx::VectorIcon& icon) const {
  return VectorIconToResourceName(icon);
}

// static
searchbox::mojom::InputKeywordModelPtr
SearchboxHandler::CreateInputKeywordModel(searchbox::mojom::KeywordType type,
                                          const std::u16string& keyword,
                                          const TemplateURL* template_url,
                                          const OmniboxClient* client) {
  std::u16string display_text =
      template_url ? template_url->GetFullName() : std::u16string();
  if (display_text.empty()) {
    display_text = keyword;
  }

  std::string icon_path;
  if (template_url) {
    if (template_url->type() == TemplateURL::OMNIBOX_API_EXTENSION &&
        template_url->is_agent_extension() &&
        base::FeatureList::IsEnabled(omnibox::kFeaturedAgentExtensionSearch)) {
      icon_path = GetExtensionIconDataUrl(client, template_url);
    } else if (template_url->starter_pack_id() ==
               template_url_starter_pack_data::StarterPackId::kGemini) {
      icon_path = GetGeminiStarterPackIconDataUrl().spec();
    }
    if (icon_path.empty()) {
      const gfx::VectorIcon& keyword_icon =
          searchbox::GetKeywordVectorIcon(*template_url);
      if (&keyword_icon != &vector_icons::kSearchIcon &&
          &keyword_icon != &vector_icons::kSearchChromeRefreshOldIcon) {
        icon_path = VectorIconToResourceName(keyword_icon);
      }
    }
  }

  // Construct with all fields explicitly so adding a field to
  // `InputKeywordModel` breaks the build here instead of letting callers drift.
  return searchbox::mojom::InputKeywordModel::New(
      type, base::UTF16ToUTF8(keyword), base::UTF16ToUTF8(display_text),
      std::move(icon_path),
      base::UTF16ToUTF8(
          AutocompleteMatch::GetKeywordPlaceholder(template_url)));
}

searchbox::mojom::AutocompleteResultPtr
SearchboxHandler::CreateAutocompleteResult(
    int32_t query_id,
    const std::u16string& input,
    const AutocompleteResult& result,
    bookmarks::BookmarkModel* bookmark_model,
    const PrefService* prefs,
    const TemplateURLService* turl_service) const {
  // The AIM suggestion activity link is shown below the dropdown when any
  // match is a non-canned AIM suggestion.
  const bool show_aim_activity_link =
      std::ranges::any_of(result, [](const AutocompleteMatch& match) {
        return match.suggestion_group_id == omnibox::GROUP_MIA_RECOMMENDATIONS;
      });
  return searchbox::mojom::AutocompleteResult::New(
      query_id, result.sequence_id(), input,
      CreateSuggestionGroupsMap(result, prefs, result.suggestion_groups_map()),
      CreateAutocompleteMatches(result, bookmark_model,
                                result.suggestion_groups_map(), turl_service),
      base::UTF8ToUTF16(result.smart_compose_inline_hint()),
      show_aim_activity_link, result.show_popup_without_matches());
}

base::flat_map<int32_t, searchbox::mojom::SuggestionGroupPtr>
SearchboxHandler::CreateSuggestionGroupsMap(
    const AutocompleteResult& result,
    const PrefService* prefs,
    const omnibox::GroupConfigMap& suggestion_groups_map) const {
  base::flat_map<int32_t, searchbox::mojom::SuggestionGroupPtr> result_map;
  for (const auto& pair : suggestion_groups_map) {
    std::u16string header =
        autocomplete_controller()->GetSuggestionGroupHeaderText(pair.first);

    if (!header.empty()) {
      searchbox::mojom::SuggestionGroupPtr suggestion_group =
          searchbox::mojom::SuggestionGroup::New();
      suggestion_group->header = header;
      suggestion_group->side_type = ToMojomSideType(pair.second.side_type());
      suggestion_group->render_type =
          ToMojomRenderType(pair.second.render_type());

      result_map.emplace(static_cast<int>(pair.first),
                         std::move(suggestion_group));
    }
  }
  return result_map;
}

std::vector<searchbox::mojom::AutocompleteMatchPtr>
SearchboxHandler::CreateAutocompleteMatches(
    const AutocompleteResult& result,
    bookmarks::BookmarkModel* bookmark_model,
    const omnibox::GroupConfigMap& suggestion_groups_map,
    const TemplateURLService* turl_service) const {
  // Tracks whether the first contextual match has been flagged to always show
  // its secondary text, ensuring only the first one gets flagged.
  bool flagged_contextual = false;
  std::vector<searchbox::mojom::AutocompleteMatchPtr> matches;
  for (size_t line = 0; line < result.size(); ++line) {
    const AutocompleteMatch& match = result.match_at(line);
    auto mojom_match = CreateAutocompleteMatch(
        match, bookmark_model, suggestion_groups_map, turl_service);
    if (mojom_match) {
      if (!flagged_contextual && ShouldShowFirstContextualSecondaryText() &&
          match.suggestion_group_id ==
              omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH) {
        mojom_match.value()->show_secondary_text_only_on_selection = false;
        flagged_contextual = true;
      }
      std::u16string emphasis_text = match.fill_into_edit;
      if (line == 0 && match.allowed_to_be_default_match &&
          autocomplete_controller() &&
          !autocomplete_controller()->input().text().empty() &&
          !autocomplete_controller()->input().in_keyword_mode()) {
        emphasis_text = autocomplete_controller()->input().text() +
                        match.inline_autocompletion;
      }
      mojom_match.value()->url_emphasis = ComputeUrlEmphasis(
          emphasis_text,
          /*text_is_url=*/!mojom_match.value()->is_search_type,
          /*include_security_style=*/false, client());
      PopulateAccessibilityLabels(result, line, turl_service,
                                  mojom_match.value().get());
      matches.push_back(std::move(mojom_match.value()));
    }
  }
  return matches;
}

void SearchboxHandler::PopulateAccessibilityLabels(
    const AutocompleteResult& result,
    size_t line,
    const TemplateURLService* turl_service,
    searchbox::mojom::AutocompleteMatch* mojom_match) const {
  // Use the same logic as the omnibox edit model so that screen readers
  // announce the same text regardless of which omnibox UI is in use. The
  // narrated match text mirrors the omnibox edit model, which narrates the
  // temporary text shown in the input when a match is selected, unless the
  // server sent accessibility text (see `GetNarratedMatchText()`).
  const AutocompleteMatch& match = result.match_at(line);
  const std::u16string header_text =
      autocomplete_controller()->GetSuggestionGroupHeaderText(
          match.suggestion_group_id);
  const std::u16string narrated_text = GetNarratedMatchText(match);
  auto label_for_state = [&](OmniboxPopupSelection::LineState state) {
    const OmniboxPopupSelection selection(line, state);
    std::u16string label = searchbox::GetAccessibilityLabelForSelection(
        result, selection, header_text, narrated_text,
        /*include_positional_info=*/true, turl_service,
        autocomplete_controller()->autocomplete_provider_client());
    // AIM button visibility isn't known here. It only affects whether the IPH
    // row's dismiss button suffix is read after the first match, when the AIM
    // button is focusable in between.
    label += searchbox::GetAccessibilityLabelForFollowingIphSuggestion(
        autocomplete_controller()->input(), result, selection,
        GetTemplateURLService(), /*aim_button_visible=*/false);
    return label;
  };

  mojom_match->a11y_label =
      label_for_state(OmniboxPopupSelection::LineState::kNormal);
  mojom_match->remove_button_a11y_label = label_for_state(
      OmniboxPopupSelection::LineState::kFocusedButtonRemoveSuggestion);
  if (mojom_match->keyword_model &&
      OmniboxPopupSelection(line,
                            OmniboxPopupSelection::LineState::kKeywordMode)
          .IsControlPresentOnMatch(result)) {
    mojom_match->keyword_model->chip_a11y = base::UTF16ToUTF8(
        label_for_state(OmniboxPopupSelection::LineState::kKeywordMode));
  }
}

// TODO(b/546186345): Consider extending this behavior to other searchboxes if
// they also need to show the contextual secondary text.
bool SearchboxHandler::ShouldShowFirstContextualSecondaryText() const {
  return false;
}

bool SearchboxHandler::SupportsKeywordMode() const {
  return false;
}

void SearchboxHandler::OverrideIconPaths(
    const AutocompleteMatch& match,
    searchbox::mojom::AutocompleteMatch* mojom_match) const {
  // For enterprise search aggregator people suggestions, use branded icon if
  // branded build.
  if (match.enterprise_search_aggregator_type ==
      AutocompleteMatch::EnterpriseSearchAggregatorType::PEOPLE) {
    mojom_match->is_enterprise_search_aggregator_people_type = true;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    mojom_match->icon_path =
        base::FeatureList::IsEnabled(omnibox::kUseAgentspace25Logo)
            ? kGoogleAgentspace25IconResourceName
            : kGoogleAgentspaceIconResourceName;
#endif
  }
}

std::optional<searchbox::mojom::AutocompleteMatchPtr>
SearchboxHandler::CreateAutocompleteMatch(
    const AutocompleteMatch& match,
    bookmarks::BookmarkModel* bookmark_model,
    const omnibox::GroupConfigMap& suggestion_groups_map,
    const TemplateURLService* turl_service) const {
  // Skip the primary column horizontal matches. This check guards against
  // this unexpected scenario as the UI expects the primary column matches to
  // be vertical ones.
  if (MatchHasSideTypeAndRenderType(
          match, omnibox::GroupConfig_SideType_DEFAULT_PRIMARY,
          omnibox::GroupConfig_RenderType_HORIZONTAL, suggestion_groups_map)) {
    return std::nullopt;
  }

  // Skip the secondary column horizontal matches that are not entities or do
  // not have images. This check guards against this unexpected scenario as
  // the UI expects the secondary column horizontal matches to be entity
  // suggestions with images.
  if (MatchHasSideTypeAndRenderType(
          match, omnibox::GroupConfig_SideType_SECONDARY,
          omnibox::GroupConfig_RenderType_HORIZONTAL, suggestion_groups_map) &&
      (match.type != omnibox::AutocompleteMatchType::kSearchSuggestEntity ||
       !match.image_url.is_valid())) {
    return std::nullopt;
  }

  searchbox::mojom::AutocompleteMatchPtr mojom_match =
      searchbox::mojom::AutocompleteMatch::New();
  mojom_match->is_hidden = match.ShouldHideBasedOnStarterPack(turl_service);
  mojom_match->allowed_to_be_default_match = match.allowed_to_be_default_match;
  mojom_match->destination_url = match.destination_url;
  mojom_match->suggestion_group_id =
      match.suggestion_group_id.value_or(omnibox::GROUP_INVALID);
  const bool is_bookmarked =
      bookmark_model->IsBookmarked(match.destination_url);
  // For starter pack suggestions, use template url to generate proper vector
  // icon.
  const TemplateURL* associated_keyword_turl =
      match.associated_keyword.empty()
          ? nullptr
          : turl_service->GetTemplateURLForKeyword(match.associated_keyword);
  mojom_match->icon_path = AutocompleteIconToResourceName(
      match.GetVectorIcon(is_bookmarked, associated_keyword_turl));
  OverrideIconPaths(match, mojom_match.get());
  mojom_match->icon_url = match.icon_url;
  // For omnibox API extension (featured agent and in-keyword-mode rows) and
  // featured enterprise search suggestions, use template url to generate the
  // proper icon url.
  const TemplateURL* keyword_turl =
      match.keyword.empty()
          ? nullptr
          : turl_service->GetTemplateURLForKeyword(match.keyword);
  const bool is_extension_turl =
      keyword_turl &&
      keyword_turl->type() == TemplateURL::OMNIBOX_API_EXTENSION &&
      match.destination_url.is_valid();
  const bool is_featured_agent_match =
      is_extension_turl &&
      AutocompleteMatch::IsFeaturedAgentExtensionSearchType(match.type) &&
      match.destination_url == GURL(keyword_turl->url());
  // Keyword-mode extension matches substitute {searchTerms} into the query
  // string, so compare origins rather than the full template URL to reject
  // stale matches after a keyword is reassigned to another extension.
  const bool is_extension_keyword_match =
      is_extension_turl &&
      match.type == omnibox::AutocompleteMatchType::kSearchOtherEngine &&
      match.from_keyword && match.icon_url.is_empty() &&
      url::IsSameOriginWith(match.destination_url, GURL(keyword_turl->url()));
  if (is_featured_agent_match || is_extension_keyword_match) {
    std::string icon_data_url = GetExtensionIconDataUrl(client(), keyword_turl);
    if (!icon_data_url.empty()) {
      mojom_match->icon_url = GURL(std::move(icon_data_url));
    }
  } else if (AutocompleteMatch::IsStarterPackType(match.type) &&
             associated_keyword_turl &&
             associated_keyword_turl->starter_pack_id() ==
                 template_url_starter_pack_data::StarterPackId::kGemini) {
    const GURL& gemini_icon_url = GetGeminiStarterPackIconDataUrl();
    if (!gemini_icon_url.is_empty()) {
      mojom_match->icon_url = gemini_icon_url;
    }
  } else if (AutocompleteMatch::IsFeaturedEnterpriseSearchType(match.type) &&
             keyword_turl) {
    const GURL& favicon_url = keyword_turl->favicon_url();
    mojom_match->icon_url =
        favicon_url.is_valid() && favicon_url.SchemeIsHTTPOrHTTPS()
            ? favicon_url
            : GURL();
  }
  mojom_match->fill_into_edit = match.fill_into_edit;
  mojom_match->inline_autocompletion = match.inline_autocompletion;
  mojom_match->additional_text =
      omnibox::FormatAdditionalText(match.additional_text);
  mojom_match->is_search_type = AutocompleteMatch::IsSearchType(match.type);
  mojom_match->type = omnibox::AutocompleteMatchTypeToString(match.type);
  mojom_match->supports_deletion = match.SupportsDeletion();
  mojom_match->suggest_template =
      suggest_template_info::CreateSuggestTemplateInfo(match);
  mojom_match->secondary_text_is_url = SecondaryTextIsUrl(match);
  if (!match.from_keyword) {
    for (const auto& action : match.actions) {
// TODO(b/544764632): Implement Pedals for Android.
#if BUILDFLAG(IS_ANDROID)
      if (action->ActionId() == OmniboxActionId::PEDAL) {
        continue;
      }
#endif
      std::string icon_path;
      if (action->GetIconImage().IsEmpty()) {
        icon_path = AutocompleteIconToResourceName(action->GetVectorIcon());
      } else {
        icon_path = webui::GetBitmapDataUrl(action->GetIconImage().AsBitmap());
      }
      const OmniboxAction::LabelStrings& label_strings =
          action->GetLabelStrings();
      mojom_match->actions.emplace_back(searchbox::mojom::Action::New(
          base::UTF16ToUTF8(label_strings.hint),
          base::UTF16ToUTF8(label_strings.suggestion_contents), icon_path,
          base::UTF16ToUTF8(label_strings.accessibility_hint)));
    }
  }
  // `a11y_label` and `remove_button_a11y_label` are populated by
  // `PopulateAccessibilityLabels()`, since they depend on the whole result.

  mojom_match->tail_suggest_common_prefix = match.tail_suggest_common_prefix;

  // Contextual suggestions only show their secondary text on selection or
  // hover. `CreateAutocompleteMatches()` may override this for the first one.
  mojom_match->show_secondary_text_only_on_selection =
      match.IsContextualSearchSuggestion();

  if (SupportsKeywordMode()) {
    KeywordState keyword_state;
    std::u16string keyword;
    std::u16string keyword_placeholder;
    match.GetKeywordUiState(turl_service, &keyword_state, &keyword,
                            &keyword_placeholder);

    searchbox::mojom::KeywordType keyword_type;
    bool has_keyword = false;
    if (keyword_state == KeywordState::kKeyword) {
      keyword_type = searchbox::mojom::KeywordType::kInKeyword;
      has_keyword = true;
    } else if (match.HasInstantKeyword(turl_service)) {
      keyword_type = searchbox::mojom::KeywordType::kInstant;
      has_keyword = true;
    } else if (keyword_state == KeywordState::kHint ||
               !match.associated_keyword.empty()) {
      keyword_type = searchbox::mojom::KeywordType::kChip;
      has_keyword = true;
    }

    // Populate `keyword_model`.
    if (has_keyword) {
      auto keyword_model = searchbox::mojom::MatchKeywordModel::New();
      keyword_model->type = keyword_type;
      keyword_model->keyword = base::UTF16ToUTF8(keyword);
      keyword_model->placeholder = base::UTF16ToUTF8(keyword_placeholder);
      const auto names = searchbox::GetKeywordLabelNames(keyword, turl_service);
      keyword_model->chip_hint = base::UTF16ToUTF8(names.full_name);
      keyword_model->chip_a11y =
          l10n_util::GetStringFUTF8(IDS_ACC_KEYWORD_MODE, names.short_name);
      mojom_match->keyword_model = std::move(keyword_model);
    }
  }

  return mojom_match;
}

// static
searchbox::mojom::UrlEmphasisPtr SearchboxHandler::ComputeUrlEmphasis(
    const std::u16string& text,
    bool text_is_url,
    bool include_security_style,
    const OmniboxClient* client) {
  auto emphasis = searchbox::mojom::UrlEmphasis::New();
  emphasis->deemphasis_mode = searchbox::mojom::UrlDeemphasisMode::kNothing;
  emphasis->text_is_url = false;
  emphasis->scheme_strike_through = false;
  emphasis->scheme_dangerous = false;

  if (text.empty() || !client) {
    return emphasis;
  }

  emphasis->text_is_url = text_is_url;
  if (!text_is_url) {
    return emphasis;
  }

  url::Component scheme;
  url::Component host;
  AutocompleteInput::ParseForEmphasizeComponents(
      text, client->GetSchemeClassifier(), &scheme, &host);

  const std::u16string_view url_scheme =
      scheme.is_nonempty()
          ? std::u16string_view(text).substr(scheme.begin, scheme.len)
          : std::u16string_view();

  const bool is_extension_url =
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
      base::EqualsASCII(url_scheme, extensions::kExtensionScheme);
#else
      false;
#endif

  // Extension IDs are not human-readable, so deemphasize everything to draw
  // attention to the human-readable name in the location icon text.
  // Data URLs are rarely human-readable and can be used for spoofing, so draw
  // attention to the scheme to emphasize "this is just a bunch of data".
  // For normal URLs, the host is the best proxy for "identity".
  if (is_extension_url) {
    emphasis->deemphasis_mode =
        searchbox::mojom::UrlDeemphasisMode::kEverything;
  } else if (url_scheme == url::kDataScheme16) {
    emphasis->deemphasis_mode =
        searchbox::mojom::UrlDeemphasisMode::kAllButScheme;
  } else if (host.is_nonempty()) {
    emphasis->deemphasis_mode =
        searchbox::mojom::UrlDeemphasisMode::kAllButHost;
  }

  if (scheme.is_nonempty()) {
    emphasis->scheme_range = gfx::Range(scheme.begin, scheme.end());

    // Emphasize the scheme for security UI display purposes (if necessary).
    //
    // Do not style the scheme for non-http/https URLs. For such schemes,
    // styling could be confusing or misleading. For example, the scheme isn't
    // meaningful in about:blank URLs. Or in blob: or filesystem: URLs, which
    // have an inner origin, the URL is likely too syntax-y to be able to
    // meaningfully draw attention to any part of it.
    if (include_security_style &&
        client->GetNavigationEntryURL().SchemeIsHTTPOrHTTPS()) {
      if (net::IsCertStatusError(client->GetCertStatus())) {
        if (client->GetSecurityLevel() == security_state::DANGEROUS) {
          emphasis->scheme_dangerous = true;
        }
        emphasis->scheme_strike_through = true;
      }
    }
  }
  if (host.is_nonempty()) {
    emphasis->host_range = gfx::Range(host.begin, host.end());
  }

  return emphasis;
}

ui::mojom::WindowOpenDisposition SearchboxHandler::ComputeWindowOpenDisposition(
    uint8_t mouse_button,
    bool alt_key,
    bool ctrl_key,
    bool meta_key,
    bool shift_key,
    bool via_keyboard) {
  return ui::DispositionFromClick(
      /*middle_button=*/mouse_button == 1, alt_key, ctrl_key, meta_key,
      shift_key);
}

SearchboxHandler::SearchboxHandler(
    mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_page,
    Profile* profile,
    content::WebContents* web_contents,
    std::unique_ptr<OmniboxClient> client,
    std::optional<base::TimeDelta> autocomplete_stop_timer_duration)
    : profile_(profile),
      web_contents_(web_contents),
      client_(std::move(client)),
      page_handler_(this, std::move(pending_page_handler)),
      page_(std::move(pending_page)) {
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    if (client_) {
      AutocompleteControllerConfig autocomplete_controller_config{
          .provider_types = AutocompleteClassifier::DefaultOmniboxProviders()};
      if (omnibox::IsWebUIOmniboxPopupEnabled()) {
        autocomplete_controller_config.show_iph_matches = false;
      }
      if (autocomplete_stop_timer_duration.has_value()) {
        autocomplete_controller_config.stop_timer_duration =
            autocomplete_stop_timer_duration.value();
      }
      autocomplete_controller_ = std::make_unique<AutocompleteController>(
          client_->CreateAutocompleteProviderClient(),
          autocomplete_controller_config);

      // Register with emitter.
      if (auto* emitter = client_->GetAutocompleteControllerEmitter()) {
        autocomplete_controller_->AddObserver(emitter);
      }
    }
  } else {
    if (client_) {
      owned_controller_ = std::make_unique<OmniboxController>(
          std::move(client_), autocomplete_stop_timer_duration);
      controller_ = owned_controller_.get();
    }
  }

  if (web_contents_) {
    permissions::PermissionPromptObserver::CreateForWebContents(web_contents_);
    permissions::PermissionPromptObserver::FromWebContents(web_contents_)
        ->AddObserver(this);
    speech::SpeechAudioLevelObserver::CreateForWebContents(web_contents_);
    speech::SpeechAudioLevelObserver::FromWebContents(web_contents_)
        ->AddObserver(this);
  }

  if (profile_ && profile_->GetPrefs()) {
    pref_change_registrar_.Init(profile_->GetPrefs());
    pref_change_registrar_.Add(
        omnibox::kKeywordSpaceTriggeringEnabled,
        base::BindRepeating(
            &SearchboxHandler::OnKeywordSpaceTriggeringPrefChanged,
            base::Unretained(this)));
    OnKeywordSpaceTriggeringPrefChanged();
  }

  if (auto* template_url_service = GetTemplateURLService()) {
    template_url_service_observation_.Observe(template_url_service);
  }
  SendAvailableKeywordModels();
}

SearchboxHandler::~SearchboxHandler() {
  controller_ = nullptr;
  if (web_contents_) {
    if (auto* observer = permissions::PermissionPromptObserver::FromWebContents(
            web_contents_)) {
      observer->RemoveObserver(this);
    }
    if (auto* speech_observer =
            speech::SpeechAudioLevelObserver::FromWebContents(web_contents_)) {
      speech_observer->RemoveObserver(this);
    }
  }
  template_url_service_observation_.Reset();
}

void SearchboxHandler::OnTemplateURLServiceChanged() {
  SendAvailableKeywordModels();
}

void SearchboxHandler::OnTemplateURLServiceShuttingDown() {
  template_url_service_observation_.Reset();
}

TemplateURLService* SearchboxHandler::GetTemplateURLService() const {
  if (client()) {
    return client()->GetTemplateURLService();
  }
  if (profile_) {
    return TemplateURLServiceFactory::GetForProfile(profile_);
  }
  return nullptr;
}

void SearchboxHandler::SendAvailableKeywordModels() {
  if (!page_) {
    return;
  }

  TemplateURLService* template_url_service = GetTemplateURLService();
  if (!template_url_service) {
    page_->SetAvailableKeywordModels({}, "");
    return;
  }

  std::string default_search_provider_keyword;
  if (const TemplateURL* dse =
          template_url_service->GetDefaultSearchProvider()) {
    default_search_provider_keyword = base::UTF16ToUTF8(dse->keyword());
  }

  std::vector<searchbox::mojom::InputKeywordModelPtr> models;
  const bool is_off_the_record = profile_ && profile_->IsOffTheRecord();

  for (TemplateURL* turl : template_url_service->GetTemplateURLs()) {
    if (!turl || turl->keyword().empty()) {
      continue;
    }

    // Must be eligible for keyword matching in omnibox autocomplete.
    if (!turl->CanBeUsedForKeywordMatching(is_off_the_record)) {
      continue;
    }

    // Must support replacement of search terms.
    if (!turl->SupportsReplacement(template_url_service->search_terms_data())) {
      continue;
    }

    // Only expose the winning engine for each keyword so shadowed entries
    // retained in `GetTemplateURLs()` cannot bypass eligibility checks or
    // diverge in `type` from `GetTemplateURLForKeyword()`. Because
    // `TemplateURLData::SetKeyword()` lowercases keywords and
    // `GetTemplateURLForKeyword()` returns one winner per keyword, this also
    // deduplicates `models`. Checked after the local predicates above to avoid
    // map lookups on ineligible engines.
    if (turl !=
        template_url_service->GetTemplateURLForKeyword(turl->keyword())) {
      continue;
    }

    const searchbox::mojom::KeywordType type =
        (turl->starter_pack_id() !=
             template_url_starter_pack_data::StarterPackId::kNone ||
         turl->featured_by_policy())
            ? searchbox::mojom::KeywordType::kInstant
            : searchbox::mojom::KeywordType::kChip;
    models.push_back(
        CreateInputKeywordModel(type, turl->keyword(), turl, client()));
  }

  page_->SetAvailableKeywordModels(std::move(models),
                                   default_search_provider_keyword);
}

void SearchboxHandler::OnKeywordSpaceTriggeringPrefChanged() {
  if (page_) {
    page_->SetKeywordSpaceTriggeringEnabled(profile_->GetPrefs()->GetBoolean(
        omnibox::kKeywordSpaceTriggeringEnabled));
  }
}

void SearchboxHandler::AddFileContextFromBrowser(
    base::UnguessableToken token,
    searchbox::mojom::SelectedFileInfoPtr file_info) {
  page_->AddFileContext(token, std::move(file_info));
}

void SearchboxHandler::OnContextualInputStatusChanged(
    base::UnguessableToken token,
    contextual_search::ContextUploadStatus status,
    std::optional<contextual_search::ContextUploadErrorType> error_type) {
  page_->OnContextualInputStatusChanged(token, status, error_type);
}

void SearchboxHandler::OnScreenshotMenuClosed() {
  page_->OnScreenshotMenuClosed();
}

void SearchboxHandler::OnFocusChanged(bool focused) {
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    metrics_tracker_.FocusChanged(focused);
  } else {
    if (focused) {
      edit_model()->OnSetFocus(false);
    } else {
      edit_model()->OnWillKillFocus();
      edit_model()->OnKillFocus();
    }
  }
}

void SearchboxHandler::QueryAutocomplete(
    int32_t query_id,
    std::optional<int32_t> tab_id,
    const std::u16string& input,
    bool prevent_inline_autocomplete,
    uint32_t cursor_position,
    omnibox::SuggestInventory suggest_inventory,
    bool is_on_focus,
    const std::string& keyword,
    searchbox::mojom::InputMethod input_method) {
  TRACE_EVENT2("omnibox", "SearchboxHandler::QueryAutocomplete", "is_on_focus",
               is_on_focus, "query_id", query_id);
  DCHECK(!tab_id.has_value())
      << "QueryAutocomplete with tab_id is only supported for the full WebUI "
         "Omnibox.";

  current_query_id_ = query_id;

  std::u16string input_with_keyword = input;
  bool is_keyword_selected = false;
  const TemplateURL* template_url = nullptr;
  if (!keyword.empty()) {
    TemplateURLService* service = GetTemplateURLService();
    if (service) {
      const std::u16string keyword16 = base::UTF8ToUTF16(keyword);
      template_url = service->GetTemplateURLForKeyword(keyword16);
      if (template_url) {
        is_keyword_selected = true;
        input_with_keyword = keyword16 + u" " + input;
        cursor_position += keyword16.length() + 1;
      }
    }
  }

  // This shouldn't happen, but, e.g., users may do unintended actions in the
  // developer console and crashing with a `CHECK()` doesn't seem warranted.
  cursor_position = std::min(
      cursor_position, static_cast<uint32_t>(input_with_keyword.length()));

  // Early exit if a query is already in progress for on focus inputs.
  if (!autocomplete_controller()->done() && is_on_focus) {
    return;
  }

  if (!base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    if (!is_on_focus) {
      // For non-ZPS input, this will SetInputInProgress and consequently mark
      // the input timer so that Omnibox.TypingDuration will be logged
      // correctly.
      edit_model()->SetUserText(input);
    }
    // There are various `CHECK()`s and assumptions in the `OmniboxEditModel`
    // that verify the keyword state is set. Even though we're relying on
    // searchbox webUI code to manage its keyword state, we need to propagate to
    // `OmniboxEditModel`'s too to avoid crashes and bugs. This won't be
    // necessary as we kill the `OmniboxEditModel`.
    if (is_keyword_selected && template_url) {
      edit_model()->SetKeywordInfo(
          KeywordState::kKeyword, template_url->keyword(),
          AutocompleteMatch::GetKeywordPlaceholder(template_url),
          metrics::OmniboxEventProto::SPACE_AT_END);
    } else {
      edit_model()->SetKeywordInfo(KeywordState::kNone, u"", u"",
                                   metrics::OmniboxEventProto::INVALID);
    }
  } else if (!is_on_focus &&
             metrics_tracker_.time_user_first_modified_omnibox().is_null()) {
    metrics_tracker_.set_time_user_first_modified_omnibox(
        base::TimeTicks::Now());
  }

  // RealboxOmniboxClient::GetPageClassification() ignores the arguments.
  const auto page_classification =
      client()->GetPageClassification(/*is_prefetch=*/false);
  AutocompleteInput autocomplete_input(
      input_with_keyword, cursor_position, page_classification,
      ChromeAutocompleteSchemeClassifier(profile_));
  autocomplete_input.set_current_url(client()->GetURL());
  autocomplete_input.set_current_title(client()->GetTitle());
  autocomplete_input.set_focus_type(
      is_on_focus ? metrics::OmniboxFocusType::INTERACTION_FOCUS
                  : metrics::OmniboxFocusType::INTERACTION_DEFAULT);
  autocomplete_input.set_prevent_inline_autocomplete(
      prevent_inline_autocomplete);
  // Outside keyword mode this must stay false, so that e.g. pasted
  // "<keyword> <query>" text doesn't produce a default keyword match. Views
  // also sets it for one autocomplete pass after a space is typed in the middle
  // of "<keyword><query>", to enter keyword mode via the result. The WebUI
  // detects that case in `keyword_mode_manager.ts` and queries with the keyword
  // instead, so `is_keyword_selected` is already true here.
  autocomplete_input.set_allow_exact_keyword_match(is_keyword_selected);
  autocomplete_input.set_in_keyword_mode(is_keyword_selected);
  // Set the lens overlay suggest inputs, if available.
  if (std::optional<lens::proto::LensOverlaySuggestInputs> suggest_inputs =
          client()->GetLensOverlaySuggestInputs()) {
    // Don't set lens params if in "Create Image" with an image present or in
    // "Canvas" mode. This prevents the contextual client from being used in
    // this tool mode.
    autocomplete_input.set_lens_overlay_suggest_inputs(*suggest_inputs);
  }
  if (client()->GetContextualInputData().has_value()) {
    auto context_data = client()->GetContextualInputData().value();
    if (context_data.page_title.has_value() &&
        context_data.page_url.has_value()) {
      autocomplete_input.set_context_tab_title(
          base::UTF8ToUTF16(context_data.page_title.value()));
      autocomplete_input.set_context_tab_url(context_data.page_url.value());
    }
  }

  autocomplete_input.set_input_state(GetInputState());
  autocomplete_input.set_previous_query(GetPreviousQuery());
  autocomplete_input.set_suggest_inventory(suggest_inventory);
  // TODO(crbug.com/543112749): Support other input methods for Smart Compose.
  autocomplete_input.set_input_method(
      static_cast<omnibox::metrics::ChromeSearchboxStats::InputMethod>(
          input_method));
  autocomplete_input.set_has_previous_submitted_thread_context(
      client()->HasPreviousSubmittedThreadContext());
  autocomplete_input.set_has_auto_suggested_tab(
      client()->HasAutoSuggestedTab());

  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    autocomplete_controller()->Start(autocomplete_input);
  } else {
    edit_model()->SetAutocompleteInput(autocomplete_input);
    omnibox_controller()->StartAutocomplete(autocomplete_input);
  }
}

void SearchboxHandler::StopAutocomplete(bool clear_result) {
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    autocomplete_controller()->Stop(clear_result
                                        ? AutocompleteStopReason::kClobbered
                                        : AutocompleteStopReason::kInteraction);
  } else {
    omnibox_controller()->StopAutocomplete(clear_result);
  }
}

void SearchboxHandler::OpenMatch(
    OmniboxPopupSelection selection,
    AutocompleteMatch match,
    ui::mojom::WindowOpenDisposition disposition,
    base::TimeTicks match_selection_timestamp,
    const searchbox::AutocompleteSnapshot& snapshot) {
#if BUILDFLAG(ENABLE_EXTENSIONS)
  const bool is_executing_action =
      (selection.state == OmniboxPopupSelection::LineState::kNormal &&
       match.takeover_action) ||
      selection.IsAction();
  if (!is_executing_action &&
      base::FeatureList::IsEnabled(
          extensions_features::kSearchEngineExplicitChoiceDialog) &&
      AutocompleteMatch::IsSearchType(match.type) &&
      match.destination_url.is_valid() &&
      client()->ShowConfirmationDialogIfDefaultSearchExtensionControlled(
          match,
          base::BindOnce(&SearchboxHandler::OnDefaultSearchExtensionDialogDone,
                         weak_ptr_factory_.GetWeakPtr(), selection, match,
                         disposition, match_selection_timestamp))) {
    return;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

  metrics_tracker_.set_match_selection_timestamp(match_selection_timestamp);
  metrics_tracker_.set_focus_resulted_in_navigation(true);
  searchbox::OpenMatch(autocomplete_controller(), client(), snapshot, selection,
                       match, disposition, metrics_tracker_,
                       metrics::OmniboxEventProto::INVALID, u"");
}

void SearchboxHandler::OpenAutocompleteMatch(
    uint32_t result_sequence_id,
    uint8_t line,
    const GURL& url,
    bool are_matches_showing,
    uint8_t mouse_button,
    searchbox::mojom::ActionModifiersPtr modifiers,
    bool via_keyboard) {
  TRACE_EVENT("omnibox", "SearchboxHandler::OpenAutocompleteMatch", "line",
              line);
  const base::TimeTicks timestamp = base::TimeTicks::Now();
  const ui::mojom::WindowOpenDisposition disposition =
      ComputeWindowOpenDisposition(mouse_button, modifiers->alt_key,
                                   modifiers->ctrl_key, modifiers->meta_key,
                                   modifiers->shift_key, via_keyboard);

  if (line == static_cast<uint8_t>(OmniboxPopupSelection::kNoMatch)) {
    const OmniboxPopupSelection selection(OmniboxPopupSelection::kNoMatch);
    // TODO(crbug.com/545723506): Use match from AutocompleteResult.
    if (base::FeatureList::IsEnabled(
            omnibox::kWebUISearchboxWithoutModelController)) {
      AutocompleteMatch verbatim_match;
      searchbox::ClassifyString(
          client(), autocomplete_controller()->input().text(),
          /*in_keyword_mode=*/false,
          /*allow_exact_keyword_match=*/true, &verbatim_match);
      // The verbatim match is classified from the live input rather than
      // taken from a published result, so snapshot the live state.
      OpenMatch(selection, verbatim_match, disposition, timestamp,
                searchbox::MakeAutocompleteSnapshot(autocomplete_controller()));
    } else {
      edit_model()->OpenSelection(selection, timestamp, disposition,
                                  via_keyboard);
    }
    return;
  }

  const MatchActivationStatus status =
      GetMatchActivationStatus(result_sequence_id, line, url);
  base::UmaHistogramEnumeration(kMatchActivationStatusHistogram, status);

  const AutocompleteResult& ac_result = autocomplete_controller()->result();
  if (status == MatchActivationStatus::kSnapshotMatch &&
      ac_result.sequence_id() > result_sequence_id) {
    base::UmaHistogramExactLinear(kSnapshotMatchSequenceDistanceHistogram,
                                  ac_result.sequence_id() - result_sequence_id,
                                  50);
  }

  const AutocompleteMatch* match = nullptr;
  // Non-null only when the match was activated from a stale result; the
  // `edit_model()` path below distinguishes this from the live result case.
  // Retained by ref-count so mutations to `autocomplete_result_snapshots_`
  // (e.g. from `OnResultChanged()` during `OpenSelection()` or `OpenMatch()`)
  // cannot invalidate or destroy the snapshot while it is in use, without
  // copying it.
  AutocompleteSnapshotRef snapshot;
  switch (status) {
    case MatchActivationStatus::kLiveResultMatch:
      match = &ac_result.match_at(line);
      break;
    case MatchActivationStatus::kSnapshotMatch: {
      auto it = autocomplete_result_snapshots_.find(result_sequence_id);
      CHECK(it != autocomplete_result_snapshots_.end());
      snapshot = it->second;
      match = &snapshot->data.result.match_at(line);
      break;
    }
    case MatchActivationStatus::kSnapshotNotFoundOrEvicted:
    case MatchActivationStatus::kUrlMismatch:
    case MatchActivationStatus::kIndexOutOfBounds:
      return;
  }
  const OmniboxPopupSelection selection(line);
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    // Open the match against the input and result it was activated from.
    if (snapshot) {
      OpenMatch(selection, *match, disposition, timestamp, snapshot->data);
    } else {
      OpenMatch(selection, *match, disposition, timestamp,
                searchbox::MakeAutocompleteSnapshot(autocomplete_controller()));
    }
  } else {
    edit_model()->OpenSelection(selection, timestamp, disposition, via_keyboard,
                                snapshot ? &snapshot->data : nullptr);
  }
}

OmniboxPopupSelection ConvertSelection(
    searchbox::mojom::OmniboxPopupSelectionPtr selection) {
  std::optional<OmniboxPopupSelection::LineState> state;
  switch (selection->state) {
    case searchbox::mojom::SelectionLineState::kNormal: {
      state = OmniboxPopupSelection::LineState::kNormal;
      break;
    }
    case searchbox::mojom::SelectionLineState::kKeywordMode: {
      state = OmniboxPopupSelection::LineState::kKeywordMode;
      break;
    }
    case searchbox::mojom::SelectionLineState::kFocusedButtonAction: {
      state = OmniboxPopupSelection::LineState::kFocusedButtonAction;
      break;
    }
    case searchbox::mojom::SelectionLineState::kFocusedButtonRemoveSuggestion: {
      state = OmniboxPopupSelection::LineState::kFocusedButtonRemoveSuggestion;
      break;
    }
    case searchbox::mojom::SelectionLineState::kFocusedButtonAim: {
      state = OmniboxPopupSelection::LineState::kFocusedButtonAim;
      break;
    }
    case searchbox::mojom::SelectionLineState::kFocusedButtonContextEntrypoint:
    case searchbox::mojom::SelectionLineState::kFocusedButtonVoiceSearch:
    case searchbox::mojom::SelectionLineState::kFocusedButtonLensSearch:
    case searchbox::mojom::SelectionLineState::kFocusedButtonContextualChip:
    case searchbox::mojom::SelectionLineState::kFocusedButtonProfile: {
      // Buttons that only WebUI handles. Renderers don't send these; see
      // `selectionIsNativelySupported()`.
      NOTREACHED();
    }
    case searchbox::mojom::SelectionLineState::kCtrlEnter: {
      state = OmniboxPopupSelection::LineState::kCtrlEnter;
      break;
    }
  }
  CHECK(state.has_value());
  // Special case line for mojom equivalent of kNoMatch; it is represented
  // as uint8_t so direct conversion would become a positive out of bounds
  // index.
  return OmniboxPopupSelection(
      selection->line == static_cast<uint8_t>(OmniboxPopupSelection::kNoMatch)
          ? OmniboxPopupSelection::kNoMatch
          : selection->line,
      state.value(), selection->action_index);
}

void SearchboxHandler::SetPopupSelection(
    searchbox::mojom::OmniboxPopupSelectionPtr selection) {
  if (!base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    OmniboxPopupSelection popup_selection =
        ConvertSelection(std::move(selection));
    const AutocompleteResult& result = autocomplete_controller()->result();
    if (popup_selection.IsNonMatchSelection() ||
        popup_selection.IsControlPresentOnMatch(result)) {
      edit_model()->SetPopupSelection(popup_selection, false, false, false);
    } else if (!result.empty() &&
               popup_selection.line == OmniboxPopupSelection::kNoMatch &&
               popup_selection.state ==
                   OmniboxPopupSelection::LineState::kNormal) {
      // The WebUI moved its selection off the matches (e.g. to the "+" button)
      // and shows only the typed text, so drop the temporary text and inline
      // autocompletion too, or blurring would keep them as the draft. Empty
      // results also reset the WebUI's selection but keep the inline
      // autocompletion, hence `!result.empty()`.
      edit_model()->ClearPopupSelection();
    }
  }
}

void SearchboxHandler::OpenPopupSelection(
    uint32_t result_sequence_id,
    searchbox::mojom::OmniboxPopupSelectionPtr selection,
    searchbox::mojom::ActionModifiersPtr modifiers) {
  // All current call paths are keyboard events (Enter on a keyword chip); mouse
  // clicks use `OpenAutocompleteMatch()`, `ExecuteAction()`, or
  // `ActivateKeyword()`.
  OpenPopupSelectionWithDisposition(
      result_sequence_id, std::move(selection),
      ComputeWindowOpenDisposition(/*mouse_button=*/0, modifiers->alt_key,
                                   modifiers->ctrl_key, modifiers->meta_key,
                                   modifiers->shift_key,
                                   /*via_keyboard=*/true));
}

void SearchboxHandler::OpenPopupSelectionWithDisposition(
    uint32_t result_sequence_id,
    searchbox::mojom::OmniboxPopupSelectionPtr selection,
    ui::mojom::WindowOpenDisposition disposition) {
  const OmniboxPopupSelection popup_selection =
      ConvertSelection(std::move(selection));
  const bool sequence_id_matched =
      result_sequence_id == autocomplete_controller()->result().sequence_id();
  // Verbatim Ctrl+Enter (on kNoMatch) navigates using the raw typed input
  // text rather than an AutocompleteResult match item, so it is exempted from
  // being dropped on result sequence ID mismatches.
  const bool is_verbatim_ctrl_enter =
      popup_selection.state == OmniboxPopupSelection::LineState::kCtrlEnter &&
      popup_selection.line == OmniboxPopupSelection::kNoMatch;

  if (!base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    // OmniboxEditModel does not have a persistent `kCtrlEnter` state, so for
    // Ctrl+Enter selections verify that the selected line matches.
    const bool selection_matched =
        popup_selection == edit_model()->GetPopupSelection() ||
        popup_selection.IsNonMatchSelection() ||
        (popup_selection.state ==
             OmniboxPopupSelection::LineState::kCtrlEnter &&
         popup_selection.line == edit_model()->GetPopupSelection().line);
    base::UmaHistogramBoolean("Omnibox.WebUI.SelectionMatched",
                              selection_matched);
    base::UmaHistogramBoolean(
        "Omnibox.WebUI.AutocompleteResultSequenceIdMatched",
        sequence_id_matched);

    if ((!selection_matched || !sequence_id_matched) &&
        !is_verbatim_ctrl_enter &&
        base::FeatureList::IsEnabled(kDropMismatchedSelections)) {
      return;
    }

    // All current call paths are keyboard events (Ctrl+Enter, Enter in the
    // Omnibox view, or `OpenPopupSelection()` above).
    edit_model()->OpenSelection(popup_selection, base::TimeTicks::Now(),
                                disposition, /*via_keyboard=*/true);
    return;
  }

  base::UmaHistogramBoolean("Omnibox.WebUI.AutocompleteResultSequenceIdMatched",
                            sequence_id_matched);

  if (!sequence_id_matched && !is_verbatim_ctrl_enter &&
      base::FeatureList::IsEnabled(kDropMismatchedSelections)) {
    return;
  }

  // For Ctrl+Enter selections, the match is generated here rather than taken
  // from the result, and the selection may have no corresponding match at all,
  // e.g. for verbatim input, so this is handled before the range check below.
  if (popup_selection.state == OmniboxPopupSelection::LineState::kCtrlEnter &&
      autocomplete_controller()->history_url_provider()) {
    const AutocompleteInput& input = autocomplete_controller()->input();
    const AutocompleteResult& result = autocomplete_controller()->result();
    // TODO(crbug.com/545723506): Use match from AutocompleteResult.
    // There is no edit model on this path, and `input()` is never cleared, so
    // this can be stale after a revert.
    std::u16string text_for_tld = input.text();
    const AutocompleteMatch* selected_match = nullptr;
    if (popup_selection.line > 0 && popup_selection.line < result.size()) {
      selected_match = &result.match_at(popup_selection.line);
      text_for_tld = selected_match->fill_into_edit;
    }
    AutocompleteMatch url_match =
        searchbox::GenerateDotComMatch(client(), autocomplete_controller(),
                                       input, text_for_tld, selected_match);
    if (url_match.destination_url.is_valid()) {
      // `url_match` isn't in the result, so pass `kNoMatch` to log it as the
      // only match, instead of logging the line that `popup_selection` is on.
      OpenMatch(OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch),
                url_match, disposition, base::TimeTicks::Now(),
                searchbox::MakeAutocompleteSnapshot(autocomplete_controller()));
      return;
    }
  }

  if (popup_selection.line >= autocomplete_controller()->result().size()) {
    return;
  }

  const AutocompleteMatch& match =
      autocomplete_controller()->result().match_at(popup_selection.line);

  if (popup_selection.state ==
      OmniboxPopupSelection::LineState::kFocusedButtonAction) {
    if (popup_selection.action_index < match.actions.size()) {
      auto* action = match.actions[popup_selection.action_index].get();
      if (action) {
        client()->ExecuteAction(
            action, disposition, base::TimeTicks::Now(),
            *(autocomplete_controller()->autocomplete_provider_client()));
      }
    }
  } else {
    OpenMatch(popup_selection, match, disposition, base::TimeTicks::Now(),
              searchbox::MakeAutocompleteSnapshot(autocomplete_controller()));
  }
}

void SearchboxHandler::OnNavigationLikely(
    uint8_t line,
    const GURL& url,
    omnibox::mojom::NavigationPredictor navigation_predictor) {
  const AutocompleteMatch* match = GetMatchWithUrl(line, url);
  if (!match) {
    // This can happen due to asynchronous updates changing the result while
    // the web UI is referencing a stale match.
    return;
  }

  if (auto* search_prefetch_service =
          SearchPrefetchServiceFactory::GetForProfile(profile_)) {
    search_prefetch_service->OnNavigationLikely(
        line, *match, navigation_predictor,
        /*initiator_web_contents=*/web_contents_.get(),
        /*target_web_contents=*/nullptr);
  }

  if (SearchPreloadService* search_preload_service =
          SearchPreloadServiceFactory::GetForProfile(profile_)) {
    search_preload_service->OnNavigationLikely(
        line, *match, navigation_predictor,
        /*initiator_web_contents=*/web_contents_.get(),
        /*target_web_contents=*/nullptr);
  }
}

void SearchboxHandler::DeleteAutocompleteMatch(uint8_t line, const GURL& url) {
  const AutocompleteMatch* match = GetMatchWithUrl(line, url);
  if (!match || !match->SupportsDeletion()) {
    // This can happen due to asynchronous updates changing the result while
    // the web UI is referencing a stale match.
    return;
  }
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    autocomplete_controller()->Stop(AutocompleteStopReason::kInteraction);
  } else {
    omnibox_controller()->StopAutocomplete(/*clear_result=*/false);
  }
  autocomplete_controller()->DeleteMatch(*match);
}

void SearchboxHandler::ActivateKeyword(
    uint8_t line,
    const GURL& url,
    base::TimeTicks match_selection_timestamp,
    searchbox::mojom::KeywordActivationMethod activation_method) {
  // TODO(b/449785444): Allow embedders other than the Omnibox to activate
  // keyword mode.
  NOTREACHED();
}

void SearchboxHandler::ExecuteAction(uint8_t line,
                                     uint8_t action_index,
                                     const GURL& url,
                                     base::TimeTicks match_selection_timestamp,
                                     uint8_t mouse_button,
                                     bool alt_key,
                                     bool ctrl_key,
                                     bool meta_key,
                                     bool shift_key) {
  const AutocompleteMatch* match = GetMatchWithUrl(line, url);
  if (!match) {
    // This can happen due to asynchronous updates changing the result while
    // the web UI is referencing a stale match.
    return;
  }
  if (action_index >= match->actions.size()) {
    return;
  }
  const ui::mojom::WindowOpenDisposition disposition = ui::DispositionFromClick(
      /*middle_button=*/mouse_button == 1, alt_key, ctrl_key, meta_key,
      shift_key);
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    auto* action = match->actions[action_index].get();
    if (action) {
      client()->ExecuteAction(
          action, disposition, match_selection_timestamp,
          *(autocomplete_controller()->autocomplete_provider_client()));
    }
  } else {
    edit_model()->OpenSelection(
        OmniboxPopupSelection(
            line, OmniboxPopupSelection::LineState::kFocusedButtonAction,
            action_index),
        match_selection_timestamp, disposition);
  }
}

void SearchboxHandler::GetCyclingPlaceholderConfig(
    GetCyclingPlaceholderConfigCallback callback) {
  std::vector<std::u16string> placeholders;

  AimEligibilityService* service =
      AimEligibilityServiceFactory::GetForProfile(profile_);

  // Non-AI-gated: always first per UX spec.
  placeholders.emplace_back(l10n_util::GetStringUTF16(
      IDS_NTP_SEARCH_BOX_DYNAMIC_PLACEHOLDER_ASK_GOOGLE));

  // Evergreen placeholders, gated on AI Mode eligibility only.
  if (service && service->IsAimEligible()) {
    placeholders.emplace_back(l10n_util::GetStringUTF16(
        IDS_NTP_SEARCH_BOX_DYNAMIC_PLACEHOLDER_RESEARCH_TOPIC));
    placeholders.emplace_back(l10n_util::GetStringUTF16(
        IDS_NTP_SEARCH_BOX_DYNAMIC_PLACEHOLDER_LEARN_SKILL));
    placeholders.emplace_back(l10n_util::GetStringUTF16(
        IDS_NTP_SEARCH_BOX_DYNAMIC_PLACEHOLDER_GET_ADVICE));
  }

  // Cycling requires at least 2 texts. If the user is not eligible, clear
  // the placeholders to disable cycling and fall back to the static
  // placeholder text.
  if (placeholders.size() <= 1) {
    placeholders.clear();
  }

  const auto placeholder_config = ntp_composebox::FeatureConfig::Get()
                                      .config.composebox()
                                      .placeholder_config();
  searchbox::mojom::PlaceholderConfigPtr config =
      searchbox::mojom::PlaceholderConfig::New();
  config->texts = std::move(placeholders);
  config->change_text_animation_interval = base::Milliseconds(
      placeholder_config.change_text_animation_interval_ms());
  config->fade_text_animation_duration =
      base::Milliseconds(placeholder_config.fade_text_animation_duration_ms());
  std::move(callback).Run(std::move(config));
}

void SearchboxHandler::GetRecentTabs(GetRecentTabsCallback callback) {
  std::move(callback).Run({});
}

void SearchboxHandler::WaitForTabFaviconLoad(
    int32_t tab_id,
    WaitForTabFaviconLoadCallback callback) {
  std::move(callback).Run(std::nullopt);
}

void SearchboxHandler::GetInputState(GetInputStateCallback callback) {
  std::move(callback).Run(GetInputState());
}

void SearchboxHandler::OnResultChanged(AutocompleteController* controller,
                                       bool default_match_changed) {
  TemplateURLService* template_url_service = GetTemplateURLService();

  std::u16string input_text = controller->input().text();
  if (controller->input().in_keyword_mode() && template_url_service) {
    std::u16string keyword;
    std::u16string query;
    if (AutocompleteInput::ExtractKeywordFromInput(
            controller->input(), template_url_service, &keyword, &query)) {
      input_text = query;
    }
  }

  const auto& result = autocomplete_controller()->result();
  autocomplete_result_snapshots_[result.sequence_id()] = base::MakeRefCounted<
      base::RefCountedData<searchbox::AutocompleteSnapshot>>(
      std::in_place, autocomplete_controller()->input(),
      result.CopyForSnapshot());

  const size_t max_snapshots = static_cast<size_t>(
      std::max(0, omnibox::kWebUIOmniboxFullPopupSnapshotCacheSize.Get()));
  while (autocomplete_result_snapshots_.size() > max_snapshots) {
    autocomplete_result_snapshots_.erase(
        autocomplete_result_snapshots_.begin());
  }

  page_->AutocompleteResultChanged(CreateAutocompleteResult(
      current_query_id_, input_text, autocomplete_controller()->result(),
      BookmarkModelFactory::GetForBrowserContext(profile_),
      profile_->GetPrefs(), template_url_service));

  // If the AutocompleteController is owned by the handler, notify the prerender
  // here to start preloading if the results are ready.
  bool should_preload = false;
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    should_preload = !!client_;
  } else {
    should_preload = !!owned_controller_;
  }

  if (should_preload) {
    if (autocomplete_controller()->done()) {
      if (auto* dictionary_preload_service =
              AutocompleteDictionaryPreloadServiceFactory::GetForProfile(
                  profile_)) {
        dictionary_preload_service->MaybePreload(
            autocomplete_controller()->result());
      }
      if (SearchPrefetchService* search_prefetch_service =
              SearchPrefetchServiceFactory::GetForProfile(profile_)) {
        search_prefetch_service->OnResultChanged(
            /*initiator_web_contents=*/web_contents_.get(),
            /*target_web_contents=*/nullptr,
            autocomplete_controller()->result());
      }

      if (SearchPreloadService* search_preload_service =
              SearchPreloadServiceFactory::GetForProfile(profile_)) {
        search_preload_service->OnAutocompleteResultChanged(
            /*initiator_web_contents=*/web_contents_.get(),
            /*target_web_contents=*/nullptr,
            autocomplete_controller()->result());
      }
    }
  }
}

void SearchboxHandler::OnControllerDestroying(
    AutocompleteController* controller) {
  if (autocomplete_controller_observation_.IsObservingSource(controller)) {
    autocomplete_controller_observation_.Reset();
    // Snapshots store AutocompleteMatch::provider raw_ptrs owned by the
    // controller; clear them before the controller destroys its providers.
    autocomplete_result_snapshots_.clear();
  }
}

void SearchboxHandler::OnPermissionPromptChanged(bool is_showing,
                                                 const gfx::Size& prompt_size) {
  gfx::Size size_with_buffer;
  if (is_showing) {
    const int width = prompt_size.width();
    const int height = prompt_size.height();
    // Ensure buffer is not added if height or width is 0.
    size_with_buffer.SetSize(width > 0 ? width + kPromptWidthBuffer : 0,
                             height > 0 ? height + kPromptHeightBuffer : 0);
  }

  if (page_) {
    page_->OnPermissionPromptChanged(is_showing, size_with_buffer);
  }

  if (omnibox_delegate_) {
    omnibox_delegate_->OnEmbeddedPermissionDialogChanged(is_showing,
                                                         size_with_buffer);
  }
}

void SearchboxHandler::OnSpeechAudioLevelChanged(float level) {
  if (page_) {
    page_->OnSpeechAudioLevelChanged(level);
  }
}

const AutocompleteMatch* SearchboxHandler::GetMatchWithUrl(
    uint32_t result_sequence_id,
    size_t index,
    const GURL& url) const {
  // If the user is attempting to activate a match from an up-to-date
  // autocomplete result (`result_sequence_id` match), then fetch the match
  // directly from the live autocomplete result.
  if (autocomplete_controller()->result().sequence_id() == result_sequence_id &&
      index < autocomplete_controller()->result().size()) {
    const AutocompleteMatch& match =
        autocomplete_controller()->result().match_at(index);
    if (match.destination_url == url) {
      return &match;
    }
  }

  // Otherwise, if the user is attempting to activate a match from a stale
  // autocomplete result (`result_sequence_id` mismatch), then fetch the match
  // from the stored set of autocomplete result snapshots to work around
  // potential autocomplete result desynchronization between the renderer and
  // browser processes (e.g. WebUI holds a stale result at the time of match
  // activation, while the autocomplete controller is holding a more up-to-date
  // result).
  if (auto it = autocomplete_result_snapshots_.find(result_sequence_id);
      it != autocomplete_result_snapshots_.end()) {
    const auto& snapshot = it->second->data;
    if (index < snapshot.result.size()) {
      const AutocompleteMatch& match = snapshot.result.match_at(index);
      if (match.destination_url == url) {
        return &match;
      }
    }
  }

  return nullptr;
}

const AutocompleteMatch* SearchboxHandler::GetMatchWithUrl(
    size_t index,
    const GURL& url) const {
  return GetMatchWithUrl(autocomplete_controller()->result().sequence_id(),
                         index, url);
}

SearchboxHandler::MatchActivationStatus
SearchboxHandler::GetMatchActivationStatus(uint32_t result_sequence_id,
                                           size_t line,
                                           const GURL& url) const {
  const AutocompleteResult& ac_result = autocomplete_controller()->result();
  if (result_sequence_id == ac_result.sequence_id()) {
    if (line >= ac_result.size()) {
      return MatchActivationStatus::kIndexOutOfBounds;
    }
    if (ac_result.match_at(line).destination_url != url) {
      return MatchActivationStatus::kUrlMismatch;
    }
    return MatchActivationStatus::kLiveResultMatch;
  }

  auto it = autocomplete_result_snapshots_.find(result_sequence_id);
  if (it == autocomplete_result_snapshots_.end()) {
    return MatchActivationStatus::kSnapshotNotFoundOrEvicted;
  }
  const AutocompleteResult& snapshot_result = it->second->data.result;
  if (line >= snapshot_result.size()) {
    return MatchActivationStatus::kIndexOutOfBounds;
  }
  if (snapshot_result.match_at(line).destination_url != url) {
    return MatchActivationStatus::kUrlMismatch;
  }
  return MatchActivationStatus::kSnapshotMatch;
}

const AutocompleteInput* SearchboxHandler::GetInput(
    uint32_t result_sequence_id) const {
  if (autocomplete_controller()->result().sequence_id() == result_sequence_id) {
    return &autocomplete_controller()->input();
  }
  if (const auto* snapshot = GetSnapshot(result_sequence_id)) {
    return &snapshot->input;
  }
  return nullptr;
}

const searchbox::AutocompleteSnapshot* SearchboxHandler::GetSnapshot(
    uint32_t result_sequence_id) const {
  if (auto it = autocomplete_result_snapshots_.find(result_sequence_id);
      it != autocomplete_result_snapshots_.end()) {
    return &it->second->data;
  }
  return nullptr;
}

omnibox::InputState SearchboxHandler::GetInputState() const {
  return omnibox::InputState();
}

std::string SearchboxHandler::GetPreviousQuery() {
  return std::string();
}

void SearchboxHandler::GetDriveDisclaimerStatus(
    GetDriveDisclaimerStatusCallback callback) {
  std::move(callback).Run(searchbox::mojom::DriveDisclaimerStatus::kRestricted);
}

void SearchboxHandler::OnDriveDisclaimerAccepted() {}

void SearchboxHandler::OnDriveUploadClicked(
    OnDriveUploadClickedCallback callback) {
  std::move(callback).Run(searchbox::mojom::DriveUploadResponse::New());
}

OmniboxController* SearchboxHandler::omnibox_controller() const {
  return controller_;
}

OmniboxClient* SearchboxHandler::client() const {
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController) &&
      client_) {
    return client_.get();
  }
  return controller_ ? controller_->client() : nullptr;
}

AutocompleteController* SearchboxHandler::autocomplete_controller() const {
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController) &&
      autocomplete_controller_) {
    return autocomplete_controller_.get();
  }
  return controller_ ? controller_->autocomplete_controller() : nullptr;
}

OmniboxEditModel* SearchboxHandler::edit_model() const {
  return controller_ ? controller_->edit_model() : nullptr;
}

void SearchboxHandler::SetAutocompleteControllerForTesting(
    std::unique_ptr<AutocompleteController> controller) {
  if (base::FeatureList::IsEnabled(
          omnibox::kWebUISearchboxWithoutModelController)) {
    autocomplete_controller_ = std::move(controller);
  } else if (controller_) {
    controller_->SetAutocompleteControllerForTesting(std::move(controller));
  }
}

void SearchboxHandler::GetPageClassification(
    GetPageClassificationCallback callback) {
  metrics::OmniboxEventProto::PageClassification classification_enum =
      client()->GetPageClassification(/*is_prefetch=*/false);
  std::move(callback).Run(::metrics::OmniboxEventProto::PageClassification_Name(
      classification_enum));
}

void SearchboxHandler::OnDefaultSearchExtensionDialogDone(
    OmniboxPopupSelection selection,
    AutocompleteMatch match,
    ui::mojom::WindowOpenDisposition disposition,
    base::TimeTicks match_selection_timestamp,
    OmniboxClient::ExtensionControlledDialogResult dialog_result) {
  if (dialog_result ==
      OmniboxClient::ExtensionControlledDialogResult::kAccept) {
    OpenMatch(selection, match, disposition, match_selection_timestamp,
              searchbox::MakeAutocompleteSnapshot(autocomplete_controller()));
  } else if (dialog_result ==
             OmniboxClient::ExtensionControlledDialogResult::kReject) {
    std::u16string input_text = autocomplete_controller()->input().text();
    AutocompleteMatch new_match;
    GURL new_alternate_nav_url;

    searchbox::ClassifyString(
        client(), input_text,
        autocomplete_controller()->input().in_keyword_mode(),
        /*allow_exact_keyword_match=*/true, &new_match, &new_alternate_nav_url);

    OpenMatch(selection, new_match, disposition, match_selection_timestamp,
              searchbox::MakeAutocompleteSnapshot(autocomplete_controller()));
    client()->FocusWebContents();
  }
}

#if !BUILDFLAG(IS_ANDROID)
void SearchboxHandler::SetSmartTabSharingActive(bool active) {}

void SearchboxHandler::GetSmartTabSharingActive(
    GetSmartTabSharingActiveCallback callback) {
  std::move(callback).Run(false);
}

void SearchboxHandler::ResetSmartTabSharing(
    ResetSmartTabSharingCallback callback) {
  std::move(callback).Run(false);
}
#endif

void SearchboxHandler::StartScreenshare(bool prefer_entire_screen,
                                        StartScreenshareCallback callback) {
  NOTREACHED();
}

void SearchboxHandler::CaptureRegionScreenshot(
    CaptureRegionScreenshotCallback callback) {
  NOTREACHED();
}

void SearchboxHandler::ShowHotkeyDropdown(const gfx::Rect& anchor_bounds,
                                          ShowHotkeyDropdownCallback callback) {
  NOTREACHED();
}

OmniboxController* SearchboxHandler::Delegate::GetOmniboxController() {
  return nullptr;
}
