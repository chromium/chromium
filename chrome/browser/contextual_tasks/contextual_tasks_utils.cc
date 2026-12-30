// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/containers/fixed_flat_map.h"
#include "base/feature_list.h"
#include "base/functional/function_ref.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/aim_message_poster.h"
#include "chrome/browser/contextual_tasks/contextual_tasks.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_interface.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/entry_point_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/site_exclusion_detail.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/tab_list/constants.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/search_engines/util.h"  // For IsAimURL(), IsAimZeroStateURL().
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_handle_factory.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_user_data.h"
#include "net/http/http_response_headers.h"
#if !BUILDFLAG(IS_ANDROID)
#include "build/branding_buildflags.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/contextual_tasks/contextual_tasks_ephemeral_button_controller.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/theme_resources.h"
#include "components/contextual_tasks/public/features.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/strings/grit/components_strings.h"
#include "ui/actions/actions.h"
#include "ui/base/models/image_model.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#endif
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/contextual_task_context.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/contextual_tasks/public/utils.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/common/url_constants.h"
#include "ipc/constants.mojom-shared.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/lens_server_proto/aim_communication.pb.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "ui/base/device_form_factor.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/color/color_provider_key.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_tasks/android/contextual_tasks_panel_host_desktop_android.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "ui/android/window_android.h"
#include "ui/base/base_window.h"
#else
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host_desktop.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "components/omnibox/common/omnibox_features.h"
#endif

namespace contextual_tasks {

namespace {

// Returns true if `url` is an AI Mode page. `IsAiUrl()` also covers AI Mode
// hosts that `IsAimURL()` does not know about (e.g. g.ai and a forced embedded
// page host).
bool IsAiModeUrl(const GURL& url, content::BrowserContext* browser_context) {
  if (IsAimURL(url) || IsAimZeroStateURL(url)) {
    return true;
  }
  if (!browser_context) {
    return false;
  }
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContextIfExists(
          browser_context);
  return ui_service && ui_service->IsAiUrl(url);
}

}  // namespace

std::vector<contextual_search::TabInfo> ToRestoredTabInfos(
    const ContextualTaskContext* context) {
  if (!context) {
    return {};
  }
  std::vector<contextual_search::TabInfo> restored_tabs;
  for (const auto& attachment : context->GetUrlAttachments()) {
    if (attachment.GetResourceType() != ResourceType::kWebpage ||
        !attachment.HasChromeTabData()) {
      continue;
    }
    // Skip entries with invalid URLs or empty titles.
    GURL url = attachment.GetURL();
    if (!url.is_valid()) {
      continue;
    }
    std::string title = base::UTF16ToUTF8(attachment.GetTitle());
    if (title.empty()) {
      continue;
    }
    contextual_search::TabInfo tab;
    if (attachment.GetTabSessionId().is_valid()) {
      tab.tab_id = attachment.GetTabSessionId();
    }
    tab.url = std::move(url);
    tab.title = std::move(title);
    tab.submitted = true;
    restored_tabs.push_back(std::move(tab));
  }
  return restored_tabs;
}

bool IsContextualTasksUrl(const GURL& url) {
  return url.scheme() == content::kChromeUIScheme &&
         url.host() == chrome::kChromeUIContextualTasksHost;
}

std::optional<std::string> GetAiModeThreadId(const GURL& url) {
  std::string thread_id;
  if (!net::GetValueForKeyInQuery(url, "mtid", &thread_id) ||
      thread_id.empty()) {
    return std::nullopt;
  }
  return thread_id;
}

void UpdateAiModeThreadForTask(ContextualTasksService& service,
                               const base::Uuid& task_id,
                               const std::string& thread_id,
                               const GURL& url,
                               std::optional<std::string> synced_title) {
  std::optional<std::string> title = std::move(synced_title);
  if (title.has_value() && title->empty()) {
    title.reset();
  }
  if (!title.has_value()) {
    std::optional<ContextualTask> existing_task =
        service.GetTaskFromServerId(ThreadType::kAiMode, thread_id);
    const bool has_existing_title = existing_task &&
                                    existing_task->GetThread() &&
                                    !existing_task->GetThread()->title.empty();
    if (!has_existing_title) {
      std::string query;
      if (net::GetValueForKeyInQuery(url, "q", &query)) {
        std::string trimmed = base::UTF16ToUTF8(
            base::TrimWhitespace(base::UTF8ToUTF16(query), base::TRIM_ALL));
        if (!trimmed.empty()) {
          title = std::move(trimmed);
        }
      }
    }
  }
  std::string mstk;
  service.UpdateThreadForTask(task_id, ThreadType::kAiMode, thread_id,
                              net::GetValueForKeyInQuery(url, "mstk", &mstk)
                                  ? std::make_optional(mstk)
                                  : std::nullopt,
                              title);
}

std::unique_ptr<
    contextual_search::ContextualSearchContextController::ConfigParams>
CreateQueryControllerConfigParams() {
  auto config_params = std::make_unique<
      contextual_search::ContextualSearchContextController::ConfigParams>();
  config_params->send_lns_surface = true;
  config_params->enable_viewport_images = true;
  config_params->attach_page_title_and_url_to_suggest_requests = false;
#if !BUILDFLAG(IS_ANDROID)
  // For desktop, prioritize suggestions for the first attached document when
  // the feature to open the cobrowse side panel with visual selection is
  // enabled. This is needed to be able to see zero state suggestions in the
  // cobrowse side panel.
  if (omnibox::kAskGCoBrowseWithVisualSelection.Get()) {
    config_params->prioritize_suggestions_for_the_first_attached_document =
        true;
  }
#endif
  return config_params;
}

void ShowAndRecordErrorPage(mojo::Remote<contextual_tasks::mojom::Page>& page,
                            contextual_search::ContextualSearchSource source) {
  if (page) {
    page->ShowErrorPage();
  }
  RecordErrorPageShown(source);
}

void RecordErrorPageShown(contextual_search::ContextualSearchSource source) {
  base::UmaHistogramEnumeration(
      base::StrCat({"ContextualSearch.ErrorPageShown", ".",
                    contextual_search::ContextualSearchMetricsRecorder::
                        ContextualSearchSourceToString(source)}),
      contextual_search::ContextualSearchErrorPage::kPageContextNotEligible);
}

void RecordInnerFrameContentsHttpResponseCode(int http_status_code,
                                              bool is_zero_state) {
  base::UmaHistogramSparse(
      "ContextualTasks.InnerFrameContents.HttpResponseCode", http_status_code);
  if (!is_zero_state) {
    base::UmaHistogramSparse(
        "ContextualTasks.InnerFrameContents.HttpResponseCode."
        "ExcludeZeroStateLoads",
        http_status_code);
  }
}

void RecordContextualTasksNavigationMetrics(
    content::NavigationHandle* navigation_handle,
    bool is_zero_state) {
  if (!navigation_handle || navigation_handle->IsSameDocument() ||
      !navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }
  const GURL& url = navigation_handle->GetURL();
  if (url.is_empty() || url.IsAboutBlank()) {
    return;
  }

  if (const net::HttpResponseHeaders* response_headers =
          navigation_handle->GetResponseHeaders()) {
    int response_code = response_headers->response_code();
    base::UmaHistogramSparse("ContextualTasks.Navigation.HttpResponseCode",
                             response_code);
    if (!is_zero_state) {
      base::UmaHistogramSparse(
          "ContextualTasks.Navigation.HttpResponseCode.ExcludeZeroStateLoads",
          response_code);
    }
  }

  net::Error net_error = navigation_handle->GetNetErrorCode();
  if (navigation_handle->HasCommitted() ||
      (net_error != net::OK && net_error != net::ERR_ABORTED)) {
    base::UmaHistogramSparse("ContextualTasks.Navigation.NetErrorCode",
                             std::abs(net_error));
  }
}

ContextualTasksUIInterface* GetWebUiInterface(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }

