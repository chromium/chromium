// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_ui.h"

#include <utility>

#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/i18n/rtl.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/window_chips.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_fre_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_ui_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/search/most_visited_metrics_logger.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/location_bar/omnibox_popup_file_selector.h"
#include "chrome/browser/ui/views/omnibox/omnibox_context_menu.h"
#include "chrome/browser/ui/views/user_education/browser_help_bubble.h"
#include "chrome/browser/ui/webui/cr_components/most_visited/most_visited_handler.h"
#include "chrome/browser/ui/webui/cr_components/most_visited/most_visited_pref_observer.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_screenshare_controller.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/plural_string_provider.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/browser/ui/webui/metrics_reporter/metrics_reporter_service.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/composebox_everywhere_handler.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/debug/omnibox_everywhere_debug_page_handler.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/mojom/omnibox_everywhere.mojom.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_file_selector.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_handler.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_hotkey_bubble_view.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_page_handler.h"
#include "chrome/browser/ui/webui/sanitized_image/sanitized_image_source.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/chrome_unscaled_resources.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/omnibox_everywhere_resources.h"
#include "chrome/grit/omnibox_everywhere_resources_map.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/strings/grit/components_strings.h"
#include "components/user_education/webui/help_bubble_handler.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/display/screen.h"
#include "ui/gfx/image/image.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_model_adapter.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#include "ui/webui/webui_util.h"
#include "url/gurl.h"

namespace {

bool IsScreenshotCommand(int command_id) {
  switch (command_id) {
    case OmniboxEverywhereUI::kScreenshotEntireScreen:
    case OmniboxEverywhereUI::kScreenshotWindow:
    case OmniboxEverywhereUI::kScreenshotRegion:
      return true;
    default:
      return false;
  }
}
// Minimum preferred width for the screenshot Views menu, matching UX specs
// and the previous dropdown implementation (320px).
constexpr int kScreenshotMenuWidth = 320;

OmniboxEverywhereUI::WindowChipResult ToWindowChipResult(
    omnibox_everywhere::WindowChips::AddChipError error) {
  using AddChipError = omnibox_everywhere::WindowChips::AddChipError;
  using WindowChipResult = OmniboxEverywhereUI::WindowChipResult;
  switch (error) {
    case AddChipError::kWindowClosed:
      return WindowChipResult::kWindowClosed;
    case AddChipError::kWindowNotVisible:
      return WindowChipResult::kWindowNotVisible;
    case AddChipError::kCaptureFailed:
      return WindowChipResult::kCaptureFailed;
  }
  NOTREACHED();
}

void RecordWindowChipResult(OmniboxEverywhereUI::WindowChipResult result) {
  base::UmaHistogramEnumeration("OmniboxEverywhere.WindowChips.Result", result);
}

void RecordWindowChipAttachDone(
    base::OnceCallback<void(bool)> callback,
    base::expected<base::UnguessableToken,
                   omnibox_everywhere::WindowChips::AddChipError> result) {
  if (result.has_value()) {
    RecordWindowChipResult(OmniboxEverywhereUI::WindowChipResult::kAttached);
  } else {
    RecordWindowChipResult(ToWindowChipResult(result.error()));
  }
  std::move(callback).Run(result.has_value());
}

class OmniboxEverywhereMostVisitedPrefObserver
    : public MostVisitedPrefObserver {
 public:
  OmniboxEverywhereMostVisitedPrefObserver(Profile* profile,
                                           MostVisitedHandler* handler)
      : MostVisitedPrefObserver(profile, handler) {
    if (profile_ && profile_->GetPrefs()) {
      pref_change_registrar_.Add(
          omnibox_everywhere::prefs::kOmniboxEverywhereShowShortcuts,
          base::BindRepeating(&OmniboxEverywhereMostVisitedPrefObserver::
                                  OnTilesVisibilityPrefChanged,
                              base::Unretained(this)));
    }
    OnTilesVisibilityPrefChanged();
  }

 protected:
  bool IsShortcutsVisible() const override {
    return omnibox_everywhere::prefs::IsOmniboxEverywhereShortcutsVisible(
        profile_);
  }

  void OnTileTypesChanged() override {
    MostVisitedPrefObserver::OnTileTypesChanged();
    OnTilesVisibilityPrefChanged();
  }
};

void AddMostVisitedSourceStrings(content::WebUIDataSource* source) {
  source->AddLocalizedStrings(MostVisitedHandler::GetWebUIDataSourceDict());

  source->AddBoolean("omniboxEverywhereMostVisitedEnabled",
                     omnibox::kOmniboxEverywhereMostVisitedParam.Get());
  source->AddBoolean(
      "omniboxEverywhereMostVisitedHideTitle",
      !omnibox::kOmniboxEverywhereMostVisitedShowTitleParam.Get());
  source->AddLocalizedString("close", IDS_ACCNAME_CLOSE);

  source->AddInteger("preconnectStartTimeThreshold", 0);
  source->AddInteger("prefetchStartTimeThreshold", 0);
  source->AddBoolean("prefetchTriggerEnabled", false);
  source->AddBoolean("prerenderOnPressEnabled", false);
  source->AddBoolean("mostVisitedHighDpiFaviconsEnabled", true);
}

}  // namespace

bool OmniboxEverywhereUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return omnibox::IsOmniboxEverywhereEnabled(profile);
}

bool OmniboxEverywhereUIConfig::ShouldCrashOnJavascriptErrorInDevelopmentBuild()
    const {
  return true;
}

