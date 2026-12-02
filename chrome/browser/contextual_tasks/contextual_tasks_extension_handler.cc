// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_extension_handler.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <ranges>
#include <set>
#include <utility>
#include <vector>

#include "base/containers/adapters.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/strings/utf_string_conversions.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_tasks/public/features.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_overlay_dismissal_source.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/omnibox/common/input_state.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "third_party/lens_server_proto/aim_communication.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#endif

namespace {

#if !BUILDFLAG(IS_ANDROID)
void DeleteTabToken(
    contextual_search::ContextualSearchSessionHandle* session_handle,
    const base::UnguessableToken& token) {
  if (!session_handle) {
    return;
  }
  if (!session_handle->DeleteFile(token)) {
    session_handle->RemoveUploadedContextToken(token);
  }
}

bool IsTabSharable(content::RenderFrameHost& rfh,
                   int32_t tab_id,
                   bool allow_empty_url) {
  Profile* profile = Profile::FromBrowserContext(rfh.GetBrowserContext());
  tabs::TabInterface* tab = tabs::TabHandle(tab_id).Get();
  content::WebContents* wc = tab ? tab->GetContents() : nullptr;
  if (!profile || !contextual_tasks::CanShareTabContext(profile) || !wc ||
      Profile::FromBrowserContext(wc->GetBrowserContext()) != profile) {
    return false;
  }
  const GURL& url = wc->GetLastCommittedURL();
  return (allow_empty_url && url.is_empty()) ||
         contextual_tasks::IsUrlValidForContextSharing(url);
}
#endif

searchbox::mojom::TabInfoPtr CreateMojomTab(
    const contextual_search::TabInfo& tab,
    int32_t tab_handle_id) {
  auto mojom_tab = searchbox::mojom::TabInfo::New();
  mojom_tab->tab_id = tab_handle_id;
  mojom_tab->title = tab.title;
  mojom_tab->url = tab.url;
  return mojom_tab;
}

}  // namespace

DOCUMENT_USER_DATA_KEY_IMPL(ContextualTasksExtensionHandler);

ContextualTasksExtensionHandler::ContextualTasksExtensionHandler(
    content::RenderFrameHost* rfh)
    : content::DocumentUserData<ContextualTasksExtensionHandler>(rfh) {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    user_data->RegisterExtensionFrame(this);
  }
  if (auto* web_contents =
          content::WebContents::FromRenderFrameHost(&render_frame_host())) {
    session_changed_subscription_ =
        ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
            web_contents)
            ->RegisterSessionChangedCallback(base::BindRepeating(
                &ContextualTasksExtensionHandler::OnSessionChanged,
                base::Unretained(this)));
  }
}

ContextualTasksExtensionHandler::~ContextualTasksExtensionHandler() {
  if (auto* web_contents =
          content::WebContents::FromRenderFrameHost(&render_frame_host())) {
    if (auto* user_data = contextual_tasks::ContextualTasksWebContentsUserData::
            FromWebContents(web_contents)) {
      user_data->UnregisterExtensionFrame(this);
    }
  }
}

contextual_tasks::ContextualTasksWebContentsUserData*
ContextualTasksExtensionHandler::GetOrCreateWebContentsUserData() const {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  if (!web_contents) {
    return nullptr;
  }
  return contextual_tasks::ContextualTasksWebContentsUserData::
      GetOrCreateForWebContents(web_contents);
}

void ContextualTasksExtensionHandler::OnLensOverlayStateChanged(
    bool is_showing) {
  if (contextual_tasks_page_) {
    contextual_tasks_page_->OnLensOverlayStateChanged(is_showing);
  }
}

void ContextualTasksExtensionHandler::OnPermissionPromptChanged(
    bool is_showing,
    const gfx::Size& prompt_size) {
  if (searchbox_page_) {
    searchbox_page_->OnPermissionPromptChanged(is_showing, prompt_size);
  }
}

void ContextualTasksExtensionHandler::OnSpeechAudioLevelChanged(float level) {
  if (searchbox_page_) {
    searchbox_page_->OnSpeechAudioLevelChanged(level);
  }
}

void ContextualTasksExtensionHandler::BindComposeboxFactory(
    mojo::PendingReceiver<composebox::mojom::PageHandlerFactory> receiver) {
  composebox_factory_receiver_.reset();
  composebox_factory_receiver_.Bind(std::move(receiver));
}