  content::WebUI* web_ui = web_contents->GetWebUI();
  if (!web_ui) {
    return nullptr;
  }

  content::WebUIController* controller = web_ui->GetController();
  if (!controller || !controller->GetType()) {
    return nullptr;
  }

  return controller->GetAs<ContextualTasksUI>();
}

bool IsTabSharingEligible(Profile* profile) {
  // Forcing entry point eligibility should ONLY be used for local testing and
  // debugging purposes to bypass server and backend eligibility checks.
  if (base::FeatureList::IsEnabled(
          kContextualTasksForceEntryPointEligibility)) {
    return true;
  }
  if (!profile || (profile->IsOffTheRecord() &&
                   !IsContextualTasksRearchitectureEnabled())) {
    return false;
  }
  if (!contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile->GetPrefs())) {
    return false;
  }
  auto* aim_service = AimEligibilityServiceFactory::GetForProfile(profile);
  return aim_service && aim_service->IsAimEligible() &&
         aim_service->IsFuseboxEligible();
}

namespace {

bool IsSidePanelEntryPointEligible(Profile* profile) {
  if (!CanShareTabContext(profile)) {
    return false;
  }
  auto* eligibility_manager =
      ContextualTasksEligibilityManager::GetForProfile(profile);
  return eligibility_manager && eligibility_manager->IsSidePanelAvailable();
}

}  // namespace

bool AreContextualTasksUpdatedEntryPointsEnabled(Profile* profile) {
  return base::FeatureList::IsEnabled(kContextualTasksUpdatedEntryPoints) &&
         IsSidePanelEntryPointEligible(profile);
}

bool IsLensOverlaySideDoorEnabled(Profile* profile) {
  return lens::features::IsLensOverlaySideDoorEnabled() &&
         IsSidePanelEntryPointEligible(profile);
}

bool ShouldShowAskGoogleContextMenu(Profile* profile) {
  return AreContextualTasksUpdatedEntryPointsEnabled(profile) &&
         kContextualTasksContextMenuShowAskGoogle.Get();
}

bool ShouldRouteAskGoogleToOmnibox(Profile* profile) {
  return AreContextualTasksUpdatedEntryPointsEnabled(profile) &&
         kContextualTasksContextMenuRouteAskGoogleToOmnibox.Get();
}

bool ShouldUseContextualTasksContextMenuSubmenu(Profile* profile) {
  // Check ShouldShowAskGoogleContextMenu so that the submenu is not used if
  // there is only one subitem.
  return ShouldShowAskGoogleContextMenu(profile) &&
         kContextualTasksContextMenuSubmenu.Get();
}

bool CanShareTabContext(Profile* profile) {
  if (!profile ||
      (profile->IsOffTheRecord() &&
       !IsContextualTasksRearchitectureEnabled()) ||
      !IsTabSharingEligible(profile)) {
    return false;
  }
  return contextual_search::ContextualSearchService::IsContextSharingEnabled(
      profile->GetPrefs());
}

lens::ImageEncodingOptions CreateImageEncodingOptions() {
  const auto& image_upload_config =
      ntp_composebox::FeatureConfig::Get().config.composebox().image_upload();
  return lens::ImageEncodingOptions{
      .max_size = image_upload_config.downscale_max_image_size(),
      .max_height = image_upload_config.downscale_max_image_height(),
      .max_width = image_upload_config.downscale_max_image_width(),
      .compression_quality = image_upload_config.image_compression_quality()};
}

void RecordTabAddedMetric(
    tabs::TabInterface* tab,
    contextual_search::ContextualSearchMetricsRecorder* metrics_recorder,
    bool is_tab_suggestion_chip,
    BrowserWindowInterface* browser_window_interface) {
  if (!metrics_recorder || !tab || !tab->GetContents()) {
    return;
  }
  if (!browser_window_interface) {
    browser_window_interface = tab->GetBrowserWindowInterface();
  }
  if (!browser_window_interface) {
    return;
  }

  auto* tab_list = TabListInterface::From(browser_window_interface);
  if (!tab_list) {
    return;
  }
  int tab_index = tab_list->GetIndexOfTab(tab->GetHandle());
  if (tab_index == ::tab_list::kNoTabIndex) {
    return;
  }

  const std::u16string& current_title = tab->GetContents()->GetTitle();

  int title_count = 0;
  std::vector<std::pair<size_t, base::TimeTicks>> last_active_times;
  auto all_tabs = tab_list->GetAllTabs();
  for (size_t i = 0; i < all_tabs.size(); i++) {
    tabs::TabInterface* tab_interface = all_tabs[i];
    if (!tab_interface || !tab_interface->GetContents()) {
      continue;
    }

    const std::u16string& tab_title = tab_interface->GetContents()->GetTitle();
    if (tab_title == current_title) {
      title_count++;
    }

    last_active_times.emplace_back(
        i, tab_interface->GetContents()->GetLastActiveTimeTicks());
  }

  bool has_duplicate_title = title_count > 1;

  std::vector<std::pair<size_t, base::TimeTicks>>
      reverse_chron_last_active_times(last_active_times.begin(),
                                      last_active_times.end());
  std::sort(reverse_chron_last_active_times.begin(),
            reverse_chron_last_active_times.end(),
            [](const std::pair<size_t, base::TimeTicks>& a,
               const std::pair<size_t, base::TimeTicks>& b) {
              return a.second > b.second;
            });
  std::optional<int> recency_ranking;
  for (size_t i = 0; i < reverse_chron_last_active_times.size(); ++i) {
    if (reverse_chron_last_active_times[i].first ==
        static_cast<size_t>(tab_index)) {
      recency_ranking = static_cast<int>(i);
      break;
    }
  }

  metrics_recorder->RecordTabAddedMetrics(has_duplicate_title, recency_ranking,
                                          is_tab_suggestion_chip);

  if (is_tab_suggestion_chip) {
    metrics_recorder->RecordAttachmentButtonUsed(
        contextual_search::ContextualSearchAttachmentButtonType::kSuggestedTab);
  } else {
    tabs::TabInterface* active_tab = tab_list->GetActiveTab();
    if (active_tab == tab) {
      metrics_recorder->RecordAttachmentButtonUsed(
          contextual_search::ContextualSearchAttachmentButtonType::kCurrentTab);
    } else {
      metrics_recorder->RecordAttachmentButtonUsed(
          contextual_search::ContextualSearchAttachmentButtonType::kRecentTab);
    }
  }
}

tabs::TabInterface* GetTabForProfile(int32_t tab_id,
                                     const Profile* expected_profile) {
  if (!expected_profile) {
    return nullptr;
  }
  tabs::TabInterface* const tab = tabs::TabHandle(tab_id).Get();
  return (tab && tab->GetProfile() == expected_profile) ? tab : nullptr;
}

