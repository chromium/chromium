// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/core/ntp_load_time_data.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/after_startup_task_utils.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform_page_handler.h"
#include "chrome/browser/new_tab_page/new_tab_page_util.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/background/ntp_custom_background_service.h"
#include "chrome/browser/search/background/ntp_custom_background_service_factory.h"
#include "chrome/browser/search_engines/google_search_host_override.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/webui/cr_components/most_visited/most_visited_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_eligibility.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/new_tab_page/untrusted_source.h"
#include "chrome/browser/ui/webui/sanitized_image/sanitized_image_source.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_tasks/public/features.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/lens_url_utils.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/strings/grit/components_strings.h"
#include "components/themes/ntp_background_data.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "net/base/url_util.h"
#include "skia/ext/skia_utils_base.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "third_party/omnibox_proto/lhs_rail_config.pb.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/color/color_provider.h"
#include "ui/webui/webui_allowlist.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"
#include "url/url_util.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/launchpad/features.h"           // nogncheck
#include "chrome/browser/launchpad/launchpad_service.h"  // nogncheck
#include "chrome/browser/ui/views/side_panel/customize_chrome/customize_chrome_utils.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace ntp {

namespace {

// The value for the "udm" (Unified Drilldown Mode) query parameter.
// value "50" triggers AI mode as opposed to traditional search.
constexpr char kAIMDisplayMode[] = "50";
// The value for the "atvm" (AIM Threads Visibility Mode) query parameter.
// value "3" corresponds to Threads Visibility Mode "Always Open".
constexpr char kAIMThreadsVisibilityMode[] = "3";
// The value for the "csui" (Conversational Search UI) query parameter.
// value "3" enables CGI parameter color-scheme triggering (cs=0|1).
constexpr char kAIMConversationalSearchUI[] = "3";
// Google Search page shown in the NTP's left-hand side (LHS) panel, relative
// to the Google search base URL.
constexpr char kLhsRelativeUrl[] = "/search?nem=341";

// Returns whether the 2026 version of the Google logo is used.
bool UseGoogleLogo26() {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  return base::FeatureList::IsEnabled(ntp_features::kNtpGoogleLogo26);
#else
  return false;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
}

// Returns whether the left-hand side (LHS) threads rail is shown on the NTP.
// The rail embeds Google Search AI Mode content, so it is only available on
// Google Chrome branded builds. The folded rail renders items from
// `LhsRailConfig`, so a non-null config is required.
bool IsThreadsRailEnabled(bool aim_eligible, bool has_lhs_rail_config) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  return aim_eligible &&
         base::FeatureList::IsEnabled(ntp_features::kNtpThreadsRail) &&
         has_lhs_rail_config;
#else
  return false;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
}

std::string GetLaunchpadUrl(
    const std::vector<ModuleIdDetail>& module_id_details,
    const base::FeatureParam<std::string>& param) {
  if (!std::ranges::contains(module_id_details, ntp_modules::kLaunchpadModuleId,
                             &ModuleIdDetail::id_)) {
    return std::string();
  }
  const GURL url(param.Get());
  if (!url.is_valid() || !url.SchemeIs(url::kHttpsScheme)) {
    return std::string();
  }
  return url.spec();
}

std::string GetUserGivenName(Profile* profile) {
  const signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return std::string();
  }
  const CoreAccountInfo primary_account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (primary_account.IsEmpty()) {
    return std::string();
  }
  const AccountInfo account_info =
      identity_manager->FindExtendedAccountInfo(primary_account);
  return std::string(account_info.GetGivenName().value_or(""));
}

bool IsSignedInForWidgets(Profile* profile) {
  const signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return false;
  }
  return !identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin));
}

}  // namespace

void AddDataSources(Profile* profile) {
  content::URLDataSource::Add(profile,
                              std::make_unique<SanitizedImageSource>(profile));
  content::URLDataSource::Add(
      profile, std::make_unique<FaviconSource>(
                   profile, chrome::FaviconUrlFormat::kFavicon2));
  content::URLDataSource::Add(profile,
                              std::make_unique<UntrustedSource>(profile));
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(
                                           profile, /*serve_untrusted=*/true));
// TODO(b/502297163): Implement for Android.
#if BUILDFLAG(IS_ANDROID)
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));
#endif
}

