// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/containers/flat_set.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/numerics/safe_conversions.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/contextual_tasks/ai_mode_context_library_converter.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/site_exclusion_detail.h"
#include "chrome/browser/contextual_tasks/smart_tab_sharing_metrics.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/desktop_query_contextualizer_delegate.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_tasks/public/account_utils.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_overlay_dismissal_source.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/permissions/permission_request.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/permission_uma_constants.h"
#include "components/permissions/request_type.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/util.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/tabs/public/tab_handle_factory.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page.h"
#include "content/public/browser/page_user_data.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/buildflags/buildflags.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/browser/extension_api_frame_id_map.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/lens/lens_overlay_controller.h"
#include "chrome/browser/ui/lens/lens_overlay_query_controller.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#endif

namespace contextual_tasks {

namespace {

constexpr size_t kMaxSearchMessageBytes = 1024 * 1024;
constexpr size_t kMaxPendingSearchMessages = 100;
// Matches `WebContentsImpl::HasRecentInteraction()` so a voice utterance that
// ends right before `OnSubmitQueryRequest` (or a newly granted microphone
// permission prompt) has a 5-second submission window.
constexpr base::TimeDelta kRecentAudioCaptureWindow = base::Seconds(5);

// Normalizes an incoming or synced thread title to single-line text bounded to
// 512 UTF-8 bytes.
std::string NormalizeSyncedThreadTitle(std::string_view raw_title) {
  static constexpr size_t kMaxSyncedThreadTitleBytes = 512;
  std::string normalized = base::UTF16ToUTF8(
      base::CollapseWhitespace(base::UTF8ToUTF16(raw_title),
                               /*trim_sequences_with_line_breaks=*/false));
  if (normalized.size() > kMaxSyncedThreadTitleBytes) {
    normalized = std::string(
        base::TruncateUTF8ToByteSize(normalized, kMaxSyncedThreadTitleBytes));
    base::TrimWhitespaceASCII(normalized, base::TRIM_TRAILING, &normalized);
  }
  return normalized;
}

struct IdentityState {
  bool is_signed_in = false;
  bool browser_identity_matches_aim_identity = false;
};

IdentityState GetIdentityState(content::WebContents* web_contents) {
  if (!web_contents) {
    return {};
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  auto* ui_service = profile
                         ? contextual_tasks::ContextualTasksUiServiceFactory::
                               GetForBrowserContext(profile)
                         : nullptr;
  GURL url = web_contents->GetLastCommittedURL();
  IdentityState state;
  if (ui_service) {
    state.is_signed_in = ui_service->IsSignedInToBrowserWithValidCredentials();
    state.browser_identity_matches_aim_identity =
        state.is_signed_in && ui_service->IsUrlForPrimaryAccount(url);
  } else if (profile && omnibox::kComposeboxDriveIdentityFallback.Get()) {
    if (auto* identity_manager =
            IdentityManagerFactory::GetForProfile(profile)) {
      if (contextual_tasks::IsSignedInToBrowserWithValidCredentials(
              identity_manager)) {
        state.is_signed_in = true;
        state.browser_identity_matches_aim_identity =
            contextual_tasks::IsUrlForPrimaryAccount(identity_manager, url);
      }
    }
  }
  return state;
}

// Returns the ID that identifies a context library tab to WebUI over mojo. See
// `ContextualTasksWebContentsUserData::ContextLibraryTab::GetMojoTabId()`.
int32_t ToMojoTabId(std::optional<tabs::TabHandle> tab_handle,
                    SessionID session_tab_id) {
  return tab_handle ? tab_handle->raw_value() : session_tab_id.id();
}

std::optional<tabs::TabHandle> FindOpenTabHandleForSessionTabId(
    SessionID session_tab_id,
    BrowserWindowInterface* browser_window_interface) {
  if (!browser_window_interface) {
    return std::nullopt;
  }
  auto* tab_list = TabListInterface::From(browser_window_interface);
  if (!tab_list) {
    return std::nullopt;
  }
  for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
    if (!tab || !tab->GetContents()) {
      continue;
    }
    const SessionID open_tab_session_id =
        sessions::SessionTabHelper::IdForTab(tab->GetContents());
    if (open_tab_session_id.is_valid() &&
        open_tab_session_id == session_tab_id) {
      return tab->GetHandle();
    }
  }
  return std::nullopt;
}

// An open tab that a restored tab can be resolved to.
struct OpenTabInfo {
  SessionID session_id;
  GURL url;
  std::string title;
};

// Returns the open tabs in `browser_window`.
std::vector<OpenTabInfo> GetOpenTabs(BrowserWindowInterface* browser_window) {
  std::vector<OpenTabInfo> open_tabs;
  TabListInterface* tab_list =
      browser_window ? TabListInterface::From(browser_window) : nullptr;
  if (!tab_list) {
    return open_tabs;
  }
  for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
    content::WebContents* contents = tab ? tab->GetContents() : nullptr;
    if (!contents) {
      continue;
    }
    const GURL& url = contents->GetLastCommittedURL();
    if (!IsUrlValidForContextSharing(url)) {
      continue;
    }
    const SessionID session_id = sessions::SessionTabHelper::IdForTab(contents);
    if (session_id.is_valid()) {
      open_tabs.push_back(
          {session_id, url, base::UTF16ToUTF8(contents->GetTitle())});
    }
  }
  return open_tabs;
}

// Returns whether tabs can be deselected after they were submitted. Matches
// `ContextualSearchSessionHandle`, which only reports deselected submitted tabs
// to the server in `removed_contexts` under these flags.
bool IsTabDeselectionEnabled() {
  return omnibox::IsTabDeselectionInComposeboxEnabled() ||
         IsContextualTasksRearchitectureEnabled() ||
         IsContextualTasksSidePanelRearchitectureEnabled();
}

#if !BUILDFLAG(IS_ANDROID)
tabs::TabInterface* ResolveActiveBrowserTab(
    BrowserWindowInterface* browser_window_interface) {
  if (!browser_window_interface) {
    return nullptr;
  }
  if (tabs::TabInterface* active_tab =
          browser_window_interface->GetActiveTabInterface()) {
    return active_tab;
  }
  if (auto* tab_list = TabListInterface::From(browser_window_interface)) {
    return tab_list->GetActiveTab();
  }
  return nullptr;
}

void RemoveAttachedTabUnderline(
    std::optional<SessionID> session_tab_id,
    ContextualTasksWebContentsUserData& user_data,
    BrowserWindowInterface* browser_window_interface) {
  if (!session_tab_id.has_value() || !browser_window_interface) {
    return;
  }
  content::WebContents* source_web_contents = &user_data.GetWebContents();
  const Profile* const profile = browser_window_interface->GetProfile();
  if (std::optional<tabs::TabHandle> open_tab_handle =
          FindOpenTabHandleForSessionTabId(*session_tab_id,
                                           browser_window_interface)) {
    contextual_tasks::RemoveTabUnderline(*open_tab_handle, profile,
                                         browser_window_interface,
                                         source_web_contents);
    return;
  }
  if (std::optional<tabs::TabHandle> tab_handle =
          user_data.GetTabHandleForSessionTabId(*session_tab_id)) {
    contextual_tasks::RemoveTabUnderline(
        *tab_handle, profile, browser_window_interface, source_web_contents);
  }
}
#endif

// Returns true if `resource` still counts as task context: the user has not
// displaced (closed, navigated, or deleted) or deselected it since the last
// thread update.
bool IsCommittedResourceActive(
    const contextual_tasks::UrlResource& resource,
    const contextual_search::ContextualSearchSessionHandle& session_handle) {
  if (resource.context_id.has_value() &&
      session_handle.IsContextDisplaced(*resource.context_id)) {
    return false;
  }
  if (!resource.tab_id.has_value()) {
    return true;
  }
  const std::string title = resource.title.value_or("");
  return !session_handle.IsTabDisplaced(*resource.tab_id, resource.url,
                                        title) &&
         !session_handle.IsTabDeselected(*resource.tab_id, resource.url, title);
}

// Returns the serialized `OnContextStateChanged` message for the initial
// `CONTEXT_STATE_NONE` state (with empty `input_types` and
// `has_explicit_context` set to false). Pre-initializing
// `last_sent_context_state_serialized` to these bytes preserves the behavior of
// not sending a redundant `CONTEXT_STATE_NONE` message on initial handshake
// when no context was added (`set_context_state(CONTEXT_STATE_NONE)` and
// `set_has_explicit_context(false)` serialize to non-empty bytes under Protobuf
// Edition 2024 explicit presence).
std::string SerializeDefaultContextState() {
  lens::ClientToSearchMessage::OnContextStateChanged state_changed;
  state_changed.set_context_state(
      lens::ClientToSearchMessage::OnContextStateChanged::CONTEXT_STATE_NONE);
  state_changed.set_has_explicit_context(false);
  return state_changed.SerializeAsString();
}

}  // namespace

ContextualTasksWebContentsUserData::ExtensionFrameInfo::ExtensionFrameInfo() =
    default;
ContextualTasksWebContentsUserData::ExtensionFrameInfo::ExtensionFrameInfo(
    const ExtensionFrameInfo&) = default;
ContextualTasksWebContentsUserData::ExtensionFrameInfo&
ContextualTasksWebContentsUserData::ExtensionFrameInfo::operator=(
    const ExtensionFrameInfo&) = default;
ContextualTasksWebContentsUserData::ExtensionFrameInfo::ExtensionFrameInfo(
    ExtensionFrameInfo&&) = default;
ContextualTasksWebContentsUserData::ExtensionFrameInfo&
ContextualTasksWebContentsUserData::ExtensionFrameInfo::operator=(
    ExtensionFrameInfo&&) = default;
ContextualTasksWebContentsUserData::ExtensionFrameInfo::~ExtensionFrameInfo() =
    default;

struct ContextualTasksWebContentsUserData::PageSearchState
    : public content::PageUserData<
          ContextualTasksWebContentsUserData::PageSearchState> {
  explicit PageSearchState(content::Page& page)
      : content::PageUserData<PageSearchState>(page) {}
  ~PageSearchState() override { RecordTeardownMetricsIfNeeded(); }

  void RecordTeardownMetricsIfNeeded() {
    if (handshake_start_time.has_value() && !handshake_status_recorded) {
      handshake_status_recorded = true;
      RecordExtensionHandshakeStatus(ExtensionHandshakeStatus::kFrameDetached);
    }
    if ((handshake_start_time.has_value() || !pending_search_messages.empty() ||
         dropped_overflow_messages > 0) &&
        !queued_messages_dropped_recorded) {
      queued_messages_dropped_recorded = true;
      RecordExtensionQueuedSearchMessagesDropped(
          pending_search_messages.size() + dropped_overflow_messages);
    }
    handshake_start_time.reset();
    pending_search_messages.clear();
    dropped_overflow_messages = 0;
  }

  std::string connected_document_id;
  ServiceWorkerPostMessageCallback service_worker_post_message_cb;
  std::optional<base::TimeTicks> handshake_start_time;
  bool handshake_status_recorded = false;
  bool queued_messages_dropped_recorded = false;
  size_t dropped_overflow_messages = 0;
  bool is_handshake_complete = false;
  std::optional<base::TimeTicks> handshake_complete_time;
  bool has_recorded_first_thread_context_library_update = false;
  std::vector<std::vector<uint8_t>> pending_search_messages;
  bool is_lens_crop_mounted = false;
  bool has_aim_unsubmitted_input = false;
  std::string last_lens_crop_data_uri;
  bool context_library_is_active = false;
  int32_t last_sent_context_library_tab_count = 0;
  bool tab_picker_is_active = false;
  bool is_zero_state = false;
  // Whether `is_zero_state` reflects a known state, i.e. the page has reported
  // its state via `OnPageChanged()` or a query was submitted since the page
  // connected or the input plate was last cleared.
  bool has_known_page_state = false;
  std::vector<contextual_tasks::UrlResource> committed_url_resources;
  bool server_supports_tabs = true;
  ContextState last_sent_context_state = ContextState::kNone;
  std::string last_sent_context_state_serialized =
      SerializeDefaultContextState();
  std::string last_sent_suggest_inputs_serialized;
  // Synced display title for the active thread on this page, if Search Web has
  // reported one.
  std::optional<std::string> synced_thread_title;
  // Server thread ID (`mtid`) associated with `synced_thread_title`, or
  // `std::nullopt` when received without an `mtid`.
  std::optional<std::string> synced_thread_id;

  PAGE_USER_DATA_KEY_DECL();
};

PAGE_USER_DATA_KEY_IMPL(ContextualTasksWebContentsUserData::PageSearchState);

// Tracks unconsumed user interactions and user-initiated microphone capture on
// the primary page so `HandleOnSubmitQueryRequest()` can attach context for
// voice queries that outlast the 5-second DOM interaction window.
class ContextualTasksWebContentsUserData::SubmitInteractionTracker
    : public MediaStreamCaptureIndicator::Observer,
      public permissions::PermissionRequestManager::Observer {
 public:
  explicit SubmitInteractionTracker(content::WebContents& web_contents)
      : web_contents_(web_contents) {
    if (auto* dispatcher = MediaCaptureDevicesDispatcher::GetInstance()) {
      capture_indicator_ = dispatcher->GetMediaStreamCaptureIndicator();
      if (capture_indicator_) {
        indicator_observation_.Observe(capture_indicator_.get());
      }
    }
    EnsureObservingPermissionRequestManager();
  }
  SubmitInteractionTracker(const SubmitInteractionTracker&) = delete;
  SubmitInteractionTracker& operator=(const SubmitInteractionTracker&) = delete;
  ~SubmitInteractionTracker() override = default;

  // Attaches `permission_request_manager_observation_` once
  // `PermissionRequestManager` exists on `web_contents_`, covering callers that
  // create it after this user data.
  void EnsureObservingPermissionRequestManager() {
    if (web_contents_->IsBeingDestroyed()) {
      return;
    }
    auto* permission_request_manager =
        permissions::PermissionRequestManager::FromWebContents(&*web_contents_);
    if (permission_request_manager &&
        !permission_request_manager_observation_.IsObservingSource(
            permission_request_manager)) {
      permission_request_manager_observation_.Reset();
      permission_request_manager_observation_.Observe(
          permission_request_manager);
    }
  }

  // Clears any pending microphone grant or audio capture authorization, used
  // when switching tasks, swapping documents, or consuming a submission.
  void ResetAudioCapture() {
    authorized_audio_page_.reset();
    is_capturing_audio_ = false;
    audio_capture_end_time_ = base::TimeTicks();
    last_mic_permission_grant_time_ = base::TimeTicks();
  }

  // Authorizes context attachment when the primary page has an unconsumed
  // recent DOM interaction or an active/recently-ended user-initiated audio
  // stream. Consumes both tokens on success so trailing dual-stream closures
  // cannot replay a second submission.
  bool ConsumeSubmitInteraction() {
    const bool has_recent_interaction = HasUnconsumedRecentInteraction();
    const bool on_authorized_page =
        authorized_audio_page_.get() == &web_contents_->GetPrimaryPage();
    const bool has_active_audio =
        on_authorized_page && is_capturing_audio_ && IsCapturingAudio();
    const bool has_recently_ended_audio =
        on_authorized_page && !is_capturing_audio_ &&
        !audio_capture_end_time_.is_null() &&
        base::TimeTicks::Now() - audio_capture_end_time_ <=
            kRecentAudioCaptureWindow;
    if (!has_recent_interaction && !has_active_audio &&
        !has_recently_ended_audio) {
      ResetAudioCapture();
      return false;
    }
    if (const base::TimeTicks last_interaction =
            web_contents_->GetLastInteractionTimeTicks();
        last_interaction > last_handled_interaction_time_) {
      last_handled_interaction_time_ = last_interaction;
    }
    ResetAudioCapture();
    return true;
  }

  // MediaStreamCaptureIndicator::Observer:
  // Marks audio capture as authorized only when started from a recent page
  // interaction or microphone permission grant so background scripts on
  // pre-authorized origins cannot silently arm context attachment. When capture
  // stops, starts a 5-second grace window for post-speech auto-submission.
  void OnIsCapturingAudioChanged(content::WebContents* web_contents,
                                 bool is_capturing_audio) override {
    if (web_contents != &*web_contents_ || web_contents->IsBeingDestroyed()) {
      return;
    }
    if (is_capturing_audio) {
      const bool has_recent_mic_grant =
          !last_mic_permission_grant_time_.is_null() &&
          base::TimeTicks::Now() - last_mic_permission_grant_time_ <=
              kRecentAudioCaptureWindow;
      if (HasUnconsumedRecentInteraction() || has_recent_mic_grant) {
        last_mic_permission_grant_time_ = base::TimeTicks();
        authorized_audio_page_ = web_contents_->GetPrimaryPage().GetWeakPtr();
        is_capturing_audio_ = true;
        audio_capture_end_time_ = base::TimeTicks();
      }
      return;
    }
    if (is_capturing_audio_ &&
        authorized_audio_page_.get() == &web_contents_->GetPrimaryPage()) {
      is_capturing_audio_ = false;
      audio_capture_end_time_ = base::TimeTicks::Now();
    } else {
      ResetAudioCapture();
    }
  }

  // permissions::PermissionRequestManager::Observer:
  // Clicking Allow on the native Views permission bubble does not update DOM
  // `WebContents::HasRecentInteraction()`, so record a fresh grant timestamp
  // when a microphone prompt is accepted after arbitrary user wait time.
  void OnRequestDecided(permissions::PermissionAction action) override {
    if (web_contents_->IsBeingDestroyed() ||
        (action != permissions::PermissionAction::GRANTED &&
         action != permissions::PermissionAction::GRANTED_ONCE)) {
      return;
    }
    auto* permission_request_manager =
        permissions::PermissionRequestManager::FromWebContents(&*web_contents_);
    if (permission_request_manager &&
        std::ranges::contains(permission_request_manager->Requests(),
                              permissions::RequestType::kMicStream,
                              &permissions::PermissionRequest::request_type)) {
      last_mic_permission_grant_time_ = base::TimeTicks::Now();
    }
  }

  // Detaches `permission_request_manager_observation_` if
  // `PermissionRequestManager` is destroyed ahead of
  // `ContextualTasksWebContentsUserData` during `WebContents` teardown.
  void OnPermissionRequestManagerDestructed() override {
    permission_request_manager_observation_.Reset();
  }

 private:
  // Checks for a DOM input event within 5 seconds that has not yet authorized
  // a query submission.
  bool HasUnconsumedRecentInteraction() const {
    return web_contents_->HasRecentInteraction() &&
           web_contents_->GetLastInteractionTimeTicks() >
               last_handled_interaction_time_;
  }

  // Queries live `MediaStreamCaptureIndicator` state so cached `is_capturing_`
  // state cannot outlive actual stream teardown (such as across BFCache).
  bool IsCapturingAudio() const {
    return capture_indicator_ &&
           capture_indicator_->IsCapturingAudio(&*web_contents_);
  }

  const raw_ref<content::WebContents> web_contents_;
  scoped_refptr<MediaStreamCaptureIndicator> capture_indicator_;
  base::TimeTicks last_handled_interaction_time_;
  base::TimeTicks last_mic_permission_grant_time_;
  base::WeakPtr<content::Page> authorized_audio_page_;
  bool is_capturing_audio_ = false;
  base::TimeTicks audio_capture_end_time_;
  base::ScopedObservation<MediaStreamCaptureIndicator,
                          MediaStreamCaptureIndicator::Observer>
      indicator_observation_{this};
  base::ScopedObservation<permissions::PermissionRequestManager,
                          permissions::PermissionRequestManager::Observer>
      permission_request_manager_observation_{this};
};