int32_t ResolveRestoredTabIdForProfile(int32_t session_id,
                                       const Profile* expected_profile) {
  const int32_t mapped_handle =
      tabs::SessionMappedTabHandleFactory::GetInstance().GetHandleForSessionId(
          session_id);
  if (mapped_handle != tabs::TabHandle::NullValue) {
    // Keep `NullValue` when `session_id` maps to a live tab in another profile
    // rather than falling back to `session_id`.
    return GetTabForProfile(mapped_handle, expected_profile)
               ? mapped_handle
               : tabs::TabHandle::NullValue;
  }
  if (SessionID::IsValidValue(session_id) &&
      !tabs::TabHandle(session_id).Get()) {
    // Only fall back to the persisted `SessionID` when unmapped and not
    // colliding with any live `tabs::TabHandle`.
    return session_id;
  }
  return tabs::TabHandle::NullValue;
}

#if !BUILDFLAG(IS_ANDROID)
void RemoveTabUnderline(tabs::TabHandle tab_handle,
                        const Profile* expected_profile,
                        BrowserWindowInterface* browser_window_interface,
                        content::WebContents* source_web_contents) {
  if (!expected_profile ||
      (!base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) &&
       !IsContextualTasksSidePanelRearchitectureEnabled())) {
    return;
  }
  tabs::TabInterface* const tab = tab_handle.Get();
  if (tab && tab->GetProfile() != expected_profile) {
    return;
  }
  auto* browser_window =
      browser_window_interface
          ? browser_window_interface
          : (tab ? tab->GetBrowserWindowInterface() : nullptr);
  if (browser_window && browser_window->GetProfile() == expected_profile) {
    if (auto* provider = ActiveTaskContextProvider::From(browser_window)) {
      provider->RemoveLocalTabUnderline(tab_handle, source_web_contents);
    }
  }
}

base::expected<base::UnguessableToken,
               contextual_search::ContextUploadErrorType>
CaptureAndUploadTabContext(
    tabs::TabHandle tab_handle,
    const Profile* expected_profile,
    contextual_search::ContextualSearchSessionHandle* session_handle,
    base::RepeatingClosure on_context_uploaded,
    BrowserWindowInterface* browser_window_interface,
    ContextualTasksWebContentsUserData* user_data) {
  if (!session_handle) {
    return base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError);
  }

  tabs::TabInterface* const tab =
      GetTabForProfile(tab_handle.raw_value(), expected_profile);
  if (!tab) {
    return base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError);
  }

  lens::TabContextualizationController* tab_contextualization_controller =
      lens::TabContextualizationController::From(tab);
  if (!tab_contextualization_controller) {
    return base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError);
  }

  RecordTabAddedMetric(tab, session_handle->GetMetricsRecorder(),
                       /*is_tab_suggestion_chip=*/false,
                       browser_window_interface);

  if (omnibox::IsTabDeselectionInComposeboxEnabled() ||
      IsContextualTasksRearchitectureEnabled() ||
      IsContextualTasksSidePanelRearchitectureEnabled()) {
    if (content::WebContents* contents = tab->GetContents()) {
      SessionID session_id = sessions::SessionTabHelper::IdForTab(contents);
      if (session_id.is_valid()) {
        session_handle->RemoveDeselectedTab(session_id);
      }
    }
  }

  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) ||
      IsContextualTasksSidePanelRearchitectureEnabled()) {
    if (auto* browser_window = browser_window_interface
                                   ? browser_window_interface
                                   : tab->GetBrowserWindowInterface()) {
      if (auto* provider = ActiveTaskContextProvider::From(browser_window)) {
        provider->AddLocalTabUnderline(
            tab->GetHandle(),
            user_data ? &user_data->GetWebContents() : nullptr);
      }
    }
  }

  auto context_token = session_handle->CreateContextToken();
  if (user_data) {
    user_data->OnTabContextUploadStarted(context_token);
  }

  session_handle->RegisterPendingTabContextCapture(
      context_token,
      base::BindOnce(
          [](tabs::TabHandle tab_handle, base::UnguessableToken context_token) {
            if (tabs::TabInterface* tab = tab_handle.Get()) {
              if (auto* controller =
                      lens::TabContextualizationController::From(tab)) {
                controller->CancelPageContextRequest(context_token);
              }
            }
          },
          tab_handle, context_token),
      base::BindOnce(
          [](tabs::TabHandle tab_handle,
             base::WeakPtr<ContextualTasksWebContentsUserData> user_data,
             base::UnguessableToken context_token) {
            if (user_data) {
              RemoveTabUnderline(
                  tab_handle,
                  Profile::FromBrowserContext(
                      user_data->GetWebContents().GetBrowserContext()),
                  user_data->GetBrowserWindowInterface(),
                  &user_data->GetWebContents());
              user_data->DeleteContext(context_token);
              user_data->NotifyExtensionFramesTabContextUpdated();
            }
          },
          tab_handle, user_data ? user_data->AsWeakPtr() : nullptr,
          context_token));

  tab_contextualization_controller->GetPageContext(
      base::BindOnce(
          [](base::UnguessableToken context_token,
             base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
                 session_handle,
             base::WeakPtr<ContextualTasksWebContentsUserData> user_data,
             base::RepeatingClosure on_context_uploaded,
             std::unique_ptr<lens::ContextualInputData> page_content_data) {
            if (!session_handle) {
              return;
            }
            session_handle->CompletePendingTabContextCapture(context_token);
            auto uploaded_context_tokens =
                session_handle->GetUploadedContextTokens();
            if (std::ranges::find(uploaded_context_tokens, context_token) ==
                uploaded_context_tokens.end()) {
              return;
            }
            if (!page_content_data) {
              if (user_data) {
                user_data->OnContextUploadStatusChanged(
                    context_token, lens::MimeType::kUnknown,
                    contextual_search::ContextUploadStatus::kValidationFailed,
                    contextual_search::ContextUploadErrorType::
                        kBrowserProcessingError);
              }
              return;
            }
            session_handle->StartTabContextUploadFlow(
                context_token, std::move(page_content_data),
                CreateImageEncodingOptions());
            if (on_context_uploaded) {
              on_context_uploaded.Run();
            }
          },
          context_token, session_handle->AsWeakPtr(),
          user_data ? user_data->AsWeakPtr() : nullptr,
          std::move(on_context_uploaded)),
      context_token);

  return base::ok(context_token);
}
#endif

bool IsValidUrlForSuggestedTab(const GURL& url,
                               Profile* profile,
                               SiteExclusionDetail& site_exclusion_detail) {
  if (!url.is_valid() || url.IsAboutBlank()) {
    return false;
  }

  if (!(url.SchemeIsHTTPOrHTTPS() || url.SchemeIsFile())) {
    return false;
  }

  if (search::IsNTPOrRelatedURL(url, profile)) {
    return false;
  }

  CHECK(profile);

  // AI Mode pages cannot be picked in the tab picker (see
  // `ContextualSearchboxHandler::GetRecentTabInfos()`), so they are not
  // auto-suggested either.
  if (IsAiModeUrl(url, profile)) {
    return false;
  }

  base::ElapsedTimer timer;
  // Since site exclusions are expected to be rare, it is generally faster
  // and simpler to use list-like key processing instead of allocating with
  // `url.GetHost()` and then having to check the dictionary for various
  // domain substrings. Using `DomainIs` means sites like `en.wikipedia.org`
  // will be filtered if the site exclusions contain `wikipedia.org`.
  site_exclusion_detail.tabs_checked++;
  for (auto it : ReadSiteExclusionsFromPrefs(profile->GetPrefs())) {
    site_exclusion_detail.exclusions_checked++;
    if (url.DomainIs(it.first)) {
      site_exclusion_detail.tabs_filtered++;
      site_exclusion_detail.duration += timer.Elapsed();
      return false;
    }
  }
  site_exclusion_detail.duration += timer.Elapsed();

  return true;
}