OmniboxEverywhereUI::OmniboxEverywhereUI(content::WebUI* web_ui)
    : TopChromeWebUIController(web_ui,
                               /*enable_chrome_send=*/true,
                               /*enable_chrome_histograms=*/true),
      profile_(Profile::FromWebUI(web_ui)) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile_, chrome::kChromeUIOmniboxEverywhereHost);

  webui::SetupWebUIDataSource(source, kOmniboxEverywhereResources,
                              IDR_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_HTML);
  source->AddResourcePath("images/product-logo.svg", IDR_PRODUCT_LOGO_SVG);
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::MediaSrc,
      "media-src blob: data: 'self';");
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::TrustedTypes,
      base::StrCat(
          {webui::kDefaultTrustedTypesPolicies, " composebox-input;"}));
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::ImgSrc,
      "img-src 'self' chrome://resources chrome://theme chrome://favicon/ "
      "chrome://favicon2/ chrome://image/ data: blob:;");

  std::string profile_avatar_url =
      "chrome://theme/IDR_PROFILE_AVATAR_PLACEHOLDER_LARGE";
  if (g_browser_process && g_browser_process->profile_manager()) {
    ProfileAttributesEntry* entry =
        g_browser_process->profile_manager()
            ->GetProfileAttributesStorage()
            .GetProfileAttributesWithPath(profile_->GetPath());
    if (entry) {
      gfx::Image icon = profiles::GetSizedAvatarIcon(
          entry->GetAvatarIcon(kProfileAvatarSizePx), kProfileAvatarSizePx,
          kProfileAvatarSizePx);
      profile_avatar_url = webui::GetBitmapDataUrl(icon.AsBitmap());

      source->AddString("profileName", base::UTF16ToUTF8(entry->GetName()));
      source->AddString("profileEmail",
                        base::UTF16ToUTF8(entry->GetUserName()));
    } else {
      source->AddString("profileName", "");
      source->AddString("profileEmail", "");
    }
  }
  source->AddString("profileAvatarUrl", profile_avatar_url);
  source->AddBoolean("omniboxEverywhereProfilePickerEnabled",
                     omnibox::kOmniboxEverywhereProfilePickerParam.Get());
  source->AddBoolean("omniboxEverywhereUnboundedEnabled",
                     omnibox::IsOmniboxEverywhereUnboundedEnabled());
  bool is_enterprise_profile =
      enterprise_util::CanShowEnterpriseBadgingForAvatar(profile_);
  source->AddBoolean("isEnterpriseProfile", is_enterprise_profile);

  auto search_engine_info = OmniboxEverywhereHandler::GetSearchEngineInfo(
      TemplateURLServiceFactory::GetForProfile(profile_));
  source->AddBoolean("hasDefaultSearchEngine", !!search_engine_info);
  source->AddString(
      "searchEnginePlaceholderText",
      search_engine_info ? search_engine_info->placeholder_text : "");
  source->AddString("searchEngineIconPath",
                    search_engine_info ? search_engine_info->icon_path : "");
  source->AddString(
      "searchEngineDarkModeIconPath",
      search_engine_info ? search_engine_info->dark_mode_icon_path : "");
  static constexpr webui::LocalizedString kStrings[] = {
      {"loomniboxFreChangeShortcutIn", IDS_LOOMNIBOX_FRE_CHANGE_SHORTCUT_IN},
      {"loomniboxFreCloseButtonAria", IDS_LOOMNIBOX_FRE_CLOSE_BUTTON_ARIA},
      {"loomniboxFreLensPrimary", IDS_LOOMNIBOX_FRE_LENS_PRIMARY},
      {"loomniboxFreLensSecondary", IDS_LOOMNIBOX_FRE_LENS_SECONDARY},
      {"loomniboxFreReminderToSearch", IDS_LOOMNIBOX_FRE_REMINDER_TO_SEARCH},
      {"loomniboxFreSelectKeyboardShortcut",
       IDS_LOOMNIBOX_FRE_SELECT_KEYBOARD_SHORTCUT},
      {"loomniboxFreSelectShortcut", IDS_LOOMNIBOX_FRE_SELECT_SHORTCUT},
      {"loomniboxFreTitle", IDS_LOOMNIBOX_FRE_TITLE},
      {"loomniboxFreToSearchOrCustomize",
       IDS_LOOMNIBOX_FRE_TO_SEARCH_OR_CUSTOMIZE},
      {"loomniboxFreWhereToFindPrimary",
       IDS_LOOMNIBOX_FRE_WHERE_TO_FIND_PRIMARY},
      {"managedByYourOrganization", IDS_MANAGED},
      // Reuses the standard "More options" accessible label for the overflow
      // (three-dot) button.
      {"otherChromeProfilesLabel",
       IDS_OMNIBOX_EVERYWHERE_OTHER_CHROME_PROFILES},
      {"overflowMenuButtonLabel", IDS_FUSEBOX_MORE_OPTIONS},
      {"profileButtonLabel", IDS_OVERFLOW_MENU_ITEM_TEXT_PROFILE},
      {"profileManagedLabel", IDS_OMNIBOX_EVERYWHERE_PROFILE_MANAGED},
      {"profileTooltipHeader", IDS_OMNIBOX_EVERYWHERE_PROFILE_TOOLTIP},
      {"screenshotEntireScreenLabel", IDS_OMNIBOX_EVERYWHERE_ENTIRE_SCREEN},
      {"screenshotRegionLabel", IDS_OMNIBOX_EVERYWHERE_REGION},
      {"screenshotWindowLabel", IDS_OMNIBOX_EVERYWHERE_WINDOW},
      {"searchBoxHintAskOrType", IDS_NTP_SEARCH_BOX_PLACEHOLDER_ASK_OR_TYPE},
      {"searchBoxHintDragAndDrop",
       IDS_OMNIBOX_EVERYWHERE_PLACEHOLDER_DRAG_AND_DROP},
      {"searchBoxHintFileOrImage",
       IDS_OMNIBOX_EVERYWHERE_PLACEHOLDER_FILE_OR_IMAGE},
      {"searchBoxHintLens", IDS_OMNIBOX_EVERYWHERE_PLACEHOLDER_LENS},
      {"shareScreenshotLabel", IDS_OMNIBOX_EVERYWHERE_SHARE_SCREENSHOT},
  };
  source->AddLocalizedStrings(kStrings);

  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile_);
  omnibox_everywhere::FreStage current_stage =
      (service && service->fre_controller())
          ? service->fre_controller()->GetCurrentStage()
          : omnibox_everywhere::FreStage::kNone;
  source->AddInteger("initialFreStage", static_cast<int>(current_stage));
  const bool is_google_dse =
      (service && service->fre_controller())
          ? service->fre_controller()->IsDefaultSearchProviderGoogle()
          : true;
  source->AddBoolean("initialFreIsGoogleDse", is_google_dse);

  base::ListValue initial_tokens;
  if (g_browser_process && g_browser_process->local_state() &&
      omnibox_everywhere::prefs::HasOmniboxEverywhereHotkey(
          g_browser_process->local_state())) {
    ui::Accelerator hotkey =
        omnibox_everywhere::prefs::GetOmniboxEverywhereHotkey(
            g_browser_process->local_state());
    std::vector<std::string> tokens =
        omnibox_everywhere::prefs::GetOmniboxEverywhereHotkeyTokens(hotkey);
    for (const auto& token : tokens) {
      initial_tokens.Append(token);
    }
  }
  base::DictValue initial_dict;
  initial_dict.Set("initialHotkeyTokens", std::move(initial_tokens));
  source->AddLocalizedStrings(initial_dict);

  // Sanitized image and favicon source initialization
  content::URLDataSource::Add(profile_,
                              std::make_unique<SanitizedImageSource>(profile_));
  content::URLDataSource::Add(
      profile_, std::make_unique<FaviconSource>(
                    profile_, chrome::FaviconUrlFormat::kFavicon2));

  bool session_allows_drag_and_drop = false;
  if (auto* session_handle = GetOrCreateContextualSessionHandle()) {
    session_allows_drag_and_drop =
        session_handle->CheckSearchContentSharingSettings(profile_->GetPrefs());
  }

  // Configure WebUIDataSource dictionary
  source->AddLocalizedStrings(SearchboxHandler::GetWebUIDataSourceDict(
      profile_,
      {.enable_voice_search = true,
       .enable_lens_search = true,
       .session_allows_drag_and_drop = session_allows_drag_and_drop}));

  source->AddBoolean("isTopChromeSearchbox", false);
  source->AddBoolean(
      "omniboxPopupDebugEnabled",
      base::FeatureList::IsEnabled(omnibox::kWebUIOmniboxPopupDebug));
  source->AddBoolean("searchboxMultiline",
                     omnibox::kOmniboxEverywhereMultilineParam.Get());
  source->AddBoolean(
      "singleLineOnInlineAutocomplete",
      omnibox::kOmniboxEverywhereSingleLineOnInlineAutocompleteParam.Get());

  source->AddBoolean("reportMetrics", true);
  source->AddString("charTypedToPaintMetricName",
                    "Omnibox.WebUI.CharTypedToRepaintLatency.ToPaint");
  source->AddString(
      "resultChangedToPaintMetricName",
      "Omnibox.Popup.WebUI.ResultChangedToRepaintLatency.ToPaint");

  // Add composebox data.
  auto composebox_config = omnibox::FeatureConfig::Get().config.composebox();
  const std::string attachment_mime_types =
      composebox_config.attachment_upload().mime_types_allowed();
  source->AddString("composeboxAttachmentFileTypes", attachment_mime_types);
  source->AddInteger("composeboxFileMaxSize",
                     composebox_config.attachment_upload().max_size_bytes());
  const std::string image_mime_types =
      composebox_config.image_upload().mime_types_allowed();
  source->AddString("composeboxImageFileTypes", image_mime_types);
  source->AddBoolean("lensSendRawFileMediaTypesEnabled",
                     lens::features::IsLensSendRawFileMediaTypesEnabled());
  source->AddBoolean(
      "caretAnimationEnabled",
      base::FeatureList::IsEnabled(omnibox::kOmniboxAnimatedCaret));
  source->AddBoolean("composeboxShowContextMenu",
                     omnibox::kShowContextMenu.Get());
  source->AddBoolean(
      "composeboxShowContextMenuDescription",
      omnibox::kShowContextMenuDescription.Get() &&
          omnibox::kWebUIOmniboxAimPopupAddContextButtonVariantParam.Get() !=
              omnibox::AddContextButtonVariant::kInline);
  source->AddBoolean("composeboxShowContextMenuTabPreviews",
                     omnibox::kShowContextMenuTabPreviews.Get());
  source->AddBoolean("composeboxShowImageSuggest",
                     omnibox::kShowComposeboxImageSuggestions.Get());

  AddMostVisitedSourceStrings(source);
  source->AddBoolean("smallLoomnibox",
                     omnibox::kOmniboxEverywhereSmallLoomniboxParam.Get());
  source->AddBoolean("dynamicSizing",
                     omnibox::kOmniboxEverywhereDynamicSizingParam.Get());
  source->AddInteger("dynamicSizingWidth",
                     omnibox::kOmniboxEverywhereDynamicSizingWidthParam.Get());
  source->AddBoolean("smallFont",
                     omnibox::kOmniboxEverywhereSmallFontParam.Get());

  source->AddBoolean("isPersistentMode",
                     !omnibox_everywhere::prefs::IsEphemeralModelEnabled());

  const bool is_fusebox_enabled = IsFuseboxEnabled(profile_);
  source->AddBoolean("searchboxShowComposeEntrypoint", is_fusebox_enabled);
  source->AddBoolean("isFuseboxEnabled", is_fusebox_enabled);
  source->AddBoolean(
      "ntpRealboxDynamicAiModeButton",
      is_fusebox_enabled && base::FeatureList::IsEnabled(
                                ntp_realbox::kNtpRealboxDynamicAiModeButton));
  source->AddBoolean(
      "ntpRealboxDynamicAiModeButtonPreventEarlyPaint",
      base::FeatureList::IsEnabled(
          ntp_realbox::kNtpRealboxDynamicAiModeButtonPreventEarlyPaint));
  source->AddBoolean("composeboxShowTypedSuggest",
                     omnibox::kShowComposeboxTypedSuggest.Get());
  source->AddBoolean("composeboxShowZps", omnibox::kShowComposeboxZps.Get());
  source->AddBoolean("composeboxSmartComposeEnabled",
                     omnibox::kShowSmartCompose.Get());
  source->AddBoolean("webuiOmniboxSimplificationEnabled",
                     base::FeatureList::IsEnabled(
                         omnibox::internal::kWebUIOmniboxSimplification));
  source->AddBoolean(
      "contextManagementInComposeboxEnabled",
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) &&
          base::FeatureList::IsEnabled(omnibox::kContextManagementInOmnibox));
  source->AddBoolean(
      "tabFaviconChipsToCoinsEnabled",
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) &&
          base::FeatureList::IsEnabled(omnibox::kContextManagementInOmnibox) &&
          base::FeatureList::IsEnabled(omnibox::kTabFaviconChipsToCoins));
  source->AddBoolean("composeboxSkillsEnabled",
                     base::FeatureList::IsEnabled(
                         omnibox::kComposeboxSkillsOmniboxEverywhere));
  source->AddBoolean("composeboxContextMenuTooltipsEnabled",
                     omnibox::IsContextMenuTooltipsInComposeboxEnabled());

  source->AddString("searchboxLayoutMode", "TallBottomContext");
  source->AddString(
      "composeboxSource",
      contextual_search::ContextualSearchMetricsRecorder::
          ContextualSearchSourceToString(
              contextual_search::ContextualSearchSource::kOmniboxEverywhere));
  source->AddBoolean("caretColorAnimationDisabled",
                     base::FeatureList::IsEnabled(
                         omnibox::kWebUIOmniboxDisableCaretColorAnimation));
  source->AddBoolean("composeboxAnimationDisabled",
                     base::FeatureList::IsEnabled(
                         omnibox::kWebUIOmniboxAimPopupDisableAnimation));
  source->AddBoolean(
      "energyEffectEnabled",
      base::FeatureList::IsEnabled(omnibox::kEnergyEffectInOmnibox));
  source->AddBoolean(
      "energyEffectAnimationEnabled",
      base::FeatureList::IsEnabled(omnibox::kEnergyEffectInOmnibox));
  source->AddBoolean("composeboxEnergyEffectAnimationEnabled", true);
  source->AddBoolean("contextButtonShapeIsOblong",
                     omnibox::kContextButtonShapeIsOblong.Get());
  // Where the system picker is used, the page shows one window chip that opens
  // it instead of a chip per window.
  source->AddBoolean(
      "windowChipsUseNativePicker",
      base::FeatureList::IsEnabled(omnibox::kOmniboxEverywhereSmartChips) &&
          ContextualSearchboxScreenshareController::UsesNativePicker());

  ui::TrackedElementHandlerDocumentSingleton::Register(
      this, {kOmniboxEverywhereLensButtonElementId});

  ForceWebUIHelpBubbles::CreateForWebContents(web_ui->GetWebContents());
  if (auto* forced =
          ForceWebUIHelpBubbles::FromWebContents(web_ui->GetWebContents())) {
    forced->SetForceWebUIForAnchors({kOmniboxEverywhereLensButtonElementId});
  }
}