ContextualTasksWebContentsUserData::ContextualTasksWebContentsUserData(
    content::WebContents* contents)
    : content::WebContentsUserData<ContextualTasksWebContentsUserData>(
          *contents),
      content::WebContentsObserver(contents),
      submit_interaction_tracker_(
          std::make_unique<SubmitInteractionTracker>(*contents)),
      // The callbacks are only run by `query_contextualizer_`, which is owned
      // by `this`, so `base::Unretained` is safe.
      query_contextualizer_delegate_(std::make_unique<
                                     DesktopQueryContextualizerDelegate>(
          Profile::FromBrowserContext(contents->GetBrowserContext()),
          base::BindRepeating(&ContextualTasksWebContentsUserData::
                                  GetOrCreateContextualSessionHandle,
                              base::Unretained(this)),
          base::BindRepeating(
              []() -> std::optional<lens::ImageEncodingOptions> {
                return CreateImageEncodingOptions();
              }),
          ContextualTasksContextServiceFactory::GetForProfile(
              Profile::FromBrowserContext(contents->GetBrowserContext())),
          base::BindRepeating(
              &ContextualTasksWebContentsUserData::GetBrowserWindowInterface,
              base::Unretained(this)))),
      query_contextualizer_(std::make_unique<QueryContextualizer>(
          ContextualTasksServiceFactory::GetForProfile(
              Profile::FromBrowserContext(contents->GetBrowserContext())),
          query_contextualizer_delegate_.get())) {
  if (auto* service = ContextualTasksServiceFactory::GetForProfile(
          Profile::FromBrowserContext(contents->GetBrowserContext()))) {
    contextual_tasks_service_observation_.Observe(service);
  }
  auto* helper =
      ContextualSearchWebContentsHelper::GetOrCreateForWebContents(contents);
  // Safe to use base::Unretained(this) because `session_changed_subscription_`
  // is owned by `this` and unsubscribes on destruction.
  session_changed_subscription_ = helper->RegisterSessionChangedCallback(
      base::BindRepeating(&ContextualTasksWebContentsUserData::OnSessionChanged,
                          base::Unretained(this)));
  MaybeRefreshTabContextSubscription(helper->session_handle());
}

ContextualTasksWebContentsUserData::PendingSubmit::PendingSubmit(
    std::string query_text,
    std::vector<lens::AddedContext> lens_added_contexts,
    std::optional<base::UnguessableToken> overlay_token)
    : query_text(std::move(query_text)),
      lens_added_contexts(std::move(lens_added_contexts)),
      overlay_token(overlay_token) {}

ContextualTasksWebContentsUserData::PendingSubmit::PendingSubmit(
    PendingSubmit&&) noexcept = default;

ContextualTasksWebContentsUserData::PendingSubmit&
ContextualTasksWebContentsUserData::PendingSubmit::operator=(
    PendingSubmit&&) noexcept = default;

ContextualTasksWebContentsUserData::PendingSubmit::~PendingSubmit() = default;