// composebox::mojom::PageHandlerFactory:
void ContextualTasksExtensionHandler::CreatePageHandler(
    mojo::PendingReceiver<composebox::mojom::PageHandler> receiver,
    mojo::PendingRemote<searchbox::mojom::Page> searchbox_page,
    mojo::PendingReceiver<searchbox::mojom::PageHandler> searchbox_handler) {
  composebox_handler_receiver_.reset();
  composebox_handler_receiver_.Bind(std::move(receiver));

  searchbox_page_.reset();
  searchbox_page_.Bind(std::move(searchbox_page));
  searchbox_handler_receiver_.reset();
  searchbox_handler_receiver_.Bind(std::move(searchbox_handler));

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  if (web_contents) {
    PermissionPromptObserver::CreateForWebContents(web_contents);
    if (auto* observer =
            PermissionPromptObserver::FromWebContents(web_contents)) {
      permission_prompt_observation_.Reset();
      permission_prompt_observation_.Observe(observer);
    }
    speech::SpeechAudioLevelObserver::CreateForWebContents(web_contents);
    if (auto* speech_observer =
            speech::SpeechAudioLevelObserver::FromWebContents(web_contents)) {
      speech_audio_level_observation_.Reset();
      speech_audio_level_observation_.Observe(speech_observer);
    }
  }

  InitializeInputStateModel();
}

void ContextualTasksExtensionHandler::BindContextualTasksFactory(
    mojo::PendingReceiver<contextual_tasks::mojom::ExtensionPageHandlerFactory>
        receiver) {
  contextual_tasks_factory_receiver_.reset();
  contextual_tasks_factory_receiver_.Bind(std::move(receiver));
}

void ContextualTasksExtensionHandler::BindTrackedElementHandler(
    mojo::PendingReceiver<tracked_element::mojom::TrackedElementHandler>
        receiver) {
#if !BUILDFLAG(IS_ANDROID)
  if (!IsEmbeddedInSidePanel()) {
    return;
  }
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  BrowserWindowInterface* browser_window = GetBrowserWindowInterface();
  if (!web_contents || !browser_window) {
    return;
  }

  BrowserElements* browser_elements = BrowserElements::From(browser_window);
  if (!browser_elements) {
    return;
  }

  ui::ElementContext context = browser_elements->GetContext();
  tracked_element_handler_ = std::make_unique<ui::TrackedElementHandler>(
      web_contents, std::move(receiver), context,
      std::vector<ui::ElementIdentifier>{kContextualTasksFaviconsElementId},
      &render_frame_host());
#endif
}

// contextual_tasks::mojom::ExtensionPageHandlerFactory:
void ContextualTasksExtensionHandler::CreateExtensionPageHandler(
    mojo::PendingRemote<contextual_tasks::mojom::ExtensionPage> page,
    mojo::PendingReceiver<contextual_tasks::mojom::ExtensionPageHandler>
        receiver) {
  contextual_tasks_handler_receiver_.reset();
  contextual_tasks_handler_receiver_.Bind(std::move(receiver));
  contextual_tasks_page_.reset();
  contextual_tasks_page_.Bind(std::move(page));
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    user_data->UpdateExtensionFrameBound(
        this, /*is_page_bound=*/true,
        base::BindRepeating(&ContextualTasksExtensionHandler::OnLensCropUpdated,
                            weak_ptr_factory_.GetWeakPtr()),
        base::BindRepeating(
            &ContextualTasksExtensionHandler::OnTabContextUpdatedFromUserData,
            weak_ptr_factory_.GetWeakPtr()));
  }
  InitializeInputStateModel();
  // Do not reset the session's tab context here. The session is shared by every
  // extension frame in this WebContents, so a frame binding in the middle of a
  // session (e.g. the context library, which mounts right after a tab is
  // attached) would drop the tabs unexpectedly. Instead, send the page any
  // tabs added before it subscribed, since subscribing does not load initial
  // state.
  if (contextual_search::ContextualSearchSessionHandle* session_handle =
          GetOrCreateContextualSessionHandle()) {
    MaybeRefreshTabContextSubscription(session_handle);
    const auto& tab_context = session_handle->GetTabContextState();
    contextual_tasks::ContextualTasksWebContentsUserData* user_data =
        GetOrCreateWebContentsUserData();
    const bool sts_enabled = user_data && user_data->IsSmartTabSharingEnabled();
    if (!tab_context.attached.empty() || !tab_context.restored.empty() ||
        sts_enabled) {
      SendTabContextToExtensionPage(tab_context);
    }
  }
  if (IsSmartTabSharingActive()) {
    PreflightSmartTabSharingEmbeddings();
  }
}

// contextual_tasks::mojom::ExtensionPageHandler:
void ContextualTasksExtensionHandler::SetTaskId(const base::Uuid& uuid) {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    user_data->SetTaskId(uuid);
  }
  OnSessionChanged(GetOrCreateContextualSessionHandle());
  GetOrCreateInputStateModel();
}

