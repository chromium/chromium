// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "chrome/browser/contextual_tasks/contextual_tasks_composebox_handler.h"

#include <algorithm>
#include <optional>
#include <set>
#include <vector>

#include "base/barrier_closure.h"
#include "base/base64.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "base/uuid.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/contextual_tasks.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/entry_point_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/smart_tab_sharing_metrics.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/desktop_query_contextualizer_delegate.h"
#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "chrome/browser/ui/webui/cr_components/composebox/composebox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_tasks/public/context_decoration_params.h"
#include "components/contextual_tasks/public/contextual_task_context.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/contextual_tasks/public/utils.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/lens_overlay_metrics.h"
#include "components/lens/lens_url_utils.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_deduplication/url_deduplication_helper.h"
#include "content/public/browser/navigation_controller.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "net/base/mime_util.h"
#include "net/base/url_util.h"
#include "third_party/lens_server_proto/aim_communication.pb.h"
#include "third_party/lens_server_proto/aim_query.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/skia_util.h"
#include "ui/shell_dialogs/select_file_dialog.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "components/omnibox/common/omnibox_features.h"
#else
#include "base/android/content_uri_utils.h"
#endif

namespace {

std::string ExtractMimeType(const base::FilePath& path) {
#if BUILDFLAG(IS_ANDROID)
  if (path.IsContentUri()) {
    return base::GetContentUriMimeType(path);
  }
#endif

  std::string mime_type;
  const base::FilePath::StringType extension = path.Extension();
  if (!extension.empty()) {
    // substr(1) strips the leading dot from the extension
    net::GetMimeTypeFromExtension(extension.substr(1), &mime_type);
  }
  return mime_type;
}

std::unique_ptr<FileData> ReadFileAndProcess(
    const base::FilePath& local_path,
    const base::FilePath::StringType& display_name) {
  auto file_data = std::make_unique<FileData>();

  if (!base::ReadFileToString(local_path, &file_data->bytes)) {
    LOG(ERROR) << "Failed to read file from path: "
               << local_path.AsUTF8Unsafe();
  }

  file_data->mime_type = ExtractMimeType(local_path);

  const base::FilePath name_path = display_name.empty()
                                       ? local_path.BaseName()
                                       : base::FilePath(display_name);
  file_data->name = name_path.AsUTF8Unsafe();

  return file_data;
}

class ContextualTasksOmniboxClient : public ContextualOmniboxClient {
 public:
  ContextualTasksOmniboxClient(
      Profile* profile,
      content::WebContents* web_contents,
      ContextualTasksComposeboxHandler* composebox_handler)
      : ContextualOmniboxClient(profile, web_contents),
        composebox_handler_(composebox_handler) {}
  ~ContextualTasksOmniboxClient() override = default;

  // OmniboxClient:
  metrics::OmniboxEventProto::PageClassification GetPageClassification(
      bool is_prefetch) const override {
    return metrics::OmniboxEventProto::CO_BROWSING_COMPOSEBOX;
  }

  std::optional<lens::proto::LensOverlaySuggestInputs>
  GetLensOverlaySuggestInputs() const override;

  void OnAutocompleteAccept(
      const GURL& destination_url,
      TemplateURLRef::PostContent* post_content,
      ui::mojom::WindowOpenDisposition disposition,
      ui::PageTransition transition,
      omnibox::AutocompleteMatchType match_type,
      base::TimeTicks match_selection_timestamp,
      bool destination_url_entered_without_scheme,
      bool destination_url_entered_with_http_scheme,
      const std::u16string& text,
      const AutocompleteMatch& match,
      const AutocompleteMatch& alternative_nav_match) override;

 private:
  raw_ptr<ContextualTasksComposeboxHandler> composebox_handler_;
  raw_ptr<ContextualSearchboxHandler> contextual_searchbox_handler_;
};

std::optional<lens::proto::LensOverlaySuggestInputs>
ContextualTasksOmniboxClient::GetLensOverlaySuggestInputs() const {
  if (!contextual_tasks::GetIsContextualTasksSuggestionsEnabled()) {
    return std::nullopt;
  }

  return ContextualOmniboxClient::GetLensOverlaySuggestInputs();
}

void ContextualTasksOmniboxClient::OnAutocompleteAccept(
    const GURL& destination_url,
    TemplateURLRef::PostContent* post_content,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    omnibox::AutocompleteMatchType match_type,
    base::TimeTicks match_selection_timestamp,
    bool destination_url_entered_without_scheme,
    bool destination_url_entered_with_http_scheme,
    const std::u16string& text,
    const AutocompleteMatch& match,
    const AutocompleteMatch& alternative_nav_match) {
  const std::map<std::string, std::string>& additional_params =
      lens::GetParametersMapWithoutQuery(destination_url);

  std::string query_text;
  net::GetValueForKeyInQuery(destination_url, "q", &query_text);
  composebox_handler_->CreateAndSendQueryMessage(
      query_text, /*is_voice_search=*/false, additional_params);
}

#if !BUILDFLAG(IS_ANDROID)
lens::LensOverlayDismissalSource ToLensOverlayDismissalSource(
    composebox::mojom::LensOverlayDismissalSource dismissal_source) {
  switch (dismissal_source) {
    case composebox::mojom::LensOverlayDismissalSource::
        kContextualTasksImageUploadsDisabled:
      return lens::LensOverlayDismissalSource::
          kContextualTasksImageUploadsDisabled;
  }
  NOTREACHED() << "Unknown dismissal source: "
               << static_cast<int>(dismissal_source);
}
#endif

// Tells the window's contextual tasks panel that a query was submitted, if
// `webui_contents` is the panel's active `WebContents`. A query submitted from
// a Contextual Tasks UI shown in a tab isn't counted for the panel's session.
void NotifyPanelOfQuerySubmitted(content::WebContents* webui_contents) {
  BrowserWindowInterface* browser_window_interface =
      webui::GetBrowserWindowInterface(webui_contents);
  if (!browser_window_interface) {
    return;
  }
  auto* controller = contextual_tasks::ContextualTasksPanelController::From(
      browser_window_interface);
  if (controller && controller->IsPanelOpenForContextualTask() &&
      controller->GetActiveWebContents() == webui_contents) {
    controller->OnQuerySubmitted();
  }
}

}  // namespace

ContextualTasksComposeboxHandler::ContextualTasksComposeboxHandler(
    contextual_tasks::ContextualTasksUIInterface* web_ui_interface,
    Profile* profile,
    content::WebContents* web_contents,
    mojo::PendingReceiver<composebox::mojom::PageHandler> pending_handler,
    mojo::PendingReceiver<searchbox::mojom::PageHandler>
        pending_searchbox_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page,
    GetSessionHandleCallback get_session_callback,
    ClearSessionHandleCallback clear_session_callback,
    TakeInputStateModelCallback take_input_model_callback)
    : ComposeboxHandler(
          std::move(pending_handler),
          std::move(pending_searchbox_handler),
          std::move(pending_searchbox_page),
          profile,
          web_contents,
          std::make_unique<ContextualTasksOmniboxClient>(profile,
                                                         web_contents,
                                                         this),
          std::move(get_session_callback),
          std::move(clear_session_callback)),
      take_input_model_callback_(std::move(take_input_model_callback)),
      web_ui_interface_(web_ui_interface),
      contextual_tasks_service_(
          contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
              profile)),
      desktop_delegate_(std::make_unique<
                        contextual_tasks::DesktopQueryContextualizerDelegate>(
          profile,
          base::BindRepeating(
              &ContextualTasksComposeboxHandler::GetContextualSessionHandle,
              base::Unretained(this)),
          base::BindRepeating(
              &ContextualSearchboxHandler::CreateImageEncodingOptions),
          contextual_tasks::ContextualTasksContextServiceFactory::GetForProfile(
              profile),
          base::BindRepeating(
              &contextual_tasks::ContextualTasksUIInterface::GetBrowser,
              base::Unretained(web_ui_interface)))),
      recontextualizer_(std::make_unique<contextual_tasks::QueryContextualizer>(
          contextual_tasks_service_,
          desktop_delegate_.get())) {
  if (contextual_tasks_service_) {
    contextual_tasks_service_observation_.Observe(contextual_tasks_service_);
  }
  // Set the callback for getting suggest inputs from the session.
  // The session is owned by WebUI controller and accessed via callback.
  // It is safe to use Unretained because omnibox client is owned by `this`.
  auto* omnibox_client = static_cast<ContextualTasksOmniboxClient*>(client());
  omnibox_client->SetSuggestInputsCallback(
      base::BindRepeating(&ContextualTasksComposeboxHandler::GetSuggestInputs,
                          base::Unretained(this)));
  omnibox_client->SetHasPreviousSubmittedThreadContextCallback(
      base::BindRepeating(&ContextualTasksComposeboxHandler::
                              SessionHandleHasPreviousSubmittedThreadContext,
                          base::Unretained(this)));
  omnibox_client->SetHasAutoSuggestedTabCallback(base::BindRepeating(
      &ContextualTasksComposeboxHandler::HasAutoSuggestedTab,
      base::Unretained(this)));

  InitializeInputStateModel();
}