OmniboxEverywhereUI::~OmniboxEverywhereUI() = default;

// static
bool OmniboxEverywhereUI::IsFuseboxEligible(Profile* profile) {
  if (!profile) {
    return false;
  }
  auto* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  return aim_eligibility_service &&
         aim_eligibility_service->IsFuseboxEligible();
}

// static
bool OmniboxEverywhereUI::IsFuseboxEnabled(Profile* profile) {
  return IsFuseboxEligible(profile) && profile->GetPrefs() &&
         profile->GetPrefs()->GetBoolean(
             omnibox_everywhere::prefs::kOmniboxEverywhereShowAiMode);
}

void OmniboxEverywhereUI::BindInterface(
    mojo::PendingReceiver<plural_string::mojom::PluralStringProvider>
        receiver) {
  PluralStringProvider::Create(std::move(receiver),
                               GetSearchboxPluralStringIds());
}

void OmniboxEverywhereUI::BindInterface(
    mojo::PendingReceiver<composebox::mojom::PageHandlerFactory> receiver) {
  if (!omnibox::IsOmniboxEverywhereEnabled(profile_) || !IsOwnedByUIManager()) {
    return;
  }
  if (composebox_page_factory_receiver_.is_bound()) {
    composebox_page_factory_receiver_.reset();
  }
  composebox_page_factory_receiver_.Bind(std::move(receiver));
}

void OmniboxEverywhereUI::CreatePageHandler(
    mojo::PendingReceiver<composebox::mojom::PageHandler> pending_page_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page,
    mojo::PendingReceiver<searchbox::mojom::PageHandler>
        pending_searchbox_handler) {
  // TODO(crbug.com/526629960): Create new EverywhereComposeboxHandler or allow
  // the ComposeboxHandler to parameterize the OmniboxClient.
  composebox_handler_ = std::make_unique<ComposeboxEverywhereHandler>(
      std::move(pending_page_handler), std::move(pending_searchbox_handler),
      std::move(pending_searchbox_page), profile_, web_ui()->GetWebContents(),
      base::BindRepeating(
          &OmniboxEverywhereUI::GetOrCreateContextualSessionHandle,
          base::Unretained(this)),
      base::BindRepeating(&OmniboxEverywhereUI::ClearContextualSessionHandle,
                          base::Unretained(this)),
      this);
  composebox_handler_->set_disconnect_handler(
      base::BindOnce(&OmniboxEverywhereUI::OnComposeboxHandlerDisconnected,
                     weak_factory_.GetWeakPtr()));

  for (const auto& pending : pending_upload_statuses_) {
    composebox_handler_->OnContextualInputStatusChanged(
        pending.token, pending.status, pending.error_type);
  }
  pending_upload_statuses_.clear();

  for (const auto& token : pending_screenshot_tokens_) {
    composebox_handler_->AddScreenshotContextToken(token);
  }
  pending_screenshot_tokens_.clear();
}

void OmniboxEverywhereUI::BindInterface(
    content::RenderFrameHost* host,
    mojo::PendingReceiver<searchbox::mojom::PageHandlerFactory>
        pending_page_handler) {
  if (!omnibox::IsOmniboxEverywhereEnabled(profile_) || !IsOwnedByUIManager()) {
    return;
  }
  if (searchbox_page_factory_receiver_.is_bound()) {
    searchbox_page_factory_receiver_.reset();
  }
  searchbox_page_factory_receiver_.Bind(std::move(pending_page_handler));
}

