// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_WEB_CONTENTS_USER_DATA_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_WEB_CONTENTS_USER_DATA_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/contextual_search/contextual_search_context_controller.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class LensSearchController;

namespace contextual_search {
struct TabContextState;
struct TabInfo;
}  // namespace contextual_search

namespace content {
class Page;
class RenderFrameHost;
}  // namespace content

namespace lens {
class AddedContext;
class ClientToSearchMessage;
enum class LensOverlayDismissalSource;
enum class MimeType;
class SearchToClientMessage_UpdateThreadContextLibrary;
class SearchToClientMessage_UpdateThreadTitle;
}  // namespace lens

namespace omnibox {
struct InputState;
}  // namespace omnibox

namespace contextual_tasks {

class ContextualTasksService;
class DesktopQueryContextualizerDelegate;
class QueryContextualizer;

class ContextualTasksWebContentsUserData
    : public content::WebContentsUserData<ContextualTasksWebContentsUserData>,
      public content::WebContentsObserver,
      public contextual_search::ContextualSearchContextController::
          ContextUploadStatusObserver,
      public ContextualTasksService::Observer {
 public:
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(ContextualTasksThreadContextLibraryUpdateOutcome)
  enum class ThreadContextLibraryUpdateOutcome {
    kSuccessWithTaskId = 0,
    kSuccessWithoutTaskId = 1,
    kFeatureDisabled = 2,
    kNoSessionHandle = 3,
    kEmptyConvertedContext = 4,
    kMaxValue = kEmptyConvertedContext,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_tasks/enums.xml:ContextualTasksThreadContextLibraryUpdateOutcome)

  // Whether the AI Mode page is in the zero state or mid-thread, as far as the
  // browser knows. These values are persisted to logs. Entries should not be
  // renumbered and numeric values should never be reused.
  // LINT.IfChange(ContextualTasksPageState)
  enum class PageState {
    // The page has not reported its state since it connected or since the
    // input plate was last cleared (e.g. on a task change).
    kUnknown = 0,
    // The page reported that it is in the zero state.
    kZeroState = 1,
    // The page reported that it is mid-thread, or a query was submitted.
    kThread = 2,
    kMaxValue = kThread,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_tasks/enums.xml:ContextualTasksPageState)

  enum class ContextState {
    kNone,
    kUploading,
    kReady,
  };

  struct PageSearchDebugState {
    std::string connected_document_id;
    bool is_handshake_complete = false;
    size_t pending_search_messages_count = 0;
    bool is_lens_crop_mounted = false;
    bool context_library_is_active = false;
    ContextState last_sent_context_state = ContextState::kNone;
  };

  struct ContextLibraryTab {
    // The tab's `TabHandle`, or `std::nullopt` if it resolves to neither an
    // open tab nor a recorded tab ID mapping (e.g. a closed tab).
    std::optional<tabs::TabHandle> tab_handle;
    // The tab's `SessionID`, as tracked by the session handle.
    SessionID session_tab_id = SessionID::InvalidValue();
    std::string title;
    GURL url;
    bool is_submitted = false;

    // Returns the ID that identifies this tab to WebUI over mojo (e.g.
    // `searchbox::mojom::TabInfo::tab_id`), which is the raw value of
    // `tab_handle`.
    // TODO(crbug.com/568858103): A tab without a `TabHandle` is identified by
    // the value of its `SessionID` instead. WebUI cannot tell that apart from
    // a `TabHandle` value and passes it back as one (e.g. to
    // `DeleteTabContext()`), and it can equal the `TabHandle` value of another
    // tab. Stop listing such tabs or give them an ID from a distinct space.
    int32_t GetMojoTabId() const;
  };

  struct ExtensionFrameInfo {
    ExtensionFrameInfo();
    ExtensionFrameInfo(const ExtensionFrameInfo&);
    ExtensionFrameInfo& operator=(const ExtensionFrameInfo&);
    ExtensionFrameInfo(ExtensionFrameInfo&&);
    ExtensionFrameInfo& operator=(ExtensionFrameInfo&&);
    ~ExtensionFrameInfo();

    raw_ptr<const void> handler_id = nullptr;
    bool is_page_bound = false;
    base::RepeatingCallback<void(const GURL&)> on_lens_crop_updated_cb;
    base::RepeatingClosure on_tab_context_updated_cb;
  };

  ~ContextualTasksWebContentsUserData() override;

  base::WeakPtr<contextual_search::InputStateModel> input_state_model() {
    return last_active_model_;
  }
  base::WeakPtr<const contextual_search::InputStateModel> input_state_model()
      const {
    return last_active_model_;
  }
  void set_input_state_model(
      std::unique_ptr<contextual_search::InputStateModel> input_state_model);
  static void UpdateInputStateModelIdentity(
      content::WebContents* web_contents,
      contextual_search::InputStateModel* input_state_model);

  base::WeakPtr<contextual_search::InputStateModel> GetOrCreateInputStateModel(
      contextual_search::ContextualSearchSessionHandle& session_handle);
  base::WeakPtr<contextual_search::InputStateModel>
  GetOrCreateInputStateModel();

  const std::optional<base::Uuid>& pending_task_id() const {
    return pending_task_id_;
  }
  void set_pending_task_id(const std::optional<base::Uuid>& pending_task_id) {
    pending_task_id_ = pending_task_id;
  }

  const std::optional<base::Uuid>& task_id() const { return task_id_; }
  void SetTaskId(std::optional<base::Uuid> task_id);
  void OnTaskChanged();
  // Returns `task_id_` if valid, else the task of this WebContents'
  // `ContextualSearchWebContentsHelper` (e.g. the side panel's task).
  // `task_id_` is set for full-tab AI Mode (see
  // `ContextualTasksTabNavigationObserver`).
  std::optional<base::Uuid> GetEffectiveTaskId() const;

  // Registers `callback` to run when the AI Mode page reports zero state
  // (`OnPageChanged`), before the input state is updated for it. See
  // `ContextualTasksPanelThreadObserver`.
  base::CallbackListSubscription RegisterZeroStateCallback(
      base::RepeatingClosure callback);

  // Registers `callback` to run when Search Web updates or clears the active
  // thread title via `UpdateThreadTitle` or `OnPageChanged`.
  base::CallbackListSubscription RegisterThreadTitleChangedCallback(
      base::RepeatingClosure callback);

  // Returns the synced thread title for the primary page's active thread, or
  // `std::nullopt` if none applies.
  std::optional<std::string> GetSyncedThreadTitle() const;

  // Returns the synced thread title matching `thread_id`, or `std::nullopt` if
  // none matches. When `allow_untagged` is true, also returns a title received
  // without an `mtid` (e.g., an initial query fallback before the first
  // response assigns `mtid`).
  std::optional<std::string> GetSyncedThreadTitleForThread(
      std::string_view thread_id,
      bool allow_untagged = false) const;

  void RegisterExtensionFrame(const void* handler_id);
  void UpdateExtensionFrameBound(
      const void* handler_id,
      bool is_page_bound,
      base::RepeatingCallback<void(const GURL&)> on_lens_crop_updated_cb,
      base::RepeatingClosure on_tab_context_updated_cb = base::NullCallback());
  void UnregisterExtensionFrame(const void* handler_id);
  bool HasBoundExtensionFrame() const;
  const std::vector<ExtensionFrameInfo>& extension_frames() const {
    return extension_frames_;
  }

  // Service Worker Port connection and search communication lifecycle.
  using ServiceWorkerPostMessageCallback =
      base::RepeatingCallback<void(const std::vector<uint8_t>&)>;
  void OnDocumentConnected(
      content::RenderFrameHost* main_rfh,
      ServiceWorkerPostMessageCallback post_message_cb = base::NullCallback());
  bool IsServiceWorkerPortConnected() const;
  bool IsHandshakeCompleteForTesting() const;
  const std::string& GetConnectedDocumentIdForTesting() const;
  PageSearchDebugState GetPageSearchDebugState() const;

  // Returns the zero-state/mid-thread state of the AI Mode page in the primary
  // page. This is `kZeroState` or `kThread` once the page reports its state via
  // `OnPageChanged()`, and `kThread` after a query is submitted. It is
  // `kUnknown` after the page connects and after the input plate is cleared
  // (e.g. via `OnTaskChanged()`), until the page next reports its state.
  PageState GetPageState() const;

  // Parses and handles an incoming SearchToClientMessage. Returns true if the
  // message was a valid SearchToClientMessage with a recognized payload, or
  // false if the caller should fall back to legacy AimToClientMessage parsing.
  bool OnSearchMessageReceived(base::span<const uint8_t> message);
  void OnHandshakeComplete();

  // Sends a `ClientToSearchMessage` to the AIM page via the Service Worker
  // Port, queuing if the handshake is not yet complete.
  void PostSearchMessage(const lens::ClientToSearchMessage& message);

  void OnTabContextUploadStarted(const base::UnguessableToken& context_token);
  void OnTabContextRemoved(const base::UnguessableToken& context_token);

  // contextual_search::ContextualSearchContextController::
  //     ContextUploadStatusObserver:
  void OnContextUploadStatusChanged(
      const base::UnguessableToken& context_token,
      lens::MimeType mime_type,
      contextual_search::ContextUploadStatus context_upload_status,
      const std::optional<contextual_search::ContextUploadErrorType>&
          error_type) override;

  // ContextualTasksService::Observer:
  void OnTaskUpdated(const ContextualTask& task,
                     ContextualTasksService::TriggerSource source) override;
  void OnTaskDisassociatedFromTab(const base::Uuid& task_id,
                                  SessionID tab_id) override;
  void OnWillBeDestroyed() override;

  // content::WebContentsObserver:
  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override;
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host) override;
  void WebContentsDestroyed() override;