void ContextualTasksExtensionHandler::OnWebviewMessage(
    const std::vector<uint8_t>& message,
    const std::optional<std::string>& document_id) {
  // Only implemented on `ContextualTasksExtensionServiceWorkerHandler`.
  DLOG(WARNING)
      << "Unexpected call to ContextualTasksExtensionHandler::OnWebviewMessage";
}

void ContextualTasksExtensionHandler::GetHandshakeMessage(
    const std::optional<std::string>& document_id,
    GetHandshakeMessageCallback callback) {
  // Only implemented on `ContextualTasksExtensionServiceWorkerHandler`.
  DLOG(WARNING) << "Unexpected call to "
                   "ContextualTasksExtensionHandler::GetHandshakeMessage";
  std::move(callback).Run(mojo_base::ProtoWrapper(lens::ClientToAimMessage()));
}

void ContextualTasksExtensionHandler::GetLensCropPreview(
    GetLensCropPreviewCallback callback) {
  auto model = GetOrCreateInputStateModel();
  if (!model) {
    base::UmaHistogramBoolean("ContextualTasks.LensRegionChip.PreviewLoaded",
                              false);
    std::move(callback).Run(std::nullopt);
    return;
  }
  auto crop = model->GetLensCrop();
  base::UmaHistogramBoolean("ContextualTasks.LensRegionChip.PreviewLoaded",
                            crop.has_value());
  if (crop.has_value()) {
    base::RecordAction(
        base::UserMetricsAction("ContextualTasks.LensRegionChip.Shown"));
    base::UmaHistogramBoolean("ContextualTasks.LensRegionChip.Shown", true);
  }
  std::move(callback).Run(std::move(crop));
}

void ContextualTasksExtensionHandler::RemoveLensCrop() {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    user_data->RemoveLensCrop();
  }
}

void ContextualTasksExtensionHandler::OpenDogfoodFeedback() {
  BrowserWindowInterface* browser = GetBrowserWindowInterface();
  if (!browser) {
    return;
  }
  const GURL page_url = contextual_tasks::GetFeedbackPageUrl(
      browser, content::WebContents::FromRenderFrameHost(&render_frame_host()));
  if (auto* ui_service = contextual_tasks::ContextualTasksUiServiceFactory::
          GetForBrowserContext(render_frame_host().GetBrowserContext())) {
    ui_service->OpenDogfoodFeedbackUi(browser, page_url);
  }
}

void ContextualTasksExtensionHandler::OnLensThumbnailCreated(
    const std::string& thumbnail_uri) {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    user_data->OnLensThumbnailCreated(thumbnail_uri);
  }
}

// composebox::mojom::PageHandler:
void ContextualTasksExtensionHandler::HandleLensButtonClick() {
#if !BUILDFLAG(IS_ANDROID)
  if (!IsEmbeddedInSidePanel()) {
    return;
  }

  base::RecordAction(base::UserMetricsAction(
      "ContextualTasks.Composebox.UserAction.LensButtonClicked"));
  base::UmaHistogramBoolean(
      "ContextualTasks.Composebox.UserAction.LensButtonClicked", true);

  auto* user_data = GetOrCreateWebContentsUserData();
  if (user_data) {
    base::UmaHistogramEnumeration(
        "ContextualTasks.Composebox.UserAction.LensButtonClicked.PageState",
        user_data->GetPageState());
  }

  if (auto* controller = GetLensSearchController()) {
    if (user_data) {
      controller->SetThumbnailCreatedCallback(base::BindRepeating(
          &contextual_tasks::ContextualTasksWebContentsUserData::
              OnLensThumbnailCreated,
          user_data->AsWeakPtr()));
    }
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
    controller->OpenLensOverlay(
        lens::LensOverlayInvocationSource::kContextualTasksComposebox);
  }
#endif
}

void ContextualTasksExtensionHandler::SetSmartTabSharingActive(bool active) {
  if (contextual_tasks::ContextualTasksWebContentsUserData* user_data =
          GetOrCreateWebContentsUserData()) {
    user_data->SetSmartTabSharingActive(active);
  }
  if (IsSmartTabSharingActive()) {
    PreflightSmartTabSharingEmbeddings();
  }
}

void ContextualTasksExtensionHandler::GetSmartTabSharingActive(
    GetSmartTabSharingActiveCallback callback) {
  std::move(callback).Run(IsSmartTabSharingActive());
}

// composebox::mojom::PageHandler stubs:
void ContextualTasksExtensionHandler::FocusChanged(bool focused) {}
void ContextualTasksExtensionHandler::StartPlatformVoiceRecognition() {}
void ContextualTasksExtensionHandler::HandleFileUpload(bool is_image) {}
void ContextualTasksExtensionHandler::NavigateUrl(const GURL& url) {}
void ContextualTasksExtensionHandler::CloseLensOverlayFromWebUI(
    composebox::mojom::LensOverlayDismissalSource dismissal_source) {}
