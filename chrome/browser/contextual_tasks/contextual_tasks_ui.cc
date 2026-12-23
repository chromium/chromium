// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"

#include "base/base64.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_split.h"
#include "base/uuid.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_search_session_finder.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_auto_suggestion_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_composebox_handler.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_composebox_handler_interface.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_page_handler.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_post_rearchitecture.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/entry_point_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/site_exclusion_detail.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/search_engines/ui_thread_search_terms_data.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/plural_string_provider.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/contextual_tasks_resources.h"
#include "chrome/grit/contextual_tasks_resources_map.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_tasks/public/account_utils.h"
#include "components/contextual_tasks/public/context_decoration_params.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/contextual_tasks/public/utils.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/logger.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/primary_account_access_token_fetcher.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_deduplication/url_deduplication_helper.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/invalidate_type.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/content_features.h"
#include "extensions/buildflags/buildflags.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/backoff_entry.h"
#include "net/base/url_util.h"
#include "net/http/http_response_headers.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/css/preferred_color_scheme.mojom.h"
#include "third_party/lens_server_proto/aim_communication.pb.h"
#include "ui/base/device_form_factor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/webui/buildflags.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#include "ui/webui/webui_util.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/flags/android/chrome_feature_list.h"
#else
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_query_flow_router.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/browser/ui/views/user_education/browser_help_bubble.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_layout_css_helper.h"
#include "chrome/grit/webui_toolbar_shared_resources.h"
#include "chrome/grit/webui_toolbar_shared_resources_map.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/omnibox/browser/searchbox.mojom-forward.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/resource/resource_scale_factor.h"
#endif

#if !BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/grit/guest_view_shared_resources_map.h"  // nogncheck
#endif  // !BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
#include "chrome/browser/ui/webui/favicon_source.h"
#endif

namespace {

void UpdateDarkModePreferenceForWebContents(content::WebContents* wc,
                                            bool use_dark) {
  blink::web_pref::WebPreferences prefs = wc->GetOrCreateWebPreferences();
  prefs.preferred_color_scheme =
      use_dark ? blink::mojom::PreferredColorScheme::kDark
               : blink::mojom::PreferredColorScheme::kLight;
  wc->SetWebPreferences(prefs);
}

bool IsUserFeedbackAllowed(Profile* profile) {
#if BUILDFLAG(IS_ANDROID)
  return profile->GetPrefs()->GetBoolean(prefs::kUserFeedbackAllowed);
#else
  return true;
#endif
}

std::string GetEncodedHandshakeMessage() {
  return base::Base64Encode(contextual_tasks::GetSerializedHandshakeMessage());
}

void AddDefaultZeroStateStrings(base::DictValue& dict) {
  dict.Set("friendlyZeroStateTitle",
           l10n_util::GetStringUTF16(
               IDS_AI_MODE_FRIENDLY_ZERO_STATE_TITLE_WITHOUT_NAME));
  dict.Set("friendlyZeroStateSubtitle", "");
  dict.Set("friendlyZeroStateGaiaName", "");
  dict.Set("friendlyZeroStateTitleBeforeName", "");
  dict.Set("friendlyZeroStateTitleAfterName", "");
}

void AddZeroStateStrings(base::DictValue& dict, Profile* profile) {
  if (!profile || !g_browser_process || !g_browser_process->profile_manager()) {
    AddDefaultZeroStateStrings(dict);
    return;
  }

  // The greeting uses the Chrome profile's GAIA name, which sticks around after
  // the user signs out of Google on the web (Chrome may keep the primary
  // account signed in, possibly in a paused state). Only greet the user by name
  // while the primary account is signed in on the web, so that a panel rebuilt
  // after a web sign-out shows the generic signed-out zero state instead.
  if (!contextual_tasks::IsSignedInToBrowserAndWeb(
          IdentityManagerFactory::GetForProfile(profile))) {
    AddDefaultZeroStateStrings(dict);
    return;
  }

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile->GetPath());
  if (!entry) {
    AddDefaultZeroStateStrings(dict);
    return;
  }

  std::u16string gaia_name = entry->GetGAIANameToDisplay();
  if (gaia_name.empty()) {
    AddDefaultZeroStateStrings(dict);
    return;
  }

  std::vector<size_t> offsets;
  const std::u16string full_string = l10n_util::GetStringFUTF16(
      IDS_AI_MODE_FRIENDLY_ZERO_STATE_TITLE, {gaia_name}, &offsets);
  std::vector<std::u16string> parts = base::SplitStringUsingSubstr(
      full_string, u"<br>", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  dict.Set("friendlyZeroStateTitle", parts.empty() ? u"" : parts[0]);

  if (offsets.size() == 1 && !parts.empty() &&
      offsets[0] + gaia_name.length() <= parts[0].length()) {
    dict.Set("friendlyZeroStateGaiaName", gaia_name);
    dict.Set("friendlyZeroStateTitleBeforeName",
             parts[0].substr(0, offsets[0]));
    dict.Set("friendlyZeroStateTitleAfterName",
             parts[0].substr(offsets[0] + gaia_name.length()));
  } else {
    // Fallback to default behavior if name replacement fails.
    dict.Set("friendlyZeroStateGaiaName", "");
    dict.Set("friendlyZeroStateTitleBeforeName", "");
    dict.Set("friendlyZeroStateTitleAfterName", "");
  }
  dict.Set("friendlyZeroStateSubtitle", parts.size() > 1 ? parts[1] : u"");
}

void AddContextMenuItemEligibilityLoadTimeData(base::DictValue& dict,
                                               Profile* profile) {
  AimEligibilityService* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  bool is_aim_eligible =
      aim_eligibility_service && aim_eligibility_service->IsAimEligible();
  dict.Set("isAimEligible", is_aim_eligible);

  if (aim_eligibility_service &&
      aim_eligibility_service->GetSearchboxConfig()->has_hint_text()) {
    dict.Set("searchboxComposePlaceholder",
             aim_eligibility_service->GetSearchboxConfig()->hint_text());
  } else {
    dict.Set("searchboxComposePlaceholder",
             l10n_util::GetStringUTF16(
                 IDS_CONTEXTUAL_TASKS_COMPOSEBOX_PLACEHOLDER_TEXT));
  }
}

std::string EntryPointToString(omnibox::ChromeAimEntryPoint entry_point) {
  switch (entry_point) {
    case omnibox::DESKTOP_CHROME_COBROWSE_PINNED_TOOLBAR_BUTTON:
      return "toolbar";
    case omnibox::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION:
      return "omnibox_action";
    case omnibox::DESKTOP_CHROME_COBROWSE_OMNIBOX_TAB_SEARCH:
      return "omnibox_tab_search";
    case omnibox::DESKTOP_CHROME_COBROWSE_OMNIBOX_CONTEXTUAL_SUGGESTION:
      return "omnibox_contextual_suggestion";
    case omnibox::DESKTOP_CHROME_COBROWSE_OMNIBOX_POPUP_BUTTON:
      return "omnibox_popup_button";
    case omnibox::DESKTOP_CHROME_PAGE_CONTEXT_MENU_ASK_GOOGLE:
      return "page_context_menu";
    case omnibox::DESKTOP_CHROME_APP_MENU_ASK_GOOGLE:
      return "app_menu";
    case omnibox::DESKTOP_CHROME_CHROMNIENT_HOMEWORK_ACTION_CHIP:
      return "homework_action_chip";
    default:
      return "unknown";
  }
}

}  // namespace

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(ContextualTasksUI,
                                      kSmartTabSharingMenuItemElementId);

bool ContextualTasksUI::AreUrlsEqual(const GURL& a, const GURL& b) {
  if (a == b) {
    return true;
  }

  if (a.host() != b.host()) {
    return false;
  }

  GURL::Replacements replacements;
  replacements.ClearQuery();
  if (a.ReplaceComponents(replacements) != b.ReplaceComponents(replacements)) {
    return false;
  }

  std::vector<std::pair<std::string_view, std::string_view>> a_params;
  for (net::QueryIterator it(a); !it.IsAtEnd(); it.Advance()) {
    a_params.emplace_back(it.GetKey(), it.GetValue());
  }

  std::vector<std::pair<std::string_view, std::string_view>> b_params;
  for (net::QueryIterator it(b); !it.IsAtEnd(); it.Advance()) {
    b_params.emplace_back(it.GetKey(), it.GetValue());
  }

  if (a_params.size() != b_params.size()) {
    return false;
  }

  std::sort(a_params.begin(), a_params.end());
  std::sort(b_params.begin(), b_params.end());

  return a_params == b_params;
}

ContextualTasksUI::ContextualTasksUI(content::WebUI* web_ui)
    : contextual_tasks::ContextualTasksUIBase(web_ui),
      auto_suggestion_manager_(
          std::make_unique<
              contextual_tasks::ContextualTasksAutoSuggestionManager>()),
      ui_service_(contextual_tasks::ContextualTasksUiServiceFactory::
                      GetForBrowserContext(
                          web_ui->GetWebContents()->GetBrowserContext())),
      contextual_tasks_service_(
          contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
              Profile::FromBrowserContext(
                  web_ui->GetWebContents()->GetBrowserContext()))) {
  Profile* profile = Profile::FromWebUI(web_ui);

#if !BUILDFLAG(IS_ANDROID)
  // This hints the IPH system to use the webui help bubble factory. It is
  // necessary to avoid floating a Views bubble when side paneled (cobrowse)
  // because the webui modal dialog can only work well with a help bubble
  // when it is part of the dialog's DOM in the browser "top layer".
  ForceWebUIHelpBubbles::CreateForWebContents(web_ui->GetWebContents());
  if (auto* forced =
          ForceWebUIHelpBubbles::FromWebContents(web_ui->GetWebContents())) {
    forced->SetForceWebUIForAnchors({kSmartTabSharingMenuItemElementId});
  }
#endif

  // In MPArch, a single webcontents is used to host multiple frame trees rather
  // than having a separate webcontents for each. In that case there's no need
  // to wait for a webcontents to be created as they all live in the same one
  // that is hosting the webui. Attach the nav observer to this contents
  // directly.
  if (base::FeatureList::IsEnabled(features::kGuestViewMPArch)) {
    nav_observer_ = std::make_unique<FrameNavObserver>(
        web_ui->GetWebContents(), ui_service_, contextual_tasks_service_, this);
  } else {
    inner_web_contents_creation_observer_ =
        std::make_unique<InnerFrameCreationObvserver>(
            web_ui->GetWebContents(),
            base::BindRepeating(&ContextualTasksUI::OnInnerWebContentsCreated,
                                weak_ptr_factory_.GetWeakPtr()),
            base::BindRepeating(&ContextualTasksUI::ResetEmbeddedPage,
                                weak_ptr_factory_.GetWeakPtr()));
  }

#if BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
  content::URLDataSource::Add(
      profile, std::make_unique<FaviconSource>(
                   profile, chrome::FaviconUrlFormat::kFavicon2));
#endif

  host_zoom_map_subscription_ =
      content::HostZoomMap::GetDefaultForBrowserContext(profile)
          ->AddZoomLevelChangedCallback(base::BindRepeating(
              &ContextualTasksUI::OnZoomLevelChanged, base::Unretained(this)));
  content::WebUIDataSource* source = RegisterWebUIDataSource(profile);

  AddInitialTaskStateToDataSource(source,
                                  web_ui->GetWebContents()->GetVisibleURL());

  std::string task_id_str;
  if (net::GetValueForKeyInQuery(web_ui->GetWebContents()->GetVisibleURL(),
                                 contextual_tasks::kTaskQueryParam,
                                 &task_id_str)) {
    base::Uuid task_id = base::Uuid::ParseLowercase(task_id_str);
    if (task_id.is_valid()) {
      task_id_ = task_id;
    }
  }

  const GURL& url = web_ui->GetWebContents()->GetVisibleURL();
  const bool is_dark_mode =
      contextual_tasks::ShouldUseDarkMode(web_ui->GetWebContents(), url);
  source->AddBoolean("darkMode", is_dark_mode);
  UpdateDarkModePreferenceForWebContents(web_ui->GetWebContents(),
                                         is_dark_mode);

  // Overwrite searchbox strings with actual session state if composebox is
  // enabled.
#if BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
  // Add required resources for the searchbox.
  bool session_allows_drag_and_drop = false;
  if (auto* session_handle = GetOrCreateContextualSessionHandle()) {
    session_allows_drag_and_drop =
        session_handle->CheckSearchContentSharingSettings(profile->GetPrefs());
  }

  source->AddLocalizedStrings(SearchboxHandler::GetWebUIDataSourceDict(
      profile, {.enable_voice_search = true,
                .session_allows_drag_and_drop = session_allows_drag_and_drop}));
#if !BUILDFLAG(IS_ANDROID)
  std::optional<lens::LensOverlayInvocationSource> invocation_source;
  if (auto* browser = GetBrowser()) {
    if (auto* active_tab = browser->GetActiveTabInterface()) {
      if (auto* controller = LensSearchController::From(active_tab)) {
        invocation_source = controller->invocation_source();
      }
    }
  }
  source->AddBoolean("clearAllInputsWhenSubmittingQuery",
                     ShouldClearAllInputsOnSubmit(invocation_source));
#endif
#endif  // BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)

  // Determine and cache tab input support on initialization.
  are_tab_inputs_supported_on_init_ =
      contextual_tasks::IsTabSharingEligible(profile);

  // Determine and cache contextual tasks eligibility on initialization. This
  // prevents the expand button from dynamically appearing or changing state
  // mid-session, avoiding a jarring user experience.
  is_contextual_tasks_eligible_on_init_ =
      contextual_tasks::EntryPointEligibilityManager::IsEligible(profile);
  is_signed_in_on_page_load_ =
      ui_service_ && ui_service_->IsSignedInToBrowserWithValidCredentials();

#if !BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  auto bindings = web_ui->GetBindings();
  bindings.Put(content::BindingsPolicyValue::kSlimWebView);
  web_ui->SetBindings(bindings);
#endif  // !BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  contextual_tasks_service_observation_.Observe(contextual_tasks_service_);
}