ContextualTasksWebContentsUserData::~ContextualTasksWebContentsUserData() {
  if (auto* session_handle = GetExistingContextualSessionHandle()) {
    session_handle->CancelAllPendingTabContextCaptures();
  }
  if (observed_controller_) {
    observed_controller_->RemoveObserver(this);
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(ContextualTasksWebContentsUserData);

void ContextualTasksWebContentsUserData::set_input_state_model(
    std::unique_ptr<contextual_search::InputStateModel> input_state_model) {
  if (!input_state_model) {
    return;
  }
  if (auto* handle = input_state_model->session_handle()) {
    last_active_model_ = input_state_model->AsWeakPtr();
    input_state_models_[handle->session_id()] = std::move(input_state_model);
    SubscribeToInputStateModel(last_active_model_);
    MaybeRefreshTabContextSubscription(handle);
  }
}

// static
void ContextualTasksWebContentsUserData::UpdateInputStateModelIdentity(
    content::WebContents* web_contents,
    contextual_search::InputStateModel* input_state_model) {
  if (!web_contents || !input_state_model) {
    return;
  }
  IdentityState identity_state = GetIdentityState(web_contents);
  input_state_model->SetIdentityState(
      identity_state.is_signed_in,
      identity_state.browser_identity_matches_aim_identity);
}

base::WeakPtr<contextual_search::InputStateModel>
ContextualTasksWebContentsUserData::GetOrCreateInputStateModel(
    contextual_search::ContextualSearchSessionHandle& session_handle) {
  // Garbage collect models whose session handles have been destroyed
  base::EraseIf(input_state_models_, [](const auto& pair) {
    return !pair.second->session_handle();
  });

  content::WebContents* web_contents = &GetWebContents();
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());

  auto* service = AimEligibilityServiceFactory::GetForProfile(profile);
  const omnibox::SearchboxConfig* config =
      service ? service->GetSearchboxConfig() : nullptr;

  IdentityState identity_state = GetIdentityState(web_contents);

  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(web_contents);
  contextual_search::ContextualSearchSessionHandle* web_contents_session =
      helper ? (task_id_.has_value() ? helper->GetSessionForTask(*task_id_)
                                     : helper->session_handle())
             : nullptr;
  const bool is_web_contents_session =
      (&session_handle == web_contents_session);

  if (auto* cached_model = base::FindPtrOrNull(input_state_models_,
                                               session_handle.session_id())) {
    // `SetIdentityState()` and `UpdateConfig()` notify subscribers, which can
    // re-enter this function and mutate `input_state_models_`.
    auto model_weak = cached_model->AsWeakPtr();
    model_weak->SetIdentityState(
        identity_state.is_signed_in,
        identity_state.browser_identity_matches_aim_identity);
    if (config) {
      model_weak->UpdateConfig(*config);
    }
    if (is_web_contents_session || !subscribed_model_) {
      last_active_model_ = model_weak;
    }
    if (is_web_contents_session) {
      SubscribeToInputStateModel(model_weak);
      MaybeRefreshTabContextSubscription(&session_handle);
    }
    return model_weak;
  }

  GURL url = web_contents->GetLastCommittedURL();
  bool is_off_the_record = profile->IsOffTheRecord();

  auto model = std::make_unique<contextual_search::InputStateModel>(
      session_handle, config ? *config : omnibox::SearchboxConfig(), url,
      is_off_the_record, identity_state.is_signed_in,
      identity_state.browser_identity_matches_aim_identity);
  if (profile) {
    model->SetPrefService(profile->GetPrefs());
  }
  model->SetSmartTabSharingActive(IsSmartTabSharingActive());

  auto model_weak = model->AsWeakPtr();
  if (is_web_contents_session || !subscribed_model_) {
    last_active_model_ = model_weak;
  }
  input_state_models_[session_handle.session_id()] = std::move(model);
  if (is_web_contents_session) {
    SubscribeToInputStateModel(model_weak);
    MaybeRefreshTabContextSubscription(&session_handle);
  }
  return model_weak;
}

base::WeakPtr<contextual_search::InputStateModel>
ContextualTasksWebContentsUserData::GetOrCreateInputStateModel() {
  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (!session_handle) {
    return nullptr;
  }
  auto model = GetOrCreateInputStateModel(*session_handle);
  SubscribeToInputStateModel(model);
  return model;
}

void ContextualTasksWebContentsUserData::SubscribeToInputStateModel(
    base::WeakPtr<contextual_search::InputStateModel> model) {
  if (subscribed_model_.get() == model.get()) {
    return;
  }
  subscribed_model_ = model;
#if !BUILDFLAG(IS_ANDROID)
  ClearVisualSelectionState();
  cached_lens_crop_sequence_ = 0;
#endif
  auto& page_state = GetPrimaryPageSearchState();
  page_state.is_lens_crop_mounted = false;
  page_state.last_lens_crop_data_uri.clear();
  if (subscribed_model_) {
    // Safe to use base::Unretained(this) because `input_state_subscription_` is
    // owned by `this` and unsubscribes on destruction.
    input_state_subscription_ =
        subscribed_model_->Subscribe(base::BindRepeating(
            &ContextualTasksWebContentsUserData::OnInputStateChanged,
            base::Unretained(this)));
#if !BUILDFLAG(IS_ANDROID)
    if (subscribed_model_->lens_crop().has_value()) {
      cached_lens_crop_sequence_ = subscribed_model_->lens_crop_sequence();
      CacheVisualSelectionState();
    }
#endif
  } else {
    input_state_subscription_ = {};
  }
}

void ContextualTasksWebContentsUserData::SetTaskId(
    std::optional<base::Uuid> task_id) {
  if (task_id.has_value() && task_id_.has_value() && task_id != task_id_) {
    OnTaskChanged();
  }
  task_id_ = task_id;
  if (!task_id_) {
    return;
  }
  // Moves to `task_id`'s session. An untasked session and its tabs are adopted
  // by `task_id` (see `GetSessionForTask()`), so do not reset its tabs. The new
  // session will adopt these unassigned tabs.
  OnSessionChanged(GetOrCreateContextualSessionHandle());
  GetOrCreateInputStateModel();
}

void ContextualTasksWebContentsUserData::OnTaskChanged() {
  ClearInputPlateState();
}

void ContextualTasksWebContentsUserData::RegisterExtensionFrame(
    const void* handler_id) {
  for (auto& frame : extension_frames_) {
    if (frame.handler_id == handler_id) {
      return;
    }
  }
  ExtensionFrameInfo info;
  info.handler_id = handler_id;
  info.is_page_bound = false;
  extension_frames_.push_back(std::move(info));
}

void ContextualTasksWebContentsUserData::UpdateExtensionFrameBound(
    const void* handler_id,
    bool is_page_bound,
    base::RepeatingCallback<void(const GURL&)> on_lens_crop_updated_cb,
    base::RepeatingClosure on_tab_context_updated_cb) {
  for (auto& frame : extension_frames_) {
    if (frame.handler_id == handler_id) {
      frame.is_page_bound = is_page_bound;
      frame.on_lens_crop_updated_cb = std::move(on_lens_crop_updated_cb);
      frame.on_tab_context_updated_cb = std::move(on_tab_context_updated_cb);
      return;
    }
  }
}

void ContextualTasksWebContentsUserData::UnregisterExtensionFrame(
    const void* handler_id) {
  std::erase_if(extension_frames_, [&](const ExtensionFrameInfo& frame) {
    return frame.handler_id == handler_id;
  });
}

bool ContextualTasksWebContentsUserData::HasBoundExtensionFrame() const {
  for (const auto& frame : extension_frames_) {
    if (frame.is_page_bound) {
      return true;
    }
  }

  return false;
}

void ContextualTasksWebContentsUserData::OnDocumentConnected(
    content::RenderFrameHost* main_rfh,
    ServiceWorkerPostMessageCallback post_message_cb) {
  if (!main_rfh) {
    return;
  }
  auto& page_state = *PageSearchState::GetOrCreateForPage(main_rfh->GetPage());
  if (page_state.handshake_start_time.has_value()) {
    page_state.RecordTeardownMetricsIfNeeded();
  }
  std::string doc_id;
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  doc_id =
      extensions::ExtensionApiFrameIdMap::GetDocumentId(main_rfh).ToString();
#endif
  if (page_state.connected_document_id != doc_id) {
    page_state.last_lens_crop_data_uri.clear();
    if (!page_state.connected_document_id.empty()) {
      submit_interaction_tracker_->ResetAudioCapture();
      page_state.synced_thread_title.reset();
      page_state.synced_thread_id.reset();
    }
  }
  submit_interaction_tracker_->EnsureObservingPermissionRequestManager();
  page_state.pending_search_messages.clear();
  page_state.is_lens_crop_mounted = false;
  page_state.has_aim_unsubmitted_input = false;
  page_state.context_library_is_active = false;
  page_state.last_sent_context_library_tab_count = 0;
  page_state.tab_picker_is_active = false;
  page_state.is_zero_state = false;
  page_state.has_known_page_state = false;
  page_state.committed_url_resources.clear();
  page_state.server_supports_tabs = true;
  page_state.last_sent_context_state = ContextState::kNone;
  page_state.last_sent_context_state_serialized =
      SerializeDefaultContextState();
  page_state.last_sent_suggest_inputs_serialized.clear();
  page_state.connected_document_id = doc_id;
  page_state.service_worker_post_message_cb = std::move(post_message_cb);
  page_state.handshake_start_time = base::TimeTicks::Now();
  page_state.handshake_status_recorded = false;
  page_state.queued_messages_dropped_recorded = false;
  page_state.dropped_overflow_messages = 0;
  page_state.is_handshake_complete = false;
  page_state.handshake_complete_time.reset();
  page_state.has_recorded_first_thread_context_library_update = false;
  GetOrCreateContextualSessionHandle();
}

bool ContextualTasksWebContentsUserData::IsServiceWorkerPortConnected() const {
  const auto* page_state = GetPrimaryPageSearchState();
  if (!page_state || page_state->connected_document_id.empty()) {
    return false;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  content::RenderFrameHost* primary_rfh =
      const_cast<content::WebContents&>(GetWebContents()).GetPrimaryMainFrame();
  if (!primary_rfh) {
    return false;
  }
  return extensions::ExtensionApiFrameIdMap::GetDocumentId(primary_rfh)
             .ToString() == page_state->connected_document_id;
#else
  return true;
#endif
}

bool ContextualTasksWebContentsUserData::IsHandshakeCompleteForTesting() const {
  const auto* page_state = GetPrimaryPageSearchState();
  return page_state && page_state->is_handshake_complete;
}

const std::string&
ContextualTasksWebContentsUserData::GetConnectedDocumentIdForTesting() const {
  const auto* page_state = GetPrimaryPageSearchState();
  return page_state ? page_state->connected_document_id : base::EmptyString();
}

ContextualTasksWebContentsUserData::PageState
ContextualTasksWebContentsUserData::GetPageState() const {
  const auto* page_state = GetPrimaryPageSearchState();
  if (!page_state || !page_state->has_known_page_state) {
    return PageState::kUnknown;
  }
  return page_state->is_zero_state ? PageState::kZeroState : PageState::kThread;
}

ContextualTasksWebContentsUserData::PageSearchDebugState
ContextualTasksWebContentsUserData::GetPageSearchDebugState() const {
  PageSearchDebugState debug_state;
  if (const auto* page_state = GetPrimaryPageSearchState()) {
    debug_state.connected_document_id = page_state->connected_document_id;
    debug_state.is_handshake_complete = page_state->is_handshake_complete;
    debug_state.pending_search_messages_count =
        page_state->pending_search_messages.size();
    debug_state.is_lens_crop_mounted = page_state->is_lens_crop_mounted;
    debug_state.context_library_is_active =
        page_state->context_library_is_active;
    debug_state.last_sent_context_state = page_state->last_sent_context_state;
  }
  return debug_state;
}

bool ContextualTasksWebContentsUserData::OnSearchMessageReceived(
    base::span<const uint8_t> message) {
  if (message.size() > kMaxSearchMessageBytes) {
    return false;
  }

  lens::SearchToClientMessage search_to_client_message;
  if (!search_to_client_message.ParseFromArray(message.data(),
                                               message.size())) {
    return false;
  }

  switch (search_to_client_message.event_message_case()) {
    case lens::SearchToClientMessage::kHandshakeResponse: {
      const auto& handshake_response =
          search_to_client_message.handshake_response();
      int32_t raw_auth_index = handshake_response.auth_user_index();
      size_t auth_user_index = static_cast<size_t>(std::max(0, raw_auth_index));
      if (auto* session_handle = GetOrCreateContextualSessionHandle()) {
        session_handle->set_auth_user_index(auth_user_index);
      }
      auto& page_state = GetPrimaryPageSearchState();
      // Before the server rolls out `HandshakeResponse.capabilities`, it sends
      // an empty capabilities list and unconditionally enables tabs integration
      // when `Chrome-Search-Capabilities-Version` is present, so `TABS` is
      // assumed to be supported. Once rolled out, the side panel response
      // always includes `LENS`, indicating the server supports capabilities and
      // intentionally may omit `TABS`.
      // TODO(crbug.com/533072697): Remove the interim `LENS` capability check
      // once the server fully rolls out `HandshakeResponse.capabilities` and
      // check `TABS` directly.
      bool has_lens_capability = false;
      bool has_tabs_capability = false;
      for (int capability : handshake_response.capabilities()) {
        has_lens_capability |=
            capability == lens::SearchToClientMessage::HandshakeResponse::LENS;
        has_tabs_capability |=
            capability == lens::SearchToClientMessage::HandshakeResponse::TABS;
      }
      page_state.server_supports_tabs =
          !has_lens_capability || has_tabs_capability;
      if (!page_state.server_supports_tabs) {
        RemoveImplicitTabContext();
        UpdateContextLibraryInputState();
        RefreshActiveTaskContext();
      }
      OnHandshakeComplete();
      return true;
    }
    case lens::SearchToClientMessage::kOnSubmitQueryRequest:
      HandleOnSubmitQueryRequest(
          search_to_client_message.on_submit_query_request().query_text());
      return true;
    case lens::SearchToClientMessage::kOpenLinkInSidePanelMode:
      HandleOpenLinkInSidePanelMode(
          search_to_client_message.open_link_in_side_panel_mode().url());
      return true;
    case lens::SearchToClientMessage::kUpdateThreadContextLibrary:
      HandleThreadContextLibraryUpdateFromAim(
          search_to_client_message.update_thread_context_library());
      return true;
    case lens::SearchToClientMessage::kOnPageChanged:
      OnPageChanged(search_to_client_message.on_page_changed().is_zero_state());
      return true;
    case lens::SearchToClientMessage::kOnInputPlateStateChanged:
      GetPrimaryPageSearchState().has_aim_unsubmitted_input =
          search_to_client_message.on_input_plate_state_changed()
              .composition_state() ==
          lens::SearchToClientMessage::OnInputPlateStateChanged::COMPOSING;
      return true;
    case lens::SearchToClientMessage::kUpdateThreadTitle:
      HandleUpdateThreadTitle(search_to_client_message.update_thread_title());
      return true;
    case lens::SearchToClientMessage::EVENT_MESSAGE_NOT_SET:
      return false;
  }
  return false;
}

void ContextualTasksWebContentsUserData::OnHandshakeComplete() {
  submit_interaction_tracker_->EnsureObservingPermissionRequestManager();
  auto& page_state = GetPrimaryPageSearchState();
  if (page_state.handshake_start_time.has_value() &&
      !page_state.handshake_status_recorded) {
    page_state.handshake_status_recorded = true;
    RecordExtensionHandshakeLatency(base::TimeTicks::Now() -
                                    *page_state.handshake_start_time);
    RecordExtensionHandshakeStatus(ExtensionHandshakeStatus::kSuccess);
  }
  const bool is_first_page_handshake = !page_state.is_handshake_complete;
  if (is_first_page_handshake) {
    page_state.handshake_complete_time = base::TimeTicks::Now();
    RecordTimeToHandshakeComplete();
  }
  page_state.is_handshake_complete = true;

  std::vector<std::vector<uint8_t>> queued =
      std::exchange(page_state.pending_search_messages, {});
  for (const auto& msg_bytes : queued) {
    DispatchSerializedSearchMessage(msg_bytes);
  }

  if (ContextualTasksPanelController::IsWebContentsInPanel(&GetWebContents())) {
    UpdateImplicitTabContext();
  }
  const int32_t context_library_tab_count = GetContextLibraryTabCount();
  if (ShouldMountContextLibrary(context_library_tab_count) &&
      !page_state.context_library_is_active) {
    SendMountContextLibrary();
  }
  UpdateContextLibraryState(context_library_tab_count);
  UpdateTabPickerVisibility();
  if (auto model = GetOrCreateInputStateModel()) {
    if (model->lens_crop().has_value() && !page_state.is_lens_crop_mounted) {
      page_state.is_lens_crop_mounted = true;
      SendInjectChromeInput(InjectedInputType::kLensChip, /*is_active=*/true);
    }
  }
  UpdateContextState();
  UpdateSuggestInputs();
}

void ContextualTasksWebContentsUserData::PostSearchMessage(
    const lens::ClientToSearchMessage& message) {
  const size_t size = message.ByteSizeLong();
  std::vector<uint8_t> bytes(size);
  message.SerializeToArray(bytes.data(), size);

  auto& page_state = GetPrimaryPageSearchState();
  if (!page_state.is_handshake_complete) {
    if (page_state.pending_search_messages.size() < kMaxPendingSearchMessages) {
      page_state.pending_search_messages.push_back(std::move(bytes));
    } else {
      ++page_state.dropped_overflow_messages;
    }
    return;
  }
  DispatchSerializedSearchMessage(bytes);
}

void ContextualTasksWebContentsUserData::SendInjectChromeInput(
    InjectedInputType type,
    bool is_active) {
  lens::ClientToSearchMessage inject_msg;
  auto* inject_input = inject_msg.mutable_inject_chrome_input();
  switch (type) {
    case InjectedInputType::kContextLibrary:
      inject_input->set_input_type(
          lens::ClientToSearchMessage::InjectChromeInput::CONTEXT_LIBRARY);
      break;
    case InjectedInputType::kLensChip:
      inject_input->set_input_type(
          lens::ClientToSearchMessage::InjectChromeInput::LENS_CHIP);
      break;
    case InjectedInputType::kTabPicker:
      inject_input->set_input_type(
          lens::ClientToSearchMessage::InjectChromeInput::TAB_PICKER);
      break;
  }
  inject_input->set_is_active(is_active);
  PostSearchMessage(inject_msg);
}

void ContextualTasksWebContentsUserData::SendMountContextLibrary() {
  GetPrimaryPageSearchState().context_library_is_active = true;
  SendInjectChromeInput(InjectedInputType::kContextLibrary,
                        /*is_active=*/true);
}

void ContextualTasksWebContentsUserData::UpdateContextLibraryInputState() {
  if (GetSelectedTabs().empty()) {
    pending_context_uploads_.clear();
    failed_context_uploads_.clear();
  }
  // Submitted and restored tabs are still shown by the context library, so
  // only unmount it once the session has no tabs left to show and Smart Tab
  // Sharing is inactive.
  const int32_t context_library_tab_count = GetContextLibraryTabCount();
  const bool should_mount =
      ShouldMountContextLibrary(context_library_tab_count);
  auto& page_state = GetPrimaryPageSearchState();
  if (should_mount != page_state.context_library_is_active) {
    if (should_mount) {
      SendMountContextLibrary();
    } else {
      page_state.context_library_is_active = false;
      SendInjectChromeInput(InjectedInputType::kContextLibrary,
                            /*is_active=*/false);
    }
  }
  UpdateContextLibraryState(context_library_tab_count);
  UpdateContextState();
  UpdateSuggestInputs();
  // Refresh tab picker visibility when session attachments change so
  // deselecting an attached ineligible tab hides the picker once no eligible
  // tabs remain.
  UpdateTabPickerVisibility();
  MaybeFinishPendingSubmit();
}

void ContextualTasksWebContentsUserData::UpdateContextLibraryState(
    int32_t tab_count) {
  auto& page_state = GetPrimaryPageSearchState();
  if (tab_count == page_state.last_sent_context_library_tab_count) {
    return;
  }
  page_state.last_sent_context_library_tab_count = tab_count;
  lens::ClientToSearchMessage message;
  message.mutable_on_context_library_state_changed()->set_tab_count(tab_count);
  PostSearchMessage(message);
}

bool ContextualTasksWebContentsUserData::CanShareTabsForCurrentPage() const {
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  if (!CanShareTabContext(profile)) {
    return false;
  }
  const auto* page_state = GetPrimaryPageSearchState();
  return !page_state || page_state->server_supports_tabs;
}

bool ContextualTasksWebContentsUserData::ShouldMountContextLibrary(
    int32_t tab_count) {
  if (!CanShareTabsForCurrentPage()) {
    return false;
  }
  return IsSmartTabSharingActive() || tab_count > 0;
}

void ContextualTasksWebContentsUserData::OnTabContextUploadStarted(
    const base::UnguessableToken& context_token) {
  pending_context_uploads_.insert(context_token);
  failed_context_uploads_.erase(context_token);
}

void ContextualTasksWebContentsUserData::OnTabContextRemoved(
    const base::UnguessableToken& context_token) {
  if (auto* session_handle = GetExistingContextualSessionHandle()) {
    session_handle->CancelPendingTabContextCapture(context_token);
  }
  pending_context_uploads_.erase(context_token);
  failed_context_uploads_.erase(context_token);
  MaybeFinishPendingSubmit();
}

void ContextualTasksWebContentsUserData::OnContextUploadStatusChanged(
    const base::UnguessableToken& context_token,
    lens::MimeType mime_type,
    contextual_search::ContextUploadStatus context_upload_status,
    const std::optional<contextual_search::ContextUploadErrorType>&
        error_type) {
  if (IsWebContentsBeingDestroyed()) {
    return;
  }
  if (contextual_search::IsTerminalContextStatus(context_upload_status)) {
    pending_context_uploads_.erase(context_token);
    if (context_upload_status ==
        contextual_search::ContextUploadStatus::kUploadSuccessful) {
      failed_context_uploads_.erase(context_token);
    } else {
      failed_context_uploads_.insert(context_token);
    }
  } else {
    pending_context_uploads_.insert(context_token);
    failed_context_uploads_.erase(context_token);
  }
#if !BUILDFLAG(IS_ANDROID)
  if (!visual_selection_invalidated_ &&
      visual_selection_overlay_token_.has_value() &&
      context_token == *visual_selection_overlay_token_) {
    if (auto* session_handle = GetExistingContextualSessionHandle()) {
      if (std::optional<contextual_search::FileInfo> updated = FindLensFileInfo(
              *session_handle, visual_selection_overlay_token_);
          updated.has_value()) {
        visual_selection_file_info_ = std::move(updated);
      }
    }
  }
#endif
  MaybeFinishPendingSubmit();
  UpdateContextState();
  UpdateSuggestInputs();
}

void ContextualTasksWebContentsUserData::OnTaskUpdated(
    const ContextualTask& task,
    ContextualTasksService::TriggerSource source) {
  if (IsWebContentsBeingDestroyed()) {
    return;
  }
  auto* page_state =
      PageSearchState::GetForPage(GetWebContents().GetPrimaryPage());
  if (!page_state || !page_state->synced_thread_title.has_value()) {
    return;
  }

  const std::optional<Thread> thread = task.GetThread();
  if (!thread || thread->type != ThreadType::kAiMode ||
      thread->server_id.empty()) {
    return;
  }

  // Match the cached title's tagged thread ID, or the active URL's `mtid` when
  // the cached title arrived untagged.
  if (page_state->synced_thread_id.has_value()) {
    if (*page_state->synced_thread_id != thread->server_id) {
      return;
    }
  } else {
    const std::optional<std::string> active_url_thread_id =
        GetAiModeThreadId(GetWebContents().GetLastCommittedURL());
    if (!active_url_thread_id.has_value() ||
        *active_url_thread_id != thread->server_id) {
      return;
    }
  }

  const std::string normalized_title =
      NormalizeSyncedThreadTitle(thread->title);
  if (normalized_title.empty() ||
      *page_state->synced_thread_title == normalized_title) {
    return;
  }

  page_state->synced_thread_title = normalized_title;
  page_state->synced_thread_id = thread->server_id;
  thread_title_callbacks_.Notify();
}

void ContextualTasksWebContentsUserData::OnTaskDisassociatedFromTab(
    const base::Uuid& task_id,
    SessionID tab_id) {
  if (IsWebContentsBeingDestroyed()) {
    return;
  }
  if (GetEffectiveTaskId() != task_id) {
    return;
  }
  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (!session_handle) {
    return;
  }
  base::UnguessableToken token = session_handle->GetTokenForTab(tab_id);
  if (token.is_empty()) {
    auto selected_tabs = GetSelectedTabs();
    if (auto it =
            std::ranges::find_if(selected_tabs,
                                 [&](const contextual_search::TabInfo& tab) {
                                   return tab.tab_id == tab_id;
                                 });
        it != selected_tabs.end()) {
      token = it->context_token;
    }
  }
  if (!token.is_empty()) {
    DeleteContext(token);
  }
}

void ContextualTasksWebContentsUserData::OnWillBeDestroyed() {
  contextual_tasks_service_observation_.Reset();
}

void ContextualTasksWebContentsUserData::RenderFrameHostChanged(
    content::RenderFrameHost* old_host,
    content::RenderFrameHost* new_host) {
  if (old_host && new_host && new_host->IsInPrimaryMainFrame()) {
    if (old_host != new_host) {
      submit_interaction_tracker_->ResetAudioCapture();
    }
    if (auto* old_state = PageSearchState::GetForPage(old_host->GetPage())) {
      old_state->RecordTeardownMetricsIfNeeded();
    }
  }
}

void ContextualTasksWebContentsUserData::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  if (render_frame_host && render_frame_host->IsInPrimaryMainFrame()) {
    if (auto* page_state =
            PageSearchState::GetForPage(render_frame_host->GetPage())) {
      page_state->RecordTeardownMetricsIfNeeded();
    }
  }
}

void ContextualTasksWebContentsUserData::WebContentsDestroyed() {
  // Invalidate WeakPtrs and abandon any pending submit before
  // `SupportsUserData::~SupportsUserData()` destroys sibling user data in
  // arbitrary order.
  weak_ptr_factory_.InvalidateWeakPtrs();
  pending_submit_.reset();
  query_contextualizer_.reset();
  if (auto* session_handle = GetExistingContextualSessionHandle()) {
    session_handle->CancelAllPendingTabContextCaptures();
  }
  ObserveContextController(nullptr);
  contextual_tasks_service_observation_.Reset();
  session_changed_subscription_ = {};
  tab_context_subscription_ = {};
  subscribed_session_handle_ = nullptr;
  input_state_subscription_ = {};
  subscribed_model_ = nullptr;
}

void ContextualTasksWebContentsUserData::HandleOnSubmitQueryRequest(
    std::string_view query_text) {
  if (IsWebContentsBeingDestroyed()) {
    return;
  }
  auto& page_state = GetPrimaryPageSearchState();
  page_state.is_zero_state = false;
  page_state.has_known_page_state = true;

  if (pending_submit_.has_value()) {
    return;
  }

  auto post_empty_response = [this]() {
    if (!GetPrimaryPageSearchState().is_handshake_complete) {
      return;
    }
    lens::ClientToSearchMessage response_message;
    response_message.mutable_on_submit_query_response();
    PostSearchMessage(response_message);
  };

  // Require an unconsumed recent user interaction or gesture-initiated
  // microphone capture on the primary page before attaching context.
  if (!submit_interaction_tracker_->ConsumeSubmitInteraction()) {
    post_empty_response();
    return;
  }

  const bool is_smart_tab_sharing_active = IsSmartTabSharingActive();
  LogThreadWithTabsSubmitted(is_smart_tab_sharing_active);
  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (is_smart_tab_sharing_active && !ShouldToggleOffAfterSubmit() &&
      session_handle && !session_handle->previous_turns().empty()) {
    LogOptOutMidThread(false);
  }
  if (!session_handle) {
    post_empty_response();
    return;
  }

  base::RecordAction(base::UserMetricsAction(
      "ContextualTasks.Composebox.UserAction.QuerySubmitted"));
  if (auto* browser = GetBrowserWindowInterface()) {
    auto* controller = ContextualTasksPanelController::From(browser);
    if (controller && controller->IsPanelOpenForContextualTask() &&
        controller->GetActiveWebContents() == &GetWebContents()) {
      controller->OnAiInteraction();
      controller->OnQuerySubmitted();
    }
  }

  // Read the Lens state now, since it may change while contextualizing.
  std::optional<base::UnguessableToken> overlay_token = GetLensOverlayToken();
  std::vector<lens::AddedContext> lens_added_contexts =
      GetLensAddedContexts(overlay_token, query_text);

  QueryContextualizer::ContextualizeParams params;
  // Without a task (e.g. untasked zero-state AI Mode), `query_contextualizer_`
  // skips `tabs_to_recontextualize` (`context` is null) and only uploads
  // `auto_suggested_chip_tabs`, smart-selected tabs, and extracted URLs.
  params.task_id = GetEffectiveTaskId();
  params.query_text = std::string(query_text);
  params.tabs_to_recontextualize =
      GetTabsToRecontextualize(*session_handle, overlay_token);
  params.auto_suggested_chip_tabs = GetPendingDelayedTabs(*session_handle);
  params.enable_smart_tab_selection =
      !overlay_token.has_value() && is_smart_tab_sharing_active;
  params.on_ineligible_callback = base::BindRepeating(
      &ContextualTasksWebContentsUserData::OnPageContextIneligible,
      weak_ptr_factory_.GetWeakPtr());
  pending_submit_.emplace(std::string(query_text),
                          std::move(lens_added_contexts), overlay_token);
  CloseLensAsync(
      lens::LensOverlayDismissalSource::kContextualTasksQuerySubmitted);
  // The contextualizer's session handle is ignored: it is null when there was
  // nothing to contextualize, so the callback gets the session handle itself.
  params.complete_callback = base::IgnoreArgs<
      base::WeakPtr<contextual_search::ContextualSearchSessionHandle>>(
      base::BindOnce(
          &ContextualTasksWebContentsUserData::OnSubmitQueryContextualized,
          weak_ptr_factory_.GetWeakPtr()));
  query_contextualizer_->Contextualize(std::move(params));
}

std::vector<int32_t>
ContextualTasksWebContentsUserData::GetTabsToRecontextualize(
    contextual_search::ContextualSearchSessionHandle& session_handle,
    const std::optional<base::UnguessableToken>& overlay_token) {
  // Recontextualize the active tab if it is tracked in the session (`attached`
  // or `restored` tabs, or active upload tokens), unless the query has a
  // visual selection or the tab was deselected. Reopened threads populate
  // `restored` in `HandleThreadContextLibraryUpdateFromAim()` before updating
  // `ContextualTasksService` (`AttachUrlToTask()` is unused), and
  // `QueryContextualizer` ignores `tabs_to_recontextualize` when `task_id` is
  // `std::nullopt`.
  auto* browser_window_interface = GetBrowserWindowInterface();
  auto* tab_list = browser_window_interface
                       ? TabListInterface::From(browser_window_interface)
                       : nullptr;
  tabs::TabInterface* active_tab =
      tab_list ? tab_list->GetActiveTab() : nullptr;
  if (!active_tab || overlay_token.has_value()) {
    return {};
  }
  SessionID active_tab_session_id =
      sessions::SessionTabHelper::IdForTab(active_tab->GetContents());
  const bool tracked_in_session =
      !session_handle.GetTokenForTab(active_tab_session_id).is_empty() ||
      session_handle.GetTabContextState().ContainsTab(active_tab_session_id);
  if (!tracked_in_session) {
    return {};
  }
  if (IsTabDeselectedForSubmission(
          session_handle, active_tab_session_id,
          active_tab->GetContents()->GetLastCommittedURL(),
          base::UTF16ToUTF8(active_tab->GetTitle()))) {
    return {};
  }
  return {active_tab->GetHandle().raw_value()};
}

std::vector<int32_t> ContextualTasksWebContentsUserData::GetPendingDelayedTabs(
    contextual_search::ContextualSearchSessionHandle& session_handle) {
  std::vector<int32_t> tabs;
  for (SessionID delayed_tab_id : session_handle.GetPendingDelayedTabIds()) {
    // Delayed tabs are mapped when added in `AddTabContext()`.
    if (std::optional<tabs::TabHandle> tab_handle =
            GetTabHandleForSessionTabId(delayed_tab_id)) {
      tabs.push_back(tab_handle->raw_value());
    }
  }

  // Also include any manually attached tabs whose initial upload failed (for
  // example, due to page context ineligibility on a CSE-protected tab) so
  // `QueryContextualizer` re-checks their eligibility on submit.
  for (const auto& attached_tab :
       session_handle.GetTabContextState().attached) {
    if (attached_tab.pending_delayed_upload ||
        !attached_tab.tab_id.has_value() ||
        !failed_context_uploads_.contains(attached_tab.context_token)) {
      continue;
    }
    if (std::optional<tabs::TabHandle> tab_handle =
            ResolveAndRecordTabHandleForSessionTabId(*attached_tab.tab_id);
        tab_handle.has_value() &&
        !std::ranges::contains(tabs, tab_handle->raw_value())) {
      tabs.push_back(tab_handle->raw_value());
    }
  }
  return tabs;
}

bool ContextualTasksWebContentsUserData::IsWebContentsBeingDestroyed() const {
  return !web_contents() || web_contents()->IsBeingDestroyed();
}

void ContextualTasksWebContentsUserData::OnSubmitQueryContextualized() {
  if (!pending_submit_.has_value()) {
    return;
  }
  pending_submit_->contextualized = true;
  MaybeFinishPendingSubmit();
}

void ContextualTasksWebContentsUserData::MaybeFinishPendingSubmit() {
  if (IsWebContentsBeingDestroyed()) {
    pending_submit_.reset();
    return;
  }
  if (!pending_submit_.has_value() || !pending_submit_->contextualized) {
    return;
  }
  if (std::ranges::any_of(
          GetSelectedTabs(), [&](const contextual_search::TabInfo& tab) {
            return pending_context_uploads_.contains(tab.context_token);
          })) {
    return;
  }
  PendingSubmit submit = *std::exchange(pending_submit_, std::nullopt);
  const size_t query_text_length = submit.query_text.size();

  const bool has_lens_added_context = !submit.lens_added_contexts.empty();
  lens::ClientToSearchMessage response_message;
  auto* on_submit_response =
      response_message.mutable_on_submit_query_response();
  for (auto& lens_added_context : submit.lens_added_contexts) {
    *on_submit_response->add_added_contexts() = std::move(lens_added_context);
  }
  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (session_handle) {
    if (auto* metrics_recorder = session_handle->GetMetricsRecorder()) {
      if (metrics_recorder->source() !=
          contextual_search::ContextualSearchSource::kContextualTasks) {
        metrics_recorder->UpdateContextualSearchSource(
            contextual_search::ContextualSearchSource::kContextualTasks);
      }
    }
    if (!submit.query_text.empty()) {
      ThreadTurn turn;
      turn.query = std::move(submit.query_text);
      session_handle->AddThreadTurn(turn);
    }
    if (ShouldToggleOffAfterSubmit() && IsSmartTabSharingActive()) {
      session_handle->set_smart_tab_sharing_active(false);
      if (base::WeakPtr<contextual_search::InputStateModel> model =
              GetOrCreateInputStateModel()) {
        model->SetSmartTabSharingActive(false);
      }
      NotifyExtensionFramesTabContextUpdated();
    }
    AppendTabContextsToOnSubmitQueryResponse(&response_message, session_handle,
                                             submit.overlay_token);
  }
  PostSearchMessage(response_message);

  if (session_handle) {
    std::vector<base::UnguessableToken> submitted_tokens;
    if (has_lens_added_context && submit.overlay_token.has_value() &&
        !std::ranges::contains(session_handle->GetSubmittedContextTokens(),
                               *submit.overlay_token)) {
      submitted_tokens.push_back(*submit.overlay_token);
    }
    session_handle->MarkQuerySubmitted(std::move(submitted_tokens),
                                       query_text_length);
  }

  // Submission moved the uploaded tabs into the session's persisted tabs, so
  // the context library chip state may have changed.
  UpdateContextLibraryInputState();

  DoSubmitQueryCleanup();
}

void ContextualTasksWebContentsUserData::OnPageContextIneligible() {
  if (IsWebContentsBeingDestroyed() || !pending_submit_.has_value() ||
      !GetIsProtectedPageErrorEnabled()) {
    return;
  }
  auto* browser = GetBrowserWindowInterface();
  auto* controller =
      browser ? ContextualTasksPanelController::From(browser) : nullptr;
  if (controller && controller->IsPanelOpenForContextualTask() &&
      controller->GetActiveWebContents() == &GetWebContents()) {
    base::UmaHistogramBoolean("ContextualTasks.PageContextIneligible.Panel",
                              true);
    RecordErrorPageShown(
        contextual_search::ContextualSearchSource::kContextualTasks);
    controller->SetErrorPageVisible(true);
    return;
  }
  if (!ContextualTasksPanelController::IsWebContentsInPanel(
          &GetWebContents()) &&
      tabs::TabInterface::MaybeGetFromContents(&GetWebContents()) != nullptr) {
    base::UmaHistogramBoolean("ContextualTasks.PageContextIneligible.Tab",
                              true);
  }
}

void ContextualTasksWebContentsUserData::OnPageChanged(bool is_zero_state) {
  if (is_zero_state) {
    zero_state_callbacks_.Notify();
  }
  const bool preserved_prestaged_context =
      std::exchange(preserve_prestaged_context_, false) && is_zero_state;
  if (!preserved_prestaged_context) {
    ClearInputPlateState();
  }
  auto& page_state = GetPrimaryPageSearchState();
  page_state.is_zero_state = is_zero_state;
  page_state.has_known_page_state = true;
  page_state.synced_thread_title.reset();
  page_state.synced_thread_id.reset();
  thread_title_callbacks_.Notify();
  if (preserved_prestaged_context) {
    // AIM resets its local tab count, context state, and suggest inputs on page
    // change, so clear the cached values to force
    // `UpdateContextLibraryState()`, `UpdateContextState()`, and
    // `UpdateSuggestInputs()` below to re-send them even though the attached
    // tabs did not change.
    page_state.last_sent_context_library_tab_count = 0;
    page_state.last_sent_context_state = ContextState::kNone;
    page_state.last_sent_context_state_serialized =
        SerializeDefaultContextState();
    page_state.last_sent_suggest_inputs_serialized.clear();
  }
  if (page_state.is_handshake_complete) {
    page_state.handshake_complete_time = base::TimeTicks::Now();
    page_state.has_recorded_first_thread_context_library_update = false;
  }
  UpdateImplicitTabContext();
  if (preserved_prestaged_context) {
    UpdateContextLibraryState(GetContextLibraryTabCount());
    UpdateContextState();
    UpdateSuggestInputs();
  }
}

void ContextualTasksWebContentsUserData::HandleUpdateThreadTitle(
    const lens::SearchToClientMessage::UpdateThreadTitle& message) {
  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      GetWebContents().GetBrowserContext());
  if (!ui_service ||
      !ui_service->IsAiUrl(GetWebContents().GetLastCommittedURL())) {
    return;
  }

  const std::string title = NormalizeSyncedThreadTitle(message.title());
  if (title.empty()) {
    return;
  }

  std::optional<std::string> thread_id;
  if (message.has_thread_id()) {
    std::string trimmed_id = base::UTF16ToUTF8(base::TrimWhitespace(
        base::UTF8ToUTF16(message.thread_id()), base::TRIM_ALL));
    if (!trimmed_id.empty()) {
      thread_id = std::move(trimmed_id);
    }
  }

  auto& page_state = GetPrimaryPageSearchState();
  const std::optional<std::string> active_url_thread_id =
      GetAiModeThreadId(GetWebContents().GetLastCommittedURL());

  if (thread_id.has_value()) {
    // Ignore updates for threads other than the active page's thread or while
    // on zero state.
    if (active_url_thread_id.has_value()) {
      if (*active_url_thread_id != *thread_id) {
        return;
      }
      if (auto* service = ContextualTasksServiceFactory::GetForProfile(
              Profile::FromBrowserContext(
                  GetWebContents().GetBrowserContext()))) {
        if (std::optional<ContextualTask> task =
                service->GetTaskFromServerId(ThreadType::kAiMode, *thread_id)) {
          const std::optional<Thread> existing_thread = task->GetThread();
          if (!existing_thread || existing_thread->title != title) {
            service->UpdateThreadForTask(
                task->GetTaskId(), ThreadType::kAiMode, *thread_id,
                /*conversation_turn_id=*/std::nullopt, title);
          }
        }
      }
    } else if (page_state.is_zero_state) {
      return;
    }
  }

  page_state.synced_thread_title = title;
  page_state.synced_thread_id =
      thread_id.has_value() ? thread_id : active_url_thread_id;
  page_state.is_zero_state = false;
  thread_title_callbacks_.Notify();
}