void OmniboxEverywhereUI::CreatePageHandler(
    mojo::PendingRemote<searchbox::mojom::Page> page,
    mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler) {
  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile_);
  CHECK(service);

  MetricsReporterService* metrics_reporter_service =
      MetricsReporterService::GetFromWebContents(web_ui()->GetWebContents());
  omnibox_handler_ = std::make_unique<OmniboxEverywhereHandler>(
      std::move(pending_page_handler), std::move(page),
      metrics_reporter_service->metrics_reporter(), web_ui(), service,
      base::BindRepeating(
          &OmniboxEverywhereUI::GetOrCreateContextualSessionHandle,
          base::Unretained(this)),
      this);
}

void OmniboxEverywhereUI::BindInterface(
    mojo::PendingReceiver<omnibox_everywhere::mojom::PageHandlerFactory>
        receiver) {
  if (!omnibox::IsOmniboxEverywhereEnabled(profile_) || !IsOwnedByUIManager()) {
    return;
  }
  if (page_factory_receiver_.is_bound()) {
    page_factory_receiver_.reset();
  }
  page_factory_receiver_.Bind(std::move(receiver));
}

void OmniboxEverywhereUI::CreatePageHandler(
    mojo::PendingRemote<omnibox_everywhere::mojom::Page> pending_page,
    mojo::PendingReceiver<omnibox_everywhere::mojom::PageHandler>
        pending_page_handler) {
  page_handler_ = std::make_unique<OmniboxEverywherePageHandler>(
      std::move(pending_page_handler), std::move(pending_page), this);

  window_chips_.reset();
  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile_);
  if (auto* desktop_windows =
          service ? service->GetDesktopWindowService() : nullptr) {
    window_chips_ =
        std::make_unique<omnibox_everywhere::WindowChips>(*desktop_windows);
  }
}

void OmniboxEverywhereUI::OnScreensharePickerOpened() {
  if (auto* service =
          OmniboxEverywhereServiceFactory::GetForProfile(profile_)) {
    service->OnScreensharePickerOpened();
  }
}

void OmniboxEverywhereUI::OnScreensharePickerClosed() {
  if (auto* service =
          OmniboxEverywhereServiceFactory::GetForProfile(profile_)) {
    service->OnScreensharePickerClosed();
  }
}

void OmniboxEverywhereUI::ShowRegionSelectOverlay(
    const SkBitmap& screenshot,
    const RegionCaptureSource& source,
    RegionSelectedCallback callback) {
  if (auto* service =
          OmniboxEverywhereServiceFactory::GetForProfile(profile_)) {
    service->ShowRegionSelectOverlay(screenshot, source, std::move(callback));
    return;
  }
  std::move(callback).Run(SkBitmap());
}

void OmniboxEverywhereUI::ShowRegionSelectOverlayForDisplays(
    const RegionSelectDisplaysParams& params,
    RegionSelectDisplaysCallback callback) {
  if (auto* service =
          OmniboxEverywhereServiceFactory::GetForProfile(profile_)) {
    service->ShowRegionSelectOverlayForDisplays(params, std::move(callback));
    return;
  }
  std::move(callback).Run({});
}

bool OmniboxEverywhereUI::CancelChromeDefaultPicker() {
  // Screensharing can be initiated from either the Omnibox searchbox or
  // Composebox. Because pre-warming switches `is_composebox_mode_` immediately,
  // check both handlers rather than relying on
  // `GetContextualSearchboxHandler()`.
  if (omnibox_handler_ && omnibox_handler_->CancelChromeDefaultPicker()) {
    return true;
  }
  if (composebox_handler_ && composebox_handler_->CancelChromeDefaultPicker()) {
    return true;
  }
  return false;
}

void OmniboxEverywhereUI::BindInterface(
    mojo::PendingReceiver<omnibox_everywhere_debug::mojom::PageHandlerFactory>
        receiver) {
  // The debug page is only meant to be opened in a browser tab, never inside
  // the floating Omnibox Everywhere popup's WebContents.
  if (!omnibox::IsOmniboxEverywhereEnabled(profile_) ||
      !web_ui()->GetWebContents() ||
      !BrowserUserEducationInterface::MaybeGetForWebContentsInTab(
          web_ui()->GetWebContents())) {
    return;
  }
  if (debug_page_factory_receiver_.is_bound()) {
    debug_page_factory_receiver_.reset();
  }
  debug_page_factory_receiver_.Bind(std::move(receiver));
}

void OmniboxEverywhereUI::CreatePageHandler(
    mojo::PendingRemote<omnibox_everywhere_debug::mojom::Page> page,
    mojo::PendingReceiver<omnibox_everywhere_debug::mojom::PageHandler>
        handler) {
  debug_page_handler_ = std::make_unique<
      omnibox_everywhere_debug::OmniboxEverywhereDebugPageHandler>(
      web_ui(), profile_, std::move(page), std::move(handler));
}

void OmniboxEverywhereUI::BindInterface(
    mojo::PendingReceiver<most_visited::mojom::MostVisitedPageHandlerFactory>
        receiver) {
  if (!base::FeatureList::IsEnabled(omnibox::kOmniboxEverywhere)) {
    return;
  }
  if (most_visited_page_factory_receiver_.is_bound()) {
    most_visited_page_factory_receiver_.reset();
  }
  most_visited_page_factory_receiver_.Bind(std::move(receiver));
}

void OmniboxEverywhereUI::CreatePageHandler(
    mojo::PendingRemote<most_visited::mojom::MostVisitedPage> pending_page,
    mojo::PendingReceiver<most_visited::mojom::MostVisitedPageHandler>
        pending_page_handler) {
  most_visited_handler_ = std::make_unique<MostVisitedHandler>(
      std::move(pending_page_handler), std::move(pending_page), profile_,
      web_ui()->GetWebContents(),
      std::make_unique<MostVisitedMetricsLogger>("Omnibox"));
  most_visited_pref_observer_ =
      std::make_unique<OmniboxEverywhereMostVisitedPrefObserver>(
          profile_, most_visited_handler_.get());
}

void OmniboxEverywhereUI::BindInterface(
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
        receiver) {
  if (help_bubble_handler_factory_receiver_.is_bound()) {
    help_bubble_handler_factory_receiver_.reset();
  }
  help_bubble_handler_factory_receiver_.Bind(std::move(receiver));
}

void OmniboxEverywhereUI::CreateHelpBubbleHandler(
    mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler) {
  help_bubble_handler_ = std::make_unique<user_education::HelpBubbleHandler>(
      std::move(handler), std::move(client),
      ui::TrackedElementHandlerDocumentSingleton::GetOrCreate(
          web_ui()->GetRenderFrameHost()));
}

bool OmniboxEverywhereUI::IsOwnedByUIManager() const {
  GlobalFeatures* features = g_browser_process->GetFeatures();
  auto* controller =
      features ? features->omnibox_everywhere_controller() : nullptr;
  auto* ui_manager = controller ? controller->ui_manager() : nullptr;
  content::WebContents* popup_contents =
      ui_manager ? ui_manager->web_contents() : nullptr;
  return popup_contents && popup_contents == web_ui()->GetWebContents();
}

ContextualSearchboxHandler* OmniboxEverywhereUI::GetContextualSearchboxHandler()
    const {
  if (is_composebox_mode_ && composebox_handler_) {
    return composebox_handler_.get();
  }
  return omnibox_handler_.get();
}

contextual_search::ContextualSearchSessionHandle*
OmniboxEverywhereUI::GetOrCreateContextualSessionHandle() {
  if (!shared_session_handle_) {
    auto* contextual_search_service =
        ContextualSearchServiceFactory::GetForProfile(profile_);
    if (contextual_search_service) {
      shared_session_handle_ = contextual_search_service->CreateSession(
          omnibox::CreateQueryControllerConfigParams(),
          contextual_search::ContextualSearchSource::kOmniboxEverywhere,
          lens::LensOverlayInvocationSource::kOmniboxEverywhereComposebox);
      shared_session_handle_->CheckSearchContentSharingSettings(
          profile_->GetPrefs());
    }
  }
  return shared_session_handle_.get();
}