void ContextualTasksExtensionHandler::
    NotifyComposeboxQuerySubmittedWithContext() {}
void ContextualTasksExtensionHandler::CanShowNextboxAnimation(
    CanShowNextboxAnimationCallback callback) {
  std::move(callback).Run(false);
}
void ContextualTasksExtensionHandler::RecordNextboxAnimationImpression(
    bool shown) {}
void ContextualTasksExtensionHandler::OnContextMenuOpened() {}

// searchbox::mojom::PageHandler stubs:
void ContextualTasksExtensionHandler::OnFocusChanged(bool focused) {}
void ContextualTasksExtensionHandler::QueryAutocomplete(
    int32_t query_id,
    std::optional<int32_t> tab_id,
    const std::u16string& input,
    bool prevent_inline_autocomplete,
    uint32_t cursor_position,
    omnibox::SuggestInventory suggest_inventory,
    bool is_on_focus,
    const std::string& keyword,
    searchbox::mojom::InputMethod input_method) {
  DCHECK(!tab_id.has_value())
      << "QueryAutocomplete with tab_id is only supported for the full WebUI "
         "Omnibox.";
  if (IsSmartTabSharingActive()) {
    PreflightSmartTabSharingEmbeddings();
  }
}
void ContextualTasksExtensionHandler::StopAutocomplete(bool clear_result) {}
void ContextualTasksExtensionHandler::OpenAutocompleteMatch(
    uint32_t result_sequence_id,
    uint8_t line,
    const GURL& url,
    bool are_matches_showing,
    uint8_t mouse_button,
    searchbox::mojom::ActionModifiersPtr modifiers,
    bool via_keyboard) {
  NavigateUrl(url);
}
void ContextualTasksExtensionHandler::SetSmartComposeStats(
    searchbox::mojom::SmartComposeStatsPtr smart_compose_stats) {}
void ContextualTasksExtensionHandler::SetPopupSelection(
    searchbox::mojom::OmniboxPopupSelectionPtr selection) {}
void ContextualTasksExtensionHandler::OpenPopupSelection(
    uint32_t result_sequence_id,
    searchbox::mojom::OmniboxPopupSelectionPtr selection,
    searchbox::mojom::ActionModifiersPtr modifiers) {}
void ContextualTasksExtensionHandler::OpenPopupSelectionWithDisposition(
    uint32_t result_sequence_id,
    searchbox::mojom::OmniboxPopupSelectionPtr selection,
    ui::mojom::WindowOpenDisposition disposition) {}
void ContextualTasksExtensionHandler::OnNavigationLikely(
    uint8_t line,
    const GURL& url,
    omnibox::mojom::NavigationPredictor navigation_predictor) {}
void ContextualTasksExtensionHandler::DeleteAutocompleteMatch(uint8_t line,
                                                              const GURL& url) {
}
void ContextualTasksExtensionHandler::ActivateKeyword(
    uint8_t line,
    const GURL& url,
    base::TimeTicks match_selection_timestamp,
    searchbox::mojom::KeywordActivationMethod activation_method) {}
void ContextualTasksExtensionHandler::ExecuteAction(
    uint8_t line,
    uint8_t action_index,
    const GURL& url,
    base::TimeTicks match_selection_timestamp,
    uint8_t mouse_button,
    bool alt_key,
    bool ctrl_key,
    bool meta_key,
    bool shift_key) {}