  void HandleOnSubmitQueryRequest(std::string_view query_text = {});
  void HandleOpenLinkInSidePanelMode(std::string_view url);
  // Syncs this thread's context library from AIM Search Web's tab history
  // into the `ContextualTasksService` for the current task.
  void HandleThreadContextLibraryUpdateFromAim(
      const lens::SearchToClientMessage_UpdateThreadContextLibrary& message);

  // Returns true if Smart Tab Sharing is enabled by feature flags and profile
  // policy.
  bool IsSmartTabSharingEnabled();
  // Returns true if Smart Tab Sharing is currently active for this thread.
  bool IsSmartTabSharingActive();
  // Enables or disables Smart Tab Sharing for this thread, clearing conflicting
  // manual/restored tab contexts and notifying bound extension frames.
  void SetSmartTabSharingActive(bool active);
  // Clears any per-thread Smart Tab Sharing override and returns whether Smart
  // Tab Sharing is active by default.
  bool ResetSmartTabSharing();

  void OnLensThumbnailCreated(const std::string& thumbnail_uri);
  // Returns true if this WebContents is hosted as the active WebContents in an
  // open Contextual Tasks side panel.
  bool IsActiveSidePanelWebContents();
#if !BUILDFLAG(IS_ANDROID)
  // Forwards `thumbnail_uri` to `OnLensThumbnailCreated()` if
  // `source_controller` is still the active, non-closing composebox Lens
  // controller and this WebContents is the active open side panel.
  void OnLensThumbnailCreatedForController(
      base::WeakPtr<LensSearchController> source_controller,
      const std::string& thumbnail_uri);
#endif
  void RemoveLensCrop();