ContextualTasksComposeboxHandler::~ContextualTasksComposeboxHandler() {
  ResetFileDialog();
  web_ui_interface_->SetComposeboxHandler(nullptr);
}

void ContextualTasksComposeboxHandler::ResetFileDialog() {
  if (file_dialog_) {
    scoped_refptr<ui::SelectFileDialog> dialog = std::move(file_dialog_);
    dialog->ListenerDestroyed();
  }
}

void ContextualTasksComposeboxHandler::MarkContextUploadFinished(
    const base::UnguessableToken& token) {
  pending_context_uploads_.erase(token);
  UpdateHasUnsubmittedQuery();
  MaybeSendPendingQuery();
}

void ContextualTasksComposeboxHandler::MarkDelayedTabUploadFinished(
    const int32_t tab_id) {
  pending_delayed_tab_ids_.erase(tab_id);
  MaybeSendPendingQuery();
}

void ContextualTasksComposeboxHandler::OnContextUploadStatusChanged(
    const base::UnguessableToken& context_token,
    lens::MimeType mime_type,
    contextual_search::ContextUploadStatus context_upload_status,
    const std::optional<contextual_search::ContextUploadErrorType>&
        error_type) {
  // Lens is not enabled on Android.
#if !BUILDFLAG(IS_ANDROID)
  // If the file token corresponds to the token uploaded via Lens when the
  // overlay is opened, then there is no need to do anything about the file
  // upload status.
  if (auto* controller = GetLensSearchController()) {
    if (controller->query_router() &&
        controller->query_router()->overlay_tab_context_file_token() ==
            context_token) {
      return;
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  ContextualSearchboxHandler::OnContextUploadStatusChanged(
      context_token, mime_type, context_upload_status, error_type);
  // Associate tab with task.

  using ContextUploadStatus = contextual_search::ContextUploadStatus;
  bool is_terminal_upload_status =
      context_upload_status == ContextUploadStatus::kUploadSuccessful ||
      context_upload_status == ContextUploadStatus::kUploadFailed ||
      context_upload_status == ContextUploadStatus::kUploadExpired ||
      context_upload_status == ContextUploadStatus::kValidationFailed ||
      context_upload_status == ContextUploadStatus::kUploadReplaced;

  // Modality chips are injected directly from the server and do not go through
  // `AddFileContext` or `AddTabContext` on the client. Consequently, their
  // tokens are not pre-registered in `pending_context_uploads_`.
  // To ensure the query flow properly tracks in-flight modality chip state
  // (e.g. stashing queries while waiting for `cluster_info_`), the token must
  // be inserted into `pending_context_uploads_` on any non-terminal status.
  if (is_terminal_upload_status) {
    MarkContextUploadFinished(context_token);
  } else {
    auto* session_handle = GetContextualSessionHandle();
    if (session_handle && session_handle->GetController()) {
      const auto* file_info =
          session_handle->GetController()->GetFileInfo(context_token);
      if (file_info && file_info->input_data &&
          file_info->input_data->modality_chip_props.has_value()) {
        pending_context_uploads_.insert(context_token);
      }
    }
  }
  if (context_upload_status == ContextUploadStatus::kUploadSuccessful ||
      context_upload_status == ContextUploadStatus::kUploadFailed ||
      context_upload_status == ContextUploadStatus::kValidationFailed) {
    auto* contextual_session_handle = GetContextualSessionHandle();
    if (!contextual_session_handle) {
      return;
    }

    const contextual_search::FileInfo* file_info =
        contextual_session_handle->GetController()->GetFileInfo(context_token);

    if (!file_info || !file_info->tab_session_id.has_value()) {
      return;
    }

    auto task_id = web_ui_interface_->GetTaskId();
    if (task_id.has_value() && contextual_tasks_service_) {
      if (context_upload_status == ContextUploadStatus::kUploadSuccessful) {
        contextual_tasks_service_->AssociateTabWithTask(
            task_id.value(), file_info->tab_session_id.value());
      } else {
        contextual_tasks_service_->DisassociateTabFromTask(
            task_id.value(), file_info->tab_session_id.value());
      }
    }
  }
}

void ContextualTasksComposeboxHandler::StartPlatformVoiceRecognition() {
  web_ui_interface_->StartPlatformVoiceRecognition();
}

void ContextualTasksComposeboxHandler::SetActiveToolMode(
    omnibox::ToolKey tool,
    bool is_set_by_server) {
  omnibox::ToolKey previous_tool =
      input_state_model_ ? input_state_model_->GetInputState().active_tool
                         : omnibox::kUnspecifiedToolKey;

  ContextualSearchboxHandler::SetActiveToolMode(tool, is_set_by_server);
  if (!is_set_by_server) {
    // Send an AIM query to notify AIM webpage (client side) of previous
    // tool (`tool_mode`) and the newly changed tool (`new_tool_mode`).
    // This path runs when a tool is added (or swapped), or removed.
    // This causes side effects on AIM webpage; e.g., Canvas chip
    // removed in Chrome -> Canvas popup is removed in AIM webpage.
    auto request_info =
        std::make_unique<contextual_search::ContextualSearchContextController::
                             CreateClientToAimRequestInfo>();
    request_info->exit_tool_info =
        contextual_search::ContextualSearchContextController::
            CreateClientToAimRequestInfo::ExitToolInfo{
                .tool_mode = previous_tool,
                .new_tool_mode = tool,
            };
    contextual_tasks::FinalizeAndSendAimQuery(std::move(request_info),
                                              GetContextualSessionHandle(),
                                              web_ui_interface_);
  }
}

void ContextualTasksComposeboxHandler::SubmitQuery(
    const std::string& query_text,
    uint8_t mouse_button,
    bool alt_key,
    bool ctrl_key,
    bool meta_key,
    bool shift_key,
    bool is_voice_search) {
  CreateAndSendQueryMessage(query_text, is_voice_search);
  // TODO(crbug.com/469535685): This should reflect the response from the
  // webview when PostAimMessage provides one.
}

void ContextualTasksComposeboxHandler::CreateAndSendQueryMessage(
    const std::string& query,
    bool is_voice_search,
    const std::map<std::string, std::string>& additional_cgi_params) {
  contextual_tasks::LogThreadWithTabsSubmitted(IsSmartTabSharingActive());
  if (IsSmartTabSharingActive() &&
      !contextual_tasks::ShouldToggleOffAfterSubmit()) {
    auto* session_handle = GetContextualSessionHandle();
    if (session_handle && !session_handle->previous_turns().empty()) {
      contextual_tasks::LogOptOutMidThread(false);
    }
  }
  base::RecordAction(base::UserMetricsAction(
      "ContextualTasks.Composebox.UserAction.QuerySubmitted"));
  NotifyPanelOfQuerySubmitted(web_ui_interface_->GetWebUIWebContents());
  auto* session_handle = GetContextualSessionHandle();

  // Retrieve the overlay token before closing the overlay, as the controller
  // might be destroyed or reset during closure.
#if !BUILDFLAG(IS_ANDROID)
  std::optional<base::UnguessableToken> overlay_token = GetLensOverlayToken();
  bool has_visual_selection = overlay_token.has_value();

  // Every time a query is submitted, close the Lens overlay if it's open.
  CloseLensOverlay(
      lens::LensOverlayDismissalSource::kContextualTasksQuerySubmitted);
#else
  std::optional<base::UnguessableToken> overlay_token;
  bool has_visual_selection = false;
#endif
  std::optional<base::Uuid> task_id = web_ui_interface_->GetTaskId();

  // Drop any delayed tabs that closed or do not belong to `profile_` before
  // checking `IsAnyContextUploading()` or taking the early-return path below.
  std::erase_if(delayed_tabs_, [this](const auto& pair) {
    tabs::TabInterface* const tab = GetTabForProfile(pair.second);
    if (!tab || !tab->GetContents()) {
      pending_delayed_tab_ids_.erase(pair.second);
      return true;
    }
    return false;
  });

  bool is_only_visual_selection =
      has_visual_selection && !IsAnyContextUploading() && session_handle &&
      session_handle->GetUploadedContextTokens().empty();
  if (is_only_visual_selection) {
    ContinueCreateAndSendQueryMessage(query, task_id, overlay_token,
                                      is_voice_search, additional_cgi_params);
    return;
  }

  // TODO(crbug.com/528416084): Move this recontextualization logic to a helper.
  std::vector<contextual_tasks::QueryContextualizer::TabId>
      tabs_to_recontextualize;
  // Get the active tab handle now, as recontextualization is an async process
  // and fetching the active tab later may result in unexpected behavior.
  tabs::TabInterface* active_tab = nullptr;
  auto* browser_window_interface = webui::GetBrowserWindowInterface(
      web_ui_interface_->GetWebUIWebContents());
  if (browser_window_interface) {
    TabListInterface* tab_list =
        TabListInterface::From(browser_window_interface);
    if (tab_list) {
      active_tab = tab_list->GetActiveTab();
      if (active_tab && !has_visual_selection) {
        bool should_block_recontextualize = false;
        if (omnibox::IsTabDeselectionInComposeboxEnabled() &&
            !IsSmartTabSharingActive()) {
          if (session_handle) {
            SessionID session_id =
                sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
            GURL current_url = active_tab->GetContents()->GetLastCommittedURL();
            should_block_recontextualize = session_handle->IsTabDeselected(
                session_id, current_url,
                base::UTF16ToUTF8(active_tab->GetTitle()));
          }
        }
        if (!should_block_recontextualize) {
          tabs_to_recontextualize.push_back(
              active_tab->GetHandle().raw_value());
        }
      }
    }

    auto* controller = contextual_tasks::ContextualTasksPanelController::From(
        browser_window_interface);
    if (controller && controller->IsPanelOpenForContextualTask()) {
      // Assume that if the panel is open for contextual tasks, the query is
      // being submitted from the side panel.
      controller->OnAiInteraction();
    }
  }

  std::vector<contextual_tasks::QueryContextualizer::TabId>
      tabs_to_force_contextualize;
  tabs_to_force_contextualize.reserve(delayed_tabs_.size());
  for (const auto& [token, tab_id] : delayed_tabs_) {
    tabs_to_force_contextualize.push_back(tab_id);
  }
  delayed_tabs_.clear();

  // Kick off the on-submit contextualization flow to upload delayed tabs and
  // recontextualize the active tab.
  recontextualization_pending_count_++;
  auto callback = base::BindOnce(
      [](base::WeakPtr<ContextualTasksComposeboxHandler> handler,
         std::string query, std::optional<base::Uuid> task_id,
         std::optional<base::UnguessableToken> token, bool voice,
         std::map<std::string, std::string> cgi_params,
         base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
             handle) {
        if (!handler) {
          return;
        }
        // The session handle is accessed via GetContextualSessionHandle(),
        // so we ignore it here.
        handler->ContinueCreateAndSendQueryMessage(query, task_id, token, voice,
                                                   std::move(cgi_params));
      },
      weak_factory_.GetWeakPtr(), query, task_id, overlay_token,
      is_voice_search, additional_cgi_params);

  contextual_tasks::QueryContextualizer::ContextualizeParams params;
  params.task_id = GetContextualTasksService() ? task_id : std::nullopt;
  params.query_text = query;
  params.tabs_to_recontextualize = tabs_to_recontextualize;
  params.auto_suggested_chip_tabs = tabs_to_force_contextualize;
  params.on_ineligible_callback = base::BindRepeating(
      &ContextualTasksComposeboxHandler::OnPageContextIneligible,
      weak_factory_.GetWeakPtr());
  params.on_processed_callback =
      base::BindRepeating(&ContextualTasksComposeboxHandler::
                              OnTabProcessedForQueryContextualization,
                          weak_factory_.GetWeakPtr());
  params.complete_callback = std::move(callback);
  params.enable_smart_tab_selection = IsSmartTabSharingActive();
  recontextualizer_->Contextualize(std::move(params));
}

contextual_tasks::ContextualTasksService*
ContextualTasksComposeboxHandler::GetContextualTasksService() {
  return contextual_tasks_service_;
}

void ContextualTasksComposeboxHandler::ResetInputStateModel() {
  ComposeboxHandler::ResetInputStateModel();
}

void ContextualTasksComposeboxHandler::UpdateStateFromUrl(const GURL& url) {
  if (input_state_model()) {
    input_state_model()->UpdateStateFromUrl(url);
  }
}

void ContextualTasksComposeboxHandler::OnTaskChanged() {
  // The page can attach a tab right before the task changes (e.g. the
  // auto-suggested tab when starting a new thread). ClearFiles() drops that
  // context here without the page knowing, so remember the attached tabs and
  // tell the page about the ones that are gone below. Tabs already submitted
  // in the previous thread are skipped: the page has already removed them from
  // its attached context, so a kUploadReplaced status for them would only be
  // stashed in its `earlyTerminalUploads` map and never consumed. Delayed tabs
  // are never submitted (their tokens are minted locally rather than by the
  // session handle, and SubmitQuery() clears `delayed_tabs_` before uploading
  // them), so they are always included.
  std::set<base::UnguessableToken> submitted_tokens;
  if (auto* session_handle = GetContextualSessionHandle()) {
    for (const auto& token :
         session_handle->GetActiveSubmittedContextTokens()) {
      submitted_tokens.insert(token);
    }
  }
  std::vector<base::UnguessableToken> attached_tab_tokens;
  for (const auto& [token, tab_id] : selected_tabs) {
    if (!submitted_tokens.contains(token)) {
      attached_tab_tokens.push_back(token);
    }
  }
  for (const auto& [token, tab_id] : delayed_tabs_) {
    attached_tab_tokens.push_back(token);
  }
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    // The session handle can be carried over from the side panel WebContents
    // (via UpdateContextualSearchWebContentsHelperForTask) and still hold the
    // tabs submitted/persisted in the previous thread. Clear them before
    // ClearFiles() runs so ClearFiles() does not retain the previous thread's
    // submitted tabs in selected_tabs, and rather than relying on
    // SetSmartTabSharingActive(false), which is a no-op when Smart Tab Sharing
    // is disabled or already inactive.
    if (auto* session_handle = GetContextualSessionHandle()) {
      session_handle->ClearSubmittedContextTokens();
      session_handle->SetPersistedTabs({});
      session_handle->set_deselected_tabs_urls({});
      session_handle->SetRestoredTabs({});
    }
  }
  ClearFiles(/*should_block_auto_suggested_tabs=*/false);
  if (SearchboxHandler::page_) {
    for (const auto& token : attached_tab_tokens) {
      SearchboxHandler::page_->OnContextualInputStatusChanged(
          token, contextual_search::ContextUploadStatus::kUploadReplaced,
          std::nullopt);
    }
  }
  SetSmartTabSharingActive(false);
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    if (auto* browser = web_ui_interface_->GetBrowser()) {
      if (auto* provider =
              contextual_tasks::ActiveTaskContextProvider::From(browser)) {
        provider->ClearAllLocalTabUnderlines();
        provider->RefreshContext();
      }
    }
  }
  InitializeInputStateModel();
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    // Clear any restored tabs on the page for the new thread; the new thread's
    // restored tabs are populated from the server once its context loads (see
    // ContextualTasksUI::OnRestoredTabsFetched()).
    SetAimThreadRestoredTabs({});
  }
}