ContextualTasksUI::~ContextualTasksUI() = default;

content::WebUIDataSource* ContextualTasksUI::RegisterWebUIDataSource(
    Profile* profile) {
  content::WebUIDataSource* source =
      contextual_tasks::ContextualTasksUIBase::RegisterWebUIDataSource(profile);
  source->AddLocalizedStrings(GetContextualTasksLoadTimeData(profile));

#if !BUILDFLAG(IS_ANDROID)
  // Exposes shared components under "shared/*" (e.g.,
  // shared/permission_chip.js)
  source->AddResourcePaths(kWebuiToolbarSharedResources);
#endif

  return source;
}

base::DictValue ContextualTasksUI::GetContextualTasksLoadTimeData(
    Profile* profile) {
  base::DictValue dict;

  static constexpr webui::LocalizedString kLocalizedStrings[] = {
      {"askGFirstRunTitle",
       IDS_CONTEXTUAL_TASKS_FIRST_RUN_EXPERIENCE_SHORT_TITLE},
      {"askGFirstRunBody", IDS_LENS_COBROWSE_CURRENT_TAB_IPH_DESCRIPTION},
      {"close", IDS_CLOSE},
      {"closeTooltip", IDS_CONTEXTUAL_TASKS_SIDE_PANEL_CLOSE_TOOL_TIP},
      {"contextTooltip", IDS_CONTEXTUAL_TASKS_SIDE_PANEL_CONTEXT_TOOL_TIP},
      {"continueThread", IDS_CONTEXTUAL_TASKS_CONTINUE_THREAD_MESSAGE},
      {"feedback", IDS_LENS_SEND_FEEDBACK},
      {"help", IDS_CONTEXTUAL_TASKS_MENU_HELP},
      {"learnMore", IDS_LEARN_MORE},
      {"moreOptionsTooltip",
       IDS_CONTEXTUAL_TASKS_SIDE_PANEL_MORE_OPTIONS_TOOL_TIP},
      {"myActivity", IDS_CONTEXTUAL_TASKS_MENU_MY_ACTIVITY},
      {"newThreadTooltip", IDS_CONTEXTUAL_TASKS_SIDE_PANEL_NEW_THREAD_TOOL_TIP},
      {"openInNewTab", IDS_CONTEXTUAL_TASKS_MENU_OPEN_IN_NEW_TAB},
      {"pinTooltip", IDS_SIDE_PANEL_HEADER_PIN_BUTTON_TOOLTIP},
      {"reopenTab", IDS_CONTEXTUAL_TASKS_REOPEN_TABS_BUTTON_TEXT},
      {"sourcesMenuTitle", IDS_CONTEXTUAL_TASKS_SOURCES_MENU_TITLE},
      {"threadHistoryTooltip",
       IDS_CONTEXTUAL_TASKS_SIDE_PANEL_HISTORY_TOOL_TIP},
      {"title", IDS_CONTEXTUAL_TASKS_AI_MODE_TITLE},
      {"unpinTooltip", IDS_SIDE_PANEL_HEADER_UNPIN_BUTTON_TOOLTIP},
      {"onboardingTitle", IDS_CONTEXTUAL_TASKS_FIRST_RUN_EXPERIENCE_TITLE},
      {"onboardingBody", IDS_CONTEXTUAL_TASKS_FIRST_RUN_EXPERIENCE_DESCRIPTION},
      {"onboardingLink", IDS_CONTEXTUAL_TASKS_FIRST_RUN_EXPERIENCE_LEARN_MORE},
      {"onboardingAcceptButton",
       IDS_CONTEXTUAL_TASKS_FIRST_RUN_EXPERIENCE_ACCEPT_BUTTON},
      {"oauthErrorDialogTitle", IDS_CONTEXTUAL_TASKS_OAUTH_ERROR_DIALOG_TITLE},
      {"oauthErrorDialogBody", IDS_CONTEXTUAL_TASKS_OAUTH_ERROR_DIALOG_BODY},
      {"oauthErrorDialogReloadButton",
       IDS_CONTEXTUAL_TASKS_OAUTH_ERROR_DIALOG_RELOAD_BUTTON},
      {"stsTryItTurnOn", IDS_STS_IPH_TRY_IT_TURN_ON},
      {"stsTryItNotNow", IDS_STS_IPH_TRY_IT_NOT_NOW},
      {"stsDefaultOnLink", IDS_STS_IPH_DEFAULT_ON_LINK},
      {"stsDefaultOnBodyEnd", IDS_STS_IPH_DEFAULT_ON_BODY_END},
      {"stsDefaultOnTurnOn", IDS_STS_IPH_DEFAULT_ON_TURN_ON},
      {"stsDefaultOnNotNow", IDS_STS_IPH_DEFAULT_ON_NOT_NOW},
#if !BUILDFLAG(IS_ANDROID)
      {"composeboxHintTextLensOverlay",
       IDS_LENS_COMPOSEBOX_HINT_TEXT_SELECT_PAGE},
#endif
      {"lensRegionChipLabel", IDS_CONTEXTUAL_TASKS_LENS_REGION_CHIP_LABEL},
      {"lensRegionChipDismissLabel",
       IDS_CONTEXTUAL_TASKS_LENS_REGION_CHIP_DISMISS_LABEL},
      {"lensRegionChipDismissA11yLabel",
       IDS_CONTEXTUAL_TASKS_LENS_REGION_CHIP_DISMISS_LABEL},
  };

  for (const auto& str : kLocalizedStrings) {
    dict.Set(str.name, l10n_util::GetStringUTF16(str.id));
  }

#if BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
  // Add required resources for the searchbox (default values for startup).
  bool session_allows_drag_and_drop = false;
  dict.Merge(SearchboxHandler::GetWebUIDataSourceDict(
      profile, {.enable_voice_search = true,
                .session_allows_drag_and_drop = session_allows_drag_and_drop}));
  dict.Set("composeboxSmartTabSharingSupported", !BUILDFLAG(IS_ANDROID));
#endif  // BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)

  int stsDefaultOnHeaderId = IDS_STS_IPH_DEFAULT_ON_HEADER;
  int stsDefaultOnBodyId = IDS_STS_IPH_DEFAULT_ON_BODY;
  switch (contextual_tasks::kSmartTabSharingIphDefaultOnOption.Get()) {
    case contextual_tasks::SmartTabSharingIphDefaultOnOption::kIphDefaultOnV1:
      stsDefaultOnHeaderId = IDS_STS_IPH_DEFAULT_ON_HEADER;
      stsDefaultOnBodyId = IDS_STS_IPH_DEFAULT_ON_BODY;
      break;
    case contextual_tasks::SmartTabSharingIphDefaultOnOption::kIphDefaultOnV2:
      stsDefaultOnHeaderId = IDS_STS_IPH_DEFAULT_ON_HEADER_V2;
      stsDefaultOnBodyId = IDS_STS_IPH_DEFAULT_ON_BODY_V2;
      break;
  }
  dict.Set("stsDefaultOnHeader",
           l10n_util::GetStringUTF16(stsDefaultOnHeaderId));
  dict.Set("stsDefaultOnBody", l10n_util::GetStringUTF16(stsDefaultOnBodyId));

  int stsTryItHeaderId = IDS_STS_IPH_TRY_IT_HEADER;
  int stsTryItBodyId = IDS_STS_IPH_TRY_IT_BODY;
  switch (contextual_tasks::kSmartTabSharingIphTryItPromoOption.Get()) {
    case contextual_tasks::SmartTabSharingIphTryItPromoOption::kIphTryItPromoV1:
      stsTryItHeaderId = IDS_STS_IPH_TRY_IT_HEADER;
      stsTryItBodyId = IDS_STS_IPH_TRY_IT_BODY;
      break;
    case contextual_tasks::SmartTabSharingIphTryItPromoOption::kIphTryItPromoV2:
      stsTryItHeaderId = IDS_STS_IPH_TRY_IT_HEADER_V2;
      stsTryItBodyId = IDS_STS_IPH_TRY_IT_BODY_V2;
      break;
  }
  dict.Set("stsTryItHeader", l10n_util::GetStringUTF16(stsTryItHeaderId));
  dict.Set("stsTryItBody", l10n_util::GetStringUTF16(stsTryItBodyId));

  dict.Set("lensSearchButtonLabel",
           l10n_util::GetStringUTF16(
               IDS_TOOLTIP_LENS_REINVOKE_VISUAL_SELECTION_A11Y_LABEL));

  dict.Set("onboardingLinkUrl",
           contextual_tasks::GetContextualTasksOnboardingTooltipHelpUrl());
  dict.Set("askGHelpUrl",
           contextual_tasks::GetContextualTasksTabHelpUrl());
  dict.Set("composeboxImageFileTypes",
           contextual_tasks::kContextualTasksNextboxImageFileTypes.Get());
  dict.Set("composeboxAttachmentFileTypes",
           contextual_tasks::kContextualTasksNextboxAttachmentFileTypes.Get());
  dict.Set("lensSendRawFileMediaTypesEnabled",
           lens::features::IsLensSendRawFileMediaTypesEnabled());

  bool is_eligible =
      contextual_tasks::EntryPointEligibilityManager::IsEligible(profile);
  dict.Set("isCobrowseEligible", is_eligible);

  dict.Set("nlmUrlParam", contextual_tasks::GetContextualTasksNlmUrlParam());
  dict.Set("enableCustomNlmUi", contextual_tasks::IsCustomNlmUiEnabled());
#if !BUILDFLAG(IS_ANDROID)
  dict.Set(
      "webUIOmniboxAskGAboutThisPageEnabled",
      base::FeatureList::IsEnabled(omnibox::kWebUIOmniboxAskGAboutThisPage));
  dict.Set(
      "contextualTasksUpdatedEntryPointsEnabled",
      contextual_tasks::AreContextualTasksUpdatedEntryPointsEnabled(profile));
#else
  dict.Set("webUIOmniboxAskGAboutThisPageEnabled", false);
  dict.Set("contextualTasksUpdatedEntryPointsEnabled", false);
#endif

  dict.Set("composeboxFileMaxSize",
           contextual_tasks::kContextualTasksNextboxMaxFileSize.Get());
  dict.Set("composeboxShowTypedSuggest", false);
  dict.Set("composeboxShowZps", true);
  dict.Set("composeboxShowImageSuggest", true);
  dict.Set("composeboxShowContextMenu",
           contextual_tasks::GetIsContextualTasksNextboxContextMenuEnabled());
  dict.Set("composeboxShowContextMenuDescription", false);
  dict.Set(
      "contextMenuAnimationLimitingEnabled",
      base::FeatureList::IsEnabled(omnibox::kContextMenuAnimationLimiting));
  dict.Set(
      "composeboxSkillsEnabled",
      base::FeatureList::IsEnabled(omnibox::kComposeboxSkillsContextualTasks));
  const bool can_pin_or_unpin =
      contextual_tasks::EntryPointEligibilityManager::CanPinOrUnpin(profile);
  dict.Set("enablePinButton", can_pin_or_unpin);
  // Intentionally not gated on pinning eligibility: eligibility can change
  // while the page is open and is pushed separately via
  // `OnPinButtonEligibilityChanged()`, which the WebUI already combines with
  // this flag.
  dict.Set("enablePinButtonOnSrp",
           contextual_tasks::IsContextualTasksPinButtonOnSrpEnabled());
  dict.Set("isSidePanelPinned",
           contextual_tasks::GetEffectivePinState(profile));
  dict.Set("showOnboardingTooltip",
           base::FeatureList::IsEnabled(
               contextual_tasks::kContextualTasksShowOnboardingTooltip));
  dict.Set("composeboxShowOnboardingTooltipSessionImpressionCap",
           contextual_tasks::
               GetContextualTasksShowOnboardingTooltipSessionImpressionCap());
  dict.Set(
      "composeboxShowOnboardingTooltipImpressionDelay",
      contextual_tasks::GetContextualTasksOnboardingTooltipImpressionDelay());
  dict.Set(
      "isOnboardingTooltipDismissCountBelowCap",
      profile->GetPrefs()->GetInteger(
          contextual_tasks::kContextualTasksOnboardingTooltipDismissedCount) <
          contextual_tasks::GetContextualTasksOnboardingTooltipDismissedCap());
  dict.Set(
      "isAskGTooltipDismissCountBelowCap",
      profile->GetPrefs()->GetInteger(
          contextual_tasks::kContextualTasksAskGTooltipDismissedCount) <
          contextual_tasks::GetContextualTasksAskGTooltipDismissedCap());
  dict.Set("askGTooltipSessionImpressionCap",
           contextual_tasks::
               GetContextualTasksAskGTooltipSessionImpressionCap());
  dict.Set("askGCoBrowseEnabled", omnibox::kAskGCoBrowse.Get());
  dict.Set("clearAllInputsWhenSubmittingQuery",
           ShouldClearAllInputsOnSubmit(std::nullopt));
  dict.Set("contextualTasksSidePanelRearchitectureEnabled",
           contextual_tasks::IsContextualTasksSidePanelRearchitectureEnabled());

  dict.Set("isLensSearchbox", true);
  dict.Set("forceHideEllipsis", true);
  dict.Set("enableCsbMotionTweaks", true);
  dict.Set("enableThumbnailSizingTweaks", true);
  dict.Set("composeboxSmartComposeEnabled",
           contextual_tasks::GetEnableContextualTasksSmartCompose());
  dict.Set("enableNativeZeroStateSuggestions",
           contextual_tasks::GetEnableNativeZeroStateSuggestions());

  AddContextMenuItemEligibilityLoadTimeData(dict, profile);
  dict.Set("composeboxShowChip", false);
  dict.Set("composeboxShowContextMenuTabPreviews", false);
  dict.Set("composeboxContextMenuEnableTabDeselection",
           omnibox::IsTabDeselectionInComposeboxEnabled());
  dict.Set("composeboxContextMenuTooltipsEnabled",
           omnibox::IsContextMenuTooltipsInComposeboxEnabled());
  dict.Set("contextualTasksSingleTabMenuItemEnabled",
           contextual_tasks::IsContextualTasksSingleTabMenuItemEnabled());
  dict.Set("enableGhostLoader", contextual_tasks::GetIsGhostLoaderEnabled());
  dict.Set("forceBasicModeIfOpeningThreadHistory",
           contextual_tasks::ShouldForceBasicModeIfOpeningThreadHistory());
  dict.Set("enableBasicMode", contextual_tasks::GetIsBasicModeEnabled());
  dict.Set("enableBasicModeZOrder",
           contextual_tasks::ShouldEnableBasicModeZOrder());
  dict.Set("enableLockAndUnlockInputCapability",
           contextual_tasks::ShouldEnableLockAndUnlockInputCapability());
  dict.Set("enableFileHint", contextual_tasks::GetEnableFileHint());
  dict.Set("windowTrackingEnabled",
           contextual_tasks::GetIsContextualTasksWindowTrackingEnabled());
  dict.Set("supportsLensButtonInComposebox", !BUILDFLAG(IS_ANDROID));
  // Android delegates voice search to the platform recognition activity.
  // Desktop Android can opt into the in-panel WebUI voice search UI instead;
  // phone and tablet Clank always stay on the platform path.
  const bool use_webui_voice_search =
      contextual_tasks::IsAndroidDesktopFormFactor() &&
      contextual_tasks::
          GetIsContextualTasksWebUiVoiceSearchDesktopAndroidEnabled();
  dict.Set("isSystemVoiceSearchEnabled",
           !!BUILDFLAG(IS_ANDROID) && !use_webui_voice_search);
  // Drives audio wave simulation in the WebUI voice search UI in side panel.
  dict.Set("androidSpeechRecognition", use_webui_voice_search);
  dict.Set("isUserFeedbackAllowed", IsUserFeedbackAllowed(profile));
  dict.Set("enableComposeboxJumpFix",
           contextual_tasks::GetEnableComposeboxJumpFix());
  dict.Set("roundedClipPathEnabled",
           contextual_tasks::IsRoundedClipPathEnabled());
  dict.Set("hideMenuOnAiPageEnabled",
           base::FeatureList::IsEnabled(
               contextual_tasks::kContextualTasksHideMenuOnAiPage));
  dict.Set("contextualTasksUnboundedMenuEnabled",
           contextual_tasks::IsContextualTasksUnboundedMenuEnabled());
  dict.Set("debugUiBordersEnabled",
           contextual_tasks::ContextualTasksUiService::
               IsDebugUiBordersEnabledForProfile(profile));
  dict.Set(
      "contextualTasksEnableSpatialModelToolbarLayout",
      contextual_tasks::GetContextualTasksSpatialModelToolbarLayoutEnabled());
  dict.Set(
      "contextualTasksEnableSpatialModelToolbarLayoutNewThreadInOverflow",
      contextual_tasks::
          GetContextualTasksSpatialModelToolbarLayoutNewThreadInOverflow());
  dict.Set(
      "contextManagementInComposeboxEnabled",
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox));
  dict.Set("tabFaviconChipsToCoinsEnabled",
           base::FeatureList::IsEnabled(omnibox::kTabFaviconChipsToCoins) &&
               !omnibox::IsTabChipsInComposeboxEnabled());

  dict.Set(
      "composeboxSource",
      contextual_search::ContextualSearchMetricsRecorder::
          ContextualSearchSourceToString(
              contextual_search::ContextualSearchSource::kContextualTasks));
  // Profile-scoped default: GetContextualTasksLoadTimeData() has no WebContents
  // (and WebUIDataSource is shared per profile). ContextualTasksUI overrides
  // "darkMode" with ShouldUseDarkMode(web_contents, url) when constructed.
  dict.Set("darkMode", contextual_tasks::ShouldUseDarkModeForProfile(profile));
  dict.Set("protectedErrorPageTopLine",
           l10n_util::GetStringUTF16(
               IDS_SIDE_PANEL_LENS_OVERLAY_PROTECTED_PAGE_ERROR_FIRST_LINE));
  dict.Set("protectedErrorPageBottomLine",
           l10n_util::GetStringUTF16(
               IDS_SIDE_PANEL_LENS_OVERLAY_PROTECTED_PAGE_ERROR_SECOND_LINE));

  dict.Set("userAgentSuffix",
           contextual_tasks::GetContextualTasksUserAgentSuffix());
  const url::Origin google_base_origin =
      url::Origin::Create(GURL(UIThreadSearchTermsData().GoogleBaseURLValue()));
  dict.Set("googleBaseOrigin",
           google_base_origin.opaque() ? "" : google_base_origin.Serialize());
  dict.Set("handshakeMessage", GetEncodedHandshakeMessage());

  dict.Set("isSmallDeviceFormFactor",
           ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE);

  auto forced_host = contextual_tasks::GetForcedEmbeddedPageHost();
  dict.Set("forcedEmbeddedPageHost",
           forced_host ? forced_host->ToString() : "");
  dict.Set("contextualTasksSignInDomains",
           base::JoinString(contextual_tasks::GetContextualTasksSignInDomains(),
                            ","));

  dict.Set(
      "expandButtonEnabled",
      is_eligible &&
          contextual_tasks::GetExpandButtonOption() ==
              contextual_tasks::ExpandButtonOption::kSidePanelExpandButton);

  dict.Set("caretAnimationEnabled",
           base::FeatureList::IsEnabled(
               contextual_tasks::kContextualTasksAnimatedCaret));

  dict.Set(
      "energyEffectEnabled",
      base::FeatureList::IsEnabled(contextual_tasks::kEnergyEffectInNextbox));


  dict.Set("smartTabSharingEnabled",
           contextual_tasks::ContextualTasksContextService::
               GetIsSmartTabSharingEnabled(profile));

  dict.Set(
      "enableContextManagementInComposebox",
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox));

  dict.Set("webuiRoundedIconsAttribute",
           features::IsWebUIRoundedIconsEnabled() ? "webui-rounded-icons" : "");

  AddZeroStateStrings(dict, profile);
  dict.Merge(contextual_tasks::ContextualTasksUIBase::
                 GetDogfoodFeedbackLoadTimeData());

  return dict;
}