  contextual_search::ContextualSearchSessionHandle*
  GetExistingContextualSessionHandle();
  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateContextualSessionHandle();
  const contextual_search::ContextualSearchSessionHandle*
  GetExistingContextualSessionHandle() const;
  std::optional<base::UnguessableToken> GetLensOverlayToken();
#if !BUILDFLAG(IS_ANDROID)
  LensSearchController* GetLensSearchController() const;
#endif
  void DoSubmitQueryCleanup();
  void CloseLensAsync(lens::LensOverlayDismissalSource dismissal_source);

  // Returns the tabs selected as context: the session handle's attached tabs
  // that are delayed tabs pending upload or whose context token is still
  // pending submission (in `GetUploadedContextTokens()`).
  std::vector<contextual_search::TabInfo> GetSelectedTabs();
  std::vector<contextual_search::TabInfo> GetSelectedTabsSnapshot() const;
  // Returns the deduplicated tabs currently displayed in the context library
  // (attached tabs newest-first, followed by restored tabs newest-first), or an
  // empty vector when tab sharing is unavailable or Smart Tab Sharing is
  // active.
  std::vector<ContextLibraryTab> GetContextLibraryTabs(
      const contextual_search::TabContextState& state,
      base::span<const base::UnguessableToken> uploaded_tokens);
  int32_t GetContextLibraryTabCount();
  const base::flat_set<base::UnguessableToken>& pending_context_uploads()
      const {
    return pending_context_uploads_;
  }
  const base::flat_set<base::UnguessableToken>& failed_context_uploads() const {
    return failed_context_uploads_;
  }
  bool submit_pending() const { return pending_submit_.has_value(); }
  std::optional<base::UnguessableToken> pending_submit_overlay_token() const;
  // Returns true if the user has input that has not been submitted yet: typed
  // text in the AIM input plate, a mounted Lens crop, or a manually added tab.
  bool HasUnsubmittedQuery() const;
  void set_has_unsubmitted_query(bool has_unsubmitted_query) {
    has_unsubmitted_query_ = has_unsubmitted_query;
  }
  void DeleteContext(const base::UnguessableToken& file_token);
  // Deletes the context of the tab identified by `tab_handle`, which may be a
  // closed tab if its tab ID mapping was recorded (see `RecordTabIdMapping()`).
  void DeleteTabContext(tabs::TabHandle tab_handle);
  bool OnBrowserTabClosedOrNavigated(SessionID tab_session_id,
                                     std::optional<GURL> current_url,
                                     std::optional<std::string> current_title);
  // Removes a closed or navigated tab from the task: detaches each of
  // `tab_urls` that `session_handle` no longer references from the task, and
  // drops the committed URL resources owned by `tab_session_id` (or, for
  // resources without a tab ID, matching one of `tab_urls`).
  void RemoveTabFromTaskState(
      const contextual_search::ContextualSearchSessionHandle& session_handle,
      SessionID tab_session_id,
      const std::vector<GURL>& tab_urls);
  void ClearFiles(bool should_block_auto_suggested_tabs = false);
  void ClearInputPlateState();