std::unique_ptr<contextual_search::ContextualSearchContextController::
                    CreateClientToAimRequestInfo>
PrepareClientToAimRequestInfo(
    const std::string& query,
    contextual_search::ContextualSearchSessionHandle* session_handle,
    AimMessagePoster* message_poster,
    omnibox::ToolKey active_tool,
    omnibox::ModelKey active_model,
    std::optional<int64_t> active_tab_context_id,
    std::optional<base::UnguessableToken> overlay_token,
    bool is_voice_search,
    const std::map<std::string, std::string>& additional_cgi_params) {
  CHECK(message_poster);
  auto info =
      std::make_unique<contextual_search::ContextualSearchContextController::
                           CreateClientToAimRequestInfo>();
  info->query_text = query;
  info->additional_cgi_params = additional_cgi_params;
  info->query_text_source =
      is_voice_search ? lens::QueryPayload::QUERY_TEXT_SOURCE_VOICE_INPUT
                      : lens::QueryPayload::QUERY_TEXT_SOURCE_KEYBOARD_INPUT;
  info->query_start_time = base::Time::Now();
  if (overlay_token) {
    info->overlay_token = overlay_token;
  }

  info->active_tool = active_tool;
  info->active_model = active_model;

  if (active_tab_context_id.has_value()) {
    lens::ContextTurnMetadata active_tab_context_turn_metadata;
    active_tab_context_turn_metadata.set_context_id(*active_tab_context_id);
    active_tab_context_turn_metadata.mutable_tab_metadata()->set_is_active_tab(
        true);
    info->context_turn_metadata.push_back(active_tab_context_turn_metadata);
  }

  std::vector<base::UnguessableToken> file_tokens;
  if (session_handle) {
    file_tokens = session_handle->GetUploadedContextTokens();
  }

  for (const auto& token : file_tokens) {
    const contextual_search::FileInfo* file_info =
        session_handle->GetController()->GetFileInfo(token);
    if (file_info && file_info->GetInjectedInputId().has_value()) {
      SendInjectedInputRemovedUpdate(message_poster,
                                     file_info->GetInjectedInputId().value());
    }
  }

  if (overlay_token.has_value()) {
    if (!std::ranges::contains(file_tokens, *overlay_token)) {
      file_tokens.push_back(*overlay_token);
    }
    // When an overlay token is present, it implies a recent Lens Overlay
    // interaction, such as a region search. Setting this flag forces the
    // inclusion of that interaction's data in the request. This is required
    // to support immediate postmessage-based follow-up queries after the
    // initial search URL loads, allowing the user to ask follow-up questions
    // about the same region without re-selecting it.
    info->force_include_latest_interaction_request_data = true;
  }

  info->file_tokens = std::move(file_tokens);

  return info;
}

void FinalizeAndSendAimQuery(
    std::unique_ptr<contextual_search::ContextualSearchContextController::
                        CreateClientToAimRequestInfo> request_info,
    contextual_search::ContextualSearchSessionHandle* session_handle,
    AimMessagePoster* message_poster) {
  if (!session_handle || !message_poster) {
    return;
  }

  lens::ClientToAimMessage client_to_page_message =
      session_handle->CreateClientToAimRequest(std::move(request_info));

  message_poster->PostAimMessage(client_to_page_message);
}

void SendInjectedInputRemovedUpdate(AimMessagePoster* message_poster,
                                    const std::string& id) {
  CHECK(message_poster);

  lens::ClientToAimMessage client_to_aim_message;
  lens::InjectedInputUpdate* injected_input_update =
      client_to_aim_message.mutable_injected_input_update();
  injected_input_update->mutable_payload()->set_id(id);
  injected_input_update->mutable_payload()->set_update_type(
      lens::InjectedInputUpdatePayload::UpdateType::
          InjectedInputUpdatePayload_UpdateType_REMOVED);

  message_poster->PostAimMessage(client_to_aim_message);
}

bool IsAndroidMobileFormFactor() {
#if BUILDFLAG(IS_ANDROID)
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE;
#else
  return false;
#endif
}

bool IsAndroidDesktopFormFactor() {
#if BUILDFLAG(IS_ANDROID)
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_DESKTOP;
#else
  return false;
#endif
}

bool IsInternalPageUrl(const GURL& url) {
  return url.SchemeIs(content::kChromeUIScheme) ||
         url.SchemeIs(content::kChromeUIUntrustedScheme) ||
         url.SchemeIs("chrome-extension");
}

bool IsUrlValidForContextSharing(const GURL& url) {
  return url.is_valid() && !url.IsAboutBlank() && !IsInternalPageUrl(url);
}

bool IsRecentTabSelectable(
    tabs::TabInterface& tab,
    const GURL& url,
    const base::flat_set<SessionID>& always_include_tab_ids,
    bool exclude_page_context_ineligible_tabs) {
  // Never list blank or invalid URLs.
  if (!url.is_valid() || url.IsAboutBlank()) {
    return false;
  }

  // Keep tabs already attached to the session so users can deselect them.
  if (!always_include_tab_ids.empty() && tab.GetContents() &&
      always_include_tab_ids.contains(
          sessions::SessionTabHelper::IdForTab(tab.GetContents()))) {
    return true;
  }

  // AI Mode pages cannot be added as context. One that is already attached to
  // the session stays listed above so that it can be deselected.
  content::WebContents* contents = tab.GetContents();
  if (IsAiModeUrl(url, contents ? contents->GetBrowserContext() : nullptr)) {
    return false;
  }

  // Exclude unattached internal pages and, when requested, tabs whose last
  // known eligibility is not `kEligible`. Using the last known result keeps the
  // picker steady while a reloaded page is `kUnknown`, and tabs that have
  // never resolved stay hidden until they do.
  if (!IsUrlValidForContextSharing(url)) {
    return false;
  }
  if (exclude_page_context_ineligible_tabs) {
    auto* eligibility_helper = tabs::PageContextEligibilityHelper::From(&tab);
    if (!eligibility_helper ||
        eligibility_helper->GetLastKnownPageContextEligibility() !=
            optimization_guide::PageContextEligibilityStatus::kEligible) {
      return false;
    }
  }
  return true;
}

// static
std::unique_ptr<ContextualTasksPanelHost> ContextualTasksPanelHost::Create(
    BrowserWindowInterface* browser_window) {
#if BUILDFLAG(IS_ANDROID)
  // We shouldn't reach this method for phones and tablets.
  CHECK(IsContextualTasksFormFactorSupported());
  return std::make_unique<ContextualTasksPanelHostDesktopAndroid>(
      browser_window);
#else
  return std::make_unique<ContextualTasksPanelHostDesktop>(browser_window);
#endif
}

bool GetEffectivePinState(Profile* profile) {
  if (!profile) {
    return false;
  }
#if !BUILDFLAG(IS_ANDROID)
  if (auto* model = PinnedToolbarActionsModel::Get(profile)) {
    return model->Contains(kActionSidePanelShowContextualTasks);
  }
#endif
  return false;
}