std::vector<int32_t> ContextualTasksComposeboxHandler::GetSelectedTabIds()
    const {
  std::vector<int32_t> tab_ids =
      ContextualSearchboxHandler::GetSelectedTabIds();
  for (const auto& [token, tab_id] : delayed_tabs_) {
    tabs::TabInterface* const tab =
        contextual_tasks::GetTabForProfile(tab_id, profile_);
    if (!tab || !tab->GetContents()) {
      continue;
    }
    tab_ids.push_back(tab_id);
  }
  return tab_ids;
}

bool ContextualTasksComposeboxHandler::HasUnsubmittedQuery() {
  // Intentionally calls the base class GetSelectedTabIds() rather than the
  // override, which also includes `delayed_tabs_`.
  if (!pending_context_uploads_.empty() ||
      !ContextualSearchboxHandler::GetSelectedTabIds().empty()) {
    return true;
  }
#if !BUILDFLAG(IS_ANDROID)
  // Has visual selection.
  if (visual_selection_token_.has_value()) {
    return true;
  }
#endif
  // Check if there are any uploaded tabs in the session handle.
  return !GetUploadedContextTokens().empty();
}

void ContextualTasksComposeboxHandler::UpdateHasUnsubmittedQuery() {
  if (!web_ui_interface_) {
    return;
  }
  content::WebContents* web_contents = web_ui_interface_->GetWebUIWebContents();
  if (!web_contents) {
    return;
  }
  contextual_tasks::ContextualTasksWebContentsUserData::
      GetOrCreateForWebContents(web_contents)
          ->set_has_unsubmitted_query(HasUnsubmittedQuery());
}