void ContextualTasksWebContentsUserData::HandleOpenLinkInSidePanelMode(
    std::string_view url) {
  GURL target_url(url);
  // Only accept valid URLs that are HTTP or HTTPS.
  if (!target_url.is_valid() || !target_url.SchemeIsHTTPOrHTTPS()) {
    return;
  }

  content::WebContents* web_contents = &GetWebContents();
  // Require and consume transient user activation so a compromised side panel
  // renderer cannot programmatically trigger or replay tab focus / text
  // fragment lookups on the active tab.
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  if (!main_frame || !main_frame->HasTransientUserActivation() ||
      !ConsumeUserActivation(main_frame)) {
    return;
  }

  auto* ui_service =
      contextual_tasks::ContextualTasksUiServiceFactory::GetForBrowserContext(
          web_contents->GetBrowserContext());
  if (!ui_service) {
    return;
  }

  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  BrowserWindowInterface* browser = GetBrowserWindowInterface();

  base::Uuid task_id = GetEffectiveTaskId().value_or(base::Uuid());

  ui_service->OnThreadLinkClicked(
      target_url, task_id, tab ? tab->GetWeakPtr() : nullptr,
      browser ? browser->GetWeakPtr() : nullptr,
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
}

void ContextualTasksWebContentsUserData::
    HandleThreadContextLibraryUpdateFromAim(
        const lens::SearchToClientMessage::UpdateThreadContextLibrary&
            message) {
  auto* ui_service = ContextualTasksUiServiceFactory::GetForBrowserContext(
      GetWebContents().GetBrowserContext());
  content::RenderFrameHost* main_frame = GetWebContents().GetPrimaryMainFrame();
  if (!ui_service || !main_frame) {
    return;
  }
  const GURL& url = main_frame->GetLastCommittedURL();
  if (!url.SchemeIs(url::kHttpsScheme) || main_frame->IsErrorDocument() ||
      !main_frame->GetLastCommittedOrigin().IsSameOriginWith(url) ||
      !ui_service->IsAiUrl(url)) {
    return;
  }

  auto& page_state = GetPrimaryPageSearchState();
  if (!page_state.has_recorded_first_thread_context_library_update &&
      page_state.handshake_complete_time.has_value()) {
    page_state.has_recorded_first_thread_context_library_update = true;
    base::UmaHistogramMediumTimes(
        "ContextualTasks.ThreadContextLibrary.TimeFromHandshakeToFirstUpdate",
        base::TimeTicks::Now() - *page_state.handshake_complete_time);
  }

  if (!base::FeatureList::IsEnabled(
          contextual_tasks::kContextualTasksContextLibrary) ||
      !CanShareTabsForCurrentPage()) {
    base::UmaHistogramEnumeration(
        "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
        ThreadContextLibraryUpdateOutcome::kFeatureDisabled);
    return;
  }
  contextual_search::ContextualSearchSessionHandle* session_handle =
      GetOrCreateContextualSessionHandle();
  if (!session_handle) {
    base::UmaHistogramEnumeration(
        "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
        ThreadContextLibraryUpdateOutcome::kNoSessionHandle);
    return;
  }

  std::vector<contextual_search::FileInfo> submitted_context =
      session_handle->GetSubmittedContextFileInfos();

  std::vector<contextual_tasks::UrlResource> committed_context =
      contextual_tasks::ConvertAiModeContextToUrlResources(message,
                                                           submitted_context);
  if (committed_context.empty()) {
    base::UmaHistogramEnumeration(
        "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
        ThreadContextLibraryUpdateOutcome::kEmptyConvertedContext);
    GetPrimaryPageSearchState().committed_url_resources.clear();
    UpdateImplicitTabContext();
    return;
  }

  // Save the thread's tabs in the session handle's central restored tabs
  // tracker. Restored tabs are only kept while their tab is open, so resolve
  // each one to an open tab in this window and drop the ones that were closed.
  const std::vector<OpenTabInfo> open_tabs =
      GetOpenTabs(GetBrowserWindowInterface());
  const auto find_open_tab =
      [&open_tabs](SessionID session_id) -> const OpenTabInfo* {
    auto it =
        std::ranges::find_if(open_tabs, [session_id](const OpenTabInfo& tab) {
          return tab.session_id == session_id;
        });
    return it != open_tabs.end() ? &*it : nullptr;
  };
  size_t tab_context_count = 0;
  std::vector<contextual_search::TabInfo> restored_tabs;
  std::vector<contextual_tasks::UrlResource> active_committed_resources;
  for (const auto& resource : committed_context) {
    if (!IsCommittedResourceActive(resource, *session_handle)) {
      continue;
    }
    const std::string title = resource.title.value_or("");
    active_committed_resources.push_back(resource);
    if (!resource.has_chrome_tab_data) {
      continue;
    }
    ++tab_context_count;
    std::optional<SessionID> tab_id;
    // The tab matched to this session's submitted context.
    if (resource.tab_id.has_value() && find_open_tab(*resource.tab_id)) {
      tab_id = resource.tab_id;
    }
    // Any open tab showing the same page. This covers reopened threads and
    // later updates, which cannot match submitted context since its tokens are
    // cleared below.
    if (!tab_id.has_value()) {
      auto open_tab =
          std::ranges::find_if(open_tabs, [&](const OpenTabInfo& tab) {
            return session_handle->AreUrlsEquivalent(resource.url, title,
                                                     tab.url, tab.title);
          });
      if (open_tab != open_tabs.end()) {
        tab_id = open_tab->session_id;
      }
    }
    // The tab was closed, so it is no longer part of the context library.
    if (!tab_id.has_value()) {
      continue;
    }
    // Deselections are only tracked locally until sent to the server on the
    // next query submission, so deselected tabs are skipped if in AIM thread
    // updates.
    if (const OpenTabInfo* open_tab = find_open_tab(*tab_id);
        open_tab && session_handle->IsTabDeselected(*tab_id, open_tab->url,
                                                    open_tab->title)) {
      continue;
    }
    // Record the resolved open tab's `SessionID` on the server `UrlResource` as
    // well: on reopened threads `submitted_context` is empty, so
    // `ConvertAiModeContextToUrlResources()` leaves `tab_id` unset, which would
    // otherwise prevent `QueryContextualizer::GetMatchingAttachment()` from
    // matching the restored active tab on subsequent submissions.
    if (!active_committed_resources.back().tab_id.has_value()) {
      active_committed_resources.back().tab_id = *tab_id;
    }
    contextual_search::TabInfo tab;
    tab.tab_id = *tab_id;
    tab.url = resource.url;
    tab.title = title;
    tab.submitted = true;

    restored_tabs.push_back(std::move(tab));
  }
  const size_t committed_context_count = committed_context.size();
  const size_t restored_tab_count = restored_tabs.size();
  GetPrimaryPageSearchState().committed_url_resources =
      active_committed_resources;
  session_handle->SetRestoredTabs(std::move(restored_tabs));

  // The submitted contexts are now part of the task's server-provided
  // context (and the restored tabs above), so the session handle no longer
  // needs to track their tokens.
  session_handle->ClearSubmittedContextTokens();

  // Save the server-reported URL resources only if task ID exists to trigger
  // recomputation of tab strip underlines. Task ID might not exist since this
  // postMessage (that triggered this function) can arrive before `mtid` is in
  // the URL and a task is created. However, restored tabs etc. should be set
  // when this postMessage is sent, even if task ID does not exist.
  const std::optional<base::Uuid> task_id = GetEffectiveTaskId();
  if (task_id.has_value()) {
    if (auto* service =
            contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
                Profile::FromBrowserContext(
                    GetWebContents().GetBrowserContext()))) {
      service->SetUrlResourcesFromServer(*task_id,
                                         std::move(active_committed_resources));
    }
  }

  base::UmaHistogramEnumeration(
      "ContextualTasks.ThreadContextLibrary.UpdateOutcome",
      task_id.has_value()
          ? ThreadContextLibraryUpdateOutcome::kSuccessWithTaskId
          : ThreadContextLibraryUpdateOutcome::kSuccessWithoutTaskId);
  base::UmaHistogramCounts100(
      "ContextualTasks.ThreadContextLibrary.CommittedContextCount",
      committed_context_count);
  base::UmaHistogramCounts100(
      "ContextualTasks.ThreadContextLibrary.CommittedTabContextCount",
      tab_context_count);
  base::UmaHistogramCounts100(
      "ContextualTasks.ThreadContextLibrary.RestoredTabCount",
      restored_tab_count);

  // The restored tabs may be the only tabs in the session (e.g. when reopening
  // a previous thread), so mount the context library if it is not mounted.
  UpdateImplicitTabContext();
  UpdateContextLibraryInputState();
}

bool ContextualTasksWebContentsUserData::IsSmartTabSharingEnabled() {
  Profile* profile =
      Profile::FromBrowserContext(GetWebContents().GetBrowserContext());
  return ContextualTasksContextService::GetIsSmartTabSharingEnabled(profile) &&
         kContextualTasksContextSmartTabSharingRearchitecture.Get() &&
         CanShareTabContext(profile);
}

bool ContextualTasksWebContentsUserData::IsSmartTabSharingActive() {
  if (!IsSmartTabSharingEnabled() || !CanShareTabsForCurrentPage()) {
    return false;
  }
  if (subscribed_model_) {
    const auto& state = subscribed_model_->GetInputState();
    if (std::ranges::contains(state.disabled_input_types,
                              omnibox::InputType::INPUT_TYPE_BROWSER_TAB)) {
      return false;
    }
  }
  contextual_search::ContextualSearchSessionHandle* session_handle =
      GetOrCreateContextualSessionHandle();
  if (session_handle &&
      session_handle->smart_tab_sharing_active().has_value()) {
    return *session_handle->smart_tab_sharing_active();
  }
  Profile* profile =
      Profile::FromBrowserContext(GetWebContents().GetBrowserContext());
  if (profile &&
      base::FeatureList::IsEnabled(
          kContextualTasksContextSmartTabSharingDefaultOnAvailability)) {
    return profile->GetPrefs()->GetBoolean(
        kContextualTasksShareOpenTabsEveryThread);
  }
  return false;
}