#if !BUILDFLAG(IS_ANDROID)
void UpdatePinButtonVisibilityState(BrowserWindowInterface* browser_window) {
  if (!browser_window || !BrowserActions::From(browser_window)) {
    return;
  }

  actions::ActionItem* const scope_action =
      BrowserActions::From(browser_window)->root_action_item();
  if (!scope_action) {
    return;
  }

  actions::ActionItem* const action_item =
      actions::ActionManager::Get().FindAction(
          kActionSidePanelShowContextualTasks, scope_action);

  if (!action_item) {
    return;
  }

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  if (features::IsWebUIPinnedToolbarActionsEnabled() &&
      ShouldUseSuperGIconForPinButtons()) {
    // WebUI pinned toolbar actions resolves known resource images by comparing
    // the ImageSkia backing object against ResourceBundle, and applies the icon
    // size delta in CSS. Replace the resized ImageSkia with the raw resource
    // image if it is not already set so WebUI's known-resource check succeeds.
    const gfx::ImageSkia* const raw_super_g =
        ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
            IDR_GOOGLE_G_GRADIENT_20);
    if (raw_super_g && (!action_item->GetImage().IsImage() ||
                        !action_item->GetImage()
                             .GetImage()
                             .AsImageSkia()
                             .BackedBySameObjectAs(*raw_super_g))) {
      action_item->SetImage(ui::ImageModel::FromImageSkia(*raw_super_g));
    }
  }
#endif

  const bool is_pinning_eligible =
      contextual_tasks::EntryPointEligibilityManager::IsPinningEligible(
          browser_window->GetProfile());
  if (IsContextualTasksEphemeralPinButtonRefactorEnabled()) {
    action_item->SetProperty(
        actions::kActionItemPinnableKey,
        static_cast<std::underlying_type_t<actions::ActionPinnableState>>(
            is_pinning_eligible ? actions::ActionPinnableState::kPinnable
                                : actions::ActionPinnableState::kNotPinnable));

    if (!browser_window->GetProfile()->IsOffTheRecord()) {
      // Unpinned toolbar presence is owned by `ShowActionEphemerallyInToolbar`;
      // hiding `action_item` directly bypasses `AnimatingLayoutManager`
      // fade-out and leaves a popped-out button queued for removal that
      // resurrects if eligibility is restored before layout completes.
      if (!GetEffectivePinState(browser_window->GetProfile())) {
        action_item->SetVisible(true);
        return;
      }

      bool should_show_ephemeral = false;
      if (auto* ephemeral_controller =
              ContextualTasksEphemeralButtonController::From(browser_window)) {
        should_show_ephemeral =
            ephemeral_controller->ShouldShowEphemeralButton();
      }
      action_item->SetVisible(is_pinning_eligible || should_show_ephemeral);
    }
    return;
  }

  // If it's not eligible, actively pull it out of the pinned model space.
  // Do not pull it out if the user is currently in an incognito window, as
  // this would unpin it for the parent profile.
  if (!browser_window->GetProfile()->IsOffTheRecord()) {
    if (auto* model =
            PinnedToolbarActionsModel::Get(browser_window->GetProfile())) {
      if (model->Contains(kActionSidePanelShowContextualTasks)) {
        action_item->SetVisible(is_pinning_eligible);
      }
    }
  }
}

int GetContextualTasksPinningStringId(int default_resource_id) {
  const auto variant = GetContextualTasksPinningStringVariant();
  if (variant == PinningStringVariant::kAiMode) {
    return default_resource_id;
  }

  struct VariantIds {
    int side_panel;
    int in_side_panel;
    int in_chrome;
    int panel;
  };
#define CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(base_id)        \
  {                                                              \
    base_id, {                                                   \
      base_id##_SIDE_PANEL, base_id##_IN_SIDE_PANEL,             \
          base_id##_IN_CHROME, base_id##_PANEL                   \
    }                                                            \
  }
  static constexpr auto kVariants =
      base::MakeFixedFlatMap<int, VariantIds>({
          CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(
              IDS_CONTEXTUAL_TASKS_CUSTOMIZE_CHROME_LABEL),
          CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(
              IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CLOSE_TOOL_TIP),
          CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(
              IDS_CONTEXTUAL_TASKS_SIDE_PANEL_REOPEN_TOOL_TIP),
          CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(
              IDS_SIDE_PANEL_CONTEXTUAL_TASKS_PINNABLE_IPH),
          CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(
              IDS_CONTEXTUAL_TASKS_EPHEMERAL_TOOLBAR_BUTTON_IPH),
          CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(
              IDS_CONTEXTUAL_TASKS_EPHEMERAL_TOOLBAR_BUTTON_IPH_SCREENREADER),
          CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(
              IDS_CONTEXTUAL_TASKS_PINNED_ICON_CHANGED_IPH),
          CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(
              IDS_CONTEXTUAL_TASKS_PINNED_ICON_CHANGED_IPH_SCREENREADER),
          CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS(
              IDS_TUTORIAL_CONTEXTUAL_TASKS_STEP3),
      });
#undef CONTEXTUAL_TASKS_PINNING_STRING_VARIANTS

  const auto it = kVariants.find(default_resource_id);
  if (it == kVariants.end()) {
    return default_resource_id;
  }

  switch (variant) {
    case PinningStringVariant::kAiMode:
      return default_resource_id;
    case PinningStringVariant::kSidePanel:
      return it->second.side_panel;
    case PinningStringVariant::kInSidePanel:
      return it->second.in_side_panel;
    case PinningStringVariant::kInChrome:
      return it->second.in_chrome;
    case PinningStringVariant::kPanel:
      return it->second.panel;
  }
}

int GetContextualTasksEphemeralButtonContextMenuCloseTextId() {
  switch (GetEphemeralButtonContextMenuOption()) {
    case EphemeralButtonContextMenuOption::kHideSidePanel:
      return IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTEXT_MENU_REMOVE;
    case EphemeralButtonContextMenuOption::kCloseSidePanel:
      return IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTEXT_MENU_CLOSE;
    case EphemeralButtonContextMenuOption::kDismissActiveSearch:
      return IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTEXT_MENU_DISMISS_ACTIVE_SEARCH;
    case EphemeralButtonContextMenuOption::kDismissActiveSearchInTab:
      return IDS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTEXT_MENU_DISMISS_ACTIVE_SEARCH_IN_TAB;
  }
}
#endif

lens::ClientToAimMessage GetHandshakeMessageProto() {
  lens::ClientToAimMessage message;
  lens::HandshakePing* ping = message.mutable_handshake_ping();
  ping->add_capabilities(lens::FeatureCapability::DEFAULT);
  ping->add_capabilities(lens::FeatureCapability::OPEN_THREADS_VIEW);
  ping->add_capabilities(lens::FeatureCapability::COBROWSING_DISPLAY_CONTROL);
  if (base::FeatureList::IsEnabled(kContextualTasksContextLibrary)) {
    ping->add_capabilities(lens::FeatureCapability::THREAD_CONTEXT_LIBRARY);
  }
  if (base::FeatureList::IsEnabled(kEnableNotifyZeroStateRenderedCapability)) {
    ping->add_capabilities(lens::FeatureCapability::NOTIFY_ZERO_STATE_RENDERED);
  }
  if (ShouldEnableLockAndUnlockInputCapability()) {
    ping->add_capabilities(lens::FeatureCapability::UNLOCK_INPUT);
    ping->add_capabilities(lens::FeatureCapability::LOCK_INPUT);
  }
  return message;
}