void ContextualTasksComposeboxHandler::OnWillBeDestroyed() {
  contextual_tasks_service_observation_.Reset();
  contextual_tasks_service_ = nullptr;
}

void ContextualTasksComposeboxHandler::OnTaskDisassociatedFromTab(
    const base::Uuid& task_id,
    SessionID tab_id) {
  if (!web_ui_interface_ || web_ui_interface_->GetTaskId() != task_id) {
    return;
  }

  std::optional<int32_t> tab_handle_id;
  if (BrowserWindowInterface* browser = web_ui_interface_->GetBrowser()) {
    if (TabListInterface* tab_list = TabListInterface::From(browser)) {
      for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
        if (tab && tab->GetContents() &&
            sessions::SessionTabHelper::IdForTab(tab->GetContents()) ==
                tab_id) {
          tab_handle_id = tab->GetHandle().raw_value();
          break;
        }
      }
    }
  }

  if (tab_handle_id.has_value()) {
    if (auto* auto_suggestion_manager =
            web_ui_interface_->GetAutoSuggestionManager();
        auto_suggestion_manager &&
        auto_suggestion_manager->GetCurrentSuggestion() &&
        auto_suggestion_manager->GetCurrentSuggestion()->tab_id ==
            *tab_handle_id) {
      auto_suggestion_manager->SetCurrentSuggestion(nullptr);
      UpdateSuggestedTabContext(nullptr);
    }
  }

  OnTabDisassociated(tab_id, tab_handle_id);
}

void ContextualTasksComposeboxHandler::OnTabDisassociated(
    SessionID tab_session_id,
    std::optional<int32_t> tab_handle_id) {
  std::set<base::UnguessableToken> tokens_to_delete;
  if (tab_handle_id.has_value()) {
    for (const auto& [token, tab_id] : delayed_tabs_) {
      if (tab_id == *tab_handle_id) {
        tokens_to_delete.insert(token);
      }
    }
    for (const auto& [token, tab_id] : selected_tabs) {
      if (tab_id == *tab_handle_id) {
        tokens_to_delete.insert(token);
      }
    }
  }
  auto* session_handle = GetContextualSessionHandle();
  const bool had_submitted_tabs =
      session_handle && !session_handle->GetSubmittedContextFileInfos().empty();
  if (session_handle && tab_session_id.is_valid()) {
    base::UnguessableToken token =
        session_handle->GetTokenForTab(tab_session_id);
    if (!token.is_empty()) {
      tokens_to_delete.insert(token);
    }
  }

  for (const auto& token : tokens_to_delete) {
    DeleteContextFromBrowser(token, /*from_automatic_chip=*/false);
  }

  if (had_submitted_tabs &&
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    CacheSubmittedTabsFromSessionHandle();
    if (session_handle &&
        session_handle->GetSubmittedContextFileInfos().empty()) {
      SetAimThreadRestoredTabs({});
    }
  }

  if (SearchboxHandler::page_) {
    SearchboxHandler::page_->OnTabStripChanged();
  }
}

void ContextualTasksComposeboxHandler::InitializeInputStateModel() {
  if (take_input_model_callback_) {
    std::unique_ptr<contextual_search::InputStateModel> current_input_state =
        take_input_model_callback_.Run();

    if (current_input_state) {
      ResetInputStateModel();

      content::WebContents* web_contents =
          web_ui_interface_->GetWebUIWebContents();
      auto* user_data =
          contextual_tasks::ContextualTasksWebContentsUserData::FromWebContents(
              web_contents);
      if (!user_data) {
        contextual_tasks::ContextualTasksWebContentsUserData::
            CreateForWebContents(web_contents);
        user_data = contextual_tasks::ContextualTasksWebContentsUserData::
            FromWebContents(web_contents);
      }
      user_data->set_input_state_model(std::move(current_input_state));
      input_state_model_ = user_data->input_state_model();

      smart_tab_sharing_active_for_thread_ =
          input_state_model_->IsSmartTabSharingActive();
      if (auto* session_handle = GetContextualSessionHandle()) {
        session_handle->set_smart_tab_sharing_active(
            input_state_model_->IsSmartTabSharingActive());
      }

      input_state_subscription_ =
          input_state_model_->Subscribe(base::BindRepeating(
              &ContextualTasksComposeboxHandler::OnInputStateChanged,
              weak_ptr_factory_.GetWeakPtr()));

      input_state_model_->Initialize();
    } else {
      ResetInputStateModel();
      ContextualSearchboxHandler::InitializeInputStateModel();
    }
  } else {
    ResetInputStateModel();
    ContextualSearchboxHandler::InitializeInputStateModel();
  }

  if (contextual_tasks::ShouldToggleOffAfterSubmit() &&
      HasSubmittedContextOrTurns()) {
    DeactivateSmartTabSharing();
  }

  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    const std::vector<int32_t>& restored_tab_ids =
        web_ui_interface_->GetRestoredTabIds();
    SearchboxHandler::page_->SetRestoredTabIds(restored_tab_ids);
    // Set cached submitted tabs so they show up before thread loading is
    // complete and after submission.
    CacheSubmittedTabsFromSessionHandle();
  }

  if (input_state_model_) {
    // crbug.com/488112121: Temporary implementation to disable file and deep
    // search when the aegc=1 URL parameter is present on the AI page.
    // This is moved from the WebUI to C++ to avoid extra Mojo APIs.
    GURL inner_frame_url = web_ui_interface_->GetInnerFrameUrl();
    std::string aegc_val;
    if (net::GetValueForKeyInQuery(inner_frame_url, "aegc", &aegc_val) &&
        aegc_val == "1") {
      input_state_model_->SetPermanentlyDisabledTools(
          {omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH});
      input_state_model_->SetPermanentlyDisabledInputTypes(
          {omnibox::InputType::INPUT_TYPE_LENS_FILE});
    }
  }
}

bool ContextualTasksComposeboxHandler::IsContextualSearchTabSharingEligible()
    const {
  return contextual_tasks::IsTabSharingEligible(profile_);
}

void ContextualTasksComposeboxHandler::SetAimThreadRestoredTabs(
    std::vector<searchbox::mojom::TabInfoPtr> tabs) {
  if (!IsContextualSearchTabSharingEligible()) {
    if (SearchboxHandler::page_) {
      SearchboxHandler::page_->SetAimThreadRestoredTabs({});
    }
    return;
  }

  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    // Collect IDs and URLs of tabs that are now committed in thread history.
    std::set<int32_t> restored_tab_ids;
    std::set<GURL> restored_urls;
    for (const auto& tab : tabs) {
      restored_tab_ids.insert(tab->tab_id);
      restored_urls.insert(tab->url);
    }

    // Remove any delayed tabs that have transitioned to restored tabs.
    std::erase_if(delayed_tabs_, [&](const auto& pair) {
      if (restored_tab_ids.contains(pair.second)) {
        pending_delayed_tab_ids_.erase(pair.second);
        return true;
      }
      return false;
    });

    // If the currently auto-suggested tab is now a restored tab, clear the
    // uncommitted auto-suggested chip in the WebUI composebox.
    auto* auto_suggestion_manager =
        web_ui_interface_->GetAutoSuggestionManager();
    if (auto_suggestion_manager) {
      const auto* current_suggestion =
          auto_suggestion_manager->GetCurrentSuggestion();
      if (current_suggestion &&
          (restored_tab_ids.contains(current_suggestion->tab_id) ||
           restored_urls.contains(current_suggestion->url))) {
        if (SearchboxHandler::page_) {
          SearchboxHandler::page_->UpdateAutoSuggestedTabContext(
              nullptr, /*invocation_source=*/std::nullopt);
        }
      }
    }
  }

  if (SearchboxHandler::page_) {
    SearchboxHandler::page_->SetAimThreadRestoredTabs(std::move(tabs));
  }
}