  // Syncs the zero-state active-tab delayed attachment with panel/tab state.
  void UpdateImplicitTabContext();
  // Injects `TAB_PICKER` (`is_active = true`) when eligible tabs exist, or
  // sends `INJECT_INPUT` (`is_active = false`) to hide the tab picker when no
  // eligible tabs exist.
  void UpdateTabPickerVisibility();
  // Runs `on_tab_context_updated_cb` on every bound extension frame.
  void NotifyExtensionFramesTabContextUpdated();
  // Unblocks `url` and clears `implicit_tab_` when manually attaching a tab.
  void OnManualTabContextAdded(const GURL& url, SessionID tab_session_id);
  std::optional<tabs::TabHandle> GetAutoSuggestedTabHandle() const;
  void SetAutoSuggestedTabForTesting(tabs::TabHandle handle) {
    implicit_tab_ = ImplicitTab{
        .token = base::UnguessableToken::Create(),
        .handle = handle,
    };
  }
  // Removes the current implicit tab if still attached; returns true if
  // removed.
  bool RemoveImplicitTabContext();
  // Clears any pending microphone grant or audio capture submit authorization.
  void ResetAudioCapture();
  void PreservePreStagedContext();

  struct PendingImageContext {
    std::string file_name;
    std::string mime_type;
    std::string bytes;
  };
  void SetPendingImageContext(std::string file_name,
                              std::string mime_type,
                              std::string bytes) {
    pending_image_context_ = PendingImageContext{
        std::move(file_name), std::move(mime_type), std::move(bytes)};
  }
  std::optional<PendingImageContext> TakePendingImageContext() {
    return std::exchange(pending_image_context_, std::nullopt);
  }

  // Associates `tab_session_id` with the task, if any, so the task knows which
  // tabs have been attached as context.
  void AssociateTabWithTask(SessionID tab_session_id);
  // Asks the browser window's ActiveTaskContextProvider to recompute the
  // active task context (e.g. tab underlines) after context was removed.
  void RefreshActiveTaskContext();

  BrowserWindowInterface* GetBrowserWindowInterface() const;

  using SearchMessageDispatcherForTesting =
      base::RepeatingCallback<void(const lens::ClientToSearchMessage&)>;
  void SetSearchMessageDispatcherForTesting(
      SearchMessageDispatcherForTesting dispatcher) {
    search_message_dispatcher_for_testing_ = std::move(dispatcher);
  }
  // Recreates `query_contextualizer_` with `service`.
  void SetContextualTasksServiceForTesting(ContextualTasksService* service);