void ContextualTasksWebContentsUserData::SetSmartTabSharingActive(bool active) {
  // Ignore the toggle if Smart Tab Sharing is disabled or already in the
  // requested state for this thread.
  if (!IsSmartTabSharingEnabled()) {
    return;
  }
  contextual_search::ContextualSearchSessionHandle* session_handle =
      GetOrCreateContextualSessionHandle();
  if (!session_handle) {
    return;
  }
  if (session_handle->smart_tab_sharing_active().has_value() &&
      *session_handle->smart_tab_sharing_active() == active) {
    return;
  }

  // Record Smart Tab Sharing toggle and mid-thread opt-out metrics.
  LogMenuOptionClicked(active ? SmartTabSharingToggleState::kToggledOn
                              : SmartTabSharingToggleState::kToggledOff);
  if (!active && IsSmartTabSharingActive() && !ShouldToggleOffAfterSubmit() &&
      !session_handle->previous_turns().empty()) {
    LogOptOutMidThread(true);
  }

  // Clear local tab strip underlines and any previously selected manual or
  // restored tabs so they do not conflict with Smart Tab Sharing state.
  // `OnSmartTabSharingToggled()` runs before `ClearFiles()` so it can inspect
  // `uploaded_context_tokens_` and record `sts_toggled_removed_contexts_`.
  const std::vector<contextual_search::TabInfo> previous_selected_tabs =
      GetSelectedTabs();
#if !BUILDFLAG(IS_ANDROID)
  auto* browser_window_interface = GetBrowserWindowInterface();
  for (const auto& attached_tab :
       session_handle->GetTabContextState().attached) {
    RemoveAttachedTabUnderline(attached_tab.tab_id, *this,
                               browser_window_interface);
  }
#endif
  {
    // Defer intermediate tab context updates until `ClearFiles()` flushes
    // the final cleared state.
    base::AutoReset<bool> defer_updates(&defer_tab_context_updates_, true);
    session_handle->OnSmartTabSharingToggled(active);
    if (active) {
      Profile* profile =
          Profile::FromBrowserContext(GetWebContents().GetBrowserContext());
      if (auto* context_service =
              ContextualTasksContextServiceFactory::GetForProfile(profile)) {
        context_service->EnsureObservingPageEmbeddingsService();
      }
    }
    for (const auto& selected_tab : previous_selected_tabs) {
      if (implicit_tab_ && selected_tab.context_token == implicit_tab_->token &&
          selected_tab.url.is_valid()) {
        dismissed_implicit_urls_.insert(selected_tab.url);
      }
      if (!selected_tab.pending_delayed_upload) {
        session_handle->RemoveUploadedContextToken(selected_tab.context_token);
      }
    }
    session_handle->SetRestoredTabs({});
  }
  ClearFiles(/*should_block_auto_suggested_tabs=*/true);

  // Clear server-reported URL resources on the task so tab strip underlines
  // from prior turns are removed when toggling Smart Tab Sharing.
  if (std::optional<base::Uuid> task_id = GetEffectiveTaskId()) {
    Profile* profile =
        Profile::FromBrowserContext(GetWebContents().GetBrowserContext());
    if (auto* service = ContextualTasksServiceFactory::GetForProfile(profile)) {
      service->SetUrlResourcesFromServer(*task_id, {});
    }
  }

  // Sync the `InputStateModel`, context library mount state, active task
  // underlines, and bound extension frames with the new Smart Tab Sharing
  // state.
  if (base::WeakPtr<contextual_search::InputStateModel> model =
          GetOrCreateInputStateModel()) {
    model->SetSmartTabSharingActive(active);
    model->OnContextChanged();
  }
  // When Smart Tab Sharing is toggled off in zero state, re-evaluate whether
  // the zero-state active-tab auto-suggestion should be restored.
  UpdateImplicitTabContext();
  UpdateContextLibraryInputState();
  RefreshActiveTaskContext();
  NotifyExtensionFramesTabContextUpdated();
}

bool ContextualTasksWebContentsUserData::ResetSmartTabSharing() {
  bool was_active = IsSmartTabSharingActive();
  bool had_override = false;
  if (contextual_search::ContextualSearchSessionHandle* session_handle =
          GetOrCreateContextualSessionHandle()) {
    had_override = session_handle->smart_tab_sharing_active().has_value();
    session_handle->set_smart_tab_sharing_active(std::nullopt);
    session_handle->set_smart_tab_sharing_toggled_since_last_turn(false);
    session_handle->set_sts_toggled_removed_contexts({});
  }
  const bool default_active = IsSmartTabSharingActive();
  if (base::WeakPtr<contextual_search::InputStateModel> model =
          GetOrCreateInputStateModel()) {
    model->SetSmartTabSharingActive(default_active);
    model->OnContextChanged();
  }
  UpdateContextLibraryInputState();
  if (was_active != default_active || had_override) {
    NotifyExtensionFramesTabContextUpdated();
  }
  return default_active;
}

void ContextualTasksWebContentsUserData::OnLensThumbnailCreated(
    const std::string& thumbnail_uri) {
  auto model = GetOrCreateInputStateModel();
  if (!model) {
    return;
  }
  model->SetLensCrop(thumbnail_uri);
}

bool ContextualTasksWebContentsUserData::IsActiveSidePanelWebContents() {
  BrowserWindowInterface* browser_window = GetBrowserWindowInterface();
  auto* panel_controller =
      browser_window ? ContextualTasksPanelController::From(browser_window)
                     : nullptr;
  // Only the contextual task `WebContents` shown in an open side panel is
  // considered active (not one outside the panel, in a closed panel, or cached
  // for another task after a thread switch).
  return panel_controller && panel_controller->IsPanelOpenForContextualTask() &&
         ContextualTasksPanelController::IsWebContentsInPanel(
             &GetWebContents()) &&
         panel_controller->GetActiveWebContents() == &GetWebContents();
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualTasksWebContentsUserData::OnLensThumbnailCreatedForController(
    base::WeakPtr<LensSearchController> source_controller,
    const std::string& thumbnail_uri) {
  if (!source_controller || source_controller->IsClosing() ||
      source_controller->invocation_source() !=
          lens::LensOverlayInvocationSource::kContextualTasksComposebox ||
      source_controller.get() != GetLensSearchController() ||
      !IsActiveSidePanelWebContents()) {
    return;
  }
  OnLensThumbnailCreated(thumbnail_uri);
}
#endif

void ContextualTasksWebContentsUserData::RemoveLensCrop() {
  auto model = GetOrCreateInputStateModel();
  if (!model || !model->lens_crop().has_value()) {
    return;
  }

  base::RecordAction(
      base::UserMetricsAction("ContextualTasks.LensRegionChip.Dismissed"));
  base::UmaHistogramBoolean("ContextualTasks.LensRegionChip.Dismissed", true);

#if !BUILDFLAG(IS_ANDROID)
  ClearVisualSelectionState();
  if (auto* controller = GetLensSearchController()) {
    if (auto* overlay = controller->lens_overlay_controller()) {
      overlay->ClearRegionSelection();
    }
    controller->CloseLensAsync(
        lens::LensOverlayDismissalSource::kContextualTasksLensChipRemoved);
  }
#endif

  model->RemoveLensCrop();
}

void ContextualTasksWebContentsUserData::OnInputStateChanged(
    const omnibox::InputState& state) {
  if (!subscribed_model_ || IsWebContentsBeingDestroyed()) {
    return;
  }

  const auto& crop = subscribed_model_->lens_crop();
  bool has_crop = crop.has_value();

#if !BUILDFLAG(IS_ANDROID)
  if (has_crop) {
    if (subscribed_model_->lens_crop_sequence() != cached_lens_crop_sequence_) {
      cached_lens_crop_sequence_ = subscribed_model_->lens_crop_sequence();
      CacheVisualSelectionState();
    }
  } else {
    cached_lens_crop_sequence_ = subscribed_model_->lens_crop_sequence();
    ClearVisualSelectionState();
  }
#endif

  auto& page_state = GetPrimaryPageSearchState();
  if (has_crop && crop->data_uri != page_state.last_lens_crop_data_uri) {
    page_state.last_lens_crop_data_uri = crop->data_uri;
    for (const auto& frame : extension_frames_) {
      if (frame.is_page_bound && frame.on_lens_crop_updated_cb) {
        frame.on_lens_crop_updated_cb.Run(GURL(crop->data_uri));
      }
    }
  } else if (!has_crop) {
    page_state.last_lens_crop_data_uri.clear();
  }

  if (page_state.is_lens_crop_mounted != has_crop) {
    page_state.is_lens_crop_mounted = has_crop;
    SendInjectChromeInput(InjectedInputType::kLensChip,
                          /*is_active=*/has_crop);
    UpdateContextState();
  }

  if (IsSmartTabSharingEnabled()) {
    UpdateContextLibraryInputState();
    NotifyExtensionFramesTabContextUpdated();
  }
}

void ContextualTasksWebContentsUserData::OnSessionChanged(
    contextual_search::ContextualSearchSessionHandle* session_handle) {
  if (IsWebContentsBeingDestroyed()) {
    MaybeRefreshTabContextSubscription(nullptr);
    return;
  }
  if (MaybeRefreshTabContextSubscription(session_handle)) {
    UpdateContextLibraryInputState();
  }
}

bool ContextualTasksWebContentsUserData::MaybeRefreshTabContextSubscription(
    contextual_search::ContextualSearchSessionHandle* session_handle) {
  ObserveContextController(session_handle ? session_handle->GetController()
                                          : nullptr);
  if (subscribed_session_handle_.get() == session_handle &&
      !subscribed_session_handle_.WasInvalidated()) {
    return false;
  }
  if (!session_handle) {
    subscribed_session_handle_ = nullptr;
    tab_context_subscription_ = {};
    return true;
  }
  subscribed_session_handle_ = session_handle->AsWeakPtr();
  // Safe to use base::Unretained(this) because `tab_context_subscription_` is
  // owned by `this` and unsubscribes on destruction.
  tab_context_subscription_ =
      session_handle->SubscribeTabContext(base::BindRepeating(
          &ContextualTasksWebContentsUserData::OnTabContextUpdated,
          base::Unretained(this)));
  return true;
}

void ContextualTasksWebContentsUserData::OnTabContextUpdated(
    const contextual_search::TabContextState& /*state*/) {
  // Defer intermediate updates while adding an implicit tab (before
  // `implicit_tab_` records its token) or performing multi-step session clears
  // ahead of `ClearFiles()`.
  if (defer_tab_context_updates_ || IsWebContentsBeingDestroyed()) {
    return;
  }
  UpdateContextLibraryInputState();
}

void ContextualTasksWebContentsUserData::ObserveContextController(
    contextual_search::ContextualSearchContextController* controller) {
  if (observed_controller_.get() == controller) {
    return;
  }
  if (observed_controller_) {
    observed_controller_->RemoveObserver(this);
    observed_controller_ = nullptr;
  }
  if (controller) {
    if (auto weak_controller = controller->AsWeakPtr()) {
      controller->AddObserver(this);
      observed_controller_ = std::move(weak_controller);
    }
  }
}

ContextualTasksWebContentsUserData::ContextState
ContextualTasksWebContentsUserData::ComputeContextState() {
  bool any_uploading = false;
  bool any_ready = GetPrimaryPageSearchState().is_lens_crop_mounted;
  if (CanShareTabsForCurrentPage()) {
    for (const auto& tab : GetSelectedTabs()) {
      if (pending_context_uploads_.contains(tab.context_token)) {
        any_uploading = true;
      } else if (!failed_context_uploads_.contains(tab.context_token)) {
        any_ready = true;
      }
    }
  }
  if (any_uploading) {
    return ContextState::kUploading;
  }
  if (any_ready) {
    return ContextState::kReady;
  }
  return ContextState::kNone;
}

void ContextualTasksWebContentsUserData::UpdateContextState() {
  ContextState current_state = ComputeContextState();
  auto& page_state = GetPrimaryPageSearchState();

  lens::ClientToSearchMessage message;
  auto* state_changed = message.mutable_on_context_state_changed();
  switch (current_state) {
    case ContextState::kNone:
      state_changed->set_context_state(
          lens::ClientToSearchMessage::OnContextStateChanged::
              CONTEXT_STATE_NONE);
      break;
    case ContextState::kUploading:
      state_changed->set_context_state(
          lens::ClientToSearchMessage::OnContextStateChanged::
              CONTEXT_STATE_UPLOADING);
      break;
    case ContextState::kReady:
      state_changed->set_context_state(
          lens::ClientToSearchMessage::OnContextStateChanged::
              CONTEXT_STATE_READY);
      break;
  }
  // Treat a Lens region as explicitly added context.
  bool has_explicit_context = page_state.is_lens_crop_mounted;
  if (page_state.is_lens_crop_mounted) {
    state_changed->add_input_types(omnibox::INPUT_TYPE_LENS_IMAGE);
  }
  if (CanShareTabsForCurrentPage()) {
    for (const auto& tab : GetSelectedTabs()) {
      if (failed_context_uploads_.contains(tab.context_token)) {
        continue;
      }
      state_changed->add_input_types(omnibox::INPUT_TYPE_BROWSER_TAB);
      if (!(implicit_tab_ && tab.context_token == implicit_tab_->token)) {
        has_explicit_context = true;
      }
    }
  }
  state_changed->set_has_explicit_context(has_explicit_context);

  std::string serialized;
  state_changed->SerializeToString(&serialized);
  if (serialized == page_state.last_sent_context_state_serialized) {
    return;
  }
  page_state.last_sent_context_state = current_state;
  page_state.last_sent_context_state_serialized = std::move(serialized);
  PostSearchMessage(message);
}

std::vector<lens::AddedContext>
ContextualTasksWebContentsUserData::ComputeSuggestInputContexts() {
  if (!subscribed_session_handle_ || !CanShareTabsForCurrentPage()) {
    return {};
  }

  const auto selected_tabs = GetSelectedTabs();
  if (selected_tabs.empty()) {
    return {};
  }

  const std::optional<base::UnguessableToken> overlay_token =
      GetLensOverlayToken();
  std::vector<lens::AddedContext> contexts;
  for (const auto& file_info :
       subscribed_session_handle_->GetUploadedContextFileInfos()) {
    if (!file_info.request_id.has_value()) {
      continue;
    }
    if (overlay_token.has_value() && file_info.file_token == *overlay_token) {
      continue;
    }
    if (file_info.is_implicit_upload ||
        (file_info.input_data && file_info.input_data->is_implicit_upload)) {
      continue;
    }
    if (pending_context_uploads_.contains(file_info.file_token) ||
        failed_context_uploads_.contains(file_info.file_token)) {
      continue;
    }
    if (std::ranges::none_of(
            selected_tabs, [&](const contextual_search::TabInfo& selected_tab) {
              return !selected_tab.pending_delayed_upload &&
                     selected_tab.context_token == file_info.file_token;
            })) {
      continue;
    }

    lens::AddedContext added;
    added.set_search_session_id(
        subscribed_session_handle_->search_session_id());
    *added.mutable_request_id() = *file_info.request_id;
    if (file_info.input_data && file_info.input_data->upload_type.has_value()) {
      added.set_contextual_input_upload_type(
          *file_info.input_data->upload_type);
    } else {
      added.set_contextual_input_upload_type(
          lens::LensOverlayContextualInputUploadType::
              CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);
    }
    contexts.push_back(std::move(added));
  }
  return contexts;
}

void ContextualTasksWebContentsUserData::UpdateSuggestInputs() {
  if (!IsContextualTasksTabBasedSuggestionsEnabled()) {
    return;
  }

  lens::ClientToSearchMessage message;
  auto* suggest_inputs = message.mutable_on_suggest_inputs_changed();
  for (auto& context : ComputeSuggestInputContexts()) {
    *suggest_inputs->add_added_contexts() = std::move(context);
  }

  std::string serialized;
  suggest_inputs->SerializeToString(&serialized);
  auto& page_state = GetPrimaryPageSearchState();
  if (serialized == page_state.last_sent_suggest_inputs_serialized) {
    return;
  }
  page_state.last_sent_suggest_inputs_serialized = std::move(serialized);
  PostSearchMessage(message);
}

contextual_search::ContextualSearchSessionHandle*
ContextualTasksWebContentsUserData::GetExistingContextualSessionHandle() {
  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(&GetWebContents());
  if (!helper) {
    return nullptr;
  }
  return task_id_.has_value() ? helper->GetSessionForTask(*task_id_)
                              : helper->session_handle();
}

contextual_search::ContextualSearchSessionHandle*
ContextualTasksWebContentsUserData::GetOrCreateContextualSessionHandle() {
  if (IsWebContentsBeingDestroyed()) {
    return nullptr;
  }
  content::WebContents* web_contents = &GetWebContents();
  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents);

  contextual_search::ContextualSearchSessionHandle* existing_session =
      task_id_.has_value() ? helper->GetSessionForTask(task_id_.value())
                           : helper->session_handle();
  if (existing_session) {
    ObserveContextController(existing_session->GetController());
    return existing_session;
  }

  if (!task_id_) {
    auto* browser_context = web_contents->GetBrowserContext();
    Profile* profile = Profile::FromBrowserContext(browser_context);
    auto* contextual_search_service =
        ContextualSearchServiceFactory::GetForProfile(profile);
    if (contextual_search_service) {
      auto session_handle = contextual_search_service->CreateSession(
          contextual_tasks::CreateQueryControllerConfigParams(),
          contextual_search::ContextualSearchSource::kContextualTasks,
          lens::LensOverlayInvocationSource::kContextualTasksComposebox);
      session_handle->CheckSearchContentSharingSettings(profile->GetPrefs());
      helper->SetTaskSession(std::nullopt, std::move(session_handle),
                             /*input_state_model=*/nullptr);
      auto* created_session = helper->session_handle();
      if (created_session) {
        ObserveContextController(created_session->GetController());
      }
      return created_session;
    }
  }

  return existing_session;
}

const contextual_search::ContextualSearchSessionHandle*
ContextualTasksWebContentsUserData::GetExistingContextualSessionHandle() const {
  const auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(&GetWebContents());
  if (!helper) {
    return nullptr;
  }
  if (task_id_.has_value()) {
    return (helper->session_handle() && helper->task_id() == task_id_)
               ? helper->session_handle()
               : nullptr;
  }
  return helper->session_handle();
}

std::optional<base::UnguessableToken>
ContextualTasksWebContentsUserData::GetLensOverlayToken() {
#if !BUILDFLAG(IS_ANDROID)
  SyncVisualSelectionCacheWithModel();
  const auto model = subscribed_model_ ? subscribed_model_ : last_active_model_;
  if (model && model->lens_crop().has_value()) {
    if (IsVisualSelectionInvalidated()) {
      return std::nullopt;
    }
    if (visual_selection_overlay_token_.has_value()) {
      return visual_selection_overlay_token_;
    }
  }

  auto* controller = GetLensSearchController();
  if (controller && !controller->IsClosing()) {
    auto* overlay = controller->lens_overlay_controller();
    if (!overlay || !overlay->HasRegionSelection()) {
      return std::nullopt;
    }
    if (auto* router = controller->query_router()) {
      return router->overlay_tab_context_file_token();
    }
  }
#endif
  return std::nullopt;
}

#if !BUILDFLAG(IS_ANDROID)
tabs::TabInterface* ContextualTasksWebContentsUserData::GetActiveBrowserTab() {
  return ResolveActiveBrowserTab(GetBrowserWindowInterface());
}

LensSearchController*
ContextualTasksWebContentsUserData::GetLensSearchController() const {
  tabs::TabInterface* active_tab =
      ResolveActiveBrowserTab(GetBrowserWindowInterface());
  return LensSearchController::From(active_tab);
}
#endif

void ContextualTasksWebContentsUserData::DoSubmitQueryCleanup() {
  auto& page_state = GetPrimaryPageSearchState();
  page_state.is_zero_state = false;
  page_state.has_known_page_state = true;
  page_state.has_aim_unsubmitted_input = false;
  has_unsubmitted_query_ = false;
  implicit_tab_.reset();
  if (auto* session_handle = GetExistingContextualSessionHandle()) {
    session_handle->CancelAllPendingTabContextCaptures();
  }
  pending_context_uploads_.clear();
  failed_context_uploads_.clear();
#if !BUILDFLAG(IS_ANDROID)
  ClearVisualSelectionState();
#endif
  if (auto model = GetOrCreateInputStateModel()) {
    model->RemoveLensCrop();
  }

  RefreshActiveTaskContext();

  UpdateContextState();
  UpdateSuggestInputs();
}