void ContextualTasksExtensionHandler::GetCyclingPlaceholderConfig(
    GetCyclingPlaceholderConfigCallback callback) {
  std::move(callback).Run(nullptr);
}
void ContextualTasksExtensionHandler::GetRecentTabs(
    GetRecentTabsCallback callback) {
  base::flat_set<SessionID> always_include_tab_ids;
  if (contextual_search::ContextualSearchSessionHandle* session_handle =
          GetOrCreateContextualSessionHandle()) {
    always_include_tab_ids = session_handle->GetNonDeselectedTabSessionIds();
  }
  std::move(callback).Run(ContextualSearchboxHandler::GetRecentTabInfos(
      GetBrowserWindowInterface(), /*max_tab_suggestions=*/std::nullopt,
      always_include_tab_ids,
      /*exclude_page_context_ineligible_tabs=*/true));
}
void ContextualTasksExtensionHandler::GetTabPreview(
    int32_t tab_id,
    GetTabPreviewCallback callback) {
  std::move(callback).Run("");
}
void ContextualTasksExtensionHandler::WaitForTabFaviconLoad(
    int32_t tab_id,
    WaitForTabFaviconLoadCallback callback) {
#if !BUILDFLAG(IS_ANDROID)
  if (!IsTabSharable(render_frame_host(), tab_id, /*allow_empty_url=*/true)) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  tab_favicon_helper_.WaitForTabFaviconLoad(
      tab_id, base::BindOnce(
                  [](base::WeakPtr<ContextualTasksExtensionHandler> self,
                     int32_t tab_id, WaitForTabFaviconLoadCallback callback,
                     const std::optional<GURL>& favicon_data_url) {
                    std::move(callback).Run(
                        (self && favicon_data_url.has_value() &&
                         IsTabSharable(self->render_frame_host(), tab_id,
                                       /*allow_empty_url=*/false))
                            ? favicon_data_url
                            : std::nullopt);
                  },
                  weak_ptr_factory_.GetWeakPtr(), tab_id, std::move(callback)));
#else
  std::move(callback).Run(std::nullopt);
#endif
}
void ContextualTasksExtensionHandler::GetInputState(
    GetInputStateCallback callback) {
  if (!input_state_model_) {
    InitializeInputStateModel();
  }
  if (input_state_model_) {
    std::move(callback).Run(input_state_model_->GetInputState());
  } else {
    std::move(callback).Run(std::nullopt);
  }
}
void ContextualTasksExtensionHandler::ResetSmartTabSharing(
    ResetSmartTabSharingCallback callback) {
  contextual_tasks::ContextualTasksWebContentsUserData* user_data =
      GetOrCreateWebContentsUserData();
  if (user_data) {
    user_data->ResetSmartTabSharing();
  }
  std::move(callback).Run(user_data && user_data->IsSmartTabSharingActive());
}
void ContextualTasksExtensionHandler::NotifySessionStarted() {}
void ContextualTasksExtensionHandler::NotifySessionAbandoned() {}
void ContextualTasksExtensionHandler::AddFileContext(
    searchbox::mojom::SelectedFileInfoPtr file_info,
    mojo_base::BigBuffer file_bytes,
    AddFileContextCallback callback) {
  std::move(callback).Run(base::unexpected(
      contextual_search::ContextUploadErrorType::kBrowserProcessingError));
}
void ContextualTasksExtensionHandler::AddTabContext(
    int32_t tab_id,
    bool delay_upload,
    searchbox::mojom::TabAttachmentSource source,
    AddTabContextCallback callback) {
#if !BUILDFLAG(IS_ANDROID)
  Profile* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (!contextual_tasks::CanShareTabContext(profile)) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  auto* user_data = GetOrCreateWebContentsUserData();
  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (!user_data || !session_handle) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  tabs::TabInterface* const tab = tabs::TabHandle(tab_id).Get();
  if (!tab || tab->GetProfile() != profile) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }
  content::WebContents* const tab_contents = tab->GetContents();
  SessionID session_id =
      tab_contents ? sessions::SessionTabHelper::IdForTab(tab_contents)
                   : SessionID::InvalidValue();
  if (session_id.is_valid()) {
    if (!delay_upload && tab_contents) {
      user_data->OnManualTabContextAdded(tab_contents->GetLastCommittedURL(),
                                         session_id);
    }
    for (const auto& selected_tab : user_data->GetSelectedTabs()) {
      if (selected_tab.tab_id == session_id.id()) {
        user_data->OnTabContextRemoved(selected_tab.context_token);
        DeleteTabToken(session_handle, selected_tab.context_token);
      }
    }
  }

  if (delay_upload) {
    if (!session_id.is_valid()) {
      std::move(callback).Run(base::unexpected(
          contextual_search::ContextUploadErrorType::kBrowserProcessingError));
      return;
    }
    user_data->RecordTabIdMapping(tab_id, session_id.id());
    // Auto-suggested chip tabs are captured and uploaded by the user data's
    // `QueryContextualizer` on submit, so that their context is as recent as
    // possible. Until then, the session handle attaches them with a token for
    // the chip, so that they can be deleted. `user_data` is notified of the tab
    // context change and updates its context library input state.
    const base::UnguessableToken token = session_handle->AddPendingDelayedTab(
        session_id.id(), tab_contents->GetLastCommittedURL(),
        base::UTF16ToUTF8(tab_contents->GetTitle()));
    contextual_tasks::RecordTabAddedMetric(
        tab, session_handle->GetMetricsRecorder(),
        /*is_tab_suggestion_chip=*/true, GetBrowserWindowInterface());
    user_data->AssociateTabWithTask(session_id);
    UpdateInputStateModelContext();
    std::move(callback).Run(base::ok(token));
    return;
  }

  const bool should_attach_tab = tab_contents && session_id.is_valid();
  auto result = contextual_tasks::CaptureAndUploadTabContext(
      tab_id, session_handle,
      /*on_context_uploaded=*/
      base::BindRepeating(
          [](base::WeakPtr<contextual_tasks::ContextualTasksWebContentsUserData>
                 ud) {
            if (ud) {
              if (base::WeakPtr<contextual_search::InputStateModel> model =
                      ud->GetOrCreateInputStateModel()) {
                model->OnContextChanged();
              }
              ud->RefreshActiveTaskContext();
            }
          },
          user_data->AsWeakPtr()),
      /*browser_window_interface=*/GetBrowserWindowInterface(),
      should_attach_tab ? user_data : nullptr);
  if (result.has_value() && should_attach_tab) {
    user_data->RecordTabIdMapping(tab_id, session_id.id());
    // Attach the tab right away, while its page context is captured, so that
    // it is selected (and can be deleted) from now on. Its upload updates the
    // attached tab in place.
    session_handle->AttachTabPendingUpload(
        *result, session_id.id(), tab_contents->GetLastCommittedURL(),
        base::UTF16ToUTF8(tab_contents->GetTitle()));
    // Associate the tab with the task as soon as it is attached as context so
    // the task knows which tabs are part of it.
    user_data->AssociateTabWithTask(session_id);
    UpdateInputStateModelContext();
    user_data->RefreshActiveTaskContext();
  }

  std::move(callback).Run(result);