// static
bool ContextualTasksUI::ShouldClearAllInputsOnSubmit(
    std::optional<lens::LensOverlayInvocationSource> invocation_source) {
#if !BUILDFLAG(IS_ANDROID)
  if (invocation_source.has_value() &&
      invocation_source.value() ==
          lens::LensOverlayInvocationSource::kOmniboxPageAction) {
    return false;
  }
#endif
  // If context management in composebox is enabled, do not wipe restored tabs
  // on submit.
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    return false;
  }
  return true;
}

void ContextualTasksUI::CreatePageHandler(
    mojo::PendingRemote<contextual_tasks::mojom::Page> page,
    mojo::PendingReceiver<contextual_tasks::mojom::PageHandler> page_handler) {
  // Reset the page and page handler before binding in case they already exists
  // (like on a reload). Not resetting them can cause unintended behavior.
  page_.reset();
  page_handler_.reset();

  page_.Bind(std::move(page));
  page_handler_ = std::make_unique<ContextualTasksPageHandler>(
      std::move(page_handler), this, ui_service_, contextual_tasks_service_,
      GetPanelController());

#if !BUILDFLAG(IS_ANDROID)
  // Determine if the Lens overlay is showing when the page is created.
  if (auto* browser = GetBrowser()) {
    if (auto* tab = browser->GetActiveTabInterface()) {
      if (auto* controller =
              LensSearchController::FromTabWebContents(tab->GetContents())) {
        OnLensOverlayStateChanged(controller->IsShowingUI(),
                                  controller->invocation_source());
      }
    }
  }
#endif
  // If a task is already active when the page handler is created (e.g., on
  // page reload), restore the WebUI state by pushing the task details. If the
  // inner frame URL is not yet available, fallback to the task's creation URL.
  if (task_id_ && web_ui() && web_ui()->GetWebContents()) {
    GURL url = GetInnerFrameUrl();
    if (url.is_empty() && ui_service_) {
      url =
          ui_service_->GetCreationUrlForTask(task_id_.value()).value_or(GURL());
    }
    PushTaskDetailsToPage(task_id_, url,
                          /*replace_navigation_entry=*/true);
  }
  if (GetThreadTitle().has_value()) {
    page_->SetThreadTitle(*GetThreadTitle());
  }
  OnInitComplete();
}