  base::WeakPtr<ContextualTasksWebContentsUserData> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // Tabs are identified in two ID spaces that must not be mixed:
  // - `tabs::TabHandle`: what the WebUI and mojo APIs (e.g.
  //   `searchbox::mojom::PageHandler::AddTabContext()`) pass as `tab_id`. It
  //   no longer resolves to a tab once the tab is closed.
  // - `SessionID`: what `ContextualSearchSessionHandle` (e.g.
  //   `contextual_search::TabInfo::tab_id`) and `ContextualTasksService` are
  //   keyed by. It stays valid after the tab is closed.
  // The functions below are the only place where a tab ID is translated from
  // one space to the other without an open tab. The two types do not convert
  // to or compare with each other, so mixing them up fails to compile.
  //
  // Records that `tab_handle` and `session_tab_id` identify the same tab, so
  // that the tab can still be translated after it is closed.
  void RecordTabIdMapping(tabs::TabHandle tab_handle, SessionID session_tab_id);
  std::optional<SessionID> GetSessionTabIdForTabHandle(
      tabs::TabHandle tab_handle) const;
  std::optional<tabs::TabHandle> GetTabHandleForSessionTabId(
      SessionID session_tab_id) const;
  // Resolves `session_tab_id` to its `TabHandle` by checking existing tab ID
  // mappings, scanning open tabs in the browser window, and falling back to
  // `SessionMappedTabHandleFactory` for live tabs in the same `Profile`
  // (recording the mapping when found). Returns `std::nullopt` if no matching
  // tab handle exists.
  std::optional<tabs::TabHandle> ResolveAndRecordTabHandleForSessionTabId(
      SessionID session_tab_id);
  const base::flat_map<tabs::TabHandle, SessionID>& tab_handle_to_session_id()
      const {
    return tab_handle_to_session_id_;
  }

  void AppendTabContextsToOnSubmitQueryResponseForTesting(
      lens::ClientToSearchMessage* response_message,
      contextual_search::ContextualSearchSessionHandle* session_handle,
      std::optional<base::UnguessableToken> overlay_token);

 private:
  enum class InjectedInputType {
    kContextLibrary,
    kLensChip,
    kTabPicker,
  };
  struct PageSearchState;
  class SubmitInteractionTracker;

  explicit ContextualTasksWebContentsUserData(content::WebContents* contents);
  friend class content::WebContentsUserData<ContextualTasksWebContentsUserData>;