#else
  std::move(callback).Run(base::unexpected(
      contextual_search::ContextUploadErrorType::kBrowserProcessingError));
#endif
}

void ContextualTasksExtensionHandler::DeleteContext(
    const base::UnguessableToken& file_token,
    bool from_automatic_chip) {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    user_data->DeleteContext(file_token);
  }
}

void ContextualTasksExtensionHandler::DeleteTabContext(int32_t tab_id) {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    user_data->DeleteTabContext(tab_id);
    UpdateInputStateModelContext();
  }
}

void ContextualTasksExtensionHandler::ClearFiles(
    bool should_block_auto_suggested_tabs) {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    user_data->ClearFiles(should_block_auto_suggested_tabs);
  }
}
void ContextualTasksExtensionHandler::SubmitQuery(const std::string& query_text,
                                                  uint8_t mouse_button,
                                                  bool alt_key,
                                                  bool ctrl_key,
                                                  bool meta_key,
                                                  bool shift_key,
                                                  bool is_voice_search) {
  DVLOG(1)
      << "ContextualTasksExtensionHandler::SubmitQuery called unexpectedly";
}
void ContextualTasksExtensionHandler::OpenLensSearch() {}
void ContextualTasksExtensionHandler::SetActiveToolMode(omnibox::ToolMode tool,
                                                        bool is_set_by_aim) {
  active_tool_ = tool;
}
void ContextualTasksExtensionHandler::RecordToolSelectionAction(
    omnibox::ToolMode tool) {}
void ContextualTasksExtensionHandler::SetActiveModelMode(
    omnibox::ModelMode model,
    bool is_set_by_aim) {
  active_model_ = model;
}
void ContextualTasksExtensionHandler::RecordModelSelectionAction(
    omnibox::ModelMode model) {}
void ContextualTasksExtensionHandler::ActivateMetricsFunnel(
    const std::string& funnel_name) {}
void ContextualTasksExtensionHandler::GetDriveDisclaimerStatus(
    GetDriveDisclaimerStatusCallback callback) {
  std::move(callback).Run(
      searchbox::mojom::DriveDisclaimerStatus::kNotAccepted);
}
void ContextualTasksExtensionHandler::OnDriveDisclaimerAccepted() {}
void ContextualTasksExtensionHandler::OnDriveUploadClicked(
    OnDriveUploadClickedCallback callback) {
  NOTREACHED();
}
void ContextualTasksExtensionHandler::OpenProfilePicker() {}
void ContextualTasksExtensionHandler::ShowScreenshotMenu(
    const gfx::Rect& anchor_rect) {}
void ContextualTasksExtensionHandler::GetPageClassification(
    GetPageClassificationCallback callback) {
  std::move(callback).Run("INVALID_SPEC");
}
void ContextualTasksExtensionHandler::OnThumbnailRemoved() {}

void ContextualTasksExtensionHandler::OnLensCropUpdated(const GURL& data_uri) {
  if (contextual_tasks_page_.is_bound()) {
    contextual_tasks_page_->OnLensCropUpdated(data_uri);
  }
}

BrowserWindowInterface*
ContextualTasksExtensionHandler::GetBrowserWindowInterface() const {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    return user_data->GetBrowserWindowInterface();
  }
  return nullptr;
}