void ContextualTasksUI::OnRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info) {}

void ContextualTasksUI::OnZeroStateChange(bool is_zero_state) {
  if (page_) {
    page_->OnZeroStateChange(is_zero_state);
  }
}

void ContextualTasksUI::OnTaskUpdated(
    const contextual_tasks::ContextualTask& task,
    contextual_tasks::ContextualTasksService::TriggerSource source) {
  if (task_id_ && task_id_.value() == task.GetTaskId()) {
    // Update the auto suggested tab chip if needed.
    OnActiveTabContextStatusChanged();
  }
}

const std::optional<base::Uuid>& ContextualTasksUI::GetTaskId() {
  return task_id_;
}

void ContextualTasksUI::SetTaskId(std::optional<base::Uuid> id) {
  const bool task_changed = (id != task_id_);
  // Only clear restored tabs if the task has changed or no id exists.
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    if ((id.has_value() && task_id_.has_value() &&
         id.value() != task_id_.value()) ||
        !id.has_value()) {
      OnRestoredTabsFetched({});
    }
    if (task_changed) {
      is_history_thread_loading_ = id.has_value();
    }
  }
  task_id_ = id;
  // Initialize input state once task id is available.
  if (composebox_handler_ && task_changed) {
    composebox_handler_->InitializeInputStateModel();
  }
}

bool ContextualTasksUI::is_history_thread_loading() const {
  return is_history_thread_loading_;
}

void ContextualTasksUI::set_is_history_thread_loading(bool loading) {
  is_history_thread_loading_ = loading;
}

const std::optional<std::string>& ContextualTasksUI::GetThreadId() {
  return thread_id_;
}

void ContextualTasksUI::SetThreadId(std::optional<std::string> id) {
  thread_id_ = id;
}

const std::optional<std::string>& ContextualTasksUI::GetThreadTitle() {
  return ContextualTasksUIBase::GetThreadTitle();
}

void ContextualTasksUI::SetThreadTitle(std::optional<std::string> title) {
  ContextualTasksUIBase::SetThreadTitle(std::move(title));
  if (page_) {
    page_->SetThreadTitle(GetThreadTitle().value_or(std::string()));
  }
}

void ContextualTasksUI::UpdateStateFromUrl(const GURL& url) {
  if (composebox_handler_) {
    composebox_handler_->UpdateStateFromUrl(url);
  }
}

void ContextualTasksUI::SetInNlm(bool in_nlm) {
  if (page_) {
    page_->SetInNlm(in_nlm);
  }
}

bool ContextualTasksUI::IsCoBrowseOmniboxAction() const {
  if (!omnibox::kAskGCoBrowseWithVisualSelection.Get()) {
    return false;
  }
  if (!ui_service_ || !task_id_.has_value()) {
    return false;
  }
  return ui_service_->GetInitialEntryPointForTask(task_id_.value()) ==
         omnibox::ChromeAimEntryPoint::DESKTOP_CHROME_COBROWSE_OMNIBOX_ACTION;
}

void ContextualTasksUI::SetIsAiPage(bool is_ai_page) {
  ContextualTasksUIBase::SetIsAiPage(is_ai_page);

  if (contextual_tasks::IsContextualTasksSidePanelRearchitectureEnabled()) {
    return;
  }

  // When AI page is first loaded, close the Lens overlay if it's open,
  // unless opened for Omnibox Co-Browse visual selection.
  if (is_ai_page && !was_ai_page_ && !IsCoBrowseOmniboxAction()) {
    auto* browser = GetBrowser();
    if (browser) {
#if !BUILDFLAG(IS_ANDROID)
      if (auto* tab = browser->GetActiveTabInterface()) {
        if (auto* controller =
                LensSearchController::FromTabWebContents(tab->GetContents())) {
          controller->CloseLensAsync(
              lens::LensOverlayDismissalSource::kContextualTasksQuerySubmitted);
        }
      }
#endif
    }
  }
  was_ai_page_ = is_ai_page;

  auto* panel_controller = GetPanelController();
  if (panel_controller) {
    panel_controller->NotifyExpandToFullTabStateChanged();
  }
}

const GURL& ContextualTasksUI::GetInnerFrameUrl() const {
  if (base::FeatureList::IsEnabled(features::kGuestViewMPArch)) {
    return nav_observer_ ? nav_observer_->last_committed_url()
                         : GURL::EmptyGURL();
  }

  if (!nav_observer_ || !nav_observer_->web_contents()) {
    return GURL::EmptyGURL();
  }

  return nav_observer_->web_contents()->GetLastCommittedURL();
}

content::WebContents* ContextualTasksUI::GetInnerWebContents() const {
  return embedded_web_contents_.get();
}

bool ContextualTasksUI::IsInitComplete() {
  return page_handler_ != nullptr;
}

void ContextualTasksUI::OnInitComplete() {
  for (auto& observer : observers_) {
    observer.OnInitComplete();
  }
}

void ContextualTasksUI::AddObserver(
    contextual_tasks::ContextualTasksUIInterface::Observer* observer) {
  observers_.AddObserver(observer);
}

void ContextualTasksUI::RemoveObserver(
    contextual_tasks::ContextualTasksUIInterface::Observer* observer) {
  observers_.RemoveObserver(observer);
}

base::WeakPtr<contextual_tasks::ContextualTasksUIInterface>
ContextualTasksUI::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

bool ContextualTasksUI::IsShownInTab() {
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_ui()->GetWebContents());
  bool is_in_tab = (tab != nullptr);
#if BUILDFLAG(IS_ANDROID)
  // On Android, verify this WebUI is the primary contents of the tab.
  is_in_tab = tab && web_ui()->GetWebContents() == tab->GetContents();
#endif

  return is_in_tab;
}

BrowserWindowInterface* ContextualTasksUI::GetBrowser() {
  return ContextualTasksUIBase::GetBrowser();
}

Profile* ContextualTasksUI::GetProfile() {
  return ContextualTasksUIBase::GetProfile();
}

contextual_tasks::ContextualTasksAutoSuggestionManager*
ContextualTasksUI::GetAutoSuggestionManager() {
  return auto_suggestion_manager_.get();
}

content::WebContents* ContextualTasksUI::GetWebUIWebContents() {
  return ContextualTasksUIBase::GetWebUIWebContents();
}

void ContextualTasksUI::CloseSidePanel() {
  ContextualTasksUIBase::CloseSidePanel();
}

void ContextualTasksUI::BindInterface(
    mojo::PendingReceiver<contextual_tasks::mojom::PageHandlerFactory>
        pending_receiver) {
  contextual_tasks_page_handler_factory_receiver_.reset();
  contextual_tasks_page_handler_factory_receiver_.Bind(
      std::move(pending_receiver));
}

bool ContextualTasksUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
#if BUILDFLAG(IS_ANDROID)
  // Keep Contextual Tasks disabled for incognito profiles unless signed-out
  // users are allowed on Desktop Android.
  if (browser_context->IsOffTheRecord() &&
      !contextual_tasks::IsAllowSignedOutUserInDesktopAndroidEnabled()) {
    return false;
  }
#endif
  return contextual_tasks::IsContextualTasksUIEnabled();
}

bool ContextualTasksUIConfig::ShouldCrashOnJavascriptErrorInDevelopmentBuild()
    const {
  return true;
}

std::unique_ptr<content::WebUIController>
ContextualTasksUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                               const GURL& url) {
  if (contextual_tasks::IsContextualTasksSidePanelRearchitectureEnabled()) {
    return std::make_unique<
        contextual_tasks::ContextualTasksUIPostRearchitecture>(web_ui);
  }
  return std::make_unique<ContextualTasksUI>(web_ui);
}

void ContextualTasksUI::BindInterface(
    mojo::PendingReceiver<plural_string::mojom::PluralStringProvider>
        receiver) {
  PluralStringProvider::Create(std::move(receiver),
                               GetSearchboxPluralStringIds());
}

void ContextualTasksUI::BindInterface(
    mojo::PendingReceiver<composebox::mojom::PageHandlerFactory>
        pending_receiver) {
  if (!contextual_tasks::IsContextualTasksUIEnabled()) {
    return;
  }
  composebox_page_handler_factory_receiver_.reset();
  composebox_page_handler_factory_receiver_.Bind(std::move(pending_receiver));
}

void ContextualTasksUI::CreatePageHandler(
    mojo::PendingReceiver<composebox::mojom::PageHandler> pending_page_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page,
    mojo::PendingReceiver<searchbox::mojom::PageHandler>
        pending_searchbox_handler) {
  auto handler = std::make_unique<ContextualTasksComposeboxHandler>(
      this, Profile::FromWebUI(web_ui()), web_ui()->GetWebContents(),
      std::move(pending_page_handler), std::move(pending_searchbox_handler),
      std::move(pending_searchbox_page),
      base::BindRepeating(
          &ContextualTasksUI::GetOrCreateContextualSessionHandle,
          base::Unretained(this)),
      base::BindRepeating(&ContextualTasksUI::ClearContextualSessionHandle,
                          base::Unretained(this)),
      base::BindRepeating(&ContextualTasksUI::TakeInputStateModel,
                          base::Unretained(this)));
  SetComposeboxHandler(nullptr);
  owned_composebox_handler_ = std::move(handler);
  if (composebox_handler_for_testing_) {
    CHECK_IS_TEST();
    SetComposeboxHandler(composebox_handler_for_testing_.get());
  } else {
    SetComposeboxHandler(owned_composebox_handler_.get());
  }

  // Sync the initial auto-suggestion state.
  if (composebox_handler_) {
    if (auto_suggestion_manager_->GetCurrentSuggestion()) {
      composebox_handler_->UpdateSuggestedTabContext(
          auto_suggestion_manager_->GetCurrentSuggestion());
    } else if (!IsShownInTab()) {
      OnActiveTabContextStatusChanged();
    }
  }
}

contextual_search::ContextualSearchSessionHandle*
ContextualTasksUI::GetOrCreateContextualSessionHandle() {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents);

  // Check if a session exists for the current task.
  contextual_search::ContextualSearchSessionHandle* existing_session =
      task_id_.has_value() ? helper->GetSessionForTask(task_id_.value())
                           : helper->session_handle();
  if (existing_session) {
    return existing_session;
  }

  auto* contextual_search_service =
      ContextualSearchServiceFactory::GetForProfile(
          Profile::FromWebUI(web_ui()));

  // Create a new session if there's no task ID yet.
  if (!task_id_) {
    if (contextual_search_service) {
      auto session_handle = contextual_search_service->CreateSession(
          contextual_tasks::CreateQueryControllerConfigParams(),
          contextual_search::ContextualSearchSource::kContextualTasks,
          lens::LensOverlayInvocationSource::kContextualTasksComposebox);
      session_handle->NotifySessionStarted();
      // TODO(crbug.com/469875164): Determine what to do with the return value
      // of this call, or move this call to a different location.
      session_handle->CheckSearchContentSharingSettings(
          Profile::FromWebUI(web_ui())->GetPrefs());
      helper->SetTaskSession(std::nullopt, std::move(session_handle),
                             /*input_state_model=*/nullptr);
      return helper->session_handle();
    }
  }

  // If no valid session exists, maintains context continuity by trying to find
  // one from affiliated tabs or side panel WebContents.
  contextual_tasks::ContextualTasksPanelController* controller =
      GetPanelController();
  if (!controller || !task_id_.has_value()) {
    return nullptr;
  }

  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_ui()->GetWebContents());
  UpdateContextualSearchWebContentsHelperForTask(
      contextual_search_service,
      /*browser_window=*/browser_window_interface, contextual_tasks_service_,
      controller, web_contents, task_id_.value());
  return helper->session_handle();
}