  void SendInjectChromeInput(InjectedInputType type, bool is_active);
  void SendMountContextLibrary();
  void UpdateContextLibraryInputState();
  void UpdateContextLibraryState(int32_t tab_count);
  void SubscribeToInputStateModel(
      base::WeakPtr<contextual_search::InputStateModel> model);
  void OnInputStateChanged(const omnibox::InputState& state);
  void OnSessionChanged(
      contextual_search::ContextualSearchSessionHandle* session_handle);
  bool MaybeRefreshTabContextSubscription(
      contextual_search::ContextualSearchSessionHandle* session_handle);
  void OnTabContextUpdated(const contextual_search::TabContextState& state);
  void ObserveContextController(
      contextual_search::ContextualSearchContextController* controller);
  ContextState ComputeContextState();
  void UpdateContextState();
  std::vector<lens::AddedContext> ComputeSuggestInputContexts();
  void UpdateSuggestInputs();
  void RecordTimeToHandshakeComplete();
  // Returns the active tab to recontextualize on submit, unless the query has
  // a visual selection (`overlay_token`) or the tab was deselected. Like
  // `GetPendingDelayedTabs()`, returns `QueryContextualizer::TabId`s.
  std::vector<int32_t> GetTabsToRecontextualize(
      contextual_search::ContextualSearchSessionHandle& session_handle,
      const std::optional<base::UnguessableToken>& overlay_token);
  // Returns the delayed tabs in `session_handle` to upload on submit.
  std::vector<int32_t> GetPendingDelayedTabs(
      contextual_search::ContextualSearchSessionHandle& session_handle);
  // Returns true once the `WebContents` begins teardown (`IsBeingDestroyed()`)
  // or after `WebContentsObserver::ResetWebContents()` clears `web_contents()`
  // ahead of `SupportsUserData::~SupportsUserData()`.
  bool IsWebContentsBeingDestroyed() const;
  // Marks `pending_submit_` as contextualized once `query_contextualizer_`
  // finishes and attempts to complete the submission.
  void OnSubmitQueryContextualized();
  // Posts `on_submit_query_response` if `pending_submit_` has finished
  // contextualizing and no selected tabs still have in-flight uploads in
  // `pending_context_uploads_`.
  void MaybeFinishPendingSubmit();
  void OnPageContextIneligible();
  void OnPageChanged(bool is_zero_state);
  void HandleUpdateThreadTitle(
      const lens::SearchToClientMessage_UpdateThreadTitle& message);
  void AppendTabContextsToOnSubmitQueryResponse(
      lens::ClientToSearchMessage* response_message,
      contextual_search::ContextualSearchSessionHandle* session_handle,
      const std::optional<base::UnguessableToken>& overlay_token);
  std::vector<lens::AddedContext> GetLensAddedContexts(
      std::optional<base::UnguessableToken>& overlay_token,
      std::string_view query_text);
  // Returns true if the tab identified by `tab_id` / `tab_url` / `tab_title`
  // has been explicitly deselected (or had its auto-suggested chip dismissed
  // without being re-attached) for the upcoming submission.
  bool IsTabDeselectedForSubmission(
      const contextual_search::ContextualSearchSessionHandle& session_handle,
      SessionID tab_id,
      const GURL& tab_url,
      std::string_view tab_title);
#if !BUILDFLAG(IS_ANDROID)
  tabs::TabInterface* GetActiveBrowserTab();
  void SyncVisualSelectionCacheWithModel();
  void CacheVisualSelectionState();
  void InvalidateVisualSelectionState();
  void ClearVisualSelectionState();
  bool IsVisualSelectionInvalidated();
  std::optional<contextual_search::FileInfo> FindLensFileInfo(
      contextual_search::ContextualSearchSessionHandle& session_handle,
      std::optional<base::UnguessableToken> candidate_token) const;
#endif
  void DispatchSerializedSearchMessage(
      const std::vector<uint8_t>& message_bytes);
  PageSearchState& GetPrimaryPageSearchState();
  const PageSearchState* GetPrimaryPageSearchState() const;
  // Returns true if both the profile allows sharing tab context and the
  // current page's server handshake did not disable the `TABS` capability.
  bool CanShareTabsForCurrentPage() const;
  // Returns true if `CONTEXT_LIBRARY` should be mounted in the AIM input plate
  // (either because the session has tabs to show or Smart Tab Sharing is
  // active).
  bool ShouldMountContextLibrary(int32_t tab_count);
  // Returns true if any open tab in the browser window is eligible to be shown
  // in the tab picker, or if the session already has tabs that the tab picker
  // lists so that they can be deselected.
  bool HasEligibleTabsForTabPicker() const;
  // Visits each deduplicated tab displayed in the context library (attached
  // tabs newest-first, followed by restored tabs newest-first). `tab_handle` is
  // `std::nullopt` if the tab's `SessionID` does not resolve to a `TabHandle`.
  // No-ops when tab sharing is unavailable or Smart Tab Sharing is active.
  void ForEachContextLibraryTab(
      const contextual_search::TabContextState& state,
      base::FunctionRef<void(const contextual_search::TabInfo&,
                             std::optional<tabs::TabHandle> tab_handle,
                             bool is_restored)> callback);
  // Returns true if `session_id` / `url` / `title` is eligible to be attached
  // as the implicit tab and is not already represented in task or session
  // context.
  bool CanAttachImplicitTab(
      contextual_search::ContextualSearchSessionHandle& session_handle,
      SessionID session_id,
      const GURL& url,
      const std::string& title);
  // Replaces the current implicit tab with `active_tab` when its URL or title
  // differs from the existing entry. Returns true if context changed.
  bool AttachOrUpdateImplicitTab(
      BrowserWindowInterface* browser_window,
      contextual_search::ContextualSearchSessionHandle& session_handle,
      tabs::TabInterface& active_tab,
      SessionID session_id,
      const GURL& url,
      const std::string& title);
  // Dispatches any extension-frame update queued during deferral and, when
  // `should_flush` is true, refreshes the input model, context library, and
  // active task context.
  void FlushDeferredTabContextUpdates(bool should_flush);