bool ContextualTasksExtensionHandler::IsEmbeddedInSidePanel() const {
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  return contextual_tasks::ContextualTasksPanelController::IsWebContentsInPanel(
      web_contents);
}

contextual_search::ContextualSearchSessionHandle*
ContextualTasksExtensionHandler::GetOrCreateContextualSessionHandle() {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    return user_data->GetOrCreateContextualSessionHandle();
  }
  return nullptr;
}

std::optional<base::UnguessableToken>
ContextualTasksExtensionHandler::GetLensOverlayToken() {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    return user_data->GetLensOverlayToken();
  }
  return std::nullopt;
}

#if !BUILDFLAG(IS_ANDROID)
LensSearchController* ContextualTasksExtensionHandler::GetLensSearchController()
    const {
  if (auto* user_data = GetOrCreateWebContentsUserData()) {
    return user_data->GetLensSearchController();
  }
  return nullptr;
}
#endif

void ContextualTasksExtensionHandler::InitializeInputStateModel() {
  input_state_model_ = nullptr;
  auto model = GetOrCreateInputStateModel();
  if (model) {
    auto* browser_context = render_frame_host().GetBrowserContext();
    if (auto* profile = Profile::FromBrowserContext(browser_context)) {
      model->SetPrefService(profile->GetPrefs());
    }
    model->Initialize();
  }
}

void ContextualTasksExtensionHandler::OnInputStateChanged(
    const omnibox::InputState& state) {
  if (searchbox_page_) {
    searchbox_page_->OnInputStateChanged(state);
  }
}

base::WeakPtr<contextual_search::InputStateModel>
ContextualTasksExtensionHandler::GetOrCreateInputStateModel() {
  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (!session_handle) {
    return nullptr;
  }
  auto* user_data = GetOrCreateWebContentsUserData();
  if (!user_data) {
    return nullptr;
  }
  auto model = user_data->GetOrCreateInputStateModel(*session_handle);
  if (input_state_model_.get() != model.get()) {
    input_state_model_ = model;
    if (model) {
      input_state_subscription_ =
          input_state_model_->Subscribe(base::BindRepeating(
              &ContextualTasksExtensionHandler::OnInputStateChanged,
              base::Unretained(this)));
    } else {
      input_state_subscription_ = {};
    }
  }
  return input_state_model_;
}

void ContextualTasksExtensionHandler::UpdateInputStateModelContext() {
  // Ask the input state model to recalculate input limits based on the
  // updated context.
  if (base::WeakPtr<contextual_search::InputStateModel> model =
          GetOrCreateInputStateModel()) {
    model->OnContextChanged();
  }
}

void ContextualTasksExtensionHandler::OnSessionChanged(
    contextual_search::ContextualSearchSessionHandle* session_handle) {
  if (subscribed_session_handle_.get() == session_handle &&
      !subscribed_session_handle_.WasInvalidated()) {
    return;
  }
  MaybeRefreshTabContextSubscription(session_handle);
  SendTabContextToExtensionPage(session_handle
                                    ? session_handle->GetTabContextState()
                                    : contextual_search::TabContextState());
}

void ContextualTasksExtensionHandler::MaybeRefreshTabContextSubscription(
    contextual_search::ContextualSearchSessionHandle* session_handle) {
  if (subscribed_session_handle_.get() == session_handle &&
      !subscribed_session_handle_.WasInvalidated()) {
    return;
  }
  if (!session_handle) {
    subscribed_session_handle_ = nullptr;
    tab_context_subscription_ = {};
    return;
  }
  subscribed_session_handle_ = session_handle->AsWeakPtr();
  tab_context_subscription_ =
      session_handle->SubscribeTabContext(base::BindRepeating(
          &ContextualTasksExtensionHandler::SendTabContextToExtensionPage,
          base::Unretained(this)));
}

void ContextualTasksExtensionHandler::OnTabContextUpdatedFromUserData() {
  if (contextual_search::ContextualSearchSessionHandle* session_handle =
          GetOrCreateContextualSessionHandle()) {
    SendTabContextToExtensionPage(session_handle->GetTabContextState());
  }
}

bool ContextualTasksExtensionHandler::IsSmartTabSharingActive() {
  contextual_tasks::ContextualTasksWebContentsUserData* user_data =
      GetOrCreateWebContentsUserData();
  return user_data && user_data->IsSmartTabSharingActive();
}

void ContextualTasksExtensionHandler::PreflightSmartTabSharingEmbeddings() {
  auto* profile =
      Profile::FromBrowserContext(render_frame_host().GetBrowserContext());
  if (!profile) {
    return;
  }
  if (auto* context_service =
          contextual_tasks::ContextualTasksContextServiceFactory::GetForProfile(
              profile)) {
    BrowserWindowInterface* browser_window = GetBrowserWindowInterface();
    context_service->OnTypedQuery(browser_window ? browser_window->GetWeakPtr()
                                                 : nullptr);
  }
}