GURL ContextualTasksUI::GetWebUiUrl() {
  return web_ui()->GetWebContents()->GetLastCommittedURL();
}

bool ContextualTasksUI::IsContextualTasksEligibleOnInit() const {
  return is_contextual_tasks_eligible_on_init_;
}

// Empty implementation, does not need to be cleared in contextual tasks. Only
// needs to be cleared when transferring ownership to a new web contents / UI
// controller which never happens for contextual tasks.
void ContextualTasksUI::ClearContextualSessionHandle() {}

std::unique_ptr<contextual_search::InputStateModel>
ContextualTasksUI::TakeInputStateModel() {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents);

  if (task_id_.has_value()) {
    return helper->TakeInputStateModelForTask(task_id_.value());
  }

  return helper->TakeInputStateModel();
}

const std::vector<int32_t>& ContextualTasksUI::GetRestoredTabIds() {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents);

  if (task_id_.has_value()) {
    return helper->GetSelectedTabIdsForTask(task_id_.value());
  }

  return helper->GetSelectedTabIds();
}

void ContextualTasksUI::SetComposeboxHandler(
    contextual_tasks::ContextualTasksComposeboxHandlerInterface* handler) {
  composebox_handler_ = handler;
  if (composebox_handler_ && web_ui() && web_ui()->GetWebContents()) {
    if (auto* user_data = contextual_tasks::ContextualTasksWebContentsUserData::
            FromWebContents(web_ui()->GetWebContents())) {
      if (auto pending = user_data->TakePendingImageContext()) {
        composebox_handler_->AddFileContextFromBytes(
            std::move(pending->file_name), std::move(pending->mime_type),
            std::move(pending->bytes));
      }
    }
  }
}

void ContextualTasksUI::AddImageContextFromBytes(std::string file_name,
                                                 std::string mime_type,
                                                 std::string bytes) {
  if (bytes.empty()) {
    return;
  }
  if (composebox_handler_) {
    composebox_handler_->AddFileContextFromBytes(
        std::move(file_name), std::move(mime_type), std::move(bytes));
    return;
  }
  if (web_ui() && web_ui()->GetWebContents()) {
    contextual_tasks::ContextualTasksWebContentsUserData::
        GetOrCreateForWebContents(web_ui()->GetWebContents())
            ->SetPendingImageContext(std::move(file_name), std::move(mime_type),
                                     std::move(bytes));
  }
}

void ContextualTasksUI::SetComposeboxHandlerForTesting(  // IN-TEST
    std::unique_ptr<contextual_tasks::ContextualTasksComposeboxHandlerInterface>
        handler) {
  CHECK_IS_TEST();
  SetComposeboxHandler(nullptr);
  composebox_handler_for_testing_ = std::move(handler);
  SetComposeboxHandler(composebox_handler_for_testing_
                           ? composebox_handler_for_testing_.get()
                           : owned_composebox_handler_.get());
}

void ContextualTasksUI::SetInnerWebContentsForTesting(  // IN-TEST
    content::WebContents* inner_contents) {
  CHECK_IS_TEST();
  OnInnerWebContentsCreated(inner_contents);
}

void ContextualTasksUI::MoveTaskUiToNewTab() {
  auto* browser = GetBrowser();
  if (!task_id_.has_value()) {
    return;
  }

  ui_service_->MoveTaskUiToNewTab(task_id_.value(), browser,
                                  GetInnerFrameUrl());
}

void ContextualTasksUI::ShowThreadHistory() {
  if (!contextual_tasks::IsContextualTasksSidePanelRearchitectureEnabled() &&
      page_handler_) {
    lens::ClientToAimMessage message;
    message.mutable_open_threads_view()->mutable_payload();
    PostAimMessage(message);
    return;
  }
  ContextualTasksUIBase::ShowThreadHistory();
}

void ContextualTasksUI::MaybeTriggerPinningPromo() {
#if BUILDFLAG(IS_ANDROID)
  return;
#else
  // Side panel is open & pinning/ephemeral button eligibility is active.
  auto* panel_controller = GetPanelController();
  if (!panel_controller || !panel_controller->IsPanelOpenForContextualTask() ||
      panel_controller->IsOnboardingTooltipVisible()) {
    return;
  }

  Profile* profile = GetProfile();
  if (!profile) {
    return;
  }

  if (!contextual_tasks::IsContextualTasksPinningV2Enabled() ||
      !contextual_tasks::EntryPointEligibilityManager::CanPinOrUnpin(profile)) {
    return;
  }

  // Results have fully loaded for a contextual query about a tab or PDF (or
  // on SRP when enabled), with no active Lens overlay.
  const GURL& inner_frame_url = GetInnerFrameUrl();
  bool is_ai_page = ui_service_ && ui_service_->IsAiUrl(inner_frame_url);
  bool is_srp = contextual_tasks::IsContextualTasksPinButtonOnSrpEnabled() &&
                ui_service_ && ui_service_->IsSearchResultsUrl(inner_frame_url);
  if (!is_ai_page && !is_srp) {
    return;
  }
  if (is_ai_page &&
      (IsLensOverlayShowing() ||
       !CanTriggerPinningPromoForAiPage(inner_frame_url, panel_controller))) {
    return;
  }

  // User hasn't yet pinned the side panel.
  bool is_pinned = contextual_tasks::GetEffectivePinState(profile);
  if (is_pinned) {
    return;
  }

  int post_onboarding_sessions = profile->GetPrefs()->GetInteger(
      contextual_tasks::kContextualTasksSessionCountPostOnboarding);
  if (post_onboarding_sessions <
      contextual_tasks::GetContextualTasksNumSessionsBeforeRequestPinPromo()) {
    return;
  }

  // Anchored to `kPinnedToolbarActionShowSidePanelContextualTasksElementId`,
  // so it only shows if the ephemeral button is visible.
  BrowserWindowInterface* browser_window = GetBrowser();
  if (!browser_window) {
    return;
  }
  BrowserUserEducationInterface::From(browser_window)
      ->MaybeShowFeaturePromo(
          feature_engagement::kIPHSidePanelContextualTasksPinnableFeature);
#endif
}

void ContextualTasksUI::PostAimMessage(
    const lens::ClientToAimMessage& message) {
  CHECK(page_handler_);
  page_handler_->PostAimMessage(message);
}

void ContextualTasksUI::ShowOauthErrorDialog() {
  if (page_) {
    page_->ShowOauthErrorDialog();
  }
}

void ContextualTasksUI::OnInnerWebContentsCreated(
    content::WebContents* inner_contents) {
  // This is assumed to only be called once per WebUI lifetime. Can be called
  // multiple times if the WebUI is reloaded, but that would have reset
  // `embedded_web_contents_`.
  if (embedded_web_contents_) {
    return;
  }

  nav_observer_ = std::make_unique<FrameNavObserver>(
      inner_contents, ui_service_, contextual_tasks_service_, this);
  embedded_web_contents_ = inner_contents->GetWeakPtr();

  // Trigger the cookie sync now that the embedded page is created. This is a
  // fire and forget call, assuming the cookie sync will succeed eventually, and
  // relying on OAuth tokens until then.
  ui_service_->EnsureCookiesSynced();
}

void ContextualTasksUI::OnContextRetrievedForActiveTab(
    base::WeakPtr<BrowserWindowInterface> browser,
    int32_t tab_id,
    const GURL& last_committed_url,
    std::unique_ptr<contextual_tasks::ContextualTaskContext> context) {
  // Do nothing is the webUI is no longer in side panel.
  if (IsShownInTab()) {
    return;
  }

  if (!browser) {
    return;
  }
  TabListInterface* tab_list = TabListInterface::From(browser.get());
  if (!tab_list) {
    return;
  }
  tabs::TabInterface* tab = tab_list->GetActiveTab();

  // If active tab or tab URL changed since the GetContextForTask() call, do
  // nothing.
  if (!tab || tab->GetHandle().raw_value() != tab_id ||
      tab->GetContents()->GetLastCommittedURL() != last_committed_url) {
    return;
  }

  // If not eligible for suggested tab context, clear any active suggestion and
  // exit early.
  if (!CanUpdateSuggestedTabContext(tab, last_committed_url)) {
    auto_suggestion_manager_->SetCurrentSuggestion(nullptr);
    if (composebox_handler_) {
      composebox_handler_->UpdateSuggestedTabContext(nullptr);
    }
    if (auto* provider =
            contextual_tasks::ActiveTaskContextProvider::From(browser.get())) {
      provider->RefreshContext();
    }
    return;
  }

  // If last_committed_url is already in the context, clear the suggested tab
  // context unless the existing suggestion is for another tab in this task that
  // is still valid and attached in the composebox.
  std::unique_ptr<url_deduplication::URLDeduplicationHelper>
      url_duplication_helper =
          contextual_tasks::CreateURLDeduplicationHelperForContextualTask();
  bool is_tab_already_in_context =
      context &&
      context->ContainsURL(last_committed_url, url_duplication_helper.get());
#if !BUILDFLAG(IS_ANDROID)
  if (is_tab_already_in_context) {
    if (auto* controller =
            LensSearchController::FromTabWebContents(tab->GetContents())) {
      if (controller->lens_overlay_controller() &&
          controller->lens_overlay_controller()->HasRegionSelection() &&
          controller->query_router() &&
          controller->query_router()
              ->overlay_tab_context_file_token()
              .has_value()) {
        is_tab_already_in_context = false;
      }
    }
  }
#endif
  if (!is_tab_already_in_context && composebox_handler_) {
    const auto* current_suggestion =
        auto_suggestion_manager_->GetCurrentSuggestion();
    if (!current_suggestion ||
        current_suggestion->tab_id != tab->GetHandle().raw_value()) {
      std::vector<int32_t> selected_tabs =
          composebox_handler_->GetSelectedTabIds();
      is_tab_already_in_context =
          std::ranges::contains(selected_tabs, tab->GetHandle().raw_value());
    }
  }

  if (is_tab_already_in_context) {
    const auto* current_suggestion =
        auto_suggestion_manager_->GetCurrentSuggestion();
    if (current_suggestion && composebox_handler_ &&
        std::ranges::contains(composebox_handler_->GetSelectedTabIds(),
                              current_suggestion->tab_id)) {
      tabs::TabInterface* suggested_tab = contextual_tasks::GetTabForProfile(
          current_suggestion->tab_id, GetProfile());
      if (suggested_tab && suggested_tab->GetContents() &&
          suggested_tab->GetContents()->GetLastCommittedURL() ==
              current_suggestion->url) {
        return;
      }
    }
  }

  std::unique_ptr<contextual_tasks::SuggestedTabInfo> suggestion;
  if (!is_tab_already_in_context) {
    content::WebContents* web_contents = tab->GetContents();
    suggestion = std::make_unique<contextual_tasks::SuggestedTabInfo>();
    suggestion->tab_id = tab->GetHandle().raw_value();
    suggestion->title = web_contents->GetTitle();
    suggestion->url = web_contents->GetLastCommittedURL();
    suggestion->last_active =
        std::max(web_contents->GetLastActiveTimeTicks(),
                 web_contents->GetLastInteractionTimeTicks());
  }

  auto_suggestion_manager_->SetCurrentSuggestion(std::move(suggestion));
  if (composebox_handler_) {
    composebox_handler_->UpdateSuggestedTabContext(
        auto_suggestion_manager_->GetCurrentSuggestion());
  }
  if (auto* provider =
          contextual_tasks::ActiveTaskContextProvider::From(browser.get())) {
    provider->RefreshContext();
  }
}