lens::ClientToSearchMessage GetSearchHandshakeMessageProto(Profile* profile) {
  lens::ClientToSearchMessage message;
  lens::ClientToSearchMessage::HandshakePing* ping =
      message.mutable_handshake_ping();
  if (CanShareTabContext(profile)) {
    ping->add_capabilities(lens::ClientToSearchMessage::HandshakePing::TABS);
  }
  ping->add_capabilities(lens::ClientToSearchMessage::HandshakePing::LENS);
  ping->add_capabilities(
      lens::ClientToSearchMessage::HandshakePing::LENS_CHIP_CORNER_CLOSE);
  ping->add_capabilities(
      lens::ClientToSearchMessage::HandshakePing::LENS_CHIP_ASPECT_RATIOS);
  return message;
}

std::vector<uint8_t> GetSerializedHandshakeMessage() {
  lens::ClientToAimMessage message = GetHandshakeMessageProto();
  const size_t size = message.ByteSizeLong();
  std::vector<uint8_t> serialized_message(size);
  message.SerializeToArray(serialized_message.data(), size);
  return serialized_message;
}

void RecordExtensionHandshakeStatus(ExtensionHandshakeStatus status) {
  base::UmaHistogramEnumeration("ContextualTasks.ExtensionHandshake.Status",
                                status);
}

void RecordExtensionHandshakeLatency(base::TimeDelta latency) {
  base::UmaHistogramMediumTimes("ContextualTasks.ExtensionHandshake.Latency",
                                latency);
}

void RecordExtensionPostMessageError(ExtensionPostMessageError error) {
  base::UmaHistogramEnumeration("ContextualTasks.ExtensionPostMessage.Error",
                                error);
}

void RecordExtensionQueuedSearchMessagesDropped(size_t count) {
  base::UmaHistogramCounts100(
      "ContextualTasks.ExtensionPostMessage.QueuedSearchMessagesDropped",
      count);
}