void ContextualTasksWebContentsUserData::CloseLensAsync(
    lens::LensOverlayDismissalSource dismissal_source) {
#if !BUILDFLAG(IS_ANDROID)
  if (auto* controller = GetLensSearchController()) {
    controller->CloseLensAsync(dismissal_source);
  }
#endif
}

std::optional<base::UnguessableToken>
ContextualTasksWebContentsUserData::pending_submit_overlay_token() const {
  return pending_submit_ ? pending_submit_->overlay_token : std::nullopt;
}

bool ContextualTasksWebContentsUserData::HasUnsubmittedQuery() const {
  if (has_unsubmitted_query_) {
    return true;
  }
  const auto* page_state = GetPrimaryPageSearchState();
  if (page_state && (page_state->has_aim_unsubmitted_input ||
                     page_state->is_lens_crop_mounted)) {
    return true;
  }
  if (!subscribed_session_handle_ || !CanShareTabsForCurrentPage()) {
    return false;
  }
  // A manually added tab counts as unsubmitted input; the auto-suggested
  // (implicit) tab and tabs whose upload failed do not.
  return std::ranges::any_of(
      GetSelectedTabsSnapshot(), [&](const contextual_search::TabInfo& tab) {
        return !(implicit_tab_ && tab.context_token == implicit_tab_->token) &&
               !failed_context_uploads_.contains(tab.context_token);
      });
}

std::vector<contextual_search::TabInfo>
ContextualTasksWebContentsUserData::GetSelectedTabs() {
  if (!subscribed_session_handle_) {
    return {};
  }
  return GetSelectedTabsSnapshot();
}

std::vector<contextual_search::TabInfo>
ContextualTasksWebContentsUserData::GetSelectedTabsSnapshot() const {
  const auto* session_handle = subscribed_session_handle_
                                   ? subscribed_session_handle_.get()
                                   : GetExistingContextualSessionHandle();
  if (!session_handle) {
    return {};
  }
  const auto& attached_tabs = session_handle->GetTabContextState().attached;
  const std::vector<base::UnguessableToken> uploaded_tokens =
      session_handle->GetUploadedContextTokens();
  const std::vector<contextual_search::FileInfo> uploaded_file_infos =
      session_handle->GetUploadedContextFileInfos();
  auto is_implicit_token = [&](const base::UnguessableToken& token) {
    return std::ranges::any_of(
        uploaded_file_infos, [&](const contextual_search::FileInfo& info) {
          return info.file_token == token &&
                 (info.is_implicit_upload ||
                  (info.input_data && info.input_data->is_implicit_upload));
        });
  };
  std::vector<contextual_search::TabInfo> selected_tabs;
  std::ranges::copy_if(
      attached_tabs, std::back_inserter(selected_tabs),
      [&](const contextual_search::TabInfo& tab) {
        return tab.pending_delayed_upload ||
               (std::ranges::contains(uploaded_tokens, tab.context_token) &&
                !is_implicit_token(tab.context_token));
      });
  return selected_tabs;
}

std::vector<ContextualTasksWebContentsUserData::ContextLibraryTab>
ContextualTasksWebContentsUserData::GetContextLibraryTabs(
    const contextual_search::TabContextState& state,
    base::span<const base::UnguessableToken> uploaded_tokens) {
  std::vector<ContextLibraryTab> tabs;
  ForEachContextLibraryTab(state, [&](const contextual_search::TabInfo& tab,
                                      std::optional<tabs::TabHandle> tab_handle,
                                      bool is_restored) {
    const bool is_submitted =
        is_restored ||
        (!tab.pending_delayed_upload &&
         !std::ranges::contains(uploaded_tokens, tab.context_token));
    tabs.push_back({.tab_handle = tab_handle,
                    .session_tab_id = *tab.tab_id,
                    .title = tab.title,
                    .url = tab.url,
                    .is_submitted = is_submitted});
  });
  return tabs;
}

int32_t ContextualTasksWebContentsUserData::GetContextLibraryTabCount() {
  if (!subscribed_session_handle_) {
    return 0;
  }
  size_t count = 0;
  ForEachContextLibraryTab(
      subscribed_session_handle_->GetTabContextState(),
      [&](const contextual_search::TabInfo&, std::optional<tabs::TabHandle>,
          bool) { ++count; });
  return base::checked_cast<int32_t>(count);
}

void ContextualTasksWebContentsUserData::DeleteContext(
    const base::UnguessableToken& file_token) {
  if (auto* session_handle = GetOrCreateContextualSessionHandle()) {
    const std::vector<contextual_search::TabInfo> selected_tabs =
        GetSelectedTabs();
    const std::optional<SessionID> session_tab_id =
        session_handle->DeleteTabContext(file_token);
    // `DeleteTabContext()` also deletes the tab's current token, if different.
    OnTabContextRemoved(file_token);
    for (const auto& tab : selected_tabs) {
      if (tab.context_token == file_token ||
          (session_tab_id.has_value() && tab.tab_id == session_tab_id)) {
        OnTabContextRemoved(tab.context_token);
        if (implicit_tab_ && implicit_tab_->token == tab.context_token) {
          implicit_tab_.reset();
        }
        if (tab.url.is_valid()) {
          dismissed_implicit_urls_.insert(tab.url);
        }
      }
    }
#if !BUILDFLAG(IS_ANDROID)
    RemoveAttachedTabUnderline(session_tab_id, *this,
                               GetBrowserWindowInterface());
#endif
  }
  if (implicit_tab_ && implicit_tab_->token == file_token) {
    implicit_tab_.reset();
  }
  if (auto model = GetOrCreateInputStateModel()) {
    model->OnContextChanged();
  }
  UpdateContextLibraryInputState();
  RefreshActiveTaskContext();
}

void ContextualTasksWebContentsUserData::DeleteTabContext(
    tabs::TabHandle tab_handle) {
  std::optional<SessionID> session_tab_id;
  Profile* const profile =
      Profile::FromBrowserContext(GetWebContents().GetBrowserContext());
  tabs::TabInterface* const tab =
      GetTabForProfile(tab_handle.raw_value(), profile);
  if (tab && tab->GetContents()) {
    SessionID session_id =
        sessions::SessionTabHelper::IdForTab(tab->GetContents());
    if (session_id.is_valid()) {
      session_tab_id = session_id;
    }
  }
  if (!session_tab_id.has_value()) {
    session_tab_id = GetSessionTabIdForTabHandle(tab_handle);
  }
  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (!session_tab_id.has_value() || !session_handle) {
    return;
  }

  const auto matches_tab = [&](const contextual_search::TabInfo& tab_info) {
    return tab_info.tab_id == *session_tab_id;
  };

  // Search every attached and restored tab, not just unsubmitted ones, so that
  // tabs from earlier turns can be deselected too.
  const contextual_search::TabContextState& tab_context =
      session_handle->GetTabContextState();
  // Compare all attached tabs to see if any match `session_tab_id`.
  auto attached_tab = std::ranges::find_if(tab_context.attached, matches_tab);

  // Cannot use 'is_restored_from_aim' to check if it is a restored tab
  // since `session_tab_id`, the tab that is being looked for, is a tab id,
  // not `TabInfo`.
  auto restored_tab = std::ranges::find_if(tab_context.restored, matches_tab);
  const bool is_attached = attached_tab != tab_context.attached.end();
  const bool is_restored = restored_tab != tab_context.restored.end();
  if (!is_attached && !is_restored) {
    return;
  }
  const bool is_submitted =
      is_attached ? attached_tab->submitted : restored_tab->submitted;
  // The server only drops a submitted tab when tab deselection is enabled, so
  // otherwise keep showing it rather than hiding context the server still uses.
  if (is_submitted && !IsTabDeselectionEnabled()) {
    return;
  }
#if !BUILDFLAG(IS_ANDROID)
  auto* const browser_window_interface = GetBrowserWindowInterface();
  contextual_tasks::RemoveTabUnderline(
      tab_handle, profile, browser_window_interface, &GetWebContents());
  RemoveAttachedTabUnderline(*session_tab_id, *this, browser_window_interface);
#endif
  if (is_attached && attached_tab->url.is_valid()) {
    dismissed_implicit_urls_.insert(attached_tab->url);
  }
  if (is_restored && restored_tab->url.is_valid()) {
    dismissed_implicit_urls_.insert(restored_tab->url);
  }
  // Remove attached and restored tabs.
  GURL current_url;
  std::string current_title;
  if (tab && tab->GetContents()) {
    current_url = tab->GetContents()->GetLastCommittedURL();
    current_title = base::UTF16ToUTF8(tab->GetContents()->GetTitle());
  }
  if (current_url.is_valid()) {
    dismissed_implicit_urls_.insert(current_url);
  }
  if (std::optional<std::vector<base::UnguessableToken>> removed_tokens =
          session_handle->DeleteTabContext(*session_tab_id, current_url,
                                           current_title)) {
    for (const auto& token : *removed_tokens) {
      OnTabContextRemoved(token);
      if (implicit_tab_ && implicit_tab_->token == token) {
        implicit_tab_.reset();
      }
    }
  }
  if (auto model = GetOrCreateInputStateModel()) {
    model->OnContextChanged();
  }
  UpdateContextLibraryInputState();
  RefreshActiveTaskContext();
}

bool ContextualTasksWebContentsUserData::OnBrowserTabClosedOrNavigated(
    SessionID tab_session_id,
    std::optional<GURL> current_url,
    std::optional<std::string> current_title) {
  auto* session_handle = GetExistingContextualSessionHandle();
#if !BUILDFLAG(IS_ANDROID)
  SyncVisualSelectionCacheWithModel();
  if (visual_selection_tab_session_id_.has_value() &&
      *visual_selection_tab_session_id_ == tab_session_id) {
    const bool page_changed = has_visual_selection_source_page_ &&
                              (!visual_selection_source_page_ ||
                               !visual_selection_source_page_->IsPrimary());
    const bool url_changed =
        !has_visual_selection_source_page_ &&
        visual_selection_tab_url_.has_value() && current_url.has_value() &&
        (session_handle ? !session_handle->AreUrlsEquivalent(
                              *visual_selection_tab_url_,
                              visual_selection_tab_title_.value_or(""),
                              *current_url, current_title.value_or(""))
                        : *visual_selection_tab_url_ != *current_url);
    if (!current_url.has_value() || page_changed || url_changed) {
      InvalidateVisualSelectionState();
    }
  }
#endif
  if (!session_handle) {
    return false;
  }
  std::vector<GURL> candidate_urls_to_detach;
  auto record_candidate_url = [&](const GURL& url) {
    if (url.is_valid() &&
        !std::ranges::contains(candidate_urls_to_detach, url)) {
      candidate_urls_to_detach.push_back(url);
    }
  };
  for (const auto& tab : session_handle->GetTabContextState().attached) {
    if (tab.tab_id == tab_session_id) {
      record_candidate_url(tab.url);
    }
  }
  for (const auto& tab : session_handle->GetTabContextState().restored) {
    if (tab.tab_id == tab_session_id) {
      record_candidate_url(tab.url);
    }
  }
  for (const auto& file_info : session_handle->GetSubmittedContextFileInfos()) {
    if (file_info.tab_session_id == tab_session_id &&
        file_info.tab_url.has_value()) {
      record_candidate_url(*file_info.tab_url);
    }
  }

  const size_t attached_before =
      session_handle->GetTabContextState().attached.size();
  const size_t restored_before =
      session_handle->GetTabContextState().restored.size();
  std::vector<base::UnguessableToken> removed_tokens =
      session_handle->OnTabClosedOrNavigated(
          tab_session_id, std::move(current_url), std::move(current_title));
  const bool state_changed =
      !removed_tokens.empty() ||
      session_handle->GetTabContextState().attached.size() != attached_before ||
      session_handle->GetTabContextState().restored.size() != restored_before;
  if (!state_changed) {
    return false;
  }
  RemoveTabFromTaskState(*session_handle, tab_session_id,
                         candidate_urls_to_detach);
  for (const auto& token : removed_tokens) {
    OnTabContextRemoved(token);
    if (implicit_tab_ && implicit_tab_->token == token) {
      implicit_tab_.reset();
    }
  }
  if (!defer_tab_context_updates_) {
    if (subscribed_model_) {
      subscribed_model_->OnContextChanged();
    }
    UpdateContextLibraryInputState();
  }
  return true;
}

void ContextualTasksWebContentsUserData::RemoveTabFromTaskState(
    const contextual_search::ContextualSearchSessionHandle& session_handle,
    SessionID tab_session_id,
    const std::vector<GURL>& tab_urls) {
  if (std::optional<base::Uuid> task_id = GetEffectiveTaskId()) {
    if (auto* service =
            contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
                Profile::FromBrowserContext(
                    GetWebContents().GetBrowserContext()))) {
      const contextual_search::TabContextState& state =
          session_handle.GetTabContextState();
      for (const GURL& url : tab_urls) {
        const bool still_referenced =
            std::ranges::contains(state.attached, url,
                                  &contextual_search::TabInfo::url) ||
            std::ranges::contains(state.restored, url,
                                  &contextual_search::TabInfo::url);
        if (!still_referenced) {
          service->DetachUrlFromTask(*task_id, url);
        }
      }
    }
  }
  std::erase_if(GetPrimaryPageSearchState().committed_url_resources,
                [&](const contextual_tasks::UrlResource& resource) {
                  return resource.tab_id.has_value()
                             ? *resource.tab_id == tab_session_id
                             : std::ranges::contains(tab_urls, resource.url);
                });
}

void ContextualTasksWebContentsUserData::ClearFiles(
    bool should_block_auto_suggested_tabs) {
#if !BUILDFLAG(IS_ANDROID)
  auto* browser_window_interface = GetBrowserWindowInterface();
#endif
  for (const auto& selected_tab : GetSelectedTabs()) {
    if (should_block_auto_suggested_tabs && implicit_tab_ &&
        selected_tab.context_token == implicit_tab_->token &&
        selected_tab.url.is_valid()) {
      dismissed_implicit_urls_.insert(selected_tab.url);
    }
#if !BUILDFLAG(IS_ANDROID)
    RemoveAttachedTabUnderline(selected_tab.tab_id, *this,
                               browser_window_interface);
#endif
  }
  implicit_tab_.reset();
  has_unsubmitted_query_ = false;
  pending_context_uploads_.clear();
  failed_context_uploads_.clear();
  if (auto* session_handle = GetOrCreateContextualSessionHandle()) {
    session_handle->ClearFiles();
  }
  if (auto model = GetOrCreateInputStateModel()) {
    model->OnContextChanged();
  }
  UpdateContextLibraryInputState();
  RefreshActiveTaskContext();
}

void ContextualTasksWebContentsUserData::ClearInputPlateState() {
  pending_submit_.reset();
  preserve_prestaged_context_ = false;
  RemoveLensCrop();
  auto& page_state = GetPrimaryPageSearchState();
  page_state.is_zero_state = false;
  page_state.has_known_page_state = false;
  page_state.has_aim_unsubmitted_input = false;
  submit_interaction_tracker_->ResetAudioCapture();
  page_state.last_lens_crop_data_uri.clear();
  if (page_state.is_lens_crop_mounted) {
    page_state.is_lens_crop_mounted = false;
    SendInjectChromeInput(InjectedInputType::kLensChip, /*is_active=*/false);
  }
  dismissed_implicit_urls_.clear();
  page_state.committed_url_resources.clear();
  if (auto* session_handle = GetOrCreateContextualSessionHandle()) {
    // Defer intermediate tab context updates until `ClearFiles()` flushes
    // the final cleared state.
    base::AutoReset<bool> defer_updates(&defer_tab_context_updates_, true);
#if !BUILDFLAG(IS_ANDROID)
    auto* browser_window_interface = GetBrowserWindowInterface();
    for (const auto& attached_tab :
         session_handle->GetTabContextState().attached) {
      RemoveAttachedTabUnderline(attached_tab.tab_id, *this,
                                 browser_window_interface);
    }
#endif
    session_handle->ClearSubmittedContextTokens();
    session_handle->SetPersistedTabs({});
    session_handle->set_deselected_tabs_urls({});
    session_handle->SetRestoredTabs({});
  }
  ClearFiles();
  ResetSmartTabSharing();
}

void ContextualTasksWebContentsUserData::UpdateImplicitTabContext() {
  UpdateTabPickerVisibility();
  if (!IsActiveSidePanelWebContents()) {
    RemoveImplicitTabContext();
    return;
  }

  BrowserWindowInterface* browser_window = GetBrowserWindowInterface();
  contextual_search::ContextualSearchSessionHandle* session_handle =
      GetOrCreateContextualSessionHandle();
  auto* tab_list =
      browser_window ? TabListInterface::From(browser_window) : nullptr;
  tabs::TabInterface* active_tab =
      tab_list ? tab_list->GetActiveTab() : nullptr;
  content::WebContents* tab_contents =
      active_tab ? active_tab->GetContents() : nullptr;
  const SessionID session_id =
      tab_contents ? sessions::SessionTabHelper::IdForTab(tab_contents)
                   : SessionID::InvalidValue();
  const GURL last_committed_url =
      tab_contents ? tab_contents->GetLastCommittedURL() : GURL();
  const std::string tab_title =
      tab_contents ? base::UTF16ToUTF8(tab_contents->GetTitle())
                   : std::string();

  // Defer session and context-library notifications across stale context
  // eviction, implicit tab removal, and replacement attachment so swapping one
  // implicit tab for another emits a single update with the final tab state.
  base::ScopedClosureRunner defer_session_notifications;
  if (session_handle) {
    defer_session_notifications =
        session_handle->DeferTabContextNotifications();
  }
  std::optional<base::AutoReset<bool>> defer_updates(
      std::in_place, &defer_tab_context_updates_, true);

  bool context_changed = false;
  if (session_id.is_valid() && OnBrowserTabClosedOrNavigated(
                                   session_id, last_committed_url, tab_title)) {
    context_changed = true;
#if !BUILDFLAG(IS_ANDROID)
    RemoveAttachedTabUnderline(session_id, *this, browser_window);
#endif
  }

  if (!session_handle || !active_tab || !tab_contents ||
      !CanAttachImplicitTab(*session_handle, session_id, last_committed_url,
                            tab_title)) {
    context_changed |= RemoveImplicitTabContext();
  } else {
    context_changed |=
        AttachOrUpdateImplicitTab(browser_window, *session_handle, *active_tab,
                                  session_id, last_committed_url, tab_title);
  }

  // Release session deferral while `defer_tab_context_updates_` is still active
  // so external subscribers receive one update with the final
  // `TabContextState`, while `this` flushes its model and context library state
  // once below.
  defer_session_notifications.RunAndReset();
  defer_updates.reset();
  FlushDeferredTabContextUpdates(context_changed);
}