void ContextualTasksUI::AddInitialTaskStateToDataSource(
    content::WebUIDataSource* source,
    const GURL& url) {
  // Set initial state based on task state to avoid UI flickers.
  std::string task_id_str;
  base::Uuid task_id;
  if (net::GetValueForKeyInQuery(url, contextual_tasks::kTaskQueryParam,
                                 &task_id_str)) {
    task_id = base::Uuid::ParseLowercase(task_id_str);
  }

  std::optional<std::string> host_value =
      contextual_tasks::ContextualTasksUiService::GetHostFromUrl(url);
  if (host_value.has_value()) {
    source->AddString(contextual_tasks::kChromeHostParam, *host_value);
  }

  std::optional<GURL> task_creation_url =
      ui_service_ ? ui_service_->GetCreationUrlForTask(task_id) : std::nullopt;
  bool show_ghost_loader = task_creation_url && task_creation_url->is_empty();
  source->AddBoolean("isGhostLoaderVisible", show_ghost_loader);
  source->AddBoolean("isAiPage",
                     ui_service_ && task_creation_url &&
                         ui_service_->IsAiUrl(task_creation_url.value()));
  source->AddBoolean("isZeroState",
                     ui_service_ && task_creation_url &&
                         IsZeroState(task_creation_url.value(), ui_service_));
  // Without a creation URL, the zero state isn't known until the page resolves
  // the task's URL after it loads. Tell the page so that it keeps the
  // composebox hidden until then, rather than showing it in the wrong state. A
  // task that is waiting for its URL is known to not be in the zero state.
  source->AddBoolean("isZeroStateKnownOnInit",
                     !ui_service_ || task_creation_url ||
                         ui_service_->IsTaskWaitingForUrl(task_id));
  source->AddBoolean("isShownInTab", IsShownInTab());
  source->AddBoolean("isSignedIn",
                     ui_service_ && ui_service_->IsSignedInToBrowserAndWeb());

  omnibox::ChromeAimEntryPoint entry_point =
      ui_service_ ? ui_service_->GetInitialEntryPointForTask(task_id)
                  : omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT;
  source->AddString("entryPoint", EntryPointToString(entry_point));
}

void ContextualTasksUI::FocusComposebox() {
  if (page_) {
    page_->FocusComposebox();
  }
}

void ContextualTasksUI::OnSidePanelStateChanged() {
  if (page_) {
    page_->OnSidePanelStateChanged();
  }

  lens::ClientToAimMessage message;
  auto* display_mode_msg = message.mutable_set_cobrowsing_display_mode();
  if (IsShownInTab()) {
    display_mode_msg->mutable_params()->set_display_mode(
        lens::CobrowsingDisplayModeParams::COBROWSING_TAB);
    if (previous_web_ui_state_ != WebUIState::kShownInTab) {
      previous_web_ui_state_ = WebUIState::kShownInTab;
      if (composebox_handler_) {
        composebox_handler_->UpdateSuggestedTabContext(nullptr);
      }
    }
  } else {
    if (previous_web_ui_state_ != WebUIState::kShownInSidePanel &&
        GetBrowser()) {
      // The WebUI starts showing in the side panel, show the auto suggested
      // chip if possible.
      previous_web_ui_state_ = WebUIState::kShownInSidePanel;
      OnActiveTabContextStatusChanged();
    }
    display_mode_msg->mutable_params()->set_display_mode(
        lens::CobrowsingDisplayModeParams::COBROWSING_SIDEPANEL);
  }

  PostAimMessage(message);

  UpdateZoom();
}

void ContextualTasksUI::OnLensOverlayStateChanged(
    bool is_showing,
    std::optional<lens::LensOverlayInvocationSource> invocation_source) {
  is_lens_overlay_showing_ = is_showing;
  if (page_) {
    bool maybe_show_overlay_hint_text =
        is_showing && invocation_source.has_value() &&
        invocation_source.value() ==
            lens::LensOverlayInvocationSource::kContextualTasksComposebox;
    page_->OnLensOverlayStateChanged(is_showing, maybe_show_overlay_hint_text);
  }
}

bool ContextualTasksUI::IsLensOverlayShowing() const {
  return is_lens_overlay_showing_;
}

void ContextualTasksUI::StartPlatformVoiceRecognition() {
  ui_service_->StartPlatformVoiceRecognition(GetBrowser(),
                                             GetWebUIWebContents());
}

void ContextualTasksUI::OnVoiceTranscribed(const std::string& query) {
  auto& page = GetPageRemote();
  if (!page.is_bound()) {
    return;
  }
  auto input = contextual_tasks::mojom::InjectedInput::New();
  input->query_text = query;
  input->submit_after_injection = true;
  page->InjectInput(std::move(input));
}

bool ContextualTasksUI::CanUpdateSuggestedTabContext(
    tabs::TabInterface* tab,
    const GURL& last_committed_url) {
  if (!GetBrowser()) {
    return false;
  }

  if (!composebox_handler_) {
    return false;
  }

  // If the WebUI is hosted in the side panel, ensure context updates are only
  // suggested if the panel is actively open for the task associated with this
  // WebUI instance.
  //
  // This prevents a race condition when switching to an unrelated tab: the
  // tab switch triggers the panel to close asynchronously, but during that
  // transition, events (like task updates) can still notify the WebUI of the
  // new active tab. If notified, the WebUI would immediately trigger an
  // automatic screenshot of the unrelated tab.
  if (!IsShownInTab()) {
    auto* controller = GetPanelController();
    if (!controller || !controller->IsPanelOpenForContextualTask()) {
      return false;
    }
    std::optional<contextual_tasks::ContextualTask> current_task =
        controller->GetCurrentTask();
    bool task_matches = current_task && task_id_ &&
                        current_task->GetTaskId() == task_id_.value();
    if (!task_matches) {
      return false;
    }
  }

  if (!are_tab_inputs_supported_on_init_) {
    return false;
  }

  if (!tab) {
    return false;
  }

  contextual_tasks::SiteExclusionDetail site_exclusion_detail;
  if (!contextual_tasks::IsValidUrlForSuggestedTab(
          last_committed_url, GetProfile(), site_exclusion_detail)) {
    return false;
  }

  if (!GetOrCreateContextualSessionHandle()) {
    return false;
  }

  return true;
}

void ContextualTasksUI::SyncAutoSuggestedTabContext() {
  if (composebox_handler_ && auto_suggestion_manager_) {
    composebox_handler_->UpdateSuggestedTabContext(
        auto_suggestion_manager_->GetCurrentSuggestion());
  }
}

void ContextualTasksUI::ResetForNewThread(const base::Uuid& task_id,
                                          const GURL& url) {
  SetTaskId(task_id);
  if (page_) {
    page_->ResetForNewThread(task_id, url);
  }
}

void ContextualTasksUI::OnActiveTabContextStatusChanged() {
  if (contextual_tasks::GetIsProtectedPageErrorEnabled() && page_) {
    page_->HideErrorPage();
  }

  BrowserWindowInterface* browser = GetBrowser();
  TabListInterface* tab_list =
      browser ? TabListInterface::From(browser) : nullptr;
  tabs::TabInterface* tab = tab_list ? tab_list->GetActiveTab() : nullptr;
  GURL last_committed_url =
      tab ? tab->GetContents()->GetLastCommittedURL() : GURL::EmptyGURL();

  // Since `task_id_` can be set by external callers, capture it locally to
  // avoid crash caused by change between `has_value()` check here and `value()`
  // use below.
  std::optional<base::Uuid> task_id = GetTaskId();
  if (!CanUpdateSuggestedTabContext(tab, last_committed_url) ||
      !task_id.has_value()) {
    // Inform the handler that the current tab cannot be added as an autochip.
    auto_suggestion_manager_->SetCurrentSuggestion(nullptr);
    if (composebox_handler_) {
      composebox_handler_->UpdateSuggestedTabContext(nullptr);
    }
    if (browser) {
      if (auto* provider =
              contextual_tasks::ActiveTaskContextProvider::From(browser)) {
        provider->RefreshContext();
      }
    }
    return;
  }

  auto context_decoration_params =
      std::make_unique<contextual_tasks::ContextDecorationParams>();
  context_decoration_params->contextual_search_session_handle =
      GetOrCreateContextualSessionHandle()->AsWeakPtr();
  contextual_tasks_service_->GetContextForTask(
      task_id.value(),
      {contextual_tasks::ContextualTaskContextSource::kUploadedContextDecorator,
       contextual_tasks::ContextualTaskContextSource::
           kSubmittedContextDecorator},
      std::move(context_decoration_params),
      base::BindOnce(&ContextualTasksUI::OnContextRetrievedForActiveTab,
                     weak_ptr_factory_.GetWeakPtr(), browser->GetWeakPtr(),
                     tab->GetHandle().raw_value(), last_committed_url));
}

void ContextualTasksUI::OnPageContextEligibilityChecked(
    bool is_page_context_eligible) {
  if (!contextual_tasks::GetIsProtectedPageErrorEnabled() || !page_) {
    return;
  }
  if (is_page_context_eligible) {
    page_->HideErrorPage();
  } else {
    contextual_tasks::ShowAndRecordErrorPage(
        page_, contextual_search::ContextualSearchSource::kContextualTasks);
  }
}

void ContextualTasksUI::TransferNavigationToEmbeddedPage(
    content::OpenURLParams params) {
  OMNIBOX_LOG("nav_trace")
      << "ContextualTasks navigation trace: "
         "TransferNavigationToEmbeddedPage called for URL: "
      << params.url;
  bool is_allowed_url = ui_service_->IsValidSearchResultsPage(params.url) ||
                        ui_service_->IsAiUrl(params.url);
  if (!embedded_web_contents_ || !is_allowed_url) {
    OMNIBOX_LOG("nav_trace")
        << "ContextualTasks navigation trace: TransferNavigationToEmbeddedPage "
           "returning early because embedded_web_contents_="
        << !!embedded_web_contents_ << " is_allowed_url=" << is_allowed_url;
    return;
  }

  // TODO(465498890): Consider clearning source_site_instance in this case
  //                  since the navigation may be targeting a different storage
  //                  partition.
  params.frame_tree_node_id =
      embedded_web_contents_->GetPrimaryMainFrame()->GetFrameTreeNodeId();
  params.is_renderer_initiated = false;
  OMNIBOX_LOG("nav_trace")
      << "ContextualTasks navigation trace: "
         "TransferNavigationToEmbeddedPage opening URL in embedded page";
  // Exit basic mode when transferring navigation to the embedded page.
  // Without this call, if the side panel entered basic mode previously (such
  // as when viewing an in-page viewer link), basic mode remains active on the
  // new query, causing the embedded webview to stack above the composebox in
  // z-order and visually hide it.
  if (page_) {
    page_->ExitBasicMode();
  }
  embedded_web_contents_->OpenURL(params, /*navigation_handle_callback=*/{});
}

bool ContextualTasksUI::IsActiveTabContextSuggestionShowing() const {
  return auto_suggestion_manager_ &&
         auto_suggestion_manager_->GetCurrentSuggestion() != nullptr;
}