void ContextualTasksComposeboxHandler::CacheSubmittedTabsFromSessionHandle() {
  if (!base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) ||
      !IsContextualSearchTabSharingEligible()) {
    return;
  }
#if !BUILDFLAG(IS_ANDROID)
  if (visual_selection_token_.has_value()) {
    return;
  }
  if (auto* controller = GetLensSearchController()) {
    if (controller->lens_overlay_controller()->HasRegionSelection() &&
        controller->query_router() &&
        controller->query_router()
            ->overlay_tab_context_file_token()
            .has_value()) {
      return;
    }
  }
#endif
  auto* session_handle = GetContextualSessionHandle();
  if (!session_handle) {
    return;
  }
  std::vector<searchbox::mojom::TabInfoPtr> submitted_tabs;
  std::vector<contextual_search::FileInfo> file_infos =
      session_handle->GetSubmittedContextFileInfos();
  // Ensures the tabs are ordered by their selection time.
  std::sort(file_infos.begin(), file_infos.end(),
            [](const contextual_search::FileInfo& a,
               const contextual_search::FileInfo& b) {
              return a.selection_time < b.selection_time;
            });
  for (const contextual_search::FileInfo& file_info : file_infos) {
    if ((file_info.mime_type == lens::MimeType::kHtml ||
         file_info.mime_type == lens::MimeType::kAnnotatedPageContent) &&
        (file_info.tab_url.has_value() || file_info.tab_title.has_value())) {
      searchbox::mojom::TabInfoPtr tab_info = searchbox::mojom::TabInfo::New();
      int32_t tab_id = tabs::TabHandle::NullValue;
      if (file_info.tab_session_id.has_value()) {
        tab_id = contextual_tasks::ResolveRestoredTabIdForProfile(
            file_info.tab_session_id.value().id(), profile_);
      }
      tab_info->tab_id = tab_id;
      tab_info->title = file_info.tab_title.value_or("");
      tab_info->url = file_info.tab_url.value_or(GURL());

      // Remove any existing entry for the same tab so it moves to the most
      // recent position with its updated title and URL.
      std::erase_if(submitted_tabs, [&](const auto& existing) {
        if (tab_info->tab_id != tabs::TabHandle::NullValue &&
            existing->tab_id != tabs::TabHandle::NullValue) {
          return existing->tab_id == tab_info->tab_id;
        }
        return !tab_info->url.is_empty() && existing->url == tab_info->url;
      });
      submitted_tabs.push_back(std::move(tab_info));
    }
  }
  if (!submitted_tabs.empty()) {
    SetAimThreadRestoredTabs(std::move(submitted_tabs));
  }
}

void ContextualTasksComposeboxHandler::AddFileContextFromBrowser(
    searchbox::mojom::SelectedFileInfoPtr file_info,
    AddFileContextCallback callback) {
  base::UnguessableToken token = base::UnguessableToken::Create();
  ContextualSearchboxHandler::page_->AddFileContext(token,
                                                    std::move(file_info));
  std::move(callback).Run(base::ok(token));
}

void ContextualTasksComposeboxHandler::OnPageContextIneligible() {
  web_ui_interface_->OnPageContextEligibilityChecked(false);
}

void ContextualTasksComposeboxHandler::OnTabProcessedForQueryContextualization(
    contextual_tasks::QueryContextualizer::TabId id) {
  pending_delayed_tab_ids_.erase(id);
}

void ContextualTasksComposeboxHandler::ContinueCreateAndSendQueryMessage(
    std::string query,
    std::optional<base::Uuid> original_task_id,
    std::optional<base::UnguessableToken> overlay_token,
    bool is_voice_search,
    const std::map<std::string, std::string>& additional_cgi_params) {
  if (recontextualization_pending_count_ > 0) {
    recontextualization_pending_count_--;
  }
  if (web_ui_interface_->GetTaskId() != original_task_id) {
    return;
  }
  // Create a client to aim message and send it to the page.
  if (auto* session_handle = GetContextualSessionHandle()) {
    if (auto* metrics_recorder = session_handle->GetMetricsRecorder()) {
      if (metrics_recorder->source() !=
          contextual_search::ContextualSearchSource::kContextualTasks) {
        metrics_recorder->UpdateContextualSearchSource(
            contextual_search::ContextualSearchSource::kContextualTasks);
      }
    }
    contextual_tasks::ThreadTurn turn;
    turn.query = query;
    session_handle->AddThreadTurn(turn);
    // If there is an auto-added tab, the user sending the query means the
    // system should upload it.
    UploadSnapshotTabContextIfPresent();

    if (contextual_tasks::ShouldToggleOffAfterSubmit()) {
      DeactivateSmartTabSharing();
    }

    // Create a client to aim message and send it to the page.
    auto create_client_to_aim_request_info =
        contextual_tasks::PrepareClientToAimRequestInfo(
            query, session_handle, web_ui_interface_,
            GetInputState().active_tool, GetInputState().active_model,
            GetActiveTabContextId(), overlay_token, is_voice_search,
            additional_cgi_params);

    // Delay submission if context still uploading.
    if (IsAnyContextUploading()) {
      // Stash the request info instead of generating the message now.
      // Generating the message here would evaluate file upload statuses
      // prematurely, causing files that are still uploading to be stripped
      // from the message. Storing the request info allows us to generate the
      // message with up-to-date successful statuses once all uploads complete.
      pending_query_request_info_ =
          std::move(create_client_to_aim_request_info);
      return;
    }

    contextual_tasks::FinalizeAndSendAimQuery(
        std::move(create_client_to_aim_request_info), session_handle,
        web_ui_interface_);
    CacheSubmittedTabsFromSessionHandle();
  }
}

void ContextualTasksComposeboxHandler::HandleFileUpload(bool is_image) {
  if (file_dialog_) {
    return;
  }

  content::WebContents* web_contents = web_ui_interface_->GetWebUIWebContents();
  gfx::NativeWindow parent_window = web_contents->GetTopLevelNativeWindow();

  file_dialog_ = ui::SelectFileDialog::Create(
      this, std::make_unique<ChromeSelectFilePolicy>(web_contents));
  if (!file_dialog_) {
    return;
  }

  ui::SelectFileDialog::FileTypeInfo file_types;
  if (is_image) {
    std::vector<base::FilePath::StringType> extensions;
    net::GetExtensionsForMimeType("image/*", &extensions);
    file_types.extensions.push_back(extensions);
  } else if (!lens::features::IsLensSendRawFileMediaTypesEnabled()) {
    file_types.extensions = {{FILE_PATH_LITERAL("pdf")}};
  }
  file_types.include_all_files = true;

  upload_destination_ = GURL(lens::features::GetLensComposeboxEndpointUrl());
  file_dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE,
                           /*title=*/std::u16string(),
                           /*default_path=*/base::FilePath(), &file_types,
                           /*file_type_index=*/0,
                           /*default_extension=*/base::FilePath::StringType(),
                           parent_window, &upload_destination_);
}

void ContextualTasksComposeboxHandler::FileSelected(
    const ui::SelectedFileInfo& file,
    int index) {
  MultiFilesSelected({file});
}