void ContextualTasksWebContentsUserData::UpdateTabPickerVisibility() {
  auto* page_state =
      PageSearchState::GetForPage(GetWebContents().GetPrimaryPage());
  if (!page_state || !page_state->is_handshake_complete) {
    return;
  }
  const bool should_show = HasEligibleTabsForTabPicker();
  if (should_show == page_state->tab_picker_is_active) {
    return;
  }
  page_state->tab_picker_is_active = should_show;
  SendInjectChromeInput(InjectedInputType::kTabPicker,
                        /*is_active=*/should_show);
}

void ContextualTasksWebContentsUserData::
    NotifyExtensionFramesTabContextUpdated() {
  if (defer_tab_context_updates_) {
    pending_extension_frame_tab_context_update_ = true;
    return;
  }
  pending_extension_frame_tab_context_update_ = false;
  for (const auto& frame : extension_frames_) {
    if (frame.is_page_bound && frame.on_tab_context_updated_cb) {
      frame.on_tab_context_updated_cb.Run();
    }
  }
}

void ContextualTasksWebContentsUserData::OnManualTabContextAdded(
    const GURL& url,
    SessionID tab_session_id) {
  dismissed_implicit_urls_.erase(url);
  if (auto* session_handle = GetExistingContextualSessionHandle()) {
    session_handle->RemoveDeselectedTab(tab_session_id);
  }
  if (implicit_tab_ &&
      std::ranges::any_of(GetSelectedTabs(), [&](const auto& t) {
        return t.context_token == implicit_tab_->token &&
               t.tab_id == tab_session_id;
      })) {
    implicit_tab_.reset();
    UpdateContextState();
  }
}

std::optional<tabs::TabHandle>
ContextualTasksWebContentsUserData::GetAutoSuggestedTabHandle() const {
  const Profile* const profile = Profile::FromBrowserContext(
      const_cast<content::WebContents&>(GetWebContents()).GetBrowserContext());
  return (implicit_tab_ &&
          GetTabForProfile(implicit_tab_->handle.raw_value(), profile))
             ? std::make_optional(implicit_tab_->handle)
             : std::nullopt;
}

bool ContextualTasksWebContentsUserData::RemoveImplicitTabContext() {
  if (!implicit_tab_.has_value()) {
    return false;
  }
  const base::UnguessableToken old_token = implicit_tab_->token;
  implicit_tab_.reset();

  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (!session_handle ||
      !std::ranges::contains(GetSelectedTabs(), old_token,
                             &contextual_search::TabInfo::context_token)) {
    return false;
  }
  [[maybe_unused]] const std::optional<SessionID> session_tab_id =
      session_handle->RemovePendingDelayedTab(old_token);
  OnTabContextRemoved(old_token);
#if !BUILDFLAG(IS_ANDROID)
  RemoveAttachedTabUnderline(session_tab_id, *this,
                             GetBrowserWindowInterface());
#endif
  if (!defer_tab_context_updates_) {
    if (auto model = GetOrCreateInputStateModel()) {
      model->OnContextChanged();
    }
    UpdateContextLibraryInputState();
    RefreshActiveTaskContext();
  }
  return true;
}

void ContextualTasksWebContentsUserData::ResetAudioCapture() {
  if (submit_interaction_tracker_) {
    submit_interaction_tracker_->ResetAudioCapture();
  }
}

void ContextualTasksWebContentsUserData::PreservePreStagedContext() {
  preserve_prestaged_context_ = true;
}

void ContextualTasksWebContentsUserData::AssociateTabWithTask(
    SessionID tab_session_id) {
  if (!tab_session_id.is_valid()) {
    return;
  }
  std::optional<base::Uuid> task_id = GetEffectiveTaskId();
  if (!task_id) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(GetWebContents().GetBrowserContext());
  if (auto* service =
          contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
              profile)) {
    service->AssociateTabWithTask(*task_id, tab_session_id);
  }
}

std::optional<base::Uuid>
ContextualTasksWebContentsUserData::GetEffectiveTaskId() const {
  if (task_id_ && task_id_->is_valid()) {
    return task_id_;
  }
  auto* helper = ContextualSearchWebContentsHelper::FromWebContents(
      &const_cast<content::WebContents&>(GetWebContents()));
  if (helper && helper->task_id() && helper->task_id()->is_valid()) {
    return helper->task_id();
  }
  return std::nullopt;
}

base::CallbackListSubscription
ContextualTasksWebContentsUserData::RegisterZeroStateCallback(
    base::RepeatingClosure callback) {
  return zero_state_callbacks_.Add(std::move(callback));
}

base::CallbackListSubscription
ContextualTasksWebContentsUserData::RegisterThreadTitleChangedCallback(
    base::RepeatingClosure callback) {
  return thread_title_callbacks_.Add(std::move(callback));
}

std::optional<std::string>
ContextualTasksWebContentsUserData::GetSyncedThreadTitle() const {
  const auto* page_state = GetPrimaryPageSearchState();
  if (!page_state || page_state->is_zero_state ||
      !page_state->synced_thread_title.has_value()) {
    return std::nullopt;
  }
  if (page_state->synced_thread_id.has_value()) {
    const std::optional<std::string> url_thread_id =
        GetAiModeThreadId(GetWebContents().GetLastCommittedURL());
    if (url_thread_id.has_value() &&
        *url_thread_id != *page_state->synced_thread_id) {
      return std::nullopt;
    }
  }
  return page_state->synced_thread_title;
}

std::optional<std::string>
ContextualTasksWebContentsUserData::GetSyncedThreadTitleForThread(
    std::string_view thread_id,
    bool allow_untagged) const {
  const auto* page_state = GetPrimaryPageSearchState();
  if (!page_state || page_state->is_zero_state ||
      !page_state->synced_thread_title.has_value()) {
    return std::nullopt;
  }
  if (page_state->synced_thread_id.has_value()) {
    if (*page_state->synced_thread_id != thread_id) {
      return std::nullopt;
    }
    return page_state->synced_thread_title;
  }
  return allow_untagged ? page_state->synced_thread_title : std::nullopt;
}

void ContextualTasksWebContentsUserData::RefreshActiveTaskContext() {
  auto* browser_window_interface = GetBrowserWindowInterface();
  if (!browser_window_interface) {
    return;
  }
  if (auto* provider = contextual_tasks::ActiveTaskContextProvider::From(
          browser_window_interface)) {
    provider->RefreshContext();
  }
}

BrowserWindowInterface*
ContextualTasksWebContentsUserData::GetBrowserWindowInterface() const {
  content::WebContents* host_contents =
      &const_cast<content::WebContents&>(GetWebContents());
  // Retrieve the browser window via TabInterface when hosted in a tab, or via
  // WebUI embedding context when hosted in the side panel.
  auto* tab = tabs::TabInterface::MaybeGetFromContents(host_contents);
  return tab ? tab->GetBrowserWindowInterface()
             : webui::GetBrowserWindowInterface(host_contents);
}

int32_t ContextualTasksWebContentsUserData::ContextLibraryTab::GetMojoTabId()
    const {
  return ToMojoTabId(tab_handle, session_tab_id);
}

void ContextualTasksWebContentsUserData::RecordTabIdMapping(
    tabs::TabHandle tab_handle,
    SessionID session_tab_id) {
  tab_handle_to_session_id_.insert_or_assign(tab_handle, session_tab_id);
}

std::optional<SessionID>
ContextualTasksWebContentsUserData::GetSessionTabIdForTabHandle(
    tabs::TabHandle tab_handle) const {
  auto it = tab_handle_to_session_id_.find(tab_handle);
  if (it != tab_handle_to_session_id_.end()) {
    return it->second;
  }
  return std::nullopt;
}

std::optional<tabs::TabHandle>
ContextualTasksWebContentsUserData::GetTabHandleForSessionTabId(
    SessionID session_tab_id) const {
  for (const auto& [tab_handle, mapped_session_id] :
       tab_handle_to_session_id_) {
    if (mapped_session_id == session_tab_id) {
      return tab_handle;
    }
  }
  return std::nullopt;
}

std::optional<tabs::TabHandle>
ContextualTasksWebContentsUserData::ResolveAndRecordTabHandleForSessionTabId(
    SessionID session_tab_id) {
  if (std::optional<tabs::TabHandle> tab_handle =
          GetTabHandleForSessionTabId(session_tab_id)) {
    return tab_handle;
  }
  if (std::optional<tabs::TabHandle> open_tab_handle =
          FindOpenTabHandleForSessionTabId(session_tab_id,
                                           GetBrowserWindowInterface())) {
    RecordTabIdMapping(*open_tab_handle, session_tab_id);
    return open_tab_handle;
  }
  const tabs::TabHandle mapped_handle(
      tabs::SessionMappedTabHandleFactory::GetInstance().GetHandleForSessionId(
          session_tab_id.id()));
  const Profile* const profile =
      Profile::FromBrowserContext(GetWebContents().GetBrowserContext());
  if (mapped_handle != tabs::TabHandle::Null() &&
      GetTabForProfile(mapped_handle.raw_value(), profile)) {
    RecordTabIdMapping(mapped_handle, session_tab_id);
    return mapped_handle;
  }
  return std::nullopt;
}

void ContextualTasksWebContentsUserData::SetContextualTasksServiceForTesting(
    ContextualTasksService* service) {
  query_contextualizer_ = std::make_unique<QueryContextualizer>(
      service, query_contextualizer_delegate_.get());
}

void ContextualTasksWebContentsUserData::
    AppendTabContextsToOnSubmitQueryResponseForTesting(
        lens::ClientToSearchMessage* response_message,
        contextual_search::ContextualSearchSessionHandle* session_handle,
        std::optional<base::UnguessableToken> overlay_token) {
  AppendTabContextsToOnSubmitQueryResponse(response_message, session_handle,
                                           overlay_token);
}

void ContextualTasksWebContentsUserData::RecordTimeToHandshakeComplete() {
  content::WebContents* wc = &GetWebContents();
  if (auto* browser = webui::GetBrowserWindowInterface(wc)) {
    if (auto* panel_controller =
            contextual_tasks::ContextualTasksPanelController::From(browser)) {
      panel_controller->RecordTimeToHandshakeComplete(wc);
    }
  }
}