void RecordSidePanelLinkClickedMetrics(
    ui::mojom::WindowOpenDisposition disposition) {
  ContextualTasksLinkOpenDisposition open_disposition =
      ContextualTasksLinkOpenDisposition::kOther;
  switch (disposition) {
    case ui::mojom::WindowOpenDisposition::kCurrentTab:
      open_disposition = ContextualTasksLinkOpenDisposition::kCurrentTab;
      break;
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
      open_disposition = ContextualTasksLinkOpenDisposition::kNewForegroundTab;
      break;
    case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
      open_disposition = ContextualTasksLinkOpenDisposition::kNewBackgroundTab;
      break;
    case ui::mojom::WindowOpenDisposition::kNewWindow:
      open_disposition = ContextualTasksLinkOpenDisposition::kNewWindow;
      break;
    case ui::mojom::WindowOpenDisposition::kOffTheRecord:
      open_disposition = ContextualTasksLinkOpenDisposition::kOffTheRecord;
      break;
    default:
      open_disposition = ContextualTasksLinkOpenDisposition::kOther;
      break;
  }
  base::UmaHistogramBoolean(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel", true);
  base::RecordAction(base::UserMetricsAction(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel"));
  base::UmaHistogramEnumeration(
      "ContextualTasks.AiResponse.UserAction.LinkClicked.Panel.OpenDisposition",
      open_disposition);
}

bool ShouldUseDarkMode(content::WebContents* web_contents, const GURL& url) {
  CHECK(web_contents);
  // 1. An explicit CS URL param wins.
  if (std::optional<bool> url_dark_mode = GetDarkModeFromUrl(url)) {
    return *url_dark_mode;
  }
  return ShouldUseDarkModeForWebContents(web_contents);
}

bool ShouldUseDarkModeForWebContents(content::WebContents* web_contents) {
  CHECK(web_contents);
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
#if BUILDFLAG(IS_ANDROID)
  // Always use dark mode in Incognito-branded profiles (including Incognito
  // CCTs), even if `web_contents` has not yet bound its color provider source.
  if (profile && profile->IsIncognitoBranded()) {
    return true;
  }
  // When attached to a window on Android, prefer the WebContents color mode
  // so per-window light/dark overrides take precedence. Before ThinWebView
  // attaches `web_contents`, CreateWebContents() already binds it to its host
  // BrowserWindowInterface's WindowAndroid (so attaching that same window
  // later will not re-fire OnColorProviderChanged()); check that host window's
  // color mode here so initial loads match it. For windowless WebContents,
  // fall back to the profile's ThemeServiceAndroid setting.
  if (web_contents->GetTopLevelNativeWindow()) {
    return web_contents->GetColorMode() ==
           ui::ColorProviderKey::ColorMode::kDark;
  }
  if (auto* browser_window = webui::GetBrowserWindowInterface(web_contents)) {
    if (ui::BaseWindow* base_window = browser_window->GetWindow()) {
      if (ui::WindowAndroid* native_window = base_window->GetNativeWindow()) {
        return native_window->GetColorMode() ==
               ui::ColorProviderKey::ColorMode::kDark;
      }
    }
  }
  return ShouldUseDarkModeForProfile(profile);
#else
  // Use dark mode if it's incognito or the Desktop theme is dark.
  return ShouldUseDarkModeForProfile(profile);
#endif
}

bool ShouldUseDarkModeForProfile(Profile* profile) {
  // Assume light mode as fallback.
  if (!profile) {
    return false;
  }

  // Always use dark mode in Incognito-branded profiles (including Incognito
  // CCTs on Android), matching ChromeWindowColorProviderDelegate.
  if (profile->IsIncognitoBranded()) {
    return true;
  }

  // In all other cases, respect the theme service dark mode preferences
  // (including ThemeServiceAndroid on Android).
  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile);
  return theme_service && theme_service->BrowserUsesDarkColors();
}

bool IsInLockedChromeOsFullscreen(const BrowserWindowInterface* browser) {
#if !BUILDFLAG(IS_ANDROID)
  return BrowserWindowFullscreenController::IsLockedFullscreen(browser);
#else
  return false;
#endif
}

GURL GetFeedbackPageUrl(BrowserWindowInterface* browser,
                        content::WebContents* fallback_web_contents) {
  GURL page_url = fallback_web_contents
                      ? fallback_web_contents->GetLastCommittedURL()
                      : GURL();
  if (!browser) {
    return page_url;
  }
  if (auto* tab_list = TabListInterface::From(browser)) {
    if (auto* active_tab = tab_list->GetActiveTab()) {
      if (active_tab->GetContents()) {
        const GURL& committed_url =
            active_tab->GetContents()->GetLastCommittedURL();
        if (!committed_url.is_empty()) {
          page_url = committed_url;
        }
      }
    }
  }
  return page_url;
}

namespace {

// Tracks the latest browser-verified user interaction timestamp consumed by
// `ConsumeUserActivation()` for an outermost `WebContents`, preventing a single
// click from being replayed via `HasRecentInteraction()`.
class ConsumedUserInteractionData
    : public content::WebContentsUserData<ConsumedUserInteractionData> {
 public:
  ~ConsumedUserInteractionData() override = default;

  base::TimeTicks last_consumed_interaction_time() const {
    return last_consumed_interaction_time_;
  }

  void RecordConsumedInteractionTime(base::TimeTicks interaction_time) {
    last_consumed_interaction_time_ =
        std::max(last_consumed_interaction_time_, interaction_time);
  }

 private:
  explicit ConsumedUserInteractionData(content::WebContents* web_contents)
      : content::WebContentsUserData<ConsumedUserInteractionData>(
            *web_contents) {}
  friend class content::WebContentsUserData<ConsumedUserInteractionData>;

  base::TimeTicks last_consumed_interaction_time_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(ConsumedUserInteractionData);

}  // namespace

bool HasUnconsumedUserActivation(content::RenderFrameHost* source_rfh) {
  if (!source_rfh) {
    return false;
  }
  if (source_rfh->HasTransientUserActivation()) {
    return true;
  }
  content::WebContents* source_wc =
      content::WebContents::FromRenderFrameHost(source_rfh);
  if (!source_wc || !source_wc->HasRecentInteraction()) {
    return false;
  }
  const auto* data = ConsumedUserInteractionData::FromWebContents(
      source_wc->GetOutermostWebContents());
  const base::TimeTicks last_consumed =
      data ? data->last_consumed_interaction_time() : base::TimeTicks();
  return source_wc->GetLastInteractionTimeTicks() > last_consumed;
}

bool ConsumeUserActivation(content::RenderFrameHost* source_rfh) {
  if (!source_rfh) {
    return false;
  }
  content::WebContents* source_wc =
      content::WebContents::FromRenderFrameHost(source_rfh);
  if (source_rfh->ConsumeTransientUserActivation()) {
    if (source_wc && source_wc->HasRecentInteraction()) {
      ConsumedUserInteractionData::GetOrCreateForWebContents(
          source_wc->GetOutermostWebContents())
          ->RecordConsumedInteractionTime(
              source_wc->GetLastInteractionTimeTicks());
    }
    return true;
  }
  if (!source_wc || !source_wc->HasRecentInteraction()) {
    return false;
  }
  const base::TimeTicks interaction_time =
      source_wc->GetLastInteractionTimeTicks();
  auto* data = ConsumedUserInteractionData::GetOrCreateForWebContents(
      source_wc->GetOutermostWebContents());
  if (interaction_time <= data->last_consumed_interaction_time()) {
    return false;
  }
  data->RecordConsumedInteractionTime(interaction_time);
  return true;
}

content::WebContents* OpenURLFromSidePanel(
    BrowserWindowInterface* browser_window,
    content::WebContents* hosted_web_contents,
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  if (!source || source != hosted_web_contents) {
    return nullptr;
  }

  // Allow the side panel's own WebUI (`chrome://contextual-tasks`) to reload or
  // navigate itself in-place without forwarding to the active browser tab.
  if (params.disposition == ui::mojom::WindowOpenDisposition::kCurrentTab &&
      ContextualTasksUiService::IsContextualTasksUrl(params.url)) {
    content::NavigationController::LoadURLParams load_url_params(params);
    base::WeakPtr<content::NavigationHandle> navigation_handle =
        source->GetController().LoadURLWithParams(load_url_params);
    if (navigation_handle_callback && navigation_handle) {
      std::move(navigation_handle_callback).Run(*navigation_handle);
    }
    return source;
  }

  if (!browser_window) {
    VLOG(1) << "Cannot find browser to open URL from tab.";
    return nullptr;
  }

  TabListInterface* tab_list = TabListInterface::From(browser_window);
  tabs::TabInterface* active_tab =
      tab_list ? tab_list->GetActiveTab() : nullptr;
#if !BUILDFLAG(IS_ANDROID)
  if (!active_tab) {
    active_tab = browser_window->GetActiveTabInterface();
  }
#endif
  if (!active_tab) {
    return nullptr;
  }

  // Resolve the frame that requested this navigation.
  content::RenderFrameHost* source_rfh = nullptr;
  if (params.initiator_frame_token.has_value()) {
    source_rfh = content::RenderFrameHost::FromFrameToken(
        content::GlobalRenderFrameHostToken(
            params.initiator_process_id, params.initiator_frame_token.value()));
  } else {
    source_rfh = content::RenderFrameHost::FromID(
        params.source_render_process_id, params.source_render_frame_id);
  }
  // Only an initiator that actually lives in this side panel (including an
  // embedded <webview> guest) may be trusted; treat anything else as an unknown
  // initiator so that its state (notably user activation) is not attributed to
  // this side panel.
  if (source_rfh) {
    content::WebContents* source_rfh_wc =
        content::WebContents::FromRenderFrameHost(source_rfh);
    if (!source_rfh_wc ||
        source_rfh_wc->GetOutermostWebContents() != hosted_web_contents) {
      source_rfh = nullptr;
    }
  }

  // Restrict forwarded navigations to valid HTTP/HTTPS URLs.
  if (!params.url.is_valid() || !params.url.SchemeIsHTTPOrHTTPS()) {
    return nullptr;
  }

  content::OpenURLParams modified_params = params;

  // Sanitize `user_gesture`, untrusted initiator metadata, and `disposition`
  // unless the request was created by the browser for a context menu command.
  // Note that IPCs sent from the legacy `chrome://contextual-tasks` WebUI frame
  // have `is_renderer_initiated` cleared by `Navigator::RequestOpenURL()`, so
  // checking `!params.started_from_context_menu` ensures those IPCs are still
  // validated.
  if (params.is_renderer_initiated || !params.started_from_context_menu) {
    // Reject requests from hidden side panels before consuming user activation.
    if (source->GetVisibility() == content::Visibility::HIDDEN) {
      return nullptr;
    }

    if (!source_rfh) {
      modified_params.initiator_frame_token.reset();
      modified_params.initiator_process_id =
          content::ChildProcessHost::kInvalidUniqueID;
      modified_params.source_render_process_id =
          content::ChildProcessHost::kInvalidUniqueID;
      modified_params.source_render_frame_id = IPC::mojom::kRoutingIdNone;
      if (modified_params.is_renderer_initiated) {
        modified_params.initiator_origin = url::Origin();
      }
    }
    if (modified_params.user_gesture && !ConsumeUserActivation(source_rfh)) {
      modified_params.user_gesture = false;
    }

    switch (modified_params.disposition) {
      case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
      case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
      case ui::mojom::WindowOpenDisposition::kNewPopup:
      case ui::mojom::WindowOpenDisposition::kNewWindow:
        break;
      default:
        modified_params.disposition =
            ui::mojom::WindowOpenDisposition::kNewForegroundTab;
        break;
    }
  }

  // Reset frame_tree_node_id to prevent mismatched frame tree lookups in the
  // target navigation controller.
  modified_params.frame_tree_node_id = content::FrameTreeNodeId();

  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      source->GetBrowserContext());
  auto* controller = ContextualTasksPanelController::From(browser_window);
  std::optional<ContextualTask> current_task =
      controller ? controller->GetCurrentTask() : std::nullopt;

  // For verified user-activated navigations in the rearchitected side panel
  // (such as links clicked in subframes or `window.open()` with `noopener`),
  // route through `ContextualTasksUiService::HandleNavigation` so that side
  // panel parameter injection, citation handling, active-tab clobbering, and
  // task association apply consistently. Unactivated requests must continue to
  // fall through to the active tab's delegate so `PopupBlockerTabHelper` can
  // block them.
  if (modified_params.user_gesture && !params.started_from_context_menu &&
      IsContextualTasksSidePanelRearchitectureEnabled() && ui_service &&
      ui_service->HandleNavigation(
          modified_params, source, /*is_from_embedded_page=*/false,
          /*from_can_create_window=*/false, /*is_same_site_or_from_ui=*/false,
          modified_params.initiator_origin,
          source_rfh ? std::make_optional(source_rfh->GetGlobalFrameToken())
                     : std::nullopt,
          blink::mojom::WindowFeatures())) {
    return nullptr;
  }

  // Pass the active tab's WebContents as the source so the navigation pipeline
  // has the correct context to evaluate disposition and popup blocking rules.
  content::WebContents* tab_contents = active_tab->GetContents();
  if (tab_contents && tab_contents->GetDelegate()) {
    content::WebContents* new_contents =
        tab_contents->GetDelegate()->OpenURLFromTab(
            tab_contents, modified_params,
            std::move(navigation_handle_callback));
    if (new_contents && new_contents != tab_contents &&
        new_contents->GetBrowserContext() == source->GetBrowserContext()) {
      if (ui_service && current_task) {
        ui_service->AssociateWebContentsToTask(new_contents,
                                               current_task->GetTaskId());
      }
      tabs::TabInterface* new_tab =
          tabs::TabInterface::MaybeGetFromContents(new_contents);
      if (tab_list && new_tab && new_tab != active_tab &&
          tab_list->GetIndexOfTab(new_tab->GetHandle()) !=
              ::tab_list::kNoTabIndex) {
        tab_list->SetOpenerForTab(new_tab->GetHandle(),
                                  active_tab->GetHandle());
      }
    }
    return new_contents;
  }
  return nullptr;
}

namespace {

std::optional<std::string> ResolveToolbarThreadTitle(content::WebContents* wc,
                                                     const GURL& url,
                                                     bool is_ai_url) {
  if (!is_ai_url || !wc) {
    return std::nullopt;
  }
  if (url == wc->GetLastCommittedURL()) {
    if (auto* user_data =
            ContextualTasksWebContentsUserData::FromWebContents(wc)) {
      if (std::optional<std::string> synced_title =
              user_data->GetSyncedThreadTitle()) {
        return synced_title;
      }
      if (user_data->GetPageState() ==
          ContextualTasksWebContentsUserData::PageState::kZeroState) {
        return std::nullopt;
      }
    }
  }
  std::string query_value;
  if (net::GetValueForKeyInQuery(url, "q", &query_value)) {
    std::string trimmed = base::UTF16ToUTF8(
        base::TrimWhitespace(base::UTF8ToUTF16(query_value), base::TRIM_ALL));
    if (!trimmed.empty()) {
      return trimmed;
    }
  }
  return std::nullopt;
}

void UpdateToolbarStateForUrl(content::WebContents* wc,
                              const GURL& url,
                              ContextualTasksUiService* ui_service,
                              ContextualTasksUIBase* toolbar_ui) {
  const bool is_ai_url = ui_service && ui_service->IsAiUrl(url);
  toolbar_ui->SetIsAiPage(is_ai_url);
  toolbar_ui->UpdateProfileIndicator(url);
  toolbar_ui->SetThreadTitle(ResolveToolbarThreadTitle(wc, url, is_ai_url));
}

}  // namespace

void UpdateToolbarStateFromWebContents(BrowserWindowInterface* browser_window,
                                       content::WebContents* wc,
                                       ContextualTasksUIBase* toolbar_ui,
                                       bool use_last_committed_url) {
  if (!toolbar_ui) {
    return;
  }

  if (!wc || !browser_window || !browser_window->GetProfile()) {
    toolbar_ui->SetIsAiPage(false);
    toolbar_ui->SetThreadTitle(std::nullopt);
    toolbar_ui->UpdateProfileIndicator(GURL());
    return;
  }

  const GURL& url =
      use_last_committed_url ? wc->GetLastCommittedURL() : wc->GetVisibleURL();
  if (url == wc->GetLastCommittedURL() && wc->GetPrimaryMainFrame() &&
      wc->GetPrimaryMainFrame()->IsErrorDocument()) {
    toolbar_ui->SetIsAiPage(false);
    toolbar_ui->SetThreadTitle(std::nullopt);
    toolbar_ui->UpdateProfileIndicator(GURL());
    return;
  }

  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      browser_window->GetProfile());
  UpdateToolbarStateForUrl(wc, url, ui_service, toolbar_ui);
}

void UpdateToolbarThreadTitleFromWebContents(
    BrowserWindowInterface* browser_window,
    content::WebContents* wc,
    ContextualTasksUIBase* toolbar_ui) {
  if (!toolbar_ui || !wc || !browser_window || !browser_window->GetProfile()) {
    return;
  }
  if (wc->GetPrimaryMainFrame() &&
      wc->GetPrimaryMainFrame()->IsErrorDocument()) {
    toolbar_ui->SetThreadTitle(std::nullopt);
    return;
  }
  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      browser_window->GetProfile());
  const GURL& url = wc->GetLastCommittedURL();
  const bool is_ai_url = ui_service && ui_service->IsAiUrl(url);
  toolbar_ui->SetThreadTitle(ResolveToolbarThreadTitle(wc, url, is_ai_url));
}