void AddThirdPartyCookieGrants(Profile* profile) {
// Give OGB 3P Cookie Permissions. Only necessary on non-Ash builds. Granting
// 3P cookies on Ash causes b/314326552.
#if !BUILDFLAG(IS_CHROMEOS)
  WebUIAllowlist::GetOrCreate(profile)->RegisterAutoGrantedThirdPartyCookies(
      url::Origin::Create(GURL(chrome::kChromeUIUntrustedNewTabPageUrl)),
      {
          ContentSettingsPattern::FromURL(GURL("https://ogs.google.com")),
          ContentSettingsPattern::FromURL(GURL("https://corp.google.com")),
      });
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

base::DictValue BuildLoadTimeData(Profile* profile,
                                  bool session_allows_drag_and_drop) {
  base::DictValue dict;

  ui::Accelerator undo_accelerator(ui::VKEY_Z, ui::EF_PLATFORM_ACCELERATOR);
  dict.Set("undoDescription",
           l10n_util::GetStringFUTF16(IDS_UNDO_DESCRIPTION,
                                      undo_accelerator.GetShortcutText()));
  dict.Set("ntpPromoDismiss", l10n_util::GetStringUTF16(IDS_NTP_PROMO_DISMISS));
  dict.Set("ntpPromoMenu",
           l10n_util::GetStringUTF16(IDS_NTP_PROMO_MENU_TOOLTIP));
  dict.Set("ntpPromoMenuA11yLabel",
           l10n_util::GetStringUTF16(IDS_NTP_PROMO_MENU_A11Y_LABEL));

  // Homepage links (such as the brandmark) use `googleBaseUrl`, whereas Search
  // pages use `googleSearchBaseUrl` so they load on the same host as the
  // default search engine's search pages.
  GURL google_base_url = GURL(TemplateURLServiceFactory::GetForProfile(profile)
                                  ->search_terms_data()
                                  .GoogleBaseURLValue());
  dict.Set("googleBaseUrl", google_base_url.spec());
  const GURL google_search_base_url =
      ApplyGoogleSearchHostOverrideForProfile(*profile, google_base_url);
  dict.Set("googleSearchBaseUrl", google_search_base_url.spec());

  GURL threads_url = google_search_base_url.Resolve("/search");
  threads_url = net::AppendQueryParameter(threads_url, "udm", kAIMDisplayMode);
  threads_url = net::AppendQueryParameter(
      threads_url, "aep",
      base::NumberToString(omnibox::DESKTOP_CHROME_NTP_THREADS_ENTRY_POINT));
  threads_url =
      net::AppendQueryParameter(threads_url, "atvm", kAIMThreadsVisibilityMode);
  threads_url = lens::AppendInvocationSourceParamToURL(
      threads_url, lens::LensOverlayInvocationSource::kNtpContextualQuery,
      /*is_contextual_tasks=*/true);
  dict.Set("threadsUrl", threads_url.spec());

  GURL expanded_lhs_url = google_search_base_url.Resolve(kLhsRelativeUrl);
  expanded_lhs_url = net::AppendQueryParameter(expanded_lhs_url, "atvm",
                                               kAIMThreadsVisibilityMode);
  expanded_lhs_url = net::AppendQueryParameter(expanded_lhs_url, "csui",
                                               kAIMConversationalSearchUI);
  expanded_lhs_url = net::AppendQueryParameter(
      expanded_lhs_url, lens::kLanguageCodeParameterKey,
      g_browser_process->GetApplicationLocale());
  if (auto forced_host = contextual_tasks::GetForcedEmbeddedPageHost()) {
    expanded_lhs_url = forced_host->ApplyToUrl(expanded_lhs_url);
  }
  dict.Set("expandedLhsUrl", expanded_lhs_url.spec());

  dict.Set("ntpShortcutsReorderEnabled",
           base::FeatureList::IsEnabled(ntp_features::kNtpShortcutsReorder));
  dict.Set("maxTilesInCollapsedState",
           ntp_features::GetMaxTilesInCollapsedState());
  dict.Set("maxShortcutsInExpandedState",
           ntp_features::GetMaxShortcutsInExpandedState());
  dict.Set("maxMostVisitedTilesInExpandedState",
           ntp_features::GetMaxMostVisitedTilesInExpandedState());
  dict.Set("maxEnterpriseShortcuts", ntp_features::GetMaxEnterpriseShortcuts());

  dict.Set("energyEffectEnabled",
           base::FeatureList::IsEnabled(ntp_features::kEnergyEffect));
  dict.Set("energyEffectVariant",
           base::FeatureList::IsEnabled(ntp_features::kEnergyEffect)
               ? ntp_features::kEnergyEffectVariantParam.GetName(
                     ntp_features::kEnergyEffectVariantParam.Get())
               : std::string());
  dict.Set("energyEffectAnimationEnabled",
           base::FeatureList::IsEnabled(ntp_features::kEnergyEffectAnimation));
  dict.Set(
      "contextMenuAnimationLimitingEnabled",
      base::FeatureList::IsEnabled(omnibox::kContextMenuAnimationLimiting));
  bool ntp_next_features_enabled =
      ntp_realbox::IsNtpRealboxNextEnabled(profile) &&
      base::FeatureList::IsEnabled(ntp_features::kNtpNextFeatures);
  dict.Set("ntpNextFeaturesEnabled", ntp_next_features_enabled);
  dict.Set("oneGoogleBarEnabled",
           base::FeatureList::IsEnabled(ntp_features::kNtpOneGoogleBar));
  dict.Set("shortcutsEnabled",
           base::FeatureList::IsEnabled(ntp_features::kNtpShortcuts));
  dict.Set("logoEnabled", base::FeatureList::IsEnabled(ntp_features::kNtpLogo));
  dict.Set("animatedDoodlesEnabled",
           base::FeatureList::IsEnabled(ntp_features::kNtpAnimatedDoodles));
  dict.Set("doodleMuralsEnabled",
           base::FeatureList::IsEnabled(ntp_features::kNtpDoodleMurals));
  dict.Set("useGoogleLogo26", UseGoogleLogo26());
  dict.Set(
      "modulesLoadTimeout",
      static_cast<int>(ntp_features::GetModulesLoadTimeout().InMilliseconds()));
  dict.Set("modulesMaxColumnCount", ntp_features::GetModulesMaxColumnCount());
  dict.Set("widgetPlatformDefaultPresetId", ntp::kClassicWidgetPresetId);
  dict.Set("widgetPlatformRowHeight",
           ntp_features::kNtpWidgetPlatformRowHeightParam.Get());
  dict.Set("multipleLoadedModulesMaxModuleInstanceCount",
           ntp_features::GetMultipleLoadedModulesMaxModuleInstanceCount());
  dict.Set("mostRelevantTabResumptionAllowFaviconServerFallback",
           base::FeatureList::IsEnabled(
               ntp_features::
                   kNtpMostRelevantTabResumptionAllowFaviconServerFallback));
  dict.Set(
      "mostRelevantTabResumptionModuleFallbackToHost",
      base::FeatureList::IsEnabled(
          ntp_features::kNtpMostRelevantTabResumptionModuleFallbackToHost));
  dict.Set("footerEnabled",
           base::FeatureList::IsEnabled(ntp_features::kNtpFooter));
  // The inline footer uses `NewTabFooterHandlerFactory`, which has no binder
  // on Android. A request for it there terminates the renderer.
  // TODO(b/601593642): Implement for Android.
#if BUILDFLAG(IS_ANDROID)
  bool ntp_1p_footer_redesign_enabled = false;
#else
  bool ntp_1p_footer_redesign_enabled =
      base::FeatureList::IsEnabled(ntp_features::kNtpFooter) &&
      base::FeatureList::IsEnabled(ntp_features::kNtp1PFooterRedesign);
#endif  // BUILDFLAG(IS_ANDROID)
  dict.Set("ntp1PFooterRedesignEnabled", ntp_1p_footer_redesign_enabled);
  dict.Set(
      "showCustomizeButton",
      base::FeatureList::IsEnabled(ntp_features::kNtpCustomizeWebUiAndroid) ||
          !BUILDFLAG(IS_ANDROID));
  dict.Set("isAndroid", static_cast<bool>(BUILDFLAG(IS_ANDROID)));
  // On Android `webkitSpeechRecognition` is backed by `SpeechRecognitionImpl`,
  // which owns the microphone itself. The shared composebox voice search UI
  // uses this to simulate the audio wave and to interpret cumulative result
  // snapshots. Kept separate from `isAndroid` so that voice behavior can be
  // decoupled from Android-specific composebox styling.
  dict.Set("androidSpeechRecognition",
           static_cast<bool>(BUILDFLAG(IS_ANDROID)));

  dict.Set("ntpRealboxNextEnabled",
           ntp_realbox::IsNtpRealboxNextEnabled(profile));
  // Fusebox being enabled on the NTP is the same as realbox next being
  // enabled. Add this param for reusable components that shouldn't rely on NTP
  // specific booleans.
  dict.Set("isFuseboxEnabled", ntp_realbox::IsNtpRealboxNextEnabled(profile));
  dict.Set("searchboxCyclingPlaceholders",
           ntp_realbox::IsNtpRealboxNextEnabled(profile) &&
               base::FeatureList::IsEnabled(
                   ntp_realbox::kNtpRealboxCyclingPlaceholders));
  dict.Set("multiLineEnabled", ntp_realbox::IsNtpRealboxNextEnabled(profile) &&
                                   ntp_realbox::kMultiLineEnabled.Get());
  dict.Set("caretAnimationEnabled",
           base::FeatureList::IsEnabled(ntp_features::kNtpAnimatedCaret));
  dict.Set(
      "voiceSearchCoherenceSearchboxEnabled",
      base::FeatureList::IsEnabled(omnibox::kVoiceSearchCoherenceSearchbox));
  dict.Set(
      "voiceSearchCoherenceAnySearchboxExperimentEnabled",
      SearchboxHandler::GetVoiceSearchCoherenceAnySearchboxExperimentEnabled());
  dict.Set("voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled",
           omnibox::kVoiceSearchCoherenceSearchboxWithLiveTranscription.Get());
  dict.Set("voiceSearchCoherenceRealboxAutoEndpointEnabled",
           omnibox::kVoiceSearchCoherenceRealboxAutoEndpoint.Get());
  dict.Set("voiceSearchCoherenceRealboxHelperTextEnabled",
           omnibox::kVoiceSearchCoherenceRealboxHelperText.Get());

  static constexpr webui::LocalizedString kStrings[] = {
      {"doneButton", IDS_DONE},
      {"dismissButton", IDS_NTP_DISMISS},
      {"title", IDS_NEW_TAB_TITLE},
      {"undo", IDS_NEW_TAB_UNDO_THUMBNAIL_REMOVE},
      {"controlledSettingPolicy", IDS_CONTROLLED_SETTING_POLICY},

      {"moduleInactivityRemovalMsg", IDS_NTP_MODULE_INACTIVITY_REMOVAL},
      {"modulesInactivityRemovalMsg", IDS_NTP_MODULES_INACTIVITY_REMOVAL},

      // Customize button and dialog.
      {"colorPickerLabel", IDS_NTP_CUSTOMIZE_COLOR_PICKER_LABEL},
      {"hueSliderTitle", IDS_NTP_CUSTOMIZE_COLOR_HUE_SLIDER_TITLE},
      {"hueSliderAriaLabel", IDS_NTP_CUSTOMIZE_COLOR_HUE_SLIDER_ARIA_LABEL},
      {"customizeButton", IDS_NTP_CUSTOMIZE_BUTTON_LABEL},
      {"customizeThisPage", IDS_NTP_CUSTOM_BG_CUSTOMIZE_NTP_LABEL},

      // Wallpaper search.
      {"customizeThisPageWallpaperSearch",
       IDS_NTP_CUSTOM_BG_CUSTOMIZE_NTP_WALLPAPER_SEARCH_LABEL},
      {"wallpaperSearchButton", IDS_NTP_WALLPAPER_SEARCH_PAGE_HEADER},

      // Voice search.
      // TODO(crbug.com/328827188): Consider moving the voice search overlay
      // code (here and elsewhere) into the searchbox directories or a new
      // component.
      {"audioError", IDS_NEW_TAB_VOICE_AUDIO_ERROR},
      {"close", IDS_NTP_CLOSE},
      {"languageError", IDS_NEW_TAB_VOICE_LANGUAGE_ERROR},
      {"learnMore", IDS_LEARN_MORE},
      {"learnMoreA11yLabel", IDS_NEW_TAB_VOICE_LEARN_MORE_ACCESSIBILITY_LABEL},
      {"networkError", IDS_NEW_TAB_VOICE_NETWORK_ERROR},
      {"noTranslation", IDS_NEW_TAB_VOICE_NO_TRANSLATION},
      {"noVoice", IDS_NEW_TAB_VOICE_NO_VOICE},
      {"otherError", IDS_NEW_TAB_VOICE_OTHER_ERROR},
      {"speak", IDS_NEW_TAB_VOICE_READY},
      {"tryAgain", IDS_NEW_TAB_VOICE_TRY_AGAIN},
      {"waiting", IDS_NEW_TAB_VOICE_WAITING},

      // Lens image search.
      // TODO(crbug.com/328827188): Consider moving the Lens upload dialog code
      // (here and elsewhere) into the searchbox directories or a new component.
      {"lensSearchUploadDialogCloseButtonLabel",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_CLOSE_BUTTON_LABEL},
      {"lensSearchUploadDialogTitle",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_TITLE_SHORT},
      {"lensSearchUploadDialogDragTitle",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_DRAG_TITLE},
      {"lensSearchUploadDialogUploadFileTitle",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_UPLOAD_FILE_TITLE},
      {"lensSearchUploadDialogOrText", IDS_LENS_SEARCH_UPLOAD_DIALOG_OR_TEXT},
      {"lensSearchUploadDialogTextPlaceholder",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_TEXT_PLACEHOLDER},
      {"lensSearchUploadDialogSearchButtonLabel",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_SEARCH_BUTTON_LABEL},
      {"lensSearchUploadDialogDragDropTitle",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_DRAG_DROP_TITLE},
      {"lensSearchUploadDialogLoadingText",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_LOADING_TEXT},
      {"lensSearchUploadDialogOfflineText",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_OFFLINE_TEXT},
      {"lensSearchUploadDialogOfflineSubtitleText",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_OFFLINE_SUBTITLE_TEXT},
      {"lensSearchUploadDialogOfflineButtonLabel",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_OFFLINE_BUTTON_LABEL},
      {"lensSearchUploadDialogErrorFileType",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_ERROR_FILE_TYPE},
      {"lensSearchUploadDialogErrorFileSize",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_ERROR_FILE_SIZE},
      {"lensSearchUploadDialogErrorMultipleFiles",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_ERROR_MULTIPLE_FILES},
      {"lensSearchUploadDialogValidationErrorScheme",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_VALIDATION_ERROR_SCHEME},
      {"lensSearchUploadDialogValidationErrorConformance",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_VALIDATION_ERROR_CONFORMANCE},
      {"lensSearchUploadDialogErrorMultipleUrls",
       IDS_LENS_SEARCH_UPLOAD_DIALOG_ERROR_MULTIPLE_URLS},

      // Logo/doodle.
      {"copyLink", IDS_NTP_DOODLE_SHARE_DIALOG_COPY_LABEL},
      {"doodleLink", IDS_NTP_DOODLE_SHARE_DIALOG_LINK_LABEL},
      {"email", IDS_NTP_DOODLE_SHARE_DIALOG_MAIL_LABEL},
      {"facebook", IDS_NTP_DOODLE_SHARE_DIALOG_FACEBOOK_LABEL},
      {"shareDoodle", IDS_NTP_DOODLE_SHARE_LABEL},
      {"twitter", IDS_NTP_DOODLE_SHARE_DIALOG_TWITTER_LABEL},

      // Theme.
      {"themeCreatedBy", IDS_NEW_TAB_ATTRIBUTION_INTRO},
      {"themeManagedDialogTitle", IDS_NTP_THEME_MANAGED_DIALOG_TITLE},
      {"themeManagedDialogBody", IDS_NTP_THEME_MANAGED_DIALOG_BODY},
      {"ok", IDS_OK},

      // Modules.
      {"dismissModuleToastMessage", IDS_NTP_MODULES_DISMISS_TOAST_MESSAGE},
      {"disableModuleToastMessage", IDS_NTP_MODULES_DISABLE_TOAST_MESSAGE},
      {"moduleHeaderMoreActionsMenu", IDS_NTP_MODULE_HEADER_MORE_ACTIONS_MENU},
      {"moduleHeaderCardSizeLabel", IDS_NTP_MODULE_HEADER_CARD_SIZE_LABEL},
      {"moduleHeaderCardSizeOption", IDS_NTP_MODULE_HEADER_CARD_SIZE_OPTION},
      {"moduleHeaderCardSizeOptionAriaLabel",
       IDS_NTP_MODULE_HEADER_CARD_SIZE_OPTION_ARIA_LABEL},
      {"moduleResizedAnnouncement", IDS_NTP_MODULE_RESIZED_ANNOUNCEMENT},
      {"moduleHeaderCustomizeWidgetsButtonText",
       IDS_NTP_MODULE_HEADER_CUSTOMIZE_WIDGETS_BUTTON_TEXT},
      {"moduleHeaderRemoveFromPageButtonText",
       IDS_NTP_MODULE_HEADER_REMOVE_FROM_PAGE_BUTTON_TEXT},
      {"moduleInfoButtonTitle", IDS_NTP_MODULES_INFO_BUTTON_TITLE},
      {"modulesDismissButtonText", IDS_NTP_MODULES_DISMISS_BUTTON_TEXT},
      {"modulesDisableButtonText", IDS_NTP_MODULES_DISABLE_BUTTON_TEXT},
      {"modulesDisableButtonTextV2", IDS_NTP_MODULES_DISABLE_BUTTON_TEXT_V2},
      {"modulesCustomizeButtonText", IDS_NTP_MODULES_CUSTOMIZE_BUTTON_TEXT},
      {"modulesTasksInfo", IDS_NTP_MODULES_TASKS_INFO},
      {"modulesDisableToastMessage",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_DISABLE_TOAST_MESSAGE},
      {"modulesDriveDisableButtonText",
       IDS_NTP_MODULES_DRIVE_DISABLE_BUTTON_TEXT},
      {"modulesDriveDisableButtonTextV2",
       IDS_NTP_MODULES_DRIVE_DISABLE_BUTTON_TEXT_V2},
      {"modulesDriveMoreActionsButtonText",
       IDS_NTP_MODULES_DRIVE_MORE_ACTIONS_BUTTON_TEXT},
      {"modulesDriveSentence", IDS_NTP_MODULES_DRIVE_NAME},
      {"modulesFilesSentence", IDS_NTP_MODULES_FILES_SENTENCE},
      {"modulesDummyLower", IDS_NTP_MODULES_DUMMY_LOWER},
      {"modulesDriveTitle", IDS_NTP_MODULES_DRIVE_NAME},
      {"modulesDriveTitleV2", IDS_NTP_MODULES_DRIVE_NAME},
      {"modulesDriveInfo", IDS_NTP_MODULES_DRIVE_INFO},
      {"modulesDriveSeeMore", IDS_NTP_MODULES_DRIVE_SEE_MORE},
      {"modulesDriveSeeMoreAcc", IDS_NTP_MODULES_DRIVE_SEE_MORE_ACCNAME},
      {"modulesDriveOpenDrive", IDS_NTP_MODULES_DRIVE_OPEN_DRIVE},
      {"modulesDriveYesterday", IDS_NTP_MODULES_DRIVE_YESTERDAY},
      {"modulesDriveEarlierThisWeek", IDS_NTP_MODULES_DRIVE_EARLIER_THIS_WEEK},
      {"modulesDriveLastWeek", IDS_NTP_MODULES_DRIVE_LAST_WEEK},
      {"modulesDriveEarlierThisMonth",
       IDS_NTP_MODULES_DRIVE_EARLIER_THIS_MONTH},
      {"modulesDriveEarlier", IDS_NTP_MODULES_DRIVE_EARLIER},
      {"modulesFilesZeroStateTitle", IDS_NTP_MODULES_FILES_ZERO_STATE_TITLE},
      {"modulesFilesZeroStateText", IDS_NTP_MODULES_FILES_ZERO_STATE_TEXT},
      {"modulesMicrosoftFilesInfo", IDS_NTP_MODULES_MICROSOFT_FILES_INFO},
      {"modulesMicrosoftFilesName", IDS_NTP_MODULES_MICROSOFT_FILES_NAME},
      {"modulesMicrosoftFilesDisableButtonText",
       IDS_NTP_MODULES_MICROSOFT_FILES_DISABLE_BUTTON_TEXT},
      {"modulesDummyTitle", IDS_NTP_MODULES_DUMMY_TITLE},
      {"modulesDismissForHoursButtonText",
       IDS_NTP_MODULES_DISMISS_FOR_HOURS_BUTTON_TEXT},
      {"modulesDismissForDaysButtonText",
       IDS_NTP_MODULES_DISMISS_FOR_DAYS_BUTTON_TEXT},
      {"modulesGoogleCalendarDismissToastMessage",
       IDS_NTP_MODULES_GOOGLE_CALENDAR_DISMISS_TOAST_MESSAGE},
      {"modulesGoogleCalendarDisableToastMessage",
       IDS_NTP_MODULES_GOOGLE_CALENDAR_DISABLE_TOAST_MESSAGE},
      {"moduleGoogleCalendarInfo", IDS_NTP_MODULES_GOOGLE_CALENDAR_INFO},
      {"modulesGoogleCalendarMoreActions",
       IDS_NTP_MODULES_GOOGLE_CALENDAR_MORE_ACTIONS},
      {"modulesGoogleCalendarTitle", IDS_NTP_MODULES_GOOGLE_CALENDAR_TITLE},
      {"modulesGoogleCalendarDisableButtonText",
       IDS_NTP_MODULES_GOOGLE_CALENDAR_DISABLE_BUTTON_TEXT},
      {"modulesMicrosoftSignOutButtonText",
       IDS_NTP_MODULES_MICROSOFT_SIGN_OUT_BUTTON_TEXT},
      {"modulesOutlookCalendarTitle", IDS_NTP_MODULES_OUTLOOK_CALENDAR_TITLE},
      {"modulesOutlookCalendarDisableButtonText",
       IDS_NTP_MODULES_OUTLOOK_CALENDAR_DISABLE_BUTTON_TEXT},
      {"modulesOutlookCalendarDismissToastMessage",
       IDS_NTP_MODULES_OUTLOOK_CALENDAR_DISMISS_TOAST_MESSAGE},
      {"modulesOutlookCalendarInfo", IDS_NTP_MODULES_OUTLOOK_CALENDAR_INFO},
      {"modulesCalendarJoinMeetingButtonText",
       IDS_NTP_MODULES_CALENDAR_JOIN_MEETING_BUTTON_TEXT},
      {"modulesCalendarJoinButtonText",
       IDS_NTP_MODULES_CALENDAR_JOIN_BUTTON_TEXT},
      {"modulesCalendarJoinMeetingButtonAcc",
       IDS_NTP_MODULES_CALENDAR_JOIN_MEETING_BUTTON_ACCNAME},
      {"modulesCalendarInProgress", IDS_NTP_MODULES_CALENDAR_IN_PROGRESS},
      {"modulesCalendarInXMin", IDS_NTP_MODULES_CALENDAR_IN_X_MIN},
      {"modulesCalendarInXHr", IDS_NTP_MODULES_CALENDAR_IN_X_HR},
      {"modulesCalendarUntilTime", IDS_NTP_MODULES_CALENDAR_UNTIL_TIME},
      {"modulesCalendarConferenceMeet",
       IDS_NTP_MODULES_CALENDAR_CONFERENCE_MEET},
      {"modulesCalendarConferenceTeams",
       IDS_NTP_MODULES_CALENDAR_CONFERENCE_TEAMS},
      {"modulesCalendarConferenceZoom",
       IDS_NTP_MODULES_CALENDAR_CONFERENCE_ZOOM},
      {"modulesCalendarSeeMore", IDS_NTP_MODULES_CALENDAR_SEE_MORE},
      {"modulesCalendarSeeMoreAcc", IDS_NTP_MODULES_CALENDAR_SEE_MORE_ACCNAME},
      {"modulesCalendarOpenCalendar", IDS_NTP_MODULES_CALENDAR_OPEN_CALENDAR},
      {"modulesCalendarZeroStateTitle",
       IDS_NTP_MODULES_CALENDAR_ZERO_STATE_TITLE},
      {"modulesCalendarZeroStateText",
       IDS_NTP_MODULES_CALENDAR_ZERO_STATE_TEXT},
      {"modulesCalendarZeroStateTodayTitle",
       IDS_NTP_MODULES_CALENDAR_ZERO_STATE_TODAY_TITLE},
      {"modulesCalendarZeroStateNextTomorrowText",
       IDS_NTP_MODULES_CALENDAR_ZERO_STATE_NEXT_TOMORROW_TEXT},
      {"modulesCalendarZeroStateNextDayText",
       IDS_NTP_MODULES_CALENDAR_ZERO_STATE_NEXT_DAY_TEXT},
      {"modulesCalendarAlsoAt", IDS_NTP_MODULES_CALENDAR_ALSO_AT},
      {"modulesCalendarMoreAtTime", IDS_NTP_MODULES_CALENDAR_MORE_AT_TIME},
      {"modulesKaleidoscopeTitle", IDS_NTP_MODULES_KALEIDOSCOPE_TITLE},
      {"modulesTasksInfoTitle", IDS_NTP_MODULES_SHOPPING_TASKS_INFO_TITLE},
      {"modulesTasksInfoClose", IDS_NTP_MODULES_SHOPPING_TASKS_INFO_CLOSE},
      {"modulesJourneysShowAll", IDS_NTP_MODULES_SHOW_ALL},
      {"modulesJourneysInfo", IDS_NTP_MODULES_HISTORY_CLUSTERS_INFO},
      {"modulesHistoryDoneButton",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_DONE_BUTTON},
      {"modulesHistoryWithDiscountInfo",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_WITH_DISCOUNT_INFO},
      {"modulesHistoryResumeBrowsingTitle",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_RESUME_BROWSING},
      {"modulesHistoryResumeBrowsingForTitle",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_RESUME_BROWSING_FOR},
      {"modulesThisTypeOfCardText",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_DISABLE_TOAST_NAME},
      {"modulesJourneyDisable",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_DISABLE_DROPDOWN_TEXT},
      {"modulesJourneysDismissButton",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_DISMISS_BUTTON},
      {"modulesJourneysShowAllButton",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_SHOW_ALL_BUTTON},
      {"modulesJourneysShowAllAcc", IDS_ACCNAME_SHOW_ALL},
      {"modulesJourneysSearchSuggAcc", IDS_ACCNAME_SEARCH_SUGG},
      {"modulesJourneysBookmarked",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_BOOKMARKED},
      {"modulesJourneysOpenAllInNewTabGroupButtonText",
       IDS_NTP_MODULES_HISTORY_CLUSTERS_OPEN_ALL_IN_NEW_TAB_GROUP_BUTTON_TEXT},
      {"modulesMoreActions", IDS_NTP_MODULES_MORE_ACTIONS},
      {"modulesSetupListDisableToastMessage",
       IDS_NTP_MODULES_SETUP_LIST_DISABLE_TOAST_MESSAGE},
      {"modulesSetupListDismissToastMessage",
       IDS_NTP_MODULES_SETUP_LIST_DISMISS_TOAST_MESSAGE},
      {"modulesSetupListInfo", IDS_NTP_MODULES_SETUP_LIST_INFO},
      {"modulesSetupListTitle", IDS_NTP_MODULES_SETUP_LIST_TITLE},
      {"modulesTabResumptionDismissButton",
       IDS_NTP_MODULES_TAB_RESUMPTION_DISMISS_BUTTON},
      {"modulesTabResumptionTitle",
       IDS_NTP_MODULES_MOST_RELEVANT_TAB_RESUMPTION_TITLE},
      {"modulesTabResumptionInfo", IDS_NTP_MODULES_TAB_RESUMPTION_INFO},
      {"modulesTabResumptionMultiDismiss",
       IDS_NTP_MODULES_TAB_RESUMPTION_MULTI_DISMISS},
      {"modulesTabResumptionSingleDismiss",
       IDS_NTP_MODULES_TAB_RESUMPTION_SINGLE_DISMISS},
      {"modulesTabResumptionDevicePrefix",
       IDS_NTP_MODULES_TAB_RESUMPTION_DEVICE_PREFIX},
      {"modulesTabResumptionZeroStateTitle",
       IDS_NTP_MODULES_TAB_RESUMPTION_ZERO_STATE_TITLE},
      {"modulesTabResumptionZeroStateText",
       IDS_NTP_MODULES_TAB_RESUMPTION_ZERO_STATE_TEXT},
      {"modulesTabResumptionSeeAllTabs",
       IDS_NTP_MODULES_TAB_RESUMPTION_SEE_ALL_TABS},
      {"modulesTabResumptionEarlierToday",
       IDS_NTP_MODULES_TAB_RESUMPTION_EARLIER_TODAY},
      {"modulesTabResumptionWidgetMoreCount",
       IDS_NTP_MODULES_TAB_RESUMPTION_WIDGET_MORE_COUNT},
      {"modulesMostRelevantTabResumptionDismissAll",
       IDS_NTP_MODULES_MOST_RELEVANT_TAB_RESUMPTION_DISMISS_BUTTON},
      {"modulesMostRelevantTabResumptionTitle",
       IDS_NTP_MODULES_MOST_RELEVANT_TAB_RESUMPTION_TITLE},
      {"modulesMostRelevantTabResumptionSeeMore",
       IDS_NTP_MODULES_MOST_RELEVANT_TAB_RESUMPTION_SEE_MORE},
      {"modulesMostRelevantTabResumptionSeeMoreAcc",
       IDS_NTP_MODULES_MOST_RELEVANT_TAB_RESUMPTION_SEE_MORE_ACCNAME},
      {"modulesMostRelevantTabResumptionMostRecent",
       IDS_TAB_RESUME_DECORATORS_MOST_RECENT},
      {"modulesMostRelevantTabResumptionFrequentlyVisited",
       IDS_TAB_RESUME_DECORATORS_FREQUENTLY_VISITED},
      {"modulesMostRelevantTabResumptionVisitedXAgo",
       IDS_TAB_RESUME_DECORATORS_VISITED_X_AGO},
      {"modulesMicrosoftAuthName",
       IDS_NTP_MODULES_MICROSOFT_AUTHENTICATION_NAME},
      {"modulesMicrosoftAuthDisable",
       IDS_NTP_MICROSOFT_AUTHENTICATION_DISABLE_BUTTON_TEXT},
      {"modulesMicrosoftAuthDismiss",
       IDS_NTP_MICROSOFT_AUTHENTICATION_DISMISS_BUTTON_TEXT},
      {"modulesMicrosoftAuthHeading", IDS_NTP_MICROSOFT_AUTHENTICATION_HEADING},
      {"modulesMicrosoftAuthSubheading",
       IDS_NTP_MICROSOFT_AUTHENTICATION_SUBHEADING},
      {"modulesMicrosoftAuthSignIn",
       IDS_NTP_MICROSOFT_AUTHENTICATION_SIGN_IN_BUTTON_TEXT},
      {"modulesTabGroupsDismissToastMessage",
       IDS_NTP_MODULES_TAB_GROUPS_DISMISS_TOAST_MESSAGE},
      {"modulesTabGroupsDisableToastMessage",
       IDS_NTP_MODULES_TAB_GROUPS_DISABLE_TOAST_MESSAGE},
      {"modulesTabGroupsInfo", IDS_NTP_MODULES_TAB_GROUPS_INFO},
      {"modulesTabGroupsCreateNewTabGroup", IDS_CREATE_NEW_TAB_GROUP},
      {"modulesTabGroupsTitle", IDS_NTP_MODULES_TAB_GROUPS_TITLE},
      {"modulesTabGroupsZeroStateTitle",
       IDS_NTP_MODULES_TAB_GROUPS_ZERO_STATE_TITLE},
      {"modulesTabGroupsZeroStateText",
       IDS_NTP_MODULES_TAB_GROUPS_ZERO_STATE_TEXT},
      {"modulesTabGroupsRecentlyUsed",
       IDS_NTP_MODULES_TAB_GROUPS_RECENTLY_USED},
      {"modulesTabGroupsWidgetZeroStateTitle",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_ZERO_STATE_TITLE},
      {"modulesTabGroupsWidgetZeroStateText",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_ZERO_STATE_TEXT},
      {"modulesTabGroupsWidgetNewTabGroup", IDS_NEW_TAB_GROUP},
      {"modulesTabGroupsWidgetOpenHere",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_OPEN_HERE},
      {"modulesTabGroupsWidgetOpenElsewhere",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_OPEN_ELSEWHERE},
      {"modulesTabGroupsWidgetClosedJustNow",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_CLOSED_JUST_NOW},
      {"modulesTabGroupsWidgetThisComputer",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_THIS_COMPUTER},
      {"modulesTabGroupsWidgetGoTo", IDS_NTP_MODULES_TAB_GROUPS_WIDGET_GO_TO},
      {"modulesTabGroupsWidgetReopen",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_REOPEN},
      {"modulesTabGroupsWidgetCloseGroup",
       IDS_TAB_GROUP_HEADER_CXMENU_CLOSE_GROUP},
      {"modulesTabGroupsWidgetRename",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_RENAME},
      {"modulesTabGroupsWidgetDeleteGroup",
       IDS_TAB_GROUP_HEADER_CXMENU_DELETE_GROUP},
      {"modulesTabGroupsWidgetRenameDialogTitle",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_RENAME_DIALOG_TITLE},
      {"modulesTabGroupsWidgetRenameInputLabel",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_RENAME_INPUT_LABEL},
      {"modulesTabGroupsWidgetCancel", IDS_CANCEL},
      {"modulesTabGroupsWidgetSave", IDS_SAVE},
      {"modulesTabGroupsWidgetRowMeta",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_ROW_META},
      {"modulesTabGroupsWidgetRowAriaLabel",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_ROW_ARIA_LABEL},
      {"modulesTabGroupsWidgetClosedSummary",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_CLOSED_SUMMARY},
      {"modulesTabGroupsWidgetClosedAnnouncement",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_CLOSED_ANNOUNCEMENT},
      {"modulesTabGroupsWidgetReopenedAnnouncement",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_REOPENED_ANNOUNCEMENT},
      {"modulesTabGroupsWidgetRenamedAnnouncement",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_RENAMED_ANNOUNCEMENT},
      {"modulesTabGroupsWidgetGoToAction",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_GO_TO_ACTION},
      {"modulesTabGroupsWidgetReopenAction",
       IDS_NTP_MODULES_TAB_GROUPS_WIDGET_REOPEN_ACTION},
      {"modulesLaunchpadTitle", IDS_NTP_MODULES_LAUNCHPAD_TITLE},
      {"modulesLaunchpadZeroStateGreeting",
       IDS_NTP_MODULES_LAUNCHPAD_ZERO_STATE_GREETING},
      {"modulesChromeShortcutsTitle", IDS_NTP_MODULES_CHROME_SHORTCUTS_TITLE},
      {"modulesChromeShortcutsEdit", IDS_NTP_MODULES_CHROME_SHORTCUTS_EDIT},
      {"modulesChromeShortcutsReset", IDS_NTP_MODULES_CHROME_SHORTCUTS_RESET},

      // Widget platform onboarding.
      {"widgetPlatformOnboardingCurrentPreset",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_CURRENT_PRESET},
      {"widgetPlatformOnboardingDescription",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_DESCRIPTION},
      {"widgetPlatformOnboardingDisableButton",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_DISABLE_BUTTON},
      {"widgetPlatformOnboardingDismissedToast",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_DISMISSED_TOAST},
      {"widgetPlatformOnboardingEyebrow",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_EYEBROW},
      {"widgetPlatformOnboardingKeepPresetButton",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_KEEP_PRESET_BUTTON},
      {"widgetPlatformOnboardingKeptToast",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_KEPT_TOAST},
      {"widgetPlatformOnboardingSwitchBackButton",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_SWITCH_BACK_BUTTON},
      {"widgetPlatformOnboardingSwitchedToast",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_SWITCHED_TOAST},
      {"widgetPlatformOnboardingTitle",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_TITLE},
      {"widgetPlatformOnboardingTryPresetButton",
       IDS_NTP_WIDGET_PLATFORM_ONBOARDING_TRY_PRESET_BUTTON},

      // Widget platform browse widgets empty state.
      {"browseWidgetsTitle", IDS_NTP_WIDGET_PLATFORM_BROWSE_WIDGETS_TITLE},
      {"browseWidgetsDescription",
       IDS_NTP_WIDGET_PLATFORM_BROWSE_WIDGETS_DESCRIPTION},
      {"browseWidgetsButtonLabel",
       IDS_NTP_WIDGET_PLATFORM_BROWSE_WIDGETS_BUTTON},
      {"browseWidgetsDismissAriaLabel",
       IDS_NTP_WIDGET_PLATFORM_BROWSE_WIDGETS_DISMISS_ARIA_LABEL},
      {"browseWidgetsDismissedToast",
       IDS_NTP_WIDGET_PLATFORM_BROWSE_WIDGETS_DISMISSED_TOAST},

      // Recently closed widget.
      {"widgetsRecentlyClosedTitle", IDS_NTP_WIDGET_RECENTLY_CLOSED_TITLE},
      {"widgetsRecentlyClosedZeroStateHeading",
       IDS_NTP_WIDGET_RECENTLY_CLOSED_ZERO_STATE_BODY_HEADING},
      {"widgetsRecentlyClosedZeroStateDescription",
       IDS_NTP_WIDGET_RECENTLY_CLOSED_ZERO_STATE_BODY_DESCRIPTION},
      {"widgetsRecentlyClosedOpenHistory",
       IDS_NTP_WIDGET_RECENTLY_CLOSED_OPEN_HISTORY},
      {"widgetsRecentlyClosedReopen", IDS_NTP_WIDGET_RECENTLY_CLOSED_REOPEN},
      {"widgetsRecentlyClosedReopened",
       IDS_NTP_WIDGET_RECENTLY_CLOSED_REOPENED},

      // Widget platform sign-in prompts.
      {"widgetSignInButton", IDS_NTP_WIDGET_SIGN_IN_BUTTON},
      {"modulesCalendarSignInHeading",
       IDS_NTP_MODULES_CALENDAR_SIGN_IN_HEADING},
      {"modulesCalendarSignInDescription",
       IDS_NTP_MODULES_CALENDAR_SIGN_IN_DESCRIPTION},
      {"modulesDriveSignInHeading", IDS_NTP_MODULES_DRIVE_SIGN_IN_HEADING},
      {"modulesDriveSignInDescription",
       IDS_NTP_MODULES_DRIVE_SIGN_IN_DESCRIPTION},
      {"modulesTabResumptionSignInHeading",
       IDS_NTP_MODULES_TAB_RESUMPTION_SIGN_IN_HEADING},
      {"modulesTabResumptionSignInDescription",
       IDS_NTP_MODULES_TAB_RESUMPTION_SIGN_IN_DESCRIPTION},

      // Open windows widget.
      {"widgetsOpenWindowsTitle", IDS_NTP_WIDGET_OPEN_WINDOWS_TITLE},
      {"widgetsOpenWindowsOpenNewWindow",
       IDS_NTP_WIDGET_OPEN_WINDOWS_OPEN_NEW_WINDOW},
      {"widgetsOpenWindowsMoreWindows",
       IDS_NTP_WIDGET_OPEN_WINDOWS_MORE_WINDOWS},

      {"mobilePromoDescription", IDS_NTP_MOBILE_PROMO_DESCRIPTION},
      {"mobilePromoHeader", IDS_NTP_MOBILE_PROMO_HEADER},
      {"mobilePromoQrCode", IDS_NTP_MOBILE_PROMO_QR_CODE_LABEL},

      // Threads rail.
      {"aimThreadsCloseSidebarLabel", IDS_NTP_THREADS_CLOSE_SIDEBAR_LABEL},
      {"aimThreadsGoogleSearchLabel", IDS_NTP_THREADS_GOOGLE_SEARCH_LABEL},
      {"aimThreadsHistoryLabel", IDS_NTP_THREADS_HISTORY_LABEL},
      {"aimThreadsNewSearchLabel", IDS_NTP_THREADS_NEW_SEARCH_LABEL},
      {"aimThreadsOfflineDescription", IDS_NTP_THREADS_OFFLINE_DESCRIPTION},
      {"aimThreadsOfflineTitle", IDS_NTP_THREADS_OFFLINE_TITLE},
      {"aimThreadsRetryLabel", IDS_NTP_THREADS_RETRY_LABEL},

      // Webstore toast.
      {"webstoreThemesToastMessage", IDS_NTP_WEBSTORE_TOAST_MESSAGE},
      {"webstoreThemesToastButtonText", IDS_NTP_WEBSTORE_TOAST_BUTTON_TEXT},

      // Widget platform preset chip.
      {"presetChipAriaLabel", IDS_NTP_PRESET_CHIP_ARIA_LABEL},
      {"presetMenuEditedLabel", IDS_NTP_PRESET_MENU_EDITED_LABEL},
      {"presetMenuManageAction", IDS_NTP_PRESET_MENU_MANAGE_ACTION},

      // Widget platform focus mode toggle.
      {"focusModeToggleAriaLabel", IDS_NTP_FOCUS_MODE_TOGGLE_ARIA_LABEL},
      {"focusModeLabel", IDS_NTP_FOCUS_MODE_LABEL},
      {"startModeLabel", IDS_NTP_START_MODE_LABEL},

      // New Tab Footer.
      {"backgroundAttributionDesc",
       IDS_NEW_TAB_FOOTER_BACKGROUND_ATTRIBUTION_ARIA_DESC},
      {"backgroundAttributionText",
       IDS_NEW_TAB_FOOTER_BACKGROUND_ATTRIBUTION_TEXT},
      {"managementLinkDesc", IDS_OPENS_MANAGEMENT_PAGE},
  };

  for (const auto& str : kStrings) {
    dict.Set(str.name, l10n_util::GetStringUTF8(str.id));
  }

  dict.Set("showDriveModuleSeeMoreLink",
           base::FeatureList::IsEnabled(ntp_features::kNtpDriveModuleLink));

  bool microsoft_module_enabled = IsMicrosoftModuleEnabledForProfile(profile);
  dict.Set("microsoftModuleEnabled", microsoft_module_enabled);
  dict.Set("modulesReloadable", microsoft_module_enabled);
  dict.Set("waitToLoadModules", microsoft_module_enabled);

  // ComposeBox LoadTimeData
  auto composebox_config =
      ntp_composebox::FeatureConfig::Get().config.composebox();
  const std::string image_mime_types =
      composebox_config.image_upload().mime_types_allowed();
  dict.Set("composeboxImageFileTypes", image_mime_types);
  dict.Set("lensSendRawFileMediaTypesEnabled",
           lens::features::IsLensSendRawFileMediaTypesEnabled());
  dict.Set("lensBypassCompressionForC2pa",
           base::FeatureList::IsEnabled(
               lens::features::kLensBypassCompressionForC2pa));
  dict.Set("lensBypassCompressionForC2paIgnorePixelLimit",
           base::FeatureList::IsEnabled(
               lens::features::kLensBypassCompressionForC2paIgnorePixelLimit));
  dict.Set("lensDesktopImageUploadParamsEnabled",
           lens::features::IsLensDesktopImageUploadParamsEnabled());
  dict.Set("lensDesktopImageUploadJpegQuality",
           lens::features::GetLensDesktopImageUploadJpegQuality());
  dict.Set("lensDesktopNtpImageUploadMaxArea",
           lens::features::GetLensDesktopNtpImageUploadMaxArea());
  const std::string attachment_mime_types =
      composebox_config.attachment_upload().mime_types_allowed();
  dict.Set("composeboxAttachmentFileTypes", attachment_mime_types);
  dict.Set("composeboxFileMaxSize",
           composebox_config.attachment_upload().max_size_bytes());
  dict.Set("composeboxSource",
           contextual_search::ContextualSearchMetricsRecorder::
               ContextualSearchSourceToString(
                   contextual_search::ContextualSearchSource::kNewTabPage));

  auto* service = AimEligibilityServiceFactory::GetForProfile(profile);
  bool aim_eligible = service && service->IsAimEligible();

  dict.Set("searchboxShowComposeEntrypoint",
           (aim_eligible || ntp_composebox::IsNtpComposeboxEnabled(profile)));

  dict.Set("ntpRealboxDynamicAiModeButton",
           ntp_realbox::IsNtpRealboxNextEnabled(profile) &&
               base::FeatureList::IsEnabled(
                   ntp_realbox::kNtpRealboxDynamicAiModeButton));
  dict.Set("ntpRealboxDynamicAiModeButtonPreventEarlyPaint",
           base::FeatureList::IsEnabled(
               ntp_realbox::kNtpRealboxDynamicAiModeButtonPreventEarlyPaint));

  if (ntp_realbox::IsNtpRealboxNextEnabled(profile)) {
    if (base::FeatureList::IsEnabled(
            ntp_realbox::kNtpRealboxCyclingPlaceholders)) {
      dict.Set("searchBoxPlaceholder",
               l10n_util::GetStringUTF8(
                   IDS_NTP_SEARCH_BOX_DYNAMIC_PLACEHOLDER_ASK_GOOGLE));
    } else {
      switch (ntp_realbox::kSteadyPlaceholder.Get()) {
        case ntp_realbox::PlaceholderText::ASK_OR_TYPE:
          dict.Set("searchBoxPlaceholder",
                   l10n_util::GetStringFUTF16(
                       IDS_WEBUI_OMNIBOX_PLACEHOLDER_TEXT, u"Google"));
          break;
        case ntp_realbox::PlaceholderText::ASK:
          dict.Set("searchBoxPlaceholder",
                   l10n_util::GetStringUTF8(
                       IDS_NTP_SEARCH_BOX_DYNAMIC_PLACEHOLDER_ASK_GOOGLE));
          break;
        default:
          NOTREACHED();
      }
    }

  } else {
    dict.Set("searchBoxPlaceholder",
             l10n_util::GetStringUTF8(IDS_GOOGLE_SEARCH_BOX_EMPTY_HINT_MD));
  }

  dict.Set("keepMenuOpenOnTabSelectForRealbox",
           omnibox::kKeepMenuOpenOnTabSelectForRealbox.Get());
  dict.Set("composeboxShowContextMenu", ntp_composebox::kShowContextMenu.Get());
  dict.Set("composeboxShowContextMenuTabPreviews",
           ntp_composebox::kShowContextMenuTabPreviews.Get());
  dict.Set("composeboxSkillsEnabled",
           base::FeatureList::IsEnabled(omnibox::kComposeboxSkillsNtp));
  dict.Set(
      "contextManagementInComposeboxEnabled",
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox));
  dict.Set(
      "tabFaviconChipsToCoinsEnabled",
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) &&
          base::FeatureList::IsEnabled(omnibox::kTabFaviconChipsToCoins) &&
          !omnibox::IsTabChipsInComposeboxEnabled());
  dict.Set("searchboxShowComposebox",
           ntp_composebox::IsNtpComposeboxEnabled(profile));
  dict.Set("composeboxContextMenuTooltipsEnabled",
           omnibox::IsContextMenuTooltipsInComposeboxEnabled());
  dict.Set("composeboxShowZps", true);
  dict.Set("composeboxShowTypedSuggest",
           ntp_composebox::kShowComposeboxTypedSuggest.Get());
  dict.Set("composeboxShowImageSuggest",
           ntp_composebox::kShowComposeboxImageSuggestions.Get());
  dict.Set("composeboxRichImageSuggestionsEnabled",
           base::FeatureList::IsEnabled(
               omnibox::kComposeboxRichImageSuggestionsRealbox));
  dict.Set("composeboxSmartComposeEnabled",
           ntp_composebox::kShowSmartCompose.Get());

  // The left-hand side (LHS) threads rail embeds AI Mode content, so it is only
  // shown to AIM eligible users.
  const omnibox::LhsRailConfig* lhs_rail_config =
      service ? service->GetLhsRailConfig() : nullptr;
  const bool enable_threads_rail =
      IsThreadsRailEnabled(aim_eligible, lhs_rail_config != nullptr);
  dict.Set("enableThreadsRail", enable_threads_rail);
  dict.Set("enableThreadsRailBrandmarkOverlay",
           enable_threads_rail &&
               base::FeatureList::IsEnabled(
                   ntp_features::kNtpThreadsRailBrandmarkOverlay));
  dict.Set("threadsRailLoadTimeoutMs",
           ntp_features::kNtpThreadsRailLoadTimeoutMsParam.Get());
  dict.Set("threadsRailPreloadDebounceMs",
           ntp_features::kNtpThreadsRailPreloadDebounceMsParam.Get());
  if (enable_threads_rail && lhs_rail_config) {
    base::DictValue lhs_rail_config_dict;
    base::ListValue items_list;
    const url::Origin google_base_origin = url::Origin::Create(google_base_url);
    for (const auto& item : lhs_rail_config->lhs_items()) {
      base::DictValue item_dict;
      // `icon_svg` and `dark_icon_svg` are untrusted server-supplied markup;
      // WebUI consumers must render them in a non-script-executing context
      // (e.g., CSS `mask-image` or `background-image` `data:image/svg+xml` URI)
      // rather than injecting raw markup into the DOM.
      item_dict.Set("iconSvg", item.icon_svg());
      if (!item.dark_icon_svg().empty()) {
        item_dict.Set("darkIconSvg", item.dark_icon_svg());
      }
      item_dict.Set("iconRenderMode",
                    static_cast<int>(item.icon_render_mode()));
      item_dict.Set("name", item.name());
      item_dict.Set("clientAction",
                    static_cast<int>(item.click_action().client_action()));
      item_dict.Set("placement", static_cast<int>(item.placement()));
      const std::string_view relative_url =
          item.click_action().link().relative_url();
      // Ensure `relative_url` is a root-relative path (not an absolute URL or
      // a scheme-relative `"//"` / `"/\\"` authority override) and resolves
      // to the same origin as `google_base_url`.
      if (relative_url.starts_with("/") && !relative_url.starts_with("//") &&
          !relative_url.starts_with("/\\")) {
        GURL target_url = google_base_url.Resolve(relative_url);
        if (target_url.is_valid() && target_url.SchemeIsHTTPOrHTTPS() &&
            google_base_origin.IsSameOriginWith(target_url)) {
          if (target_url.path() == "/search") {
            target_url =
                ApplyGoogleSearchHostOverrideForProfile(*profile, target_url);
          }
          item_dict.Set("targetUrl", target_url.spec());
        }
      }
      items_list.Append(std::move(item_dict));
    }
    lhs_rail_config_dict.Set("items", std::move(items_list));
    // Number of placeholder menu item rows (icon + label) that the expanded LHS
    // ghost loader renders when `LhsRailConfig.ghost_loader_menu_item_count` is
    // unset or non-positive. Matches the two items (New thread, Search threads)
    // the expanded LHS always shows.
    static constexpr int kDefaultGhostLoaderMenuItemCount = 2;
    // Defensive upper bound on `ghost_loader_menu_item_count`, so that an
    // unexpected server value cannot fill the ghost loader with menu rows.
    static constexpr int kMaxGhostLoaderMenuItemCount = 8;
    const int ghost_loader_menu_item_count =
        lhs_rail_config->ghost_loader_menu_item_count();
    lhs_rail_config_dict.Set("ghostLoaderMenuItemCount",
                             ghost_loader_menu_item_count > 0
                                 ? std::min(ghost_loader_menu_item_count,
                                            kMaxGhostLoaderMenuItemCount)
                                 : kDefaultGhostLoaderMenuItemCount);
    dict.Set("lhsRailConfig", std::move(lhs_rail_config_dict));
  }

  // Action Chips LoadTimeData
  bool add_tab_upload_delay_on_action_chip_click =
      ntp_features::kAddTabUploadDelayOnActionChipClick.Get();
  dict.Set("addTabUploadDelayOnActionChipClick",
           add_tab_upload_delay_on_action_chip_click);
  dict.Set("actionChipsEnabled", action_chips::AreActionChipsEligible(profile));
  dict.Set("ntpSmallActionChipsEnabled",
           action_chips::IsScaledActionChipsSmallEnabled());
  dict.Set("ntpSmallActionChipsUncappedWidthEnabled",
           base::FeatureList::IsEnabled(
               ntp_features::kNtpScaledActionChipsUncappedWidth));

  // User education browser promos.