void ContextualTasksUI::PushTaskDetailsToPage(std::optional<base::Uuid> id,
                                              const GURL& url,
                                              bool replace_navigation_entry) {
  if (page_) {
    page_->SetTaskDetails(id.value_or(base::Uuid()), url,
                          replace_navigation_entry);
  }
  tracked_zoom_host_ = url.host();
  UpdateZoom();
}

bool ContextualTasksUI::CanExpandToFullTab() const {
  // Expanding to a full tab requires the `kContextualTasks` feature flag (other
  // side panel configurations lack full-tab support), an active AI page, and
  // initial eligibility. The initialization-time eligibility is cached so the
  // expand affordance remains static and consistent throughout the session.
  return base::FeatureList::IsEnabled(contextual_tasks::kContextualTasks) &&
         was_ai_page_ && is_contextual_tasks_eligible_on_init_;
}

mojo::Remote<contextual_tasks::mojom::Page>&
ContextualTasksUI::GetPageRemote() {
  return page_;
}

contextual_tasks_toolbar::mojom::Page*
ContextualTasksUI::GetToolbarPageRemote() {
  return ContextualTasksUIBase::GetToolbarPageRemote();
}

ContextualTasksUI::FrameNavObserver::FrameNavObserver(
    content::WebContents* web_contents,
    contextual_tasks::ContextualTasksUiService* ui_service,
    contextual_tasks::ContextualTasksService* contextual_tasks_service,
    contextual_tasks::TaskInfoDelegate* task_info_delegate)
    : content::WebContentsObserver(web_contents),
      ui_service_(ui_service),
      contextual_tasks_service_(contextual_tasks_service),
      task_info_delegate_(CHECK_DEREF(task_info_delegate)) {}

void ContextualTasksUI::FrameNavObserver::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: "
                              "FrameNavObserver::DidFinishNavigation called";
  if (!ui_service_ || !contextual_tasks_service_) {
    return;
  }

  // Ignore uncommitted navigations.
  if (!navigation_handle->HasCommitted()) {
    OMNIBOX_LOG("nav_trace")
        << "ContextualTasks navigation trace: "
           "FrameNavObserver::DidFinishNavigation returning early, not "
           "committed";
    return;
  }

  // With MPArch, the webview lives in the same WebContents as the webui page.
  // Make sure any navigations in this case are actually from the guest view.
  if (base::FeatureList::IsEnabled(features::kGuestViewMPArch) &&
      !navigation_handle->IsGuestViewMainFrame()) {
    OMNIBOX_LOG("nav_trace")
        << "ContextualTasks navigation trace: "
           "FrameNavObserver::DidFinishNavigation returning early, not "
           "guest frame in MPArch";
    return;
  }

  // Ignore sub-frame navigations. Even with MPArch enabled, navigations
  // from the webview are still considered "main frame".
  if (!navigation_handle->IsInMainFrame()) {
    OMNIBOX_LOG("nav_trace")
        << "ContextualTasks navigation trace: "
           "FrameNavObserver::DidFinishNavigation returning early, not "
           "main frame";
    return;
  }

  auto current_title = task_info_delegate_->GetThreadTitle();

  // Notify the WebUI if the new page is an AI page so it can adjust the UI
  // accordingly.
  const GURL& url = navigation_handle->GetURL();
  OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: "
                              "FrameNavObserver::DidFinishNavigation URL: "
                           << url;
  bool is_ai_page = ui_service_->IsAiUrl(url);
  task_info_delegate_->SetIsAiPage(is_ai_page);

#if BUILDFLAG(IS_ANDROID)
  // On Android, the toolbar needs to be explicitly notified to refresh its
  // display URL when the inner frame navigates, as the main tab's URL
  // (chrome://contextual-tasks) hasn't changed.
  CHECK(web_contents());
  web_contents()->NotifyNavigationStateChanged(content::INVALIDATE_TYPE_URL);
#endif

  bool in_nlm = false;
  std::string value;
  if (net::GetValueForKeyInQuery(
          url, contextual_tasks::GetContextualTasksNlmUrlParam(), &value)) {
    in_nlm = true;
  }
  task_info_delegate_->SetInNlm(in_nlm);

  task_info_delegate_->UpdateStateFromUrl(url);

  OMNIBOX_LOG("embedded_page_nav") << navigation_handle->GetURL().spec();

  // Set whether this navigation is to a zero state so the UI can adjust
  // accordingly.
  bool is_zero_state = ContextualTasksUI::IsZeroState(url, ui_service_);
  if (contextual_tasks::IsAndroidMobileFormFactor() && is_zero_state &&
      task_info_delegate_->GetThreadTitle().has_value() &&
      !task_info_delegate_->GetThreadTitle()->empty()) {
    is_zero_state = false;
  }

  // Record the HTTP response code of the inner frame contents if response
  // headers are available.
  if (auto* response_headers = navigation_handle->GetResponseHeaders()) {
    contextual_tasks::RecordInnerFrameContentsHttpResponseCode(
        response_headers->response_code(), is_zero_state);
  }

  // Check if the zero state status has changed since the last navigation.
  const bool has_zero_state_changed =
      is_zero_state !=
      ContextualTasksUI::IsZeroState(last_committed_url_, ui_service_);

  if (!navigation_handle->IsSameDocument() || has_zero_state_changed) {
    task_info_delegate_->OnZeroStateChange(is_zero_state);
  }

  // Adjust the preference for dark mode to respect the CS param. This prevents
  // a UI flicker that would happen if the CS param mismatches the browser
  // settings.
  if (navigation_handle->IsInPrimaryMainFrame() &&
      navigation_handle->IsSameDocument()) {
    UpdateDarkModePreferenceForWebContents(
        web_contents(),
        contextual_tasks::ShouldUseDarkMode(web_contents(), url));
  }
  bool is_url_changed = false;
  bool last_committed_url_was_empty = last_committed_url_.is_empty();
  if (!ContextualTasksUI::AreUrlsEqual(url, last_committed_url_)) {
    last_committed_url_ = url;
    is_url_changed = true;
  }

  if (!is_url_changed) {
    OMNIBOX_LOG("nav_trace")
        << "ContextualTasks navigation trace: "
           "FrameNavObserver::DidFinishNavigation returning early, URL "
           "unchanged";
    return;
  }

  if (!is_ai_page) {
    task_info_delegate_->SetThreadTitle(std::nullopt);
    OMNIBOX_LOG("nav_trace")
        << "ContextualTasks navigation trace: "
           "FrameNavObserver::DidFinishNavigation returning early, not AI page";
    return;
  }

  // Capture the old task ID associated with this WebUI.
  std::optional<base::Uuid> old_task_id = task_info_delegate_->GetTaskId();
  // When a thread change in the side panel is scoped to the tab, the other
  // tabs of `old_task_id` keep its thread in a new panel. Save the old thread
  // URL as the task's initial URL so that the new panel loads it.
  const std::optional<std::string> old_thread_id =
      task_info_delegate_->GetThreadId();
  const GURL old_thread_url = last_thread_url_;
  auto maybe_save_old_thread_url_for_other_tabs = [&]() {
    if (!contextual_tasks::ShouldScopeSidePanelStateToTab() ||
        task_info_delegate_->IsShownInTab() || !old_task_id ||
        !old_task_id->is_valid() || !old_thread_id) {
      return;
    }
    std::string old_url_thread_id;
    if (!net::GetValueForKeyInQuery(old_thread_url, "mtid",
                                    &old_url_thread_id) ||
        old_url_thread_id != *old_thread_id) {
      return;
    }
    // Don't reopen thread history in the new panel if it was open to pick the
    // new thread.
    ui_service_->SetInitialUrlForTask(
        *old_task_id, net::AppendOrReplaceQueryParameter(old_thread_url, "atvm",
                                                         std::nullopt));
  };
  if (is_zero_state &&
      (!base::FeatureList::IsEnabled(
           contextual_tasks::kEnableNotifyZeroStateRenderedCapability) ||
       navigation_handle->IsSameDocument())) {
    OMNIBOX_LOG("nav_trace")
        << "ContextualTasks navigation trace: "
           "FrameNavObserver::DidFinishNavigation zero state logic";
    base::Uuid new_task_id;
    if (old_task_id && old_task_id->is_valid() &&
        !task_info_delegate_->GetThreadId().has_value() &&
        (last_committed_url_was_empty || !has_zero_state_changed)) {
      // Reuse the existing task ID if it is valid and has no thread ID yet
      // (it represents an unassociated zero-state task).
      new_task_id = *old_task_id;
    } else {
      // Create a new task for zero state, since there's no thread to associate
      // this with yet (or the existing task already has a thread ID).
      contextual_tasks::ContextualTask task =
          contextual_tasks_service_->CreateTask();
      new_task_id = task.GetTaskId();
    }
    task_info_delegate_->SetTaskId(new_task_id);
    task_info_delegate_->SetThreadId(std::nullopt);
    last_thread_url_ = GURL();
    // Replace state if last committed URL was empty (i.e. the page is
    // reloaded) or if zero state has not changed, otherwise push new state.
    task_info_delegate_->PushTaskDetailsToPage(
        new_task_id, url,
        /*replace_navigation_entry=*/last_committed_url_was_empty ||
            !has_zero_state_changed);
    task_info_delegate_->SetThreadTitle(std::nullopt);

    // If the task ID changed, notify the UI service and delegate of the task
    // update.
    if (old_task_id != new_task_id) {
      task_info_delegate_->PrepareForTaskChange();
      maybe_save_old_thread_url_for_other_tabs();
      ui_service_->OnTaskChanged(task_info_delegate_->GetBrowser(),
                                 task_info_delegate_->GetWebUIWebContents(),
                                 old_task_id, new_task_id,
                                 task_info_delegate_->IsShownInTab());
      task_info_delegate_->OnTaskChanged();
    }
    return;
  }

  std::string query_value;
  net::GetValueForKeyInQuery(url, "q", &query_value);

  std::string url_thread_id;
  if (!net::GetValueForKeyInQuery(url, "mtid", &url_thread_id)) {
    task_info_delegate_->MaybeTriggerPinningPromo();
    OMNIBOX_LOG("nav_trace")
        << "ContextualTasks navigation trace: "
           "FrameNavObserver::DidFinishNavigation returning early, no "
           "mtid in URL";
    return;
  }

  auto webui_thread_id = task_info_delegate_->GetThreadId();
  bool task_changed = false;

  // We need to always check if there is an existing task for the thread id.
  std::optional<contextual_tasks::ContextualTask> existing_task =
      contextual_tasks_service_->GetTaskFromServerId(
          contextual_tasks::ThreadType::kAiMode, url_thread_id);

  if (existing_task) {
    // The thread ID belongs to an existing task. We must switch to it, unless
    // we are already on it.
    if (!task_info_delegate_->GetTaskId() ||
        existing_task.value().GetTaskId() != task_info_delegate_->GetTaskId()) {
      task_changed = true;
      task_info_delegate_->SetTaskId(existing_task.value().GetTaskId());
    }
  } else {  // !existing_task
    // The thread ID is new/unknown to the service.
    // We have two sub-cases:
    // 1. We have a "pending" task (created via query, waiting for thread ID).
    //    -> Attach this new ID to the pending task, unless we believe this is
    //       actually a different task (i.e. the title changed).
    // 2. We are on a stable task (already has a thread ID) or no task.
    //    -> This is a brand new conversation. Create a new task.

    bool is_pending_task =
        task_info_delegate_->GetTaskId().has_value() && !webui_thread_id;

    // Check if the title changed while we were in a pending state.
    // We compare `query_value` (new) vs `current_title` (old, captured before
    // processing this navigation. If they differ, we assume the user switched
    // threads while we were in a bad state,  so we must create a NEW task to
    // avoid leaking context.
    bool pending_task_title_mismatch =
        !navigation_handle->IsSameDocument() && is_pending_task &&
        current_title.has_value() && !current_title.value().empty() &&
        !query_value.empty() && current_title.value() != query_value;

    // We have no thread ID and no pending task, so this is a fresh start.
    bool is_new_conversation = !webui_thread_id && !is_pending_task;

    // A user-initiated same-document navigation to a thread while the task is
    // still pending is the user selecting a different thread (e.g. from
    // history) rather than the server attaching a thread ID to the pending
    // task, which happens without a user gesture.
    bool is_pending_task_thread_selection =
        is_pending_task && navigation_handle->IsSameDocument() &&
        navigation_handle->HasUserGesture();

    // Did we switch from one active thread to another, i.e. we had a thread ID,
    // but the URL has a different one, or the user selected a thread while the
    // current task was still pending.
    bool is_thread_switch =
        (webui_thread_id && webui_thread_id.value() != url_thread_id) ||
        is_pending_task_thread_selection;

    // A same-document navigation with an updated thread ID that was not
    // initiated by the user represents an in-place server thread ID
    // resolution (e.g. client mtid to canonical server mtid) rather than a
    // switch between distinct threads. A user-initiated same-document
    // navigation (e.g. selecting a thread from history) is a thread switch.
    bool is_in_place_thread_update = is_thread_switch &&
                                     navigation_handle->IsSameDocument() &&
                                     !navigation_handle->HasUserGesture();

    bool has_reusable_task =
        base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) &&
        task_info_delegate_->GetTaskId().has_value();

    bool should_create_new_task =
        (is_thread_switch && !is_in_place_thread_update) ||
        (!has_reusable_task &&
         (pending_task_title_mismatch || is_new_conversation));

    if (should_create_new_task) {
      OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: "
                                  "FrameNavObserver::DidFinishNavigation "
                                  "should_create_new_task is true";
      task_changed = true;
      auto task = contextual_tasks_service_->CreateTaskFromUrl(url);
      task_info_delegate_->SetTaskId(task.GetTaskId());
    }
  }

  task_info_delegate_->SetThreadId(url_thread_id);
  last_thread_url_ = url;
  auto new_task_id = task_info_delegate_->GetTaskId();
  // Replace state if old task id and new task id is the same, otherwise push
  // new state. This is to make sure navigation stack works when switching
  // between tasks.
  bool replace_navigation_entry = (old_task_id == new_task_id);
  task_info_delegate_->PushTaskDetailsToPage(new_task_id, url,
                                             replace_navigation_entry);

  // Update title after navigation to make sure the current navigation updates.
  if (!query_value.empty()) {
    task_info_delegate_->SetThreadTitle(query_value);
  }

  std::optional<std::string> mstk;
  std::string url_param_mstk;
  if (net::GetValueForKeyInQuery(url, "mstk", &url_param_mstk)) {
    mstk = url_param_mstk;
  }

  if (task_info_delegate_->GetTaskId().has_value()) {
    contextual_tasks_service_->UpdateThreadForTask(
        task_info_delegate_->GetTaskId().value(),
        contextual_tasks::ThreadType::kAiMode, url_thread_id, mstk,
        task_info_delegate_->GetThreadTitle());
  }

  if (task_changed && task_info_delegate_->GetTaskId().has_value()) {
    OMNIBOX_LOG("embedded_page_nav")
        << "Task changed: "
        << task_info_delegate_->GetTaskId().value().AsLowercaseString();
    task_info_delegate_->PrepareForTaskChange();
    maybe_save_old_thread_url_for_other_tabs();
    ui_service_->OnTaskChanged(task_info_delegate_->GetBrowser(),
                               task_info_delegate_->GetWebUIWebContents(),
                               old_task_id, task_info_delegate_->GetTaskId(),
                               task_info_delegate_->IsShownInTab());
    task_info_delegate_->OnTaskChanged();
  }

  task_info_delegate_->MaybeTriggerPinningPromo();
}