void OmniboxEverywhereUI::SetIsComposebox(bool is_composebox) {
  if (is_composebox_mode_ == is_composebox) {
    return;
  }
  if (is_composebox) {
    is_composebox_mode_ = true;
  } else {
    ClearContextualSessionHandle();
  }
}

void OmniboxEverywhereUI::OnDismissMostVisited() {
  if (profile_ && profile_->GetPrefs()) {
    profile_->GetPrefs()->SetInteger(
        omnibox_everywhere::prefs::kOmniboxEverywhereShowShortcuts,
        static_cast<int>(
            omnibox_everywhere::prefs::ShowShortcutsPrefValue::kDisabled));
  }
}

void OmniboxEverywhereUI::ClearContextualSessionHandle() {
  shared_session_handle_.reset();
  pending_upload_statuses_.clear();
  pending_screenshot_tokens_.clear();
  is_composebox_mode_ = false;
  context_upload_origin_was_searchbox_ = false;

  // OmniboxEverywhereUI concurrently hosts both `omnibox_handler_` and
  // `composebox_handler_` across a persistent WebContents.
  // Because `selected_tabs` and `input_state_model_` are owned directly by each
  // ContextualSearchboxHandler rather than the shared session handle, we must
  // explicitly reset both handlers to prevent stale tab mappings or input
  // models from leaking across subsequent queries and mode switches.
  if (omnibox_handler_) {
    omnibox_handler_->selected_tabs.clear();
    omnibox_handler_->ResetInputStateModel();
  }
  if (composebox_handler_) {
    composebox_handler_->selected_tabs.clear();
    composebox_handler_->ResetInputStateModel();
    composebox_handler_->ClearScreenshotContextTokens();
  }
}

// Shows a native Views menu rather than a WebUI <cr-action-menu> so that the
// menu:
// 1. Is not clipped by the Omnibox Everywhere WebUI popup widget bounds.
// 2. Can intelligently flip and position across monitor/screen boundaries.
// 3. Matches native TopChrome menu styling, accessibility, and keyboard
//    traversal.
void OmniboxEverywhereUI::ShowScreenshotMenu(
    const gfx::Rect& anchor_rect,
    base::WeakPtr<ContextualSearchboxScreenshareController> controller) {
  if (screenshot_menu_runner_ && screenshot_menu_runner_->IsRunning()) {
    screenshot_menu_runner_->Cancel();
    if (controller) {
      controller->OnScreenshotMenuClosed();
    }
    return;
  }
  content::WebContents* web_contents = web_ui()->GetWebContents();
  if (!web_contents) {
    if (controller) {
      controller->OnScreenshotMenuClosed();
    }
    return;
  }
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
      web_contents->GetTopLevelNativeWindow());
  if (!widget || !widget->GetContentsView()) {
    if (controller) {
      controller->OnScreenshotMenuClosed();
    }
    return;
  }

  // Ensure any previous menu runner and its MenuModelAdapter are
  // torn down in the proper order (runner before adapter) before
  // re-creating them, avoiding dangling pointers.
  ResetScreenshotMenu();

  OnLensSearchClicked();

  active_screenshot_controller_ = std::move(controller);

  screenshot_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  screenshot_menu_model_->AddTitle(
      l10n_util::GetStringUTF16(IDS_OMNIBOX_EVERYWHERE_SHARE_SCREENSHOT));
  screenshot_menu_model_->AddItemWithIcon(
      kScreenshotEntireScreen,
      l10n_util::GetStringUTF16(IDS_OMNIBOX_EVERYWHERE_ENTIRE_SCREEN),
      ui::ImageModel::FromVectorIcon(vector_icons::kScreenShareIcon,
                                     ui::kColorMenuIcon, 16));
  screenshot_menu_model_->AddItemWithIcon(
      kScreenshotWindow,
      l10n_util::GetStringUTF16(IDS_OMNIBOX_EVERYWHERE_WINDOW),
      ui::ImageModel::FromVectorIcon(kDesktopWindowsIcon, ui::kColorMenuIcon,
                                     16));
  screenshot_menu_model_->AddItemWithIcon(
      kScreenshotRegion,
      l10n_util::GetStringUTF16(IDS_OMNIBOX_EVERYWHERE_REGION),
      ui::ImageModel::FromVectorIcon(vector_icons::kCropFreeIcon,
                                     ui::kColorMenuIcon, 16));

  menu_model_adapter_ = std::make_unique<views::MenuModelAdapter>(
      screenshot_menu_model_.get(),
      base::BindRepeating(&OmniboxEverywhereUI::OnScreenshotMenuClosed,
                          weak_factory_.GetWeakPtr()));
  std::unique_ptr<views::MenuItemView> menu = menu_model_adapter_->CreateMenu();
  if (menu && menu->HasSubmenu()) {
    menu->GetSubmenu()->set_minimum_preferred_width(kScreenshotMenuWidth);
  }

  screenshot_menu_runner_ = std::make_unique<views::MenuRunner>(
      std::move(menu),
      views::MenuRunner::HAS_MNEMONICS | views::MenuRunner::CONTEXT_MENU);

  gfx::Rect screen_rect =
      anchor_rect + web_contents->GetContainerBounds().OffsetFromOrigin();

  screenshot_menu_runner_->RunMenuAt(widget, nullptr, screen_rect,
                                     views::MenuAnchorPosition::kTopLeft,
                                     ui::mojom::MenuSourceType::kNone);
}

void OmniboxEverywhereUI::ResetScreenshotMenu() {
  if (screenshot_menu_runner_ && screenshot_menu_runner_->IsRunning()) {
    return;
  }
  screenshot_menu_runner_.reset();
  menu_model_adapter_.reset();
  screenshot_menu_model_.reset();
}

// These buttons are WebUI elements styled via CSS :hover (unlike native Views
// with an InkDrop). Because native modal menus capture pointer tracking,
// dismissing them without subsequent cursor movement leaves Blink with a stale
// hover target. Synthesizing a mouse event forces Blink to recalculate and
// clear the stale :hover state immediately.
void OmniboxEverywhereUI::SynthesizeMouseMoveEvent() {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    return;
  }

  if (views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
          web_contents->GetTopLevelNativeWindow())) {
    widget->SynthesizeMouseMoveEvent();
  }

  content::RenderWidgetHostView* rwhv = web_contents->GetRenderWidgetHostView();
  if (!rwhv || !rwhv->GetRenderWidgetHost()) {
    return;
  }
  display::Screen* screen = display::Screen::Get();
  if (!screen) {
    return;
  }

  gfx::Point screen_point = screen->GetCursorScreenPoint();
  gfx::Rect view_bounds = rwhv->GetViewBounds();

  if (view_bounds.Contains(screen_point)) {
    gfx::Point point_in_view = screen_point - view_bounds.OffsetFromOrigin();
    blink::WebMouseEvent mouse_event(
        blink::WebInputEvent::Type::kMouseMove, gfx::PointF(point_in_view),
        gfx::PointF(screen_point),
        blink::WebPointerProperties::Button::kNoButton,
        /*click_count_param=*/0, blink::WebInputEvent::kNoModifiers,
        base::TimeTicks::Now());
    rwhv->GetRenderWidgetHost()->ForwardMouseEvent(mouse_event);
  } else {
    blink::WebMouseEvent mouse_event(blink::WebInputEvent::Type::kMouseLeave,
                                     blink::WebInputEvent::kNoModifiers,
                                     base::TimeTicks::Now());
    rwhv->GetRenderWidgetHost()->ForwardMouseEvent(mouse_event);
  }
}

void OmniboxEverywhereUI::OnScreenshotMenuClosed() {
  if (active_screenshot_controller_) {
    auto controller = std::move(active_screenshot_controller_);
    controller->OnScreenshotMenuClosed();
  }
  // Clear stale hover state on the Lens search button after the menu closes.
  SynthesizeMouseMoveEvent();
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&OmniboxEverywhereUI::ResetScreenshotMenu,
                                weak_factory_.GetWeakPtr()));
}