#if BUILDFLAG(IS_ANDROID)
  // TODO(b/502297163): Implement for Android.
  constexpr bool kBrowserPromosEnabled = false;
#else
  constexpr bool kBrowserPromosEnabled = true;
#endif  // BUILDFLAG(IS_ANDROID)
  dict.Set("browserPromosEnabled", kBrowserPromosEnabled);

  dict.Set("composeboxPersistentAimButton",
           base::FeatureList::IsEnabled(
               omnibox::kComposeboxPersistentAimButtonRealbox));
  dict.Set(
      "composeboxRealboxOutsideClick",
      base::FeatureList::IsEnabled(omnibox::kComposeboxRealboxOutsideClick));
  dict.Set("composeboxPersistentAimButtonWithX",
           base::FeatureList::IsEnabled(
               omnibox::kComposeboxPersistentAimButtonWithX));
  dict.Set("dynamicAimFulfillmentEnabled",
           omnibox::IsDynamicAimFulfillmentEnabledForRealbox());

  dict.Merge(MostVisitedHandler::GetWebUIDataSourceDict());
  dict.Merge(SearchboxHandler::GetWebUIDataSourceDict(
      profile, {.enable_voice_search = true,
                .enable_lens_search = profile->GetPrefs()->GetBoolean(
                    prefs::kLensDesktopNTPSearchEnabled),
                .session_allows_drag_and_drop = session_allows_drag_and_drop}));