void ContextualTasksWebContentsUserData::
    AppendTabContextsToOnSubmitQueryResponse(
        lens::ClientToSearchMessage* response_message,
        contextual_search::ContextualSearchSessionHandle* session_handle,
        const std::optional<base::UnguessableToken>& overlay_token) {
  auto* on_submit_response =
      response_message->mutable_on_submit_query_response();

  // Report persisted tabs the user removed since the last turn (deselected,
  // closed, or navigated away, or removed when Smart Tab Sharing was toggled)
  // before reading the uploaded tokens, since this also drops tokens for closed
  // tabs. Skip expiring a request UUID that is actively attached on this turn
  // (e.g. a combined `MEDIA_TYPE_WEBPAGE_AND_IMAGE` overlay upload sent as
  // `MEDIA_TYPE_DEFAULT_IMAGE` after the tab was deselected).
  for (const auto& removed_id : session_handle->TakeRemovedContexts()) {
    if (std::ranges::any_of(on_submit_response->added_contexts(),
                            [&](const lens::AddedContext& added) {
                              return added.has_request_id() &&
                                     added.request_id().uuid() ==
                                         removed_id.uuid();
                            })) {
      continue;
    }
    *on_submit_response->add_removed_contexts()->mutable_request_id() =
        removed_id;
  }

  BrowserWindowInterface* browser_window = GetBrowserWindowInterface();
  TabListInterface* tab_list =
      browser_window ? TabListInterface::From(browser_window) : nullptr;
  tabs::TabInterface* active_tab =
      tab_list ? tab_list->GetActiveTab() : nullptr;
  content::WebContents* active_tab_contents =
      active_tab ? active_tab->GetContents() : nullptr;
  const SessionID active_tab_id =
      active_tab_contents
          ? sessions::SessionTabHelper::IdForTab(active_tab_contents)
          : SessionID::InvalidValue();
  std::optional<int64_t> active_tab_context_id;

  const auto matches_active_tab =
      [&](const contextual_search::FileInfo& file_info) {
        return active_tab_id.is_valid() &&
               file_info.tab_session_id == active_tab_id;
      };

  const bool has_lens_added_contexts =
      on_submit_response->added_contexts_size() > 0;
  size_t explicit_tab_count = 0;
  size_t implicit_tab_count = 0;
  const auto& attached_tabs = session_handle->GetTabContextState().attached;
  const std::string session_id = session_handle->search_session_id();
  if (!session_id.empty()) {
    const auto selected_tabs = GetSelectedTabs();
    // Add uploaded tab contexts directly from the session handle.
    for (const auto& file_info :
         session_handle->GetUploadedContextFileInfos()) {
      if (file_info.is_superceded ||
          !contextual_search::IsValidContextUploadStatusForMultimodalRequest(
              file_info.upload_status) ||
          !file_info.request_id.has_value()) {
        continue;
      }
      // If this file corresponds to the lens overlay token, it was handled
      // separately when Lens contexts were added. Still record its context ID
      // when it belongs to the active tab and Lens added contexts are present.
      if (overlay_token.has_value() && file_info.file_token == *overlay_token) {
        if (!active_tab_context_id.has_value() && has_lens_added_contexts &&
            matches_active_tab(file_info)) {
          active_tab_context_id = file_info.GetContextId();
        }
        continue;
      }
      const bool is_implicit_upload =
          file_info.is_implicit_upload ||
          (file_info.input_data && file_info.input_data->is_implicit_upload);
      const bool is_implicit_smart_tab =
          is_implicit_upload &&
          ((file_info.input_data &&
            file_info.input_data->was_smart_tab_selection) ||
           contextual_search::TabInfo::ContainsToken(attached_tabs,
                                                     file_info.file_token));
      const bool is_selected_manual_tab =
          contextual_search::TabInfo::ContainsToken(selected_tabs,
                                                    file_info.file_token);
      if (!is_selected_manual_tab && !is_implicit_smart_tab) {
        continue;
      }
      auto* added = on_submit_response->add_added_contexts();
      added->set_search_session_id(session_id);
      *added->mutable_request_id() = *file_info.request_id;
      const auto upload_type =
          (file_info.input_data &&
           file_info.input_data->upload_type.has_value())
              ? *file_info.input_data->upload_type
              : lens::LensOverlayContextualInputUploadType::
                    CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;
      added->set_contextual_input_upload_type(upload_type);
      if (file_info.viewport_request_id.has_value()) {
        auto* viewport_added = on_submit_response->add_added_contexts();
        viewport_added->set_search_session_id(session_id);
        *viewport_added->mutable_request_id() = *file_info.viewport_request_id;
        viewport_added->mutable_request_id()->set_media_type(
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
        viewport_added->set_contextual_input_upload_type(upload_type);
      }
      // If a context ID is found for the active tab's session ID, record it to
      // attach to the server metadata for the active tab.
      if (!active_tab_context_id.has_value() && matches_active_tab(file_info)) {
        active_tab_context_id = file_info.GetContextId();
      }
      const bool is_implicit =
          is_implicit_upload || upload_type !=
                                    lens::LensOverlayContextualInputUploadType::
                                        CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT;
      if (is_implicit) {
        ++implicit_tab_count;
      } else {
        ++explicit_tab_count;
      }
    }
  }

  // If the active tab context was not found in the current turn's uploads
  // (`GetUploadedContextFileInfos()` is cleared after each submission, and
  // unchanged tabs skip re-upload on follow-up turns), fall back to
  // `attached_tabs` to check tabs persisted from earlier turns in the current
  // conversation, provided the tab has not been deselected. `attached_tabs`
  // already tracks submitted tab contexts and their request IDs directly
  // without scanning non-tab submitted files.
  if (active_tab_id.is_valid() && !active_tab_context_id.has_value() &&
      !IsTabDeselectedForSubmission(
          *session_handle, active_tab_id,
          active_tab_contents->GetLastCommittedURL(),
          base::UTF16ToUTF8(active_tab_contents->GetTitle()))) {
    for (const auto& tab : attached_tabs) {
      if (tab.submitted && tab.tab_id == active_tab_id &&
          tab.request_id.has_value() && tab.request_id->has_context_id()) {
        active_tab_context_id = tab.request_id->context_id();
        break;
      }
    }
  }

  // If a context ID was found for the active tab, attach it to the server
  // metadata for the active tab.
  if (active_tab_context_id.has_value()) {
    auto* metadata = on_submit_response->add_context_turn_metadata();
    metadata->set_context_id(*active_tab_context_id);
    metadata->mutable_tab_metadata()->set_is_active_tab(true);
  }
  base::UmaHistogramCounts100(
      "ContextualTasks.TabCoins.AttachedCountAtSubmission",
      explicit_tab_count + implicit_tab_count);
  base::UmaHistogramCounts100(
      "ContextualTasks.TabCoins.AttachedCountAtSubmission.Explicit",
      explicit_tab_count);
  base::UmaHistogramCounts100(
      "ContextualTasks.TabCoins.AttachedCountAtSubmission.Implicit",
      implicit_tab_count);
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualTasksWebContentsUserData::SyncVisualSelectionCacheWithModel() {
  const auto model = subscribed_model_ ? subscribed_model_ : last_active_model_;
  if (!model || !model->lens_crop().has_value()) {
    if (cached_lens_crop_sequence_ != 0 ||
        visual_selection_overlay_token_.has_value() ||
        visual_selection_file_info_.has_value() ||
        visual_selection_invalidated_) {
      ClearVisualSelectionState();
      cached_lens_crop_sequence_ = model ? model->lens_crop_sequence() : 0;
    }
    return;
  }
  if (model->lens_crop_sequence() != cached_lens_crop_sequence_) {
    cached_lens_crop_sequence_ = model->lens_crop_sequence();
    CacheVisualSelectionState();
  }
}

void ContextualTasksWebContentsUserData::CacheVisualSelectionState() {
  ClearVisualSelectionState();
  if (tabs::TabInterface* active_tab = GetActiveBrowserTab()) {
    if (content::WebContents* tab_contents = active_tab->GetContents()) {
      const SessionID tab_id =
          sessions::SessionTabHelper::IdForTab(tab_contents);
      if (tab_id.is_valid()) {
        visual_selection_tab_session_id_ = tab_id;
      }
      visual_selection_tab_url_ = tab_contents->GetLastCommittedURL();
      visual_selection_tab_title_ = base::UTF16ToUTF8(tab_contents->GetTitle());
      visual_selection_source_page_ =
          tab_contents->GetPrimaryPage().GetWeakPtr();
      has_visual_selection_source_page_ = true;
    }
  }
  auto* controller = GetLensSearchController();
  if (controller && !controller->IsClosing()) {
    if (auto* overlay = controller->lens_overlay_controller();
        overlay && overlay->HasRegionSelection()) {
      if (auto* router = controller->query_router()) {
        visual_selection_overlay_token_ =
            router->overlay_tab_context_file_token();
      }
    }
  }
  if (auto* session_handle = GetExistingContextualSessionHandle()) {
    visual_selection_file_info_ =
        FindLensFileInfo(*session_handle, visual_selection_overlay_token_);
    if (visual_selection_file_info_.has_value()) {
      if (!visual_selection_overlay_token_.has_value() &&
          !visual_selection_file_info_->file_token.is_empty()) {
        visual_selection_overlay_token_ =
            visual_selection_file_info_->file_token;
      }
      if (!visual_selection_tab_session_id_.has_value() &&
          visual_selection_file_info_->tab_session_id.has_value()) {
        visual_selection_tab_session_id_ =
            visual_selection_file_info_->tab_session_id;
      }
      if (!visual_selection_tab_url_.has_value() &&
          visual_selection_file_info_->tab_url.has_value()) {
        visual_selection_tab_url_ = visual_selection_file_info_->tab_url;
      }
      if (!visual_selection_tab_title_.has_value() &&
          visual_selection_file_info_->tab_title.has_value()) {
        visual_selection_tab_title_ = visual_selection_file_info_->tab_title;
      }
    }
  }
}

void ContextualTasksWebContentsUserData::InvalidateVisualSelectionState() {
  visual_selection_overlay_token_.reset();
  visual_selection_file_info_.reset();
  visual_selection_source_page_.reset();
  visual_selection_invalidated_ = true;
}

void ContextualTasksWebContentsUserData::ClearVisualSelectionState() {
  visual_selection_overlay_token_.reset();
  visual_selection_file_info_.reset();
  visual_selection_tab_session_id_.reset();
  visual_selection_tab_url_.reset();
  visual_selection_tab_title_.reset();
  visual_selection_source_page_.reset();
  has_visual_selection_source_page_ = false;
  visual_selection_invalidated_ = false;
}

bool ContextualTasksWebContentsUserData::IsVisualSelectionInvalidated() {
  if (visual_selection_invalidated_) {
    return true;
  }
  if (has_visual_selection_source_page_ &&
      (!visual_selection_source_page_ ||
       !visual_selection_source_page_->IsPrimary())) {
    InvalidateVisualSelectionState();
    return true;
  }
  return false;
}

std::optional<contextual_search::FileInfo>
ContextualTasksWebContentsUserData::FindLensFileInfo(
    contextual_search::ContextualSearchSessionHandle& session_handle,
    std::optional<base::UnguessableToken> candidate_token) const {
  std::vector<contextual_search::FileInfo> uploaded_files =
      session_handle.GetUploadedContextFileInfos();
  std::vector<contextual_search::FileInfo> submitted_files =
      session_handle.GetSubmittedContextFileInfos();
  uploaded_files.insert(uploaded_files.end(), submitted_files.begin(),
                        submitted_files.end());

  auto is_valid_file = [](const contextual_search::FileInfo& info) {
    return !info.is_superceded &&
           contextual_search::IsValidContextUploadStatusForMultimodalRequest(
               info.upload_status) &&
           info.request_id.has_value();
  };

  if (candidate_token.has_value()) {
    for (const auto& info : uploaded_files) {
      if (info.file_token == *candidate_token && is_valid_file(info)) {
        return info;
      }
    }
    if (auto* context_controller = session_handle.GetController()) {
      if (const auto* info = context_controller->GetFileInfo(*candidate_token);
          info && is_valid_file(*info)) {
        return *info;
      }
    }
    return std::nullopt;
  }

  for (const auto& info : uploaded_files) {
    if (is_valid_file(info) && info.is_implicit_upload && info.input_data &&
        info.input_data->upload_type ==
            lens::LensOverlayContextualInputUploadType::
                CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY) {
      return info;
    }
  }
  return std::nullopt;
}
#endif

std::vector<lens::AddedContext>
ContextualTasksWebContentsUserData::GetLensAddedContexts(
    std::optional<base::UnguessableToken>& overlay_token,
    std::string_view query_text) {
#if !BUILDFLAG(IS_ANDROID)
  SyncVisualSelectionCacheWithModel();
  const std::optional<base::UnguessableToken> candidate_overlay_token =
      std::exchange(overlay_token, std::nullopt);

  const base::WeakPtr<contextual_search::InputStateModel> model =
      GetOrCreateInputStateModel();
  const bool has_lens_crop = model && model->lens_crop().has_value();

  auto* controller = GetLensSearchController();
  if (has_lens_crop) {
    if (IsVisualSelectionInvalidated()) {
      return {};
    }
  } else {
    if (!controller || controller->IsClosing() ||
        !controller->IsCurrentTabSameOrigin()) {
      return {};
    }
    auto* overlay = controller->lens_overlay_controller();
    if (!overlay || !overlay->HasRegionSelection()) {
      return {};
    }
  }

  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (!session_handle) {
    return {};
  }

  std::optional<contextual_search::FileInfo> resolved_file_info =
      FindLensFileInfo(*session_handle, candidate_overlay_token);
  if (!resolved_file_info.has_value() && has_lens_crop &&
      visual_selection_file_info_.has_value() &&
      (!candidate_overlay_token.has_value() ||
       visual_selection_file_info_->file_token == *candidate_overlay_token)) {
    resolved_file_info = visual_selection_file_info_;
  }
  if (!resolved_file_info.has_value()) {
    return {};
  }
  const contextual_search::FileInfo* file_info = &*resolved_file_info;

  // Resolve the tab associated with the overlay only to check whether the user
  // deselected the auto-suggested tab in the tab picker (region-only uploads
  // intentionally omit tab metadata and do not upload tab content).
  tabs::TabInterface* active_tab =
      controller ? controller->GetTabInterface() : GetActiveBrowserTab();
  content::WebContents* active_contents =
      active_tab ? active_tab->GetContents() : nullptr;
  const SessionID target_tab_id = file_info->tab_session_id.value_or(
      visual_selection_tab_session_id_.value_or(
          active_contents
              ? sessions::SessionTabHelper::IdForTab(active_contents)
              : SessionID::InvalidValue()));
  const GURL target_tab_url =
      file_info->tab_url.value_or(visual_selection_tab_url_.value_or(
          active_contents ? active_contents->GetLastCommittedURL() : GURL()));
  const std::string target_tab_title =
      file_info->tab_title.value_or(visual_selection_tab_title_.value_or(
          active_contents ? base::UTF16ToUTF8(active_contents->GetTitle())
                          : ""));
  const bool is_tab_deselected = IsTabDeselectedForSubmission(
      *session_handle, target_tab_id, target_tab_url, target_tab_title);

  // When no Lens crop chip is mounted in the composebox (`!has_lens_crop`),
  // this submission is a follow-up query without a Lens region selection (e.g.
  // LRP -> AIM) while the initial Lens Overlay remains open. Unless the tab
  // was deselected, only attach the overlay file if it carries tab context
  // (`tab_session_id`), skipping region-only image uploads so the Turn 0 region
  // crop is not resent alongside the active tab context.
  if (!has_lens_crop && !is_tab_deselected &&
      !file_info->tab_session_id.has_value()) {
    return {};
  }

  std::string search_session_id = session_handle->search_session_id();
  if (search_session_id.empty() && controller) {
    if (auto* query_controller = controller->lens_overlay_query_controller()) {
      search_session_id = query_controller->search_session_id();
    }
  }
  if (search_session_id.empty()) {
    return {};
  }

  if (!is_tab_deselected) {
    overlay_token = file_info->file_token;
  }

  lens::LensOverlayContextualInputUploadType upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;
  if (file_info->input_data && file_info->input_data->upload_type.has_value()) {
    upload_type = file_info->input_data->upload_type.value();
  }

  auto build_added_context = [&](const lens::LensOverlayRequestId& request_id) {
    lens::AddedContext added;
    added.set_search_session_id(search_session_id);
    *added.mutable_request_id() = request_id;
    added.set_contextual_input_upload_type(upload_type);
    return added;
  };

  const bool send_region_crop = has_lens_crop || is_tab_deselected;
  const bool omit_tab_webpage_context =
      is_tab_deselected && file_info->tab_session_id.has_value();
  std::vector<lens::AddedContext> added_contexts;
  lens::LensOverlayRequestId file_request_id =
      (omit_tab_webpage_context && file_info->viewport_request_id.has_value())
          ? *file_info->viewport_request_id
          : *file_info->request_id;
  if (send_region_crop && (omit_tab_webpage_context ||
                           !file_info->viewport_request_id.has_value())) {
    file_request_id.set_media_type(
        lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  }
  added_contexts.push_back(build_added_context(file_request_id));

  // When separate viewport request IDs are enabled, attach a second
  // AddedContext entry for the viewport image upload request so the webpage/PDF
  // context (`file_info->request_id`) and the viewport image
  // (`file_info->viewport_request_id`) are both sent, matching
  // `ComposeboxQueryController::CreateClientToAimRequest()`.
  if (file_info->viewport_request_id.has_value() && !omit_tab_webpage_context) {
    added_contexts.push_back(
        build_added_context(*file_info->viewport_request_id));
  }

  // Attach Visual Search Interaction Data when a Lens crop chip is actively
  // mounted in the composebox (`has_lens_crop`) or when sending the cropped
  // region image after the auto-selected tab was deselected.
  if (send_region_crop) {
    std::optional<std::string> query_text_opt =
        query_text.empty() ? std::nullopt
                           : std::make_optional<std::string>(query_text);
    std::optional<lens::LensOverlayVisualSearchInteractionData>
        visual_search_interaction_data =
            session_handle->GetVisualSearchInteractionData(
                file_info->file_token, query_text_opt);
    if (!visual_search_interaction_data.has_value()) {
      if (!has_lens_crop && omit_tab_webpage_context) {
        return {};
      }
    } else {
      *added_contexts.back().mutable_visual_search_interaction_data() =
          std::move(*visual_search_interaction_data);
    }
  }

  return added_contexts;
#else
  overlay_token.reset();
  return {};
#endif
}

bool ContextualTasksWebContentsUserData::IsTabDeselectedForSubmission(
    const contextual_search::ContextualSearchSessionHandle& session_handle,
    SessionID tab_id,
    const GURL& tab_url,
    std::string_view tab_title) {
  if (IsSmartTabSharingActive()) {
    return false;
  }
  if (IsTabDeselectionEnabled() && tab_id.is_valid() &&
      session_handle.IsTabDeselected(tab_id, tab_url, std::string(tab_title))) {
    return true;
  }
  if (tab_url.is_valid() && dismissed_implicit_urls_.contains(tab_url) &&
      (!tab_id.is_valid() ||
       !session_handle.GetTabContextState().ContainsTab(tab_id))) {
    return true;
  }
  return false;
}

void ContextualTasksWebContentsUserData::DispatchSerializedSearchMessage(
    const std::vector<uint8_t>& message_bytes) {
  if (search_message_dispatcher_for_testing_) {
    lens::ClientToSearchMessage parsed;
    if (parsed.ParseFromArray(message_bytes.data(), message_bytes.size())) {
      search_message_dispatcher_for_testing_.Run(parsed);
    }
  }

  if (IsServiceWorkerPortConnected()) {
    auto& page_state = GetPrimaryPageSearchState();
    if (page_state.service_worker_post_message_cb) {
      page_state.service_worker_post_message_cb.Run(message_bytes);
    }
  }
}

ContextualTasksWebContentsUserData::PageSearchState&
ContextualTasksWebContentsUserData::GetPrimaryPageSearchState() {
  return *PageSearchState::GetOrCreateForPage(
      GetWebContents().GetPrimaryPage());
}

const ContextualTasksWebContentsUserData::PageSearchState*
ContextualTasksWebContentsUserData::GetPrimaryPageSearchState() const {
  return PageSearchState::GetForPage(
      const_cast<content::WebContents&>(GetWebContents()).GetPrimaryPage());
}

bool ContextualTasksWebContentsUserData::HasEligibleTabsForTabPicker() const {
  BrowserWindowInterface* browser_window_interface =
      GetBrowserWindowInterface();
  if (!browser_window_interface) {
    return false;
  }
  auto* tab_list = TabListInterface::From(browser_window_interface);
  if (!tab_list) {
    return false;
  }

  // Collect non-deselected session tabs so the picker stays visible whenever
  // an attached tab can still be removed by the user.
  base::flat_set<SessionID> always_include_tab_ids;
  if (const contextual_search::ContextualSearchSessionHandle* session_handle =
          GetExistingContextualSessionHandle()) {
    always_include_tab_ids = session_handle->GetNonDeselectedTabSessionIds();
  }

  // Show the picker when any other tab passes the same filter the picker uses
  // to list recent tabs, so the button and the list stay in sync.
  for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
    if (!tab || tab->GetContents() == &GetWebContents()) {
      continue;
    }
    GURL url = tab->GetURL();
    if (url.is_empty() && tab->GetContents()) {
      url = tab->GetContents()->GetLastCommittedURL();
    }
    if (IsRecentTabSelectable(*tab, url, always_include_tab_ids,
                              /*exclude_page_context_ineligible_tabs=*/true)) {
      return true;
    }
  }
  return false;
}

void ContextualTasksWebContentsUserData::ForEachContextLibraryTab(
    const contextual_search::TabContextState& state,
    base::FunctionRef<void(const contextual_search::TabInfo&,
                           std::optional<tabs::TabHandle> tab_handle,
                           bool is_restored)> callback) {
  if (!CanShareTabsForCurrentPage() || IsSmartTabSharingActive()) {
    return;
  }

  base::flat_set<std::string_view> seen_urls;
  // Tabs are deduplicated by the ID that identifies them to WebUI, so that
  // WebUI never receives two tabs with the same ID. See the TODO on
  // `ContextLibraryTab::GetMojoTabId()`: a tab without a `TabHandle` is dropped
  // here if its `SessionID` value equals the `TabHandle` value of a tab listed
  // before it.
  base::flat_set<int32_t> seen_mojo_tab_ids;

  // Attached tabs are reversed to show the newest tabs first and processed
  // before restored tabs so they take precedence during deduplication.
  for (const auto& tab : std::views::reverse(state.attached)) {
    if (!tab.tab_id.has_value() || state.deselected.contains(*tab.tab_id)) {
      continue;
    }
    const std::optional<tabs::TabHandle> tab_handle =
        ResolveAndRecordTabHandleForSessionTabId(*tab.tab_id);
    if (!seen_mojo_tab_ids.insert(ToMojoTabId(tab_handle, *tab.tab_id))
             .second) {
      continue;
    }
    // Record the URL so restored duplicates are skipped below. Attached tabs
    // are never skipped for duplicate URLs because the user selected them.
    if (tab.url.is_valid()) {
      seen_urls.insert(tab.url.spec());
    }
    callback(tab, tab_handle, /*is_restored=*/false);
  }

  for (const auto& tab : std::views::reverse(state.restored)) {
    if (!tab.tab_id.has_value() || state.deselected.contains(*tab.tab_id)) {
      continue;
    }
    const std::optional<tabs::TabHandle> tab_handle =
        ResolveAndRecordTabHandleForSessionTabId(*tab.tab_id);
    if (!seen_mojo_tab_ids.insert(ToMojoTabId(tab_handle, *tab.tab_id))
             .second) {
      continue;
    }
    // Allow empty URLs, but skip duplicate restored URLs.
    if (tab.url.is_valid() && !seen_urls.insert(tab.url.spec()).second) {
      continue;
    }
    callback(tab, tab_handle, /*is_restored=*/true);
  }
}

bool ContextualTasksWebContentsUserData::CanAttachImplicitTab(
    contextual_search::ContextualSearchSessionHandle& session_handle,
    SessionID session_id,
    const GURL& url,
    const std::string& title) {
  Profile* profile =
      Profile::FromBrowserContext(GetWebContents().GetBrowserContext());
  SiteExclusionDetail site_exclusion_detail;
  const bool can_add_implicit_tab =
      contextual_tasks::GetIsTabAutoSuggestionChipEnabled() &&
      CanShareTabsForCurrentPage() && !IsSmartTabSharingActive() &&
      session_id.is_valid() &&
      contextual_tasks::IsValidUrlForSuggestedTab(url, profile,
                                                  site_exclusion_detail) &&
      !session_handle.IsTabDeselected(session_id, url, title) &&
      !dismissed_implicit_urls_.contains(url);
  if (!can_add_implicit_tab) {
    return false;
  }

  // Task resources only apply after the first turn; in zero state the thread
  // has no committed context yet.
  const bool already_in_task_resources =
      !GetPrimaryPageSearchState().is_zero_state &&
      std::ranges::any_of(
          GetPrimaryPageSearchState().committed_url_resources,
          [&](const contextual_tasks::UrlResource& resource) {
            return session_handle.AreUrlsEquivalent(
                       resource.url, resource.title.value_or(""), url, title) &&
                   IsCommittedResourceActive(resource, session_handle);
          });
  return !already_in_task_resources &&
         !session_handle.HasTabInContext(
             session_id, url, title,
             implicit_tab_ ? std::make_optional(implicit_tab_->token)
                           : std::nullopt);
}

bool ContextualTasksWebContentsUserData::AttachOrUpdateImplicitTab(
    BrowserWindowInterface* browser_window,
    contextual_search::ContextualSearchSessionHandle& session_handle,
    tabs::TabInterface& active_tab,
    SessionID session_id,
    const GURL& url,
    const std::string& title) {
  const std::vector<contextual_search::TabInfo> selected_tabs =
      GetSelectedTabs();
  auto existing_it = std::ranges::find(selected_tabs, session_id,
                                       &contextual_search::TabInfo::tab_id);
  if (existing_it != selected_tabs.end()) {
    if (existing_it->url == url && existing_it->title == title) {
      return false;
    }
  } else if (implicit_tab_.has_value()) {
    RemoveImplicitTabContext();
  }

  const tabs::TabHandle tab_handle = active_tab.GetHandle();
  const bool is_new_suggestion =
      (existing_it == selected_tabs.end()) || (existing_it->url != url);
  RecordTabIdMapping(tab_handle, session_id);
  implicit_tab_ = ImplicitTab{
      .token = session_handle.AddPendingDelayedTab(session_id, url, title),
      .handle = tab_handle,
  };
  if (is_new_suggestion) {
    contextual_tasks::RecordTabAddedMetric(
        &active_tab, session_handle.GetMetricsRecorder(),
        /*is_tab_suggestion_chip=*/true, browser_window);
  }
  return true;
}

void ContextualTasksWebContentsUserData::FlushDeferredTabContextUpdates(
    bool should_flush) {
  if (std::exchange(pending_extension_frame_tab_context_update_, false)) {
    NotifyExtensionFramesTabContextUpdated();
  }
  if (!should_flush) {
    return;
  }
  if (base::WeakPtr<contextual_search::InputStateModel> model =
          GetOrCreateInputStateModel()) {
    model->OnContextChanged();
  }
  UpdateContextLibraryInputState();
  RefreshActiveTaskContext();
}

}  // namespace contextual_tasks