void OmniboxEverywhereUI::ExecuteCommand(int command_id, int event_flags) {
  if (!IsScreenshotCommand(command_id) || !active_screenshot_controller_ ||
      !IsCommandIdEnabled(command_id)) {
    return;
  }

  auto controller = std::move(active_screenshot_controller_);
  controller->OnScreenshotMenuClosed();

  if (screenshot_menu_runner_ && screenshot_menu_runner_->IsRunning()) {
    screenshot_menu_runner_->Cancel();
  }

  ExecuteScreenshotOption(command_id, controller);
}

void OmniboxEverywhereUI::OnLensSearchClicked() {
  if (auto* service =
          OmniboxEverywhereServiceFactory::GetForProfile(profile_)) {
    service->OnLensSearchClicked();
  }
}

void OmniboxEverywhereUI::ExecuteScreenshotOption(
    int command_id,
    base::WeakPtr<ContextualSearchboxScreenshareController> controller) {
  if (!IsScreenshotCommand(command_id) || !controller ||
      !IsCommandIdEnabled(command_id)) {
    OnContextUploadCanceled();
    return;
  }
  RunAfterScreenshotDisclosure(
      base::BindOnce(&OmniboxEverywhereUI::ExecuteScreenshotCommand,
                     weak_factory_.GetWeakPtr(), command_id, controller));
}

void OmniboxEverywhereUI::ExecuteScreenshotCommand(
    int command_id,
    base::WeakPtr<ContextualSearchboxScreenshareController> controller) {
  if (!controller) {
    OnContextUploadCanceled();
    return;
  }

  if (!OpenPendingComposebox()) {
    return;
  }

  auto on_capture_done =
      base::BindOnce(&OmniboxEverywhereUI::OnScreenshotCaptureDone,
                     weak_factory_.GetWeakPtr());

  switch (command_id) {
    case kScreenshotEntireScreen:
      base::UmaHistogramEnumeration(
          "OmniboxEverywhere.Screenshare.OptionSelected",
          ScreenshareOption::kEntireScreen);
      controller->StartScreenshare(
          /*prefer_entire_screen=*/true, std::move(on_capture_done));
      break;
    case kScreenshotWindow:
      base::UmaHistogramEnumeration(
          "OmniboxEverywhere.Screenshare.OptionSelected",
          ScreenshareOption::kWindow);
      controller->StartScreenshare(
          /*prefer_entire_screen=*/false, std::move(on_capture_done));
      break;
    case kScreenshotRegion:
      base::UmaHistogramEnumeration(
          "OmniboxEverywhere.Screenshare.OptionSelected",
          ScreenshareOption::kRegion);
      controller->CaptureRegionScreenshot(std::move(on_capture_done));
      break;
    default:
      NOTREACHED();
  }
}

void OmniboxEverywhereUI::GetWindowChips(
    omnibox_everywhere::WindowChips::GetChipsCallback callback) {
  if (!window_chips_ || !CanUseWindowChips()) {
    std::move(callback).Run({});
    return;
  }
  window_chips_->GetChips(std::move(callback));
}

void OmniboxEverywhereUI::AddWindowChipContext(
    uint32_t chip_id,
    base::OnceCallback<void(bool attached)> callback) {
  // There is no picker, so the browser requires recent user input in a visible
  // popup.
  content::RenderFrameHost* frame = web_ui()->GetRenderFrameHost();
  if (!frame || !frame->HasTransientUserActivation() ||
      !CanCaptureWindowChip()) {
    std::move(callback).Run(false);
    return;
  }
  // Resolve the chip now: the chip list can change while the disclosure is
  // open.
  std::optional<omnibox_everywhere::WindowId> window =
      window_chips_->GetWindowId(chip_id);
  if (!window) {
    RecordWindowChipResult(WindowChipResult::kStaleChip);
    std::move(callback).Run(false);
    return;
  }
  if (IsAnyScreenshareInProgress()) {
    RecordWindowChipResult(WindowChipResult::kBusy);
    std::move(callback).Run(false);
    return;
  }
  if (!frame->ConsumeTransientUserActivation()) {
    std::move(callback).Run(false);
    return;
  }
  // Dropped (e.g. the disclosure is cancelled) means nothing was attached.
  RunAfterScreenshotDisclosure(base::BindOnce(
      &OmniboxEverywhereUI::CaptureWindowChip, weak_factory_.GetWeakPtr(),
      *window,
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback), false)));
}

void OmniboxEverywhereUI::RunAfterScreenshotDisclosure(base::OnceClosure task) {
  if (!omnibox_everywhere::prefs::IsScreenshotDisclosureAccepted(profile_)) {
    auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile_);
    if (!service) {
      OnContextUploadCanceled();
      return;
    }
    // If the user cancels the disclosure prompt, `task` is dropped.
    service->ShowScreenshotDisclosureDialog(
        std::move(task),
        base::BindOnce(&OmniboxEverywhereUI::OnContextUploadCanceled,
                       weak_factory_.GetWeakPtr()));
    return;
  }

  std::move(task).Run();
}

bool OmniboxEverywhereUI::OpenPendingComposebox() {
  // Re-check AI Mode availability: this may run after the asynchronous
  // screenshot disclosure dialog, during which eligibility can change. Reset
  // the page as for a cancelled capture.
  if (!IsFuseboxEnabled(profile_)) {
    OnScreenshotCaptureDone(std::nullopt);
    return false;
  }

  context_upload_origin_was_searchbox_ = !is_composebox_mode_;

  // Open Composebox immediately from the Lens entry point with a pending
  // screenshot state so that when the capture/picker UI dismisses, the view
  // transitions directly into Composebox without briefly rendering the
  // Loomnibox omnibox or flashing zero-prefix suggestions.
  auto initial_state = omnibox_everywhere::mojom::ComposeboxInitialState::New();
  initial_state->is_pending_context_upload = true;
  OpenComposebox(std::move(initial_state));

  return true;
}

bool OmniboxEverywhereUI::CanUseWindowChips() const {
  // Window titles and screenshots are shared with AI Mode, and the page should
  // only ask while the popup is showing (not demoted to the background).
  content::WebContents* web_contents = web_ui()->GetWebContents();
  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile_);
  return web_contents &&
         web_contents->GetVisibility() == content::Visibility::VISIBLE &&
         service && service->IsPopupVisibleForProfile() &&
         IsFuseboxEnabled(profile_) &&
         ContextualSearchServiceFactory::GetForProfile(profile_) &&
         contextual_search::ContextualSearchService::IsContextSharingEnabled(
             profile_->GetPrefs());
}

bool OmniboxEverywhereUI::CanCaptureWindowChip() const {
  return window_chips_ && GetContextualSearchboxHandler() &&
         CanUseWindowChips() && IsCommandIdEnabled(kScreenshotWindow);
}

bool OmniboxEverywhereUI::CanStartWindowChipCaptureOrRecordBusy() {
  if (!CanCaptureWindowChip()) {
    return false;
  }
  if (IsAnyScreenshareInProgress()) {
    RecordWindowChipResult(WindowChipResult::kBusy);
    return false;
  }
  return true;
}

bool OmniboxEverywhereUI::IsAnyScreenshareInProgress() const {
  // A capture started from the searchbox keeps running on the omnibox
  // handler's controller after the composebox opens, so check both.
  return (omnibox_handler_ && omnibox_handler_->IsScreenshareInProgress()) ||
         (composebox_handler_ &&
          composebox_handler_->IsScreenshareInProgress());
}

void OmniboxEverywhereUI::CaptureWindowChip(
    omnibox_everywhere::WindowId window,
    base::OnceCallback<void(bool attached)> callback) {
  // The disclosure may have been open for a while, so check again.
  if (!CanStartWindowChipCaptureOrRecordBusy()) {
    std::move(callback).Run(false);
    return;
  }
  window_chips_->AddChipContext(
      window,
      base::BindOnce(&OmniboxEverywhereUI::StartWindowChipCapture,
                     weak_factory_.GetWeakPtr()),
      base::BindOnce(&RecordWindowChipAttachDone, std::move(callback)));
}