// TODO(b/502297163): Implement for Android.
#if BUILDFLAG(IS_ANDROID)
  bool wallpaper_search_button_enabled = false;
#else
  bool wallpaper_search_button_enabled =
      base::FeatureList::IsEnabled(ntp_features::kNtpWallpaperSearchButton) &&
      customize_chrome::IsWallpaperSearchEnabledForProfile(profile);
#endif
  dict.Set("wallpaperSearchButtonEnabled", wallpaper_search_button_enabled);
// TODO(b/502297163): Implement for Android.
#if BUILDFLAG(IS_ANDROID)
  bool should_animate_wallpaper_search_button = false;
#else
  int wallpaper_search_animation_shown_threshold =
      ntp_features::GetWallpaperSearchButtonAnimationShownThreshold();
  // Animate the button if the threshold is negative (unconditional) or if the
  // button has has been shown less times than the threshold.
  bool should_animate_wallpaper_search_button =
      wallpaper_search_animation_shown_threshold < 0 ||
      wallpaper_search_animation_shown_threshold >=
          profile->GetPrefs()->GetInteger(
              prefs::kNtpWallpaperSearchButtonShownCount);
#endif
  dict.Set("wallpaperSearchButtonAnimationEnabled",
           wallpaper_search_button_enabled &&
               base::FeatureList::IsEnabled(
                   ntp_features::kNtpWallpaperSearchButtonAnimation) &&
               should_animate_wallpaper_search_button);
  dict.Set("wallpaperSearchButtonHideCondition",
           ntp_features::GetWallpaperSearchButtonHideCondition());

  return dict;
}