void ContextualTasksComposeboxHandler::MultiFilesSelected(
    const std::vector<ui::SelectedFileInfo>& files) {
  auto* session_handle = GetContextualSessionHandle();
  size_t valid_files_count =
      (session_handle ? session_handle->GetUploadedContextFileInfos().size()
                      : 0) +
      pending_context_uploads_.size();
  auto composebox_config =
      ntp_composebox::FeatureConfig::Get().config.composebox();
  size_t max_files = composebox_config.max_num_files();
  if (GetInputState().max_total_inputs > 0) {
    max_files = GetInputState().max_total_inputs;
  }
  if (max_files == 0) {
    max_files = omnibox::kDefaultMaxTotalInputs;
  }

  for (const auto& file : files) {
    if (valid_files_count >= max_files) {
      // To trigger the limit error banner on the WebUI frontend without reading
      // the exceeded file from disk or allocating memory for its contents, this
      // fakes its registration long enough to report a validation error.
      // The frontend immediately displays the global limit error toast and
      // deletes this dummy context silently, rendering no failed chip.
      auto dummy_token = base::UnguessableToken::Create();
      auto dummy_info = searchbox::mojom::SelectedFileInfo::New();
      dummy_info->file_name = file.path().BaseName().AsUTF8Unsafe();
      dummy_info->mime_type = "application/octet-stream";
      dummy_info->is_deletable = true;
      ContextualSearchboxHandler::page_->AddFileContext(dummy_token,
                                                        std::move(dummy_info));
      ContextualSearchboxHandler::page_->OnContextualInputStatusChanged(
          dummy_token,
          contextual_search::ContextUploadStatus::kValidationFailed,
          contextual_search::ContextUploadErrorType::
              kBrowserProcessingMaxFilesExceededError);
      break;
    }
    valid_files_count++;
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&ReadFileAndProcess, file.path(), file.display_name),
        base::BindOnce(&ContextualTasksComposeboxHandler::OnFileRead,
                       weak_factory_.GetWeakPtr()));
  }
  ResetFileDialog();
}

void ContextualTasksComposeboxHandler::AddFileContextFromBytes(
    std::string file_name,
    std::string mime_type,
    std::string bytes) {
  if (bytes.empty()) {
    return;
  }
  // Image-only entry point: dismiss any auto-suggested active tab chip so the
  // tab snapshot is not implicitly uploaded alongside the image (b/584354237).
  ClearFiles(/*should_block_auto_suggested_tabs=*/true);
  auto file_data = std::make_unique<FileData>();
  file_data->name = std::move(file_name);
  file_data->mime_type = std::move(mime_type);
  file_data->bytes = std::move(bytes);
  OnFileRead(std::move(file_data));
}

void ContextualTasksComposeboxHandler::OnFileRead(
    std::unique_ptr<FileData> file_data) {
  if (file_data->bytes.empty()) {
    return;
  }

  auto file_info = searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = file_data->name;
  file_info->is_deletable = true;
  file_info->mime_type = file_data->mime_type;

  if (file_data->mime_type.find("image") != std::string::npos) {
    file_info->image_data_url = "data:" + file_data->mime_type + ";base64," +
                                base::Base64Encode(file_data->bytes);
  }

  base::span<const uint8_t> file_data_span =
      base::as_bytes(base::span(file_data->bytes));

  std::vector<uint8_t> file_data_vector(file_data_span.begin(),
                                        file_data_span.end());
  mojo_base::BigBuffer file_data_buffer =
      mojo_base::BigBuffer(file_data_vector);

  AddFileContext(std::move(file_info), std::move(file_data_buffer),
                 base::DoNothing());
}

bool ContextualTasksComposeboxHandler::IsAnyContextUploading() {
  return GetNumContextUploading() > 0 || GetNumTabsDelayed() > 0 ||
         recontextualization_pending_count_ > 0;
}

bool ContextualTasksComposeboxHandler::HasPendingQueryForTesting() const {
  return pending_query_request_info_ != nullptr;
}

uint16_t ContextualTasksComposeboxHandler::GetNumTabsDelayed() const {
  return static_cast<uint16_t>(pending_delayed_tab_ids_.size());
}

uint16_t ContextualTasksComposeboxHandler::GetNumContextUploading() const {
  return static_cast<uint16_t>(pending_context_uploads_.size());
}

void ContextualTasksComposeboxHandler::AddFileContext(
    searchbox::mojom::SelectedFileInfoPtr file_info,
    mojo_base::BigBuffer file_bytes,
    AddFileContextCallback callback) {
  if (!contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile_->GetPrefs())) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }
  auto* session_handle = GetContextualSessionHandle();
  if (!session_handle) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }
  auto token = session_handle->CreateContextToken();
  pending_context_uploads_.insert(token);
  UpdateHasUnsubmittedQuery();
  std::string mime_type = file_info->mime_type;
  std::string file_name = file_info->file_name;
  ContextualSearchboxHandler::page_->AddFileContext(token,
                                                    std::move(file_info));
  std::move(callback).Run(base::ok(token));
  session_handle->StartFileContextUploadFlow(
      token, file_name, mime_type, std::move(file_bytes),
      ContextualSearchboxHandler::CreateImageEncodingOptions());
}

void ContextualTasksComposeboxHandler::FileSelectionCanceled() {
  ResetFileDialog();
}

void ContextualTasksComposeboxHandler::AddTabContext(
    int32_t tab_id,
    bool delay_upload,
    searchbox::mojom::TabAttachmentSource source,
    AddTabContextCallback callback) {
  // `source` is ignored here as contextual tasks composebox does not need to
  // preserve tab origin across sessions in the same way as WebuiOmniboxHandler.
  if (!IsContextualSearchTabSharingEligible()) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  if (!profile_ ||
      !contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile_->GetPrefs())) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  tabs::TabInterface* const tab = GetShareableTabForProfile(tab_id);
  if (!tab || !tab->GetContents()) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  // The delay_upload flag is used to indicate that the tab was auto-added
  // via the composebox. In the contextual-tasks case, added tabs should be
  // contextualized as late as possible so that the viewport and APC are
  // as recent as possible, put the tab in `delayed_tabs_` instead of using the
  // superclass method that contextualizes immediately and caches the tab
  // context for uploading in UploadSnapshotTabContextIfPresent.
  if (delay_upload) {
    // Because the superclass method is not called if delay_upload is true,
    // RecordTabAddedMetric() needs to be called here explicitly.
    RecordTabAddedMetric(tab, /*is_tab_suggestion_chip=*/true);

    // Create a new token for the tab and add it to the `delayed_tabs_` map.
    // Do not use session handle's CreateContextToken() since the tab context
    // is not being uploaded yet.
    base::UnguessableToken token = base::UnguessableToken::Create();
    delayed_tabs_[token] = tab_id;
    pending_delayed_tab_ids_.insert(tab_id);
    std::move(callback).Run(base::ok(token));
    return;
  }

  if (!lens::TabContextualizationController::From(tab)) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  auto* contextual_session_handle = GetContextualSessionHandle();
  if (!contextual_session_handle) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  // The tab was explicitly added by the user. Hence remove the URL from the
  // blocklist.
  web_ui_interface_->GetAutoSuggestionManager()->OnTabContextAdded(
      tab->GetContents()->GetLastCommittedURL(), tab->IsActivated());

  // Associate the tab with the task as soon as it is attached as context.
  auto task_id = web_ui_interface_->GetTaskId();
  if (task_id.has_value() && contextual_tasks_service_) {
    contextual_tasks_service_->AssociateTabWithTask(
        task_id.value(),
        sessions::SessionTabHelper::IdForTab(tab->GetContents()));
  }
  auto token = contextual_session_handle->CreateContextToken();

  pending_context_uploads_.insert(token);
  UpdateHasUnsubmittedQuery();

  ContextualSearchboxHandler::ContinueAddTabContext(
      tab_id, delay_upload, token,
      base::BindOnce(&ContextualTasksComposeboxHandler::ForwardTabContextResult,
                     weak_factory_.GetWeakPtr(), token, std::move(callback)));
}

void ContextualTasksComposeboxHandler::ForwardTabContextResult(
    const base::UnguessableToken& token,
    AddTabContextCallback callback,
    base::expected<base::UnguessableToken,
                   contextual_search::ContextUploadErrorType> result) {
  if (!result.has_value()) {
    MarkContextUploadFinished(token);
  }
  std::move(callback).Run(std::move(result));
}