void OmniboxEverywhereUI::StartWindowChipCapture(
    const content::DesktopMediaID& window,
    omnibox_everywhere::WindowChips::CaptureDoneCallback done) {
  // Things may have changed during the window re-check. Returning drops `done`,
  // which replies false via the wrapper in `AddWindowChipContext()` without
  // recording a capture failure.
  if (!CanStartWindowChipCaptureOrRecordBusy()) {
    return;
  }
  GetContextualSearchboxHandler()->CaptureWindow(window, std::move(done));
}

void OmniboxEverywhereUI::OnScreenshotCaptureDone(
    const std::optional<base::UnguessableToken>& token) {
  if (!token.has_value()) {
    OnContextUploadCanceled();
    return;
  }
  context_upload_origin_was_searchbox_ = false;
}

void OmniboxEverywhereUI::OnContextUploadCanceled() {
  // Shared cancellation handler for both screenshot capture and the native file
  // chooser (`OmniboxEverywhereFileSelector::FileSelectionCanceled`). If the
  // upload started from the Searchbox, revert `is_composebox_mode_` and notify
  // the WebUI so it transitions back from the collapsed Composebox pill to the
  // Searchbox.
  if (context_upload_origin_was_searchbox_) {
    SetIsComposebox(false);
  }
  if (page_handler_) {
    page_handler_->OnContextUploadCancelled();
  }
  context_upload_origin_was_searchbox_ = false;
}

bool OmniboxEverywhereUI::IsCommandIdChecked(int command_id) const {
  return false;
}

// static
bool OmniboxEverywhereUI::IsScreenshotCommandEnabled(
    ContextualSearchboxHandler* contextual_searchbox_handler) {
  if (!contextual_searchbox_handler) {
    return false;
  }
  const auto& composebox_config =
      ntp_composebox::FeatureConfig::Get().config.composebox();
  size_t max_files = composebox_config.max_num_files() > 0
                         ? composebox_config.max_num_files()
                         : omnibox::kDefaultMaxTotalInputs;

  auto* input_state_model = contextual_searchbox_handler->input_state_model();
  if (input_state_model) {
    const auto& input_state = input_state_model->GetInputState();
    if (std::ranges::contains(input_state.disabled_input_types,
                              omnibox::InputType::INPUT_TYPE_LENS_IMAGE)) {
      return false;
    }
    if (input_state.max_total_inputs > 0) {
      max_files = input_state.max_total_inputs;
    }
  }

  return contextual_searchbox_handler->GetUploadedContextTokens().size() <
         max_files;
}

bool OmniboxEverywhereUI::IsCommandIdEnabled(int command_id) const {
  switch (command_id) {
    case kScreenshotEntireScreen:
    case kScreenshotWindow:
    case kScreenshotRegion:
      // Screenshots are shared with AI Mode, so refuse them when AI Mode is
      // unavailable. `ExecuteCommand()` checks this before showing the
      // screenshot disclosure dialog.
      return IsFuseboxEnabled(profile_) &&
             IsScreenshotCommandEnabled(GetContextualSearchboxHandler());
  }
  return true;
}

bool OmniboxEverywhereUI::IsCommandIdVisible(int command_id) const {
  return true;
}

void OmniboxEverywhereUI::OpenComposebox(
    omnibox_everywhere::mojom::ComposeboxInitialStatePtr initial_state) {
  // AI Mode eligibility can change while a native menu or file chooser is open.
  if (!IsFuseboxEnabled(profile_)) {
    return;
  }
  // Clear any active autocomplete suggestions on the omnibox searchbox before
  // transitioning into Composebox mode so that stale searchbox results do not
  // linger or flash during the mode switch.
  if (omnibox_handler_) {
    omnibox_handler_->StopAutocomplete(/*clear_result=*/true);
  }
  SetIsComposebox(true);
  if (page_handler_) {
    page_handler_->OpenComposebox(std::move(initial_state));
  }
}

void OmniboxEverywhereUI::OnComposeboxHandlerDisconnected() {
  composebox_handler_.reset();
  ClearContextualSessionHandle();
}

void OmniboxEverywhereUI::AddFileContext(
    const base::UnguessableToken& token,
    searchbox::mojom::SelectedFileInfoPtr file_info) {
  context_upload_origin_was_searchbox_ = false;
  if (is_composebox_mode_ && composebox_handler_) {
    composebox_handler_->AddFileContextFromBrowser(token, std::move(file_info));
  } else {
    auto initial_state =
        omnibox_everywhere::mojom::ComposeboxInitialState::New();
    initial_state->file_token = token;
    initial_state->file_info = std::move(file_info);
    OpenComposebox(std::move(initial_state));
  }
}

void OmniboxEverywhereUI::AddScreenshotContextToken(
    const base::UnguessableToken& token) {
  if (composebox_handler_) {
    composebox_handler_->AddScreenshotContextToken(token);
  } else {
    pending_screenshot_tokens_.push_back(token);
  }
}

void OmniboxEverywhereUI::OnContextualInputStatusChanged(
    const base::UnguessableToken& token,
    contextual_search::ContextUploadStatus status,
    std::optional<contextual_search::ContextUploadErrorType> error_type) {
  if (is_composebox_mode_ && composebox_handler_) {
    composebox_handler_->OnContextualInputStatusChanged(token, status,
                                                        error_type);
  } else {
    pending_upload_statuses_.push_back({token, status, error_type});
  }
}

void OmniboxEverywhereUI::OnContextMenuClosed() {
  if (page_handler_) {
    page_handler_->OnContextMenuClosed();
  }
  // Clear stale hover state on the '+' entrypoint button.
  SynthesizeMouseMoveEvent();
}

void OmniboxEverywhereUI::OnOverflowMenuClosed() {
  if (page_handler_) {
    page_handler_->OnOverflowMenuClosed();
  }
  // Clear stale hover state on the overflow button after the menu closes.
  SynthesizeMouseMoveEvent();
}

void OmniboxEverywhereUI::CancelTransientUi() {
  if (context_menu_) {
    context_menu_->Cancel();
    context_menu_.reset();
  }
  if (screenshot_menu_runner_ && screenshot_menu_runner_->IsRunning()) {
    screenshot_menu_runner_->Cancel();
  }
  ResetScreenshotMenu();
  if (file_selector_) {
    file_selector_->Cancel();
  }
  if (omnibox_handler_) {
    omnibox_handler_->CleanupDrivePicker();
  }
  if (composebox_handler_) {
    composebox_handler_->CleanupDrivePicker();
  }
  omnibox_everywhere::OmniboxEverywhereHotkeyBubbleView::CloseIfOpen();
}

void OmniboxEverywhereUI::FocusInput() {
  if (page_handler_) {
    page_handler_->FocusInput();
  }
}

void OmniboxEverywhereUI::OnDemoted() {
  if (page_handler_) {
    page_handler_->OnDemoted();
  }
}

std::vector<omnibox_everywhere::mojom::OtherEligibleProfileInfoPtr>
OmniboxEverywhereUI::BuildOtherEligibleProfilesForSwitch() {
  if (!omnibox::kOmniboxEverywhereProfilePickerParam.Get()) {
    other_profile_paths_.clear();
    return {};
  }

  base::flat_map<base::FilePath, base::UnguessableToken> existing_tokens;
  for (const auto& [token, path] : other_profile_paths_) {
    existing_tokens.emplace(path, token);
  }
  other_profile_paths_.clear();

  std::vector<omnibox_everywhere::mojom::OtherEligibleProfileInfoPtr> profiles;
  if (!g_browser_process || !g_browser_process->profile_manager() ||
      !profile_) {
    return profiles;
  }

  ProfileManager* profile_manager = g_browser_process->profile_manager();
  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile_);
  const base::FilePath guest_path = ProfileManager::GetGuestProfilePath();
#if !BUILDFLAG(IS_CHROMEOS)
  const base::FilePath system_path = ProfileManager::GetSystemProfilePath();