bool ContextualTasksUI::IsZeroState(
    const GURL& url,
    contextual_tasks::ContextualTasksUiService* ui_service) {
  std::string query_value;
  std::string mstk_value;
  std::string smstk_value;
  std::string vsrid_value;
  std::string cinpts_value;
  std::string mtid_value;
  net::GetValueForKeyInQuery(url, "q", &query_value);
  net::GetValueForKeyInQuery(url, "mstk", &mstk_value);
  net::GetValueForKeyInQuery(url, "smstk", &smstk_value);
  net::GetValueForKeyInQuery(url, "vsrid", &vsrid_value);
  net::GetValueForKeyInQuery(url, "cinpts", &cinpts_value);
  net::GetValueForKeyInQuery(url, "mtid", &mtid_value);

  // If the URL is an AI URL and there's no query or (s)mstk/mtid, it's zero
  // state. If there is either a query or (s)mstk/mtid, assume it's not zero
  // state. If there is a vsrid/cinpts, assume it's not zero state since there
  // will soon be an mstk.
  // TODO(crbug.com/472336339): Find a more robust way to determine if the page
  // is zero state instead of query params.
  return ui_service->IsAiUrl(url) && query_value.empty() &&
         mstk_value.empty() && smstk_value.empty() && vsrid_value.empty() &&
         cinpts_value.empty() && mtid_value.empty();
}

ContextualTasksUI::InnerFrameCreationObvserver::InnerFrameCreationObvserver(
    content::WebContents* web_contents,
    base::RepeatingCallback<void(content::WebContents*)> callback,
    base::RepeatingClosure reset_callback)
    : content::WebContentsObserver(web_contents),
      callback_(std::move(callback)),
      reset_callback_(std::move(reset_callback)) {}

ContextualTasksUI::InnerFrameCreationObvserver::~InnerFrameCreationObvserver() =
    default;

void ContextualTasksUI::InnerFrameCreationObvserver::InnerWebContentsCreated(
    content::WebContents* inner_web_contents) {
  CHECK(callback_);
  callback_.Run(inner_web_contents);
}

void ContextualTasksUI::InnerFrameCreationObvserver::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // If the main frame navigates, reset the embedded page so that the
  // ContextualTaskUI can listen to the a new inner WebContents if needed.
  if (navigation_handle->IsInPrimaryMainFrame() &&
      navigation_handle->HasCommitted() &&
      !navigation_handle->IsSameDocument()) {
    CHECK(reset_callback_);
    reset_callback_.Run();
  }
}

void ContextualTasksUI::ResetEmbeddedPage() {
  embedded_web_contents_ = nullptr;
  nav_observer_.reset();
}

void ContextualTasksUI::PrepareForTaskChange() {
  auto_suggestion_manager_->Reset();
  if (composebox_handler_) {
    composebox_handler_->ResetInputStateModel();
    composebox_handler_->UpdateSuggestedTabContext(nullptr);
  }
}

void ContextualTasksUI::OnTaskChanged() {
  if (composebox_handler_) {
    composebox_handler_->OnTaskChanged();
  }
  if (!IsShownInTab()) {
    // Update the suggested tab chip.
    OnActiveTabContextStatusChanged();
  }
}

void ContextualTasksUI::UpdateExpandButtonEnabled(bool enabled) {
  ContextualTasksUIBase::UpdateExpandButtonEnabled(enabled);
}

void ContextualTasksUI::OnRestoredTabsFetched(
    std::vector<searchbox::mojom::TabInfoPtr> tabs) {
  if (composebox_handler_ &&
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    composebox_handler_->SetAimThreadRestoredTabs(std::move(tabs));
  }
}

#if !BUILDFLAG(IS_ANDROID)
// static
// Favicons for WebUI pages are only used on desktop builds.
scoped_refptr<base::RefCountedMemory>
ContextualTasksUI::GetFaviconResourceBytes(
    ui::ResourceScaleFactor scale_factor) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Use the Google G favicon for Google Chrome branded builds.
  constexpr int kId = IDR_GOOGLE_G_GRADIENT_16;
#else
  // Use the Chromium favicon for Chromium builds.
  constexpr int kId = IDR_NTP_FAVICON;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
  return ui::ResourceBundle::GetSharedInstance().LoadDataResourceBytesForScale(
      kId, scale_factor);
}
#endif  // !BUILDFLAG(IS_ANDROID)

void ContextualTasksUI::SyncZoom(bool site_to_webui) {
  if (tracked_zoom_host_.empty()) {
    return;
  }

  content::WebContents* web_contents = web_ui()->GetWebContents();
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  content::HostZoomMap* zoom_map =
      content::HostZoomMap::GetDefaultForBrowserContext(profile);

  std::string webui_host(web_contents->GetLastCommittedURL().host());
  double webui_zoom =
      zoom_map->GetZoomLevelForHostAndScheme("https", webui_host);
  double site_zoom =
      zoom_map->GetZoomLevelForHostAndScheme("https", tracked_zoom_host_);

  // Prevent infinite loops and handle floating-point precision issues by only
  // updating if the difference is significant.
  if (std::abs(webui_zoom - site_zoom) <= 0.01) {
    return;
  }

  if (site_to_webui) {
    zoom_map->SetZoomLevelForHost(webui_host, site_zoom);
  } else {
    zoom_map->SetZoomLevelForHost(tracked_zoom_host_, webui_zoom);
  }
}

void ContextualTasksUI::UpdateZoom() {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  auto* zoom_controller = zoom::ZoomController::FromWebContents(web_contents);
  if (!zoom_controller) {
    zoom::ZoomController::CreateForWebContents(web_contents);
    zoom_controller = zoom::ZoomController::FromWebContents(web_contents);
  }

  // Set the zoom mode of the outer WebContents and the
  // inner WebContents. Inner WebContents needs to update first to prevent the
  // change of the outer WebContents affecting the inner one. Specifically
  // when the outer WebContents zoom mode is set to ZOOM_MODE_DISABLED, it will
  // reset the inner WebContents host zoom level to 0. If inner WebContents'
  // zoom mode is not yet set to ZOOM_MODE_DISABLED, it will incorrectly affect
  // other tab's inner WebContents zoom level.
  const zoom::ZoomController::ZoomMode zoom_mode =
      IsShownInTab() ? zoom::ZoomController::ZOOM_MODE_DEFAULT
                     : zoom::ZoomController::ZOOM_MODE_DISABLED;

  if (content::WebContents* inner_web_contents = GetInnerWebContents()) {
    auto* inner_zoom_controller =
        zoom::ZoomController::FromWebContents(inner_web_contents);
    if (!inner_zoom_controller) {
      zoom::ZoomController::CreateForWebContents(inner_web_contents);
      inner_zoom_controller =
          zoom::ZoomController::FromWebContents(inner_web_contents);
    }
    if (inner_zoom_controller) {
      inner_zoom_controller->SetZoomMode(zoom_mode);
    }
  }

  if (zoom_controller) {
    zoom_controller->SetZoomMode(zoom_mode);
  }

  if (IsShownInTab()) {
    SyncZoom(/*site_to_webui=*/true);
  }
}

void ContextualTasksUI::WebUIPrimaryPageChanged(content::Page& page) {
  ui::MojoWebUIController::WebUIPrimaryPageChanged(page);
  is_signed_in_on_page_load_ =
      ui_service_ && ui_service_->IsSignedInToBrowserWithValidCredentials();
  // Update zoom when WebUI is loaded.
  UpdateZoom();
}

void ContextualTasksUI::OnZoomLevelChanged(
    const content::HostZoomMap::ZoomLevelChange& change) {
  if (change.mode != content::HostZoomMap::ZOOM_CHANGED_FOR_HOST) {
    return;
  }

  content::WebContents* web_contents = web_ui()->GetWebContents();
  std::string_view current_host = web_contents->GetLastCommittedURL().host();

  if (change.host == tracked_zoom_host_) {
    UpdateZoom();
  } else if (!tracked_zoom_host_.empty() && !current_host.empty() &&
             change.host == current_host) {
    SyncZoom(/*site_to_webui=*/false);
  }
}

WEB_UI_CONTROLLER_TYPE_IMPL(ContextualTasksUI)