base::DictValue BuildNavigationLoadTimeData(
    Profile* profile,
    const std::vector<ModuleIdDetail>& module_id_details) {
  base::DictValue update;
  update.Set("modulesEnabled",
             HasModulesEnabled(module_id_details,
                               IdentityManagerFactory::GetForProfile(profile)));
  update.Set("widgetPlatformEnabled",
             IsWidgetPlatformEnabled(profile->GetPrefs()));
  update.Set("isSignedIn", IsSignedInForWidgets(profile));
  update.Set("focusModeEnabled", ntp::IsFocusModeEnabled(profile->GetPrefs()));
  update.Set("browseWidgetsDismissed",
             profile->GetPrefs()->GetBoolean(
                 ntp_prefs::kNtpWidgetPlatformBrowseWidgetsDismissed));

  // Used to split NTP request timing metrics by startup and non-startup loads.
  update.Set("ntpLoadDuringStartup",
             !AfterStartupTaskUtils::IsBrowserStartupComplete());

#if !BUILDFLAG(IS_ANDROID)
  update.Set("launchpadCanActOnWeb",
             launchpad::LaunchpadService::CanActOnWeb(profile));
  update.Set("launchpadDebuggingDocUrl",
             GetLaunchpadUrl(module_id_details,
                             launchpad::features::kDebuggingDocUrl));
  update.Set(
      "launchpadBugReportUrl",
      GetLaunchpadUrl(module_id_details, launchpad::features::kBugReportUrl));
#else
  update.Set("launchpadCanActOnWeb", false);
  update.Set("launchpadDebuggingDocUrl", "");
  update.Set("launchpadBugReportUrl", "");
#endif  // !BUILDFLAG(IS_ANDROID)
  update.Set("launchpadFeedbackUrl",
             GetLaunchpadUrl(module_id_details,
                             ntp_features::kNtpLaunchpadFeedbackUrlParam));
  update.Set("userGivenName", GetUserGivenName(profile));

  return update;
}

base::DictValue BuildBackgroundColorLoadTimeData(
    const content::WebContents* web_contents) {
  base::DictValue update;
  const ui::ColorProvider& color_provider = web_contents->GetColorProvider();
  update.Set("backgroundColor",
             skia::SkColorToHexString(
                 color_provider.GetColor(kColorNewTabPageBackground)));
  return update;
}

base::DictValue BuildCustomBackgroundImageLoadTimeData(Profile* profile) {
  base::DictValue update;
  auto* ntp_custom_background_service =
      NtpCustomBackgroundServiceFactory::GetForProfile(profile);
  auto custom_background_url =
      (ntp_custom_background_service
           ? ntp_custom_background_service->GetCustomBackground()
           : std::optional<CustomBackground>())
          .value_or(CustomBackground())
          .custom_background_url;
  url::UriComponentEncoder encoded_url(custom_background_url.spec());
  update.Set(
      "backgroundImageUrl",
      encoded_url.view().length() > 0
          ? base::StrCat(
                {"chrome-untrusted://new-tab-page/custom_background_image?url=",
                 encoded_url.view()})
          : "");
  return update;
}

}  // namespace ntp