void ContextualTasksExtensionHandler::SendTabContextToExtensionPage(
    const contextual_search::TabContextState& state) {
  if (!contextual_tasks_page_.is_bound()) {
    return;
  }

  contextual_tasks::ContextualTasksWebContentsUserData* user_data =
      GetOrCreateWebContentsUserData();
  auto smart_tab_sharing_state =
      contextual_tasks::mojom::SmartTabSharingState::New();
  smart_tab_sharing_state->active =
      user_data && user_data->IsSmartTabSharingActive();
  smart_tab_sharing_state->visible =
      user_data && user_data->IsSmartTabSharingEnabled();

  // Combine and deduplicate tabs between restored tabs and attached
  // tabs into a single tab list to send to the frontend extension.
  // Key tabs by TabHandle ID (used by the frontend) rather than SessionID.
  std::vector<searchbox::mojom::TabInfoPtr> tabs;
  std::vector<int32_t> submitted_tab_ids;

  if (!smart_tab_sharing_state->active) {
    std::vector<base::UnguessableToken> uploaded_tokens;
    if (subscribed_session_handle_) {
      uploaded_tokens = subscribed_session_handle_->GetUploadedContextTokens();
    }
    std::set<GURL> seen_urls;
    std::set<int32_t> seen_tab_ids;

    // Resolve each tab's SessionID to its TabHandle ID via `user_data` (falling
    // back to SessionID if no matching open or mapped tab handle exists).
    // Frontend uses tab handle ID to identify tabs, while restored tab session
    // IDs are persistent between chat sessions.

    // Attached tabs are reversed to show the newest tabs first and processed
    // before restored tabs so they take precedence during deduplication.
    for (const auto& tab : std::views::reverse(state.attached)) {
      if (!tab.tab_id.has_value() ||
          state.deselected.contains(
              SessionID::FromSerializedValue(*tab.tab_id))) {
        continue;
      }
      const int32_t tab_handler_id =
          (user_data ? user_data->ResolveAndRecordTabHandleForSessionTabId(
                           *tab.tab_id)
                     : std::nullopt)
              .value_or(*tab.tab_id);
      // Skip duplicate tabs.
      if (!seen_tab_ids.insert(tab_handler_id).second) {
        continue;
      }
      // Record the URL so restored duplicates are skipped below. Attached tabs
      // are never skipped, even if two share a URL since the user manually
      // selected them.
      if (tab.url.is_valid()) {
        seen_urls.insert(tab.url);
      }
      tabs.push_back(CreateMojomTab(tab, tab_handler_id));
      const bool is_submitted =
          !tab.pending_delayed_upload &&
          !std::ranges::contains(uploaded_tokens, tab.context_token);
      if (is_submitted) {
        submitted_tab_ids.push_back(tab_handler_id);
      }
    }

    for (const auto& tab : std::views::reverse(state.restored)) {
      // Tab ID is not guaranteed to be present. Verify it exists and skip
      // deselected tabs.
      if (!tab.tab_id.has_value() ||
          state.deselected.contains(
              SessionID::FromSerializedValue(*tab.tab_id))) {
        continue;
      }

      const int32_t tab_handler_id =
          (user_data ? user_data->ResolveAndRecordTabHandleForSessionTabId(
                           *tab.tab_id)
                     : std::nullopt)
              .value_or(*tab.tab_id);
      // Disallow duplicate restored IDs.
      if (!seen_tab_ids.insert(tab_handler_id).second) {
        continue;
      }

      // Allow for empty URLs, but not duplicate restored URLs.
      if (tab.url.is_valid() && !seen_urls.insert(tab.url).second) {
        continue;
      }
      tabs.push_back(CreateMojomTab(tab, tab_handler_id));
      submitted_tab_ids.push_back(tab_handler_id);
    }
  }

  contextual_tasks_page_->OnTabContextUpdated(
      std::move(tabs), std::move(submitted_tab_ids),
      std::move(smart_tab_sharing_state));
}

void ContextualTasksExtensionHandler::StartScreenshare(
    bool prefer_entire_screen,
    StartScreenshareCallback callback) {
  NOTREACHED();
}

void ContextualTasksExtensionHandler::CaptureRegionScreenshot(
    CaptureRegionScreenshotCallback callback) {
  NOTREACHED();
}

void ContextualTasksExtensionHandler::ShowHotkeyDropdown(
    const gfx::Rect& anchor_bounds,
    ShowHotkeyDropdownCallback callback) {
  NOTREACHED();
}