#endif
  for (ProfileAttributesEntry* entry :
       profile_manager->GetProfileAttributesStorage()
           .GetAllProfilesAttributesSortedByNameWithCheck()) {
    if (!entry || entry->IsOmitted()) {
      continue;
    }
    const base::FilePath& path = entry->GetPath();
    if (path == profile_->GetPath() || path == guest_path
#if !BUILDFLAG(IS_CHROMEOS)
        || path == system_path
#endif
    ) {
      continue;
    }
    if (Profile* loaded_profile = profile_manager->GetProfileByPath(path);
        loaded_profile && service &&
        !service->IsProfileEligible(loaded_profile)) {
      continue;
    }

    auto token_it = existing_tokens.find(path);
    const base::UnguessableToken id = token_it != existing_tokens.end()
                                          ? token_it->second
                                          : base::UnguessableToken::Create();
    other_profile_paths_[id] = path;

    gfx::Image icon = profiles::GetSizedAvatarIcon(
        entry->GetAvatarIcon(kProfileAvatarSizePx), kProfileAvatarSizePx,
        kProfileAvatarSizePx);
    std::string avatar_url = webui::GetBitmapDataUrl(icon.AsBitmap());

    auto info = omnibox_everywhere::mojom::OtherEligibleProfileInfo::New();
    info->id = id;
    info->name = base::UTF16ToUTF8(entry->GetName());
    info->avatar_url = GURL(avatar_url);
    profiles.push_back(std::move(info));
  }
  return profiles;
}

void OmniboxEverywhereUI::PushOtherEligibleProfilesForSwitch() {
  if (!omnibox::kOmniboxEverywhereProfilePickerParam.Get()) {
    return;
  }
  if (page_handler_) {
    page_handler_->UpdateOtherEligibleProfilesForSwitch(
        BuildOtherEligibleProfilesForSwitch());
  }
}

void OmniboxEverywhereUI::SwitchToProfile(
    const base::UnguessableToken& profile_id) {
  if (!omnibox::kOmniboxEverywhereProfilePickerParam.Get()) {
    return;
  }
  auto it = other_profile_paths_.find(profile_id);
  if (it == other_profile_paths_.end() || !g_browser_process ||
      !g_browser_process->profile_manager()) {
    return;
  }

  const base::FilePath target_path = it->second;
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(target_path);
  if (!entry || entry->IsOmitted()) {
    return;
  }

  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile_);
  if (!service) {
    return;
  }
  if (entry->IsSigninRequired()) {
    service->ShowProfilePicker();
    return;
  }
  service->SwitchToProfile(target_path, gfx::NativeWindow());
}

void OmniboxEverywhereUI::OnFileChooserOpened() {
  // Record whether the user launched the file chooser from the Searchbox so
  // `OnContextUploadCanceled()` can return to the Searchbox if the dialog is
  // cancelled. Then immediately transition the WebUI into the collapsed
  // Composebox pill (`is_pending_context_upload = true`) so the widget shrinks
  // to its compact height before `OmniboxEverywhereFileSelector` presents the
  // native file chooser sheet. When `is_composebox_mode_` is already true,
  // `OpenComposebox()` updates `isPendingContextUpload` in-place on the
  // existing `<omnibox-everywhere-composebox>`, preserving any typed query,
  // attached context chips, and active tool/model selections.
  context_upload_origin_was_searchbox_ = !is_composebox_mode_;

  auto initial_state = omnibox_everywhere::mojom::ComposeboxInitialState::New();
  initial_state->is_pending_context_upload = true;
  OpenComposebox(std::move(initial_state));

  if (auto* service =
          OmniboxEverywhereServiceFactory::GetForProfile(profile_)) {
    service->OnFileChooserOpened();
  }
}

void OmniboxEverywhereUI::OnFileChooserClosed() {
  if (auto* service =
          OmniboxEverywhereServiceFactory::GetForProfile(profile_)) {
    service->OnFileChooserClosed();
  }
}

void OmniboxEverywhereUI::ShowContextActionMenu(const gfx::Rect& anchor_rect) {
  // The "+" menu's actions all open the AI Mode composebox, so don't show the
  // menu when AI Mode is unavailable.
  if (!IsFuseboxEnabled(profile_)) {
    OnContextMenuClosed();
    return;
  }
  if (context_menu_) {
    context_menu_->Cancel();
  }
  content::WebContents* web_contents = web_ui()->GetWebContents();
  if (!web_contents) {
    OnContextMenuClosed();
    return;
  }
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
      web_contents->GetTopLevelNativeWindow());
  if (!widget || !widget->GetContentsView()) {
    OnContextMenuClosed();
    return;
  }

  EnsureFileSelector(web_contents);

  gfx::Point screen_point = CalculateContextMenuAnchorPoint(
      anchor_rect, web_contents->GetContainerBounds());

  context_menu_ = std::make_unique<OmniboxContextMenu>(
      widget, file_selector_.get(), web_contents,
      base::BindRepeating(&OmniboxEverywhereUI::OnContextMenuClosed,
                          weak_factory_.GetWeakPtr()));
  context_menu_->RunMenuAt(screen_point, ui::mojom::MenuSourceType::kNone);
}

void OmniboxEverywhereUI::EnsureFileSelector(
    content::WebContents* web_contents) {
  if (file_selector_) {
    return;
  }
  file_selector_ = std::make_unique<OmniboxEverywhereFileSelector>(
      web_contents->GetTopLevelNativeWindow(),
      base::BindRepeating(&OmniboxEverywhereUI::OnFileChooserOpened,
                          weak_factory_.GetWeakPtr()),
      base::BindRepeating(&OmniboxEverywhereUI::OnFileChooserClosed,
                          weak_factory_.GetWeakPtr()),
      base::BindRepeating(&OmniboxEverywhereUI::OnContextUploadCanceled,
                          weak_factory_.GetWeakPtr()));
}

void OmniboxEverywhereUI::OpenFileUploadDialog(bool is_image) {
  if (!IsFuseboxEnabled(profile_) ||
      !omnibox::IsContentSharingEnabled(profile_,
                                        GetOrCreateContextualSessionHandle())) {
    OnContextUploadCanceled();
    return;
  }
  content::WebContents* web_contents = web_ui()->GetWebContents();
  if (!web_contents) {
    OnContextUploadCanceled();
    return;
  }
  // Route through `OmniboxEverywhereFileSelector` so macOS waits for the
  // collapsed Composebox height before presenting the sheet.
  EnsureFileSelector(web_contents);
  file_selector_->OpenFileUploadDialog(
      web_contents, is_image, /*edit_model=*/nullptr,
      OmniboxPopupFileSelector::CreateImageEncodingOptions(),
      /*was_ai_mode_open=*/is_composebox_mode_);
}

// The overflow menu is hosted by `OmniboxEverywhereUIManager` (via the service)
// so it shares the right-click menu's model, command handling, and dismissal
// suppression (the popup must stay open while the native menu has activation).
void OmniboxEverywhereUI::ShowOverflowMenu(
    const gfx::Rect& anchor_rect,
    ui::mojom::MenuSourceType source_type) {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile_);
  if (!web_contents || !service) {
    OnOverflowMenuClosed();
    return;
  }
  // `anchor_rect` is in WebUI viewport coordinates; offset it by the
  // WebContents' screen position to get screen DIP coordinates.
  service->ShowOverflowMenu(
      anchor_rect + web_contents->GetContainerBounds().OffsetFromOrigin(),
      source_type,
      base::BindOnce(&OmniboxEverywhereUI::OnOverflowMenuClosed,
                     weak_factory_.GetWeakPtr()));
}

// static
gfx::Point OmniboxEverywhereUI::CalculateContextMenuAnchorPoint(
    const gfx::Rect& anchor_rect,
    const gfx::Rect& container_bounds) {
  // `anchor_rect` is the bounding box of the '+' entrypoint button in WebUI
  // viewport coordinates (CSS DIPs relative to the top-left of the
  // WebContents). We offset it by `container_bounds.OffsetFromOrigin()`
  // (the screen position of the WebContents) to convert `anchor_rect`
  // (bottom_right in RTL, bottom_left in LTR) into desktop screen DIP
  // coordinates expected by Views MenuRunner.
  return (base::i18n::IsRTL() ? anchor_rect.bottom_right()
                              : anchor_rect.bottom_left()) +
         container_bounds.OffsetFromOrigin();
}

WEB_UI_CONTROLLER_TYPE_IMPL(OmniboxEverywhereUI)