  struct ImplicitTab {
    base::UnguessableToken token;
    tabs::TabHandle handle;
  };
  std::optional<ImplicitTab> implicit_tab_;
  // Suppresses synchronous `OnTabContextUpdated()` and intermediate
  // notification dispatches during multi-step tab context mutations so callers
  // emit a single update once the mutation completes.
  bool defer_tab_context_updates_ = false;
  // Tracks whether `NotifyExtensionFramesTabContextUpdated()` was requested
  // while `defer_tab_context_updates_` was active.
  bool pending_extension_frame_tab_context_update_ = false;
  base::flat_set<GURL> dismissed_implicit_urls_;
  bool preserve_prestaged_context_ = false;
  bool has_unsubmitted_query_ = false;
  std::optional<PendingImageContext> pending_image_context_;
  base::RepeatingClosureList zero_state_callbacks_;
  base::RepeatingClosureList thread_title_callbacks_;

  base::flat_map<base::UnguessableToken,
                 std::unique_ptr<contextual_search::InputStateModel>>
      input_state_models_;
  base::WeakPtr<contextual_search::InputStateModel> last_active_model_;
  base::WeakPtr<contextual_search::InputStateModel> subscribed_model_;
  base::CallbackListSubscription input_state_subscription_;
  base::CallbackListSubscription session_changed_subscription_;
  base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
      subscribed_session_handle_;
  base::CallbackListSubscription tab_context_subscription_;
  base::WeakPtr<contextual_search::ContextualSearchContextController>
      observed_controller_;

#if !BUILDFLAG(IS_ANDROID)
  uint64_t cached_lens_crop_sequence_ = 0;
  std::optional<base::UnguessableToken> visual_selection_overlay_token_;
  std::optional<contextual_search::FileInfo> visual_selection_file_info_;
  std::optional<SessionID> visual_selection_tab_session_id_;
  std::optional<GURL> visual_selection_tab_url_;
  std::optional<std::string> visual_selection_tab_title_;
  base::WeakPtr<content::Page> visual_selection_source_page_;
  bool has_visual_selection_source_page_ = false;
  bool visual_selection_invalidated_ = false;
#endif

  // A pending task associated with this web contents.
  std::optional<base::Uuid> pending_task_id_;
  std::optional<base::Uuid> task_id_;

  std::vector<ExtensionFrameInfo> extension_frames_;
  base::flat_set<base::UnguessableToken> pending_context_uploads_;
  base::flat_set<base::UnguessableToken> failed_context_uploads_;

  std::unique_ptr<SubmitInteractionTracker> submit_interaction_tracker_;

  // Uploads delayed tabs and recontextualizes the active tab on submit.
  std::unique_ptr<DesktopQueryContextualizerDelegate>
      query_contextualizer_delegate_;
  std::unique_ptr<QueryContextualizer> query_contextualizer_;
  struct PendingSubmit {
    PendingSubmit(std::string query_text,
                  std::vector<lens::AddedContext> lens_added_contexts,
                  std::optional<base::UnguessableToken> overlay_token);
    PendingSubmit(PendingSubmit&&) noexcept;
    PendingSubmit& operator=(PendingSubmit&&) noexcept;
    ~PendingSubmit();

    std::string query_text;
    std::vector<lens::AddedContext> lens_added_contexts;
    std::optional<base::UnguessableToken> overlay_token;
    bool contextualized = false;
  };
  // State for an in-flight query submission while waiting for
  // `query_contextualizer_` (`contextualized == false`) and any in-flight
  // manual tab uploads in `pending_context_uploads_` (`contextualized ==
  // true`). Populated in `HandleOnSubmitQueryRequest()` and cleared when
  // `MaybeFinishPendingSubmit()` posts `on_submit_query_response` or when input
  // plate state is reset (e.g. `ClearInputPlateState()`).
  std::optional<PendingSubmit> pending_submit_;

  // Maps each tab's `TabHandle` to its `SessionID` so closed tabs can still be
  // resolved when deleting tab context or removing underlines.
  base::flat_map<tabs::TabHandle, SessionID> tab_handle_to_session_id_;

  SearchMessageDispatcherForTesting search_message_dispatcher_for_testing_;

  base::ScopedObservation<ContextualTasksService,
                          ContextualTasksService::Observer>
      contextual_tasks_service_observation_{this};

  base::WeakPtrFactory<ContextualTasksWebContentsUserData> weak_ptr_factory_{
      this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_WEB_CONTENTS_USER_DATA_H_