void ContextualTasksComposeboxHandler::ClearFiles(
    bool should_block_auto_suggested_tabs) {
  // Clear delayed tabs and dismiss any auto-suggested tab chip before calling
  // the base class, which triggers ActiveTaskContextProvider::RefreshContext()
  // to recompute tab strip underlines.
  delayed_tabs_.clear();
  pending_delayed_tab_ids_.clear();
  pending_context_uploads_.clear();
  pending_query_request_info_.reset();
  if (should_block_auto_suggested_tabs) {
    web_ui_interface_->GetAutoSuggestionManager()->OnAutoSuggestionDismissed();
  }

  // Clear all files from the UI.
  ComposeboxHandler::ClearFiles(should_block_auto_suggested_tabs);

#if !BUILDFLAG(IS_ANDROID)
  if (visual_selection_token_.has_value()) {
    if (auto* controller = GetLensSearchController()) {
      if (controller->lens_overlay_controller()) {
        controller->lens_overlay_controller()->ClearRegionSelection();
      }
    }
  }
  visual_selection_token_.reset();
  visual_selection_overlay_token_.reset();
#endif
  UpdateHasUnsubmittedQuery();
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualTasksComposeboxHandler::HandleLensButtonClick() {
  base::RecordAction(base::UserMetricsAction(
      "ContextualTasks.Composebox.UserAction.LensButtonClicked"));
  base::UmaHistogramBoolean(
      "ContextualTasks.Composebox.UserAction.LensButtonClicked", true);

  if (auto* controller = GetLensSearchController()) {
    if (controller->IsShowingUI()) {
      if (controller->invocation_source() ==
          lens::LensOverlayInvocationSource::kContextualTasksComposebox) {
        controller->CloseLensAsync(
            lens::LensOverlayDismissalSource::
                kContextualTasksComposeboxLensButtonClick);
        return;
      } else {
        // If the overlay is showing from a different invocation source, clear
        // the selection and start fresh for a follow-up.
        if (controller->lens_overlay_controller()) {
          controller->lens_overlay_controller()->ClearAllSelections();
        }
        // Set the invocation source to contextual tasks so that any follow-up
        // queries are associated with the contextual tasks session via the
        // query flow router and thumbnails are added appropriately to the
        // composebox. This will work as if the overlay was opened from the
        // contextual tasks composebox in the first place.
        controller->SetInvocationSource(
            lens::LensOverlayInvocationSource::kContextualTasksComposebox);
      }
    }
    controller->SetThumbnailCreatedCallback(base::BindRepeating(
        &ContextualTasksComposeboxHandler::OnLensThumbnailCreatedForController,
        weak_factory_.GetWeakPtr(), controller->GetWeakPtr()));
    controller->OpenLensOverlay(
        lens::LensOverlayInvocationSource::kContextualTasksComposebox);
  }
}

void ContextualTasksComposeboxHandler::OnLensThumbnailCreatedForController(
    base::WeakPtr<LensSearchController> source_controller,
    const std::string& thumbnail_data) {
  if (!source_controller ||
      source_controller.get() != GetLensSearchController()) {
    return;
  }
  OnLensThumbnailCreated(thumbnail_data);
}

void ContextualTasksComposeboxHandler::OnLensThumbnailCreated(
    const std::string& thumbnail_data) {
  // Lens will handle the creation of the interaction request needed for this
  // context. Add the visual selection to the composebox UI. The overlay token
  // is needed to ensure that the visual selection is associated with the
  // correct viewport upload. Check Lens state before modifying any existing
  // visual selection, as the active tab or overlay may have changed before this
  // callback ran.
  auto* controller = GetLensSearchController();
  auto* query_router = controller ? controller->query_router() : nullptr;
  std::optional<base::UnguessableToken> overlay_token =
      query_router ? query_router->overlay_tab_context_file_token()
                   : std::nullopt;
  if (!overlay_token.has_value()) {
    return;
  }

  searchbox::mojom::SelectedFileInfoPtr file_info =
      searchbox::mojom::SelectedFileInfo::New();
  file_info->file_name = "Visual Selection";
  file_info->mime_type = "image/png";
  file_info->image_data_url = thumbnail_data;
  file_info->is_deletable = true;

  // Clear any existing visual selection context.
  if (visual_selection_token_) {
    OnContextUploadStatusChanged(
        *visual_selection_token_, lens::MimeType::kImage,
        contextual_search::ContextUploadStatus::kUploadReplaced, std::nullopt);
  }

  AddFileContextFromBrowser(
      std::move(file_info),
      base::BindOnce(&ContextualTasksComposeboxHandler::OnVisualSelectionAdded,
                     weak_factory_.GetWeakPtr(), *overlay_token));
}

// Only runs for non-delayed context. DeleteContext here runs
// ComposeboxHandler::DeleteContext.
void ContextualTasksComposeboxHandler::OnVisualSelectionAdded(
    base::UnguessableToken overlay_token,
    base::expected<base::UnguessableToken,
                   contextual_search::ContextUploadErrorType> token) {
  // Remove old visual selection if it exists.
  if (visual_selection_token_.has_value()) {
    ComposeboxHandler::DeleteContext(visual_selection_token_.value(),
                                     /*from_automatic_chip=*/false);
  }
  // Replace the visual selection token with the new one.
  if (token.has_value()) {
    visual_selection_token_ = token.value();
    // The overlay token needs to be stored along with the visual selection
    // token so that it can be used for the query even if the overlay is closed
    // and reopened.
    visual_selection_overlay_token_ = overlay_token;

    // Since a fake visual selection file is added to the composebox for the
    // purpose of UI representation, this needs to call the
    // OnContextUploadStatusChanged() to avoid the visual selection being
    // considered as pending upload. Assume it is kUploadSuccessful.
    OnContextUploadStatusChanged(
        *visual_selection_token_, lens::MimeType::kImage,
        contextual_search::ContextUploadStatus::kUploadSuccessful,
        std::nullopt);
  } else {
    visual_selection_token_ = std::nullopt;
    visual_selection_overlay_token_ = std::nullopt;
  }
  UpdateHasUnsubmittedQuery();
}
#endif  // !BUILDFLAG(IS_ANDROID)

void ContextualTasksComposeboxHandler::DeleteContext(
    const base::UnguessableToken& file_token,
    bool from_automatic_chip) {
  // Get the URL associated with the chip before deletion. If it's not an
  // auto-suggest chip the tab info should be already added to the session
  // handle. For auto-suggest chips, session handle isn't yet aware of it. So we
  // will get the active tab's URL.
  std::optional<GURL> deleted_tab_url;
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (contextual_session_handle) {
    const contextual_search::FileInfo* file_info =
        contextual_session_handle->GetController()->GetFileInfo(file_token);
    if (file_info) {
      deleted_tab_url = file_info->tab_url;
      auto injected_input_id = file_info->GetInjectedInputId();
      if (injected_input_id.has_value()) {
        contextual_tasks::SendInjectedInputRemovedUpdate(
            web_ui_interface_, injected_input_id.value());
      }
    }
  }

  auto it = delayed_tabs_.find(file_token);
  bool was_delayed = it != delayed_tabs_.end();
  if (was_delayed) {  // Delayed tab:
    const int32_t tab_id = it->second;
    delayed_tabs_.erase(it);
    MarkDelayedTabUploadFinished(tab_id);
  } else {  // File/normal context:
    ComposeboxHandler::DeleteContext(file_token, from_automatic_chip);
    MarkContextUploadFinished(file_token);
  }

#if !BUILDFLAG(IS_ANDROID)
  // Clear the visual selection token if it matches the deleted token.
  if (visual_selection_token_ && *visual_selection_token_ == file_token) {
    visual_selection_token_ = std::nullopt;
    visual_selection_overlay_token_ = std::nullopt;
    // If the user explicitly deleted the context (not from automatic chip),
    // close the Lens Overlay.
    if (!from_automatic_chip) {
      if (auto* controller = GetLensSearchController()) {
        controller->CloseLensAsync(
            lens::LensOverlayDismissalSource::kContextualTasksContextCleared);
      }
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  if (was_delayed) {
    // Delayed tabs are never uploaded, and this deletion was initiated by the
    // WebUI, so there is no upload status to report back to the page. Doing so
    // would surface a spurious upload error. Only refresh the input state.
    if (input_state_model()) {
      input_state_model()->OnContextChanged();
    }
  }

  // Hide the underline for the tab if it was associated with the deleted
  // context.
  auto* browser_window_interface = webui::GetBrowserWindowInterface(
      web_ui_interface_->GetWebUIWebContents());
  auto* active_task_context_provider =
      browser_window_interface
          ? contextual_tasks::ActiveTaskContextProvider::From(
                browser_window_interface)
          : nullptr;
  if (active_task_context_provider) {
    active_task_context_provider->RefreshContext();
  }

  auto* auto_suggestion_manager = web_ui_interface_->GetAutoSuggestionManager();
  if (from_automatic_chip) {
    auto_suggestion_manager->OnAutoSuggestionDismissed();
  } else if (deleted_tab_url.has_value()) {
    auto_suggestion_manager->OnTabContextRemoved(deleted_tab_url.value());
  }
  UpdateHasUnsubmittedQuery();
}

bool ContextualTasksComposeboxHandler::HasAutoSuggestedTab() {
  auto* auto_suggestion_manager = web_ui_interface_->GetAutoSuggestionManager();
  return auto_suggestion_manager &&
         auto_suggestion_manager->GetCurrentSuggestion() != nullptr;
}

void ContextualTasksComposeboxHandler::UpdateSuggestedTabContext(
    const contextual_tasks::SuggestedTabInfo* suggested_tab) {
  std::optional<std::string> invocation_source;
#if !BUILDFLAG(IS_ANDROID)
  if (auto* controller = GetLensSearchController()) {
    if (controller->invocation_source().has_value()) {
      invocation_source = lens::InvocationSourceToString(
          controller->invocation_source().value());
    }
  }
#endif

  if (!IsContextualSearchTabSharingEligible()) {
    SearchboxHandler::page_->UpdateAutoSuggestedTabContext(nullptr,
                                                           invocation_source);
    return;
  }

  // If context management is enabled and the tab is already restored/committed
  // in the contextual task, do not suggest it again as an uncommitted chip.
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) &&
      suggested_tab) {
    const std::vector<int32_t>& restored_ids =
        web_ui_interface_->GetRestoredTabIds();
    if (std::find(restored_ids.begin(), restored_ids.end(),
                  suggested_tab->tab_id) != restored_ids.end()) {
      SearchboxHandler::page_->UpdateAutoSuggestedTabContext(nullptr,
                                                             invocation_source);
      return;
    }
  }

  // Always use the passed info as the result of the manager's filtering.
  searchbox::mojom::TabInfoPtr filtered_suggestion;
  const bool is_tab_suggestion_enabled =
      contextual_tasks::GetIsTabAutoSuggestionChipEnabled() ||
      (suggested_tab && ShouldForceAllowTabSuggestion(suggested_tab->tab_id));

  if (is_tab_suggestion_enabled && suggested_tab) {
    filtered_suggestion = searchbox::mojom::TabInfo::New();
    filtered_suggestion->tab_id = suggested_tab->tab_id;
    filtered_suggestion->title = base::UTF16ToUTF8(suggested_tab->title);
    filtered_suggestion->url = suggested_tab->url;
    filtered_suggestion->last_active = suggested_tab->last_active;
  }

  SearchboxHandler::page_->UpdateAutoSuggestedTabContext(
      std::move(filtered_suggestion), invocation_source);
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualTasksComposeboxHandler::CloseLensOverlay(
    lens::LensOverlayDismissalSource dismissal_source) {
  if (auto* controller = GetLensSearchController()) {
    controller->CloseLensSync(dismissal_source);
  }
}

void ContextualTasksComposeboxHandler::CloseLensOverlayFromWebUI(
    composebox::mojom::LensOverlayDismissalSource dismissal_source) {
  if (auto* controller = GetLensSearchController()) {
    controller->CloseLensAsync(ToLensOverlayDismissalSource(dismissal_source));
  }
}

LensSearchController*
ContextualTasksComposeboxHandler::GetLensSearchController() const {
  auto* browser = web_ui_interface_->GetBrowser();
  if (!browser) {
    return nullptr;
  }

  auto* tab_list = TabListInterface::From(browser);
  if (!tab_list) {
    return nullptr;
  }

  auto* active_tab = tab_list->GetActiveTab();
  if (!active_tab) {
    return nullptr;
  }

  return LensSearchController::From(active_tab);
}

std::optional<base::UnguessableToken>
ContextualTasksComposeboxHandler::GetLensOverlayToken() {
  // If there is a visual selection token in the composebox, then the overlay
  // token should be returned to ensure the AIM request is correctly
  // constructed with the overlay context.
  if (visual_selection_token_.has_value()) {
    visual_selection_token_.reset();
    return visual_selection_overlay_token_;
  }

  if (auto* controller = GetLensSearchController()) {
    // If there is no region selection, then do not return the overlay token.
    // This is needed to prevent the token from being used in the client to aim
    // request when a new overlay was opened and no region was selected.
    if (!controller->lens_overlay_controller()->HasRegionSelection()) {
      return std::nullopt;
    }

    if (auto* router = controller->query_router()) {
      return router->overlay_tab_context_file_token();
    }
  }
  return std::nullopt;
}
#endif  // !BUILDFLAG(IS_ANDROID)

std::optional<int64_t>
ContextualTasksComposeboxHandler::GetActiveTabContextId() {
  auto* contextual_session_handle = GetContextualSessionHandle();
  if (!contextual_session_handle) {
    return std::nullopt;
  }

  auto* browser_window_interface = webui::GetBrowserWindowInterface(
      web_ui_interface_->GetWebUIWebContents());
  if (!browser_window_interface) {
    return std::nullopt;
  }
  TabListInterface* tab_list = TabListInterface::From(browser_window_interface);
  if (!tab_list) {
    return std::nullopt;
  }
  auto* active_tab = tab_list->GetActiveTab();
  if (!active_tab) {
    return std::nullopt;
  }
  SessionID active_tab_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  if (!active_tab_id.is_valid()) {
    return std::nullopt;
  }

  auto file_infos = contextual_session_handle->GetUploadedContextFileInfos();
  auto submitted_file_infos =
      contextual_session_handle->GetSubmittedContextFileInfos();
  file_infos.insert(file_infos.end(), submitted_file_infos.begin(),
                    submitted_file_infos.end());
  for (const auto& file_info : file_infos) {
    if (file_info.tab_session_id &&
        file_info.tab_session_id->id() == active_tab_id.id()) {
      return file_info.GetContextId();
    }
  }
  return std::nullopt;
}

bool ContextualTasksComposeboxHandler::ShouldForceAllowTabSuggestion(
    int32_t tab_id) {
  auto* browser = web_ui_interface_->GetBrowser();
  if (!browser) {
    return false;
  }
  auto* tab_list = TabListInterface::From(browser);
  if (!tab_list) {
    return false;
  }
  auto* active_tab = tab_list->GetActiveTab();
  if (!active_tab) {
    return false;
  }

  // If the tab being evaluated is not the currently active tab, ignore it.
  if (active_tab->GetHandle().raw_value() != tab_id) {
    return false;
  }

  auto* session_handle = GetContextualSessionHandle();
  if (!session_handle) {
    return false;
  }

  return session_handle->is_contextual_lens_session();
}

void ContextualTasksComposeboxHandler::MaybeSendPendingQuery() {
  if (pending_query_request_info_ && !IsAnyContextUploading()) {
    auto* session_handle = GetContextualSessionHandle();
    if (session_handle) {
      contextual_tasks::FinalizeAndSendAimQuery(
          std::move(pending_query_request_info_), session_handle,
          web_ui_interface_);
      CacheSubmittedTabsFromSessionHandle();
    }
    pending_query_request_info_.reset();
  }
}

bool ContextualTasksComposeboxHandler::HasSubmittedContextOrTurns() {
  auto* session_handle = GetContextualSessionHandle();
  return session_handle &&
         (session_handle->has_submitted_context() ||
          !session_handle->GetSubmittedContextFileInfos().empty() ||
          !session_handle->previous_turns().empty());
}

void ContextualTasksComposeboxHandler::DeactivateSmartTabSharing() {
  smart_tab_sharing_active_for_thread_ = false;
  if (auto* session_handle = GetContextualSessionHandle()) {
    session_handle->set_smart_tab_sharing_active(false);
  }
  if (input_state_model_) {
    input_state_model_->SetSmartTabSharingActive(false);
  }
#if !BUILDFLAG(IS_ANDROID)
  last_sent_smart_tab_sharing_active_ = false;
  if (SearchboxHandler::page_) {
    SearchboxHandler::page_->UpdateSmartTabSharingActive(false);
  }
#endif
}