bool IsTaskWaitingForUrl(BrowserWindowInterface* browser_window,
                         content::WebContents* wc) {
  if (!browser_window || !browser_window->GetProfile() || !wc) {
    return false;
  }
  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      browser_window->GetProfile());
  auto* helper = ContextualSearchWebContentsHelper::FromWebContents(wc);
  return ui_service && helper && helper->task_id().has_value() &&
         ui_service->IsTaskWaitingForUrl(helper->task_id().value());
}

bool HandleSidePanelDidFinishNavigation(
    content::NavigationHandle* navigation_handle,
    BrowserWindowInterface* browser_window,
    content::WebContents* wc,
    ContextualTasksUIBase* toolbar_ui,
    bool& ignore_next_stop_loading_for_about_blank,
    base::FunctionRef<void()> hide_ghost_loader) {
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return false;
  }

  if (!navigation_handle->IsSameDocument()) {
    const GURL& url = navigation_handle->GetURL();
    if (url.is_empty() || url.IsAboutBlank()) {
      ignore_next_stop_loading_for_about_blank = true;
      return false;
    }
  }

  if (!navigation_handle->HasCommitted()) {
    if (!navigation_handle->IsSameDocument()) {
      UpdateToolbarStateFromWebContents(browser_window, wc, toolbar_ui,
                                        /*use_last_committed_url=*/true);
      if (IsTaskWaitingForUrl(browser_window, wc)) {
        return false;
      }
      hide_ghost_loader();
    }
    return false;
  }

  if (navigation_handle->IsErrorPage()) {
    if (toolbar_ui) {
      toolbar_ui->SetIsAiPage(false);
      toolbar_ui->SetThreadTitle(std::nullopt);
      toolbar_ui->UpdateProfileIndicator(GURL());
    }
    if (IsTaskWaitingForUrl(browser_window, wc)) {
      return false;
    }
    hide_ghost_loader();
    return false;
  }

  if (!toolbar_ui) {
    return false;
  }

  ContextualTasksUiService* ui_service = nullptr;
  if (browser_window && browser_window->GetProfile()) {
    ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
        browser_window->GetProfile());
  }

  UpdateToolbarStateForUrl(wc, navigation_handle->GetURL(), ui_service,
                           toolbar_ui);
  toolbar_ui->MaybeTriggerPinningPromo();
  return true;
}

}  // namespace contextual_tasks
