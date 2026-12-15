// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_CONTEXTUAL_SEARCHBOX_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_CONTEXTUAL_SEARCHBOX_HANDLER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_screenshare_controller.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_omnibox_client.h"
#include "components/contextual_search/contextual_search_context_controller.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/footprints/public/drive_disclaimer_controller.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_tasks/public/contextual_task_context.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/lens/contextual_input.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/composebox/composebox_query.mojom.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"

#if BUILDFLAG(IS_ANDROID)
#include "third_party/jni_zero/jni_zero.h"
#else
#include "chrome/browser/ui/views/drive_picker_host/drive_picker_result_handler.mojom.h"
#endif

class BrowserWindowInterface;
class Profile;
class ContextualSearchboxTabFaviconHelper;
class DrivePickerHostController;
class OmniboxPopupDeactivationBlocker;

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
class ComposeboxDriveSignInPromoController;
#endif

namespace content {
struct DesktopMediaID;
class NavigationHandle;
}

namespace contextual_tasks {
class ActiveTaskContextProvider;
class ContextualTasksContextService;
class DesktopQueryContextualizerDelegate;
class ContextualTasksUIInterface;
}  // namespace contextual_tasks

namespace lens {
struct ContextualInputData;
struct ImageEncodingOptions;
}  // namespace lens

namespace tabs {
class TabInterface;
}

// Callback type for getting the contextual search session handle.
// Used to allow WebUI controllers to provide session handles to WebUI handlers.
using GetSessionHandleCallback = base::RepeatingCallback<
    contextual_search::ContextualSearchSessionHandle*()>;

class ContextualOmniboxClient : public SearchboxOmniboxClient {
 public:
  ContextualOmniboxClient(Profile* profile, content::WebContents* web_contents);
  ~ContextualOmniboxClient() override;

  using GetSuggestInputsCallback = base::RepeatingCallback<
      std::optional<lens::proto::LensOverlaySuggestInputs>()>;
  void SetSuggestInputsCallback(GetSuggestInputsCallback callback) {
    suggest_inputs_callback_ = std::move(callback);
  }
  using HasPreviousSubmittedThreadContextCallback =
      base::RepeatingCallback<bool()>;
  using HasAutoSuggestedTabCallback = base::RepeatingCallback<bool()>;
  void SetHasPreviousSubmittedThreadContextCallback(
      HasPreviousSubmittedThreadContextCallback callback) {
    has_previous_submitted_thread_context_callback_ = std::move(callback);
  }
  void SetHasAutoSuggestedTabCallback(HasAutoSuggestedTabCallback callback) {
    has_auto_suggested_tab_callback_ = std::move(callback);
  }

  bool HasPreviousSubmittedThreadContext() const override;
  bool HasAutoSuggestedTab() const override;

  std::optional<lens::proto::LensOverlaySuggestInputs>
  GetLensOverlaySuggestInputsForTesting() const {
    return GetLensOverlaySuggestInputs();
  }

 protected:
  std::optional<lens::proto::LensOverlaySuggestInputs>
  GetLensOverlaySuggestInputs() const override;

 private:
  GetSuggestInputsCallback suggest_inputs_callback_;
  HasPreviousSubmittedThreadContextCallback
      has_previous_submitted_thread_context_callback_;
  HasAutoSuggestedTabCallback has_auto_suggested_tab_callback_;
};

// This just allows declaration in class to avoid cluttering global namespace.
#define DECLARE_FEATURE(feature) static constinit const base::Feature feature

// Abstract class that extends the SearchboxHandler and implements all methods
// shared between the composebox and realbox to support contextual search.
class ContextualSearchboxHandler
    : public contextual_search::ContextualSearchContextController::
          ContextUploadStatusObserver,
      public SearchboxHandler,
      public TabListInterfaceObserver,
      public ContextualSearchboxScreenshareController::Host
#if !BUILDFLAG(IS_ANDROID)
    ,
      public drive_picker_host::mojom::DrivePickerResultHandler
#endif
{
 public:
  using RecontextualizeTabCallback = base::OnceCallback<void(bool)>;

  ContextualSearchboxHandler(
      mojo::PendingReceiver<searchbox::mojom::PageHandler>
          pending_searchbox_handler,
      mojo::PendingRemote<searchbox::mojom::Page> pending_page,
      Profile* profile,
      content::WebContents* web_contents,
      std::unique_ptr<OmniboxClient> client,
      GetSessionHandleCallback get_session_callback,
      ContextualSearchboxScreenshareController::Delegate* screenshare_delegate =
          nullptr);

  ~ContextualSearchboxHandler() override;

  virtual void SetAimButtonVisible(bool visible) {}

  // searchbox::mojom::PageHandler:
  void NotifySessionStarted() override;
  void NotifySessionAbandoned() override;
  void AddFileContext(searchbox::mojom::SelectedFileInfoPtr file_info,
                      mojo_base::BigBuffer file_bytes,
                      AddFileContextCallback callback) override;
  void AddTabContext(int32_t tab_id,
                     bool delay_upload,
                     searchbox::mojom::TabAttachmentSource source,
                     AddTabContextCallback callback) override;
  void OnDriveUploadClicked(OnDriveUploadClickedCallback callback) override;

  void DeleteContext(const base::UnguessableToken& file_token,
                     bool from_automatic_chip) override;
  void DeleteTabContext(int32_t tab_id) override;
  void DeleteContextFromBrowser(const base::UnguessableToken& file_token,
                                bool from_automatic_chip);
  void ClearFiles(bool should_block_auto_suggested_tabs) override;
  void ClearFiles(bool should_block_auto_suggested_tabs, bool query_submitted);
  void SubmitQuery(const std::string& query_text,
                   uint8_t mouse_button,
                   bool alt_key,
                   bool ctrl_key,
                   bool meta_key,
                   bool shift_key,
                   bool is_voice_search) override;

  // Returns recent tabs from the tab list associated with
  // `browser_window_interface` sorted by recency. If `max_tab_suggestions` is
  // set, the result is capped to that number of tabs. If
  // `exclude_page_context_ineligible_tabs` is true, tabs known to be
  // page-context-ineligible (`kNotEligible`) are excluded. Tabs whose
  // `SessionID` is in `always_include_tab_ids` are included even if they are
  // internal, AI Mode or page-context-ineligible pages (e.g. an NTP tab
  // attached via Lens Overlay).
  static std::vector<searchbox::mojom::TabInfoPtr> GetRecentTabInfos(
      BrowserWindowInterface* browser_window_interface,
      std::optional<int> max_tab_suggestions = std::nullopt,
      const base::flat_set<SessionID>& always_include_tab_ids = {},
      bool exclude_page_context_ineligible_tabs = false);

  void GetRecentTabs(GetRecentTabsCallback callback) override;
  void GetTabPreview(int32_t tab_id, GetTabPreviewCallback callback) override;
  void WaitForTabFaviconLoad(int32_t tab_id,
                             WaitForTabFaviconLoadCallback callback) override;
  void GetInputState(GetInputStateCallback callback) override;
  void OpenAutocompleteMatch(uint32_t result_sequence_id,
                             uint8_t line,
                             const GURL& url,
                             bool are_matches_showing,
                             uint8_t mouse_button,
                             searchbox::mojom::ActionModifiersPtr modifiers,
                             bool via_keyboard) override;
  void SetSmartComposeStats(
      searchbox::mojom::SmartComposeStatsPtr smart_compose_stats) override;
  void GetDriveDisclaimerStatus(
      GetDriveDisclaimerStatusCallback callback) override;
  void OnDriveDisclaimerAccepted() override;
  void StartScreenshare(bool prefer_entire_screen,
                        StartScreenshareCallback callback) override;
  void CaptureRegionScreenshot(
      CaptureRegionScreenshotCallback callback) override;
  void ShowScreenshotMenu(const gfx::Rect& anchor_rect) override;
  bool CancelChromeDefaultPicker();
  // See `ContextualSearchboxScreenshareController`.
  void CaptureWindow(const content::DesktopMediaID& window,
                     StartScreenshareCallback callback);
  bool IsScreenshareInProgress() const;

  // ContextualSearchboxScreenshareController::Host:
  void UploadScreenshot(
      std::string file_name,
      std::string mime_type,
      mojo_base::BigBuffer file_bytes,
      std::optional<lens::ImageEncodingOptions> image_encoding_options,
      AddFileContextCallback callback) override;
  void AddFileContextToPage(
      const base::UnguessableToken& token,
      searchbox::mojom::SelectedFileInfoPtr file_info) override;
  void OnScreenshotMenuClosed() override;

  void SetScreenshareControllerForTesting(
      std::unique_ptr<ContextualSearchboxScreenshareController> controller) {
    screenshare_controller_ = std::move(controller);
  }
  ContextualSearchboxScreenshareController*
  screenshare_controller_for_testing() {
    return screenshare_controller_.get();
  }

  // Whether the page waits for the Drive picker, which runs for the browser
  // window that embeds the WebUI.
  bool IsDriveUploadPending() const {
    return !drive_upload_click_callback_.is_null();
  }

#if !BUILDFLAG(IS_ANDROID)
  bool has_drive_picker_deactivation_blocker_for_testing() const {
    return drive_picker_deactivation_blocker_ != nullptr;
  }
#endif
  void QueryAutocomplete(int32_t query_id,
                         std::optional<int32_t> tab_id,
                         const std::u16string& input,
                         bool prevent_inline_autocomplete,
                         uint32_t cursor_position,
                         omnibox::SuggestInventory suggest_inventory,
                         bool is_on_focus,
                         const std::string& keyword,
                         searchbox::mojom::InputMethod input_method) override;

#if !BUILDFLAG(IS_ANDROID)
  // drive_picker_host::mojom::DrivePickerResultHandler:
  void OnSelection(
      std::vector<drive_picker_host::mojom::DriveFilePtr> files) override;
  void OnCancel() override;
  void OnError(drive_picker_host::mojom::DrivePickerError error) override;
  void OnPickerLoaded() override;
#endif

  // Returns true if smart tab sharing is active for the current query.
  virtual bool IsSmartTabSharingActive() const;

#if !BUILDFLAG(IS_ANDROID)
  void SetSmartTabSharingActive(bool active) override;
  void GetSmartTabSharingActive(
      searchbox::mojom::PageHandler::GetSmartTabSharingActiveCallback callback)
      override;
  void ResetSmartTabSharing(
      searchbox::mojom::PageHandler::ResetSmartTabSharingCallback callback)
      override;
#endif

  // Returns the list of selected tab IDs that should be transferred.
  virtual std::vector<int32_t> GetSelectedTabIds() const;

  virtual bool SessionHandleHasPreviousSubmittedThreadContext();

  // Continues the process of adding tab context for a given `tab_id` belonging
  // to `profile_`. This method is used when a `context_token` has already been
  // generated (e.g., by a composebox handler's AddTabContext) and the tab
  // context needs to be associated with that specific token. This differs from
  // `AddTabContext` since `AddTabContext` generates a new context token
  // associated with a session handle. If `tab_id` does not resolve to a
  // contextualizable tab in `profile_`, removes `context_token` from the
  // session handle and fails via `callback`.
  void ContinueAddTabContext(int32_t tab_id,
                             bool delay_upload,
                             base::UnguessableToken context_token,
                             AddTabContextCallback callback);

  using SearchboxHandler::AddFileContextFromBrowser;

  // Called from browser code (e.g., Views-based file selector) to add file
  // context.
  void AddFileContextFromBrowser(
      std::string file_name,
      std::string mime_type,
      mojo_base::BigBuffer file_bytes,
      std::optional<lens::ImageEncodingOptions> image_encoding_options,
      AddFileContextCallback callback);

  // contextual_search::ContextUploadStatusObserver:
  void OnContextUploadStatusChanged(
      const base::UnguessableToken& context_token,
      lens::MimeType mime_type,
      contextual_search::ContextUploadStatus context_upload_status,
      const std::optional<contextual_search::ContextUploadErrorType>&
          error_type) override;

  // TabListInterfaceObserver:
  void OnTabAdded(TabListInterface& tab_list,
                  tabs::TabInterface* tab,
                  int index) override;
  void OnActiveTabChanged(TabListInterface& tab_list,
                          tabs::TabInterface* tab) override;
  void OnTabRemoved(TabListInterface& tab_list,
                    tabs::TabInterface* tab,
                    TabRemovedReason removed_reason) override;
  void OnTabListDestroyed(TabListInterface& tab_list) override;
  void OnAllTabsAreClosing(TabListInterface& tab_list) override;

  std::optional<lens::ContextualInputData> context_input_data() {
    return context_input_data_;
  }

  // Returns the contextual session session handle, or nullptr if none exists.
  // This function also resets the context controller that is being observed for
  // file upload status updates if different from the one that's current.
  contextual_search::ContextualSearchSessionHandle*
  GetContextualSessionHandle();

  std::vector<base::UnguessableToken> GetUploadedContextTokens();

  contextual_search::InputStateModel* input_state_model() {
    return input_state_model_.get();
  }

  // Resets `input_state_model_`.
  void ResetInputStateModel();

  // Drops the state tied to the browser window that embeds the WebUI: its tab
  // observations, tab underlines and pending tab context, the Drive picker,
  // and the input state model of its active tab. Called before the WebUI's
  // WebContents moves to another browser window, while the old window still
  // embeds it.
  void DetachFromBrowserWindow();

  // Observes the tabs of the browser window that now embeds the WebUI and
  // creates the input state model for its active tab. Called after the WebUI's
  // WebContents moved to that window.
  void AttachToBrowserWindow();

  void OnAimEligibilityChanged();
  void SetActiveToolMode(omnibox::ToolKey tool, bool is_set_by_aim) override;
  void RecordToolSelectionAction(omnibox::ToolKey tool) override;
  void SetActiveModelMode(omnibox::ModelKey model, bool is_set_by_aim) override;
  void RecordModelSelectionAction(omnibox::ModelKey model) override;
  void ActivateMetricsFunnel(const std::string& funnel_name) override;

  void OnInputStateChangedForTesting(
      const contextual_search::InputState& state) {
    OnInputStateChanged(state);
  }

  void set_screenshare_delegate_for_testing(
      ContextualSearchboxScreenshareController::Delegate* screenshare_delegate);

  // Turns on dynamic AIM fulfillment for each input state model this handler
  // uses. Called by the NTP and Omnibox popup when their feature is enabled.
  void EnableDynamicAimFulfillment();

  // Returns the input state model that a handler in `web_contents` uses for
  // `session_handle`, creating it if needed. For the Omnibox popup, that's the
  // model of the active tab.
  static base::WeakPtr<contextual_search::InputStateModel>
  GetOrCreateInputStateModelForSession(
      content::WebContents* web_contents,
      contextual_search::ContextualSearchSessionHandle& session_handle);

  // Returns the current input state, lazily initializing the underlying
  // `InputStateModel` if missing (e.g. if its weak pointer was invalidated
  // after window startup) or refreshing its identity state if present. Returns
  // a default `omnibox::InputState` when no model is available.
  omnibox::InputState GetValidInputState();

  // Map of context tokens (frontend) to tab IDs (backend);
  // used for determining which tabs to underline based on frontend changes, and
  // for sending `tabID`s to cobrowsing when going from an AIM entrypoint to
  // cobrowsing.
  std::map<base::UnguessableToken, int32_t> selected_tabs;

 protected:
  // SearchboxHandler:
  omnibox::InputState GetInputState() const override;
  std::string GetPreviousQuery() override;

  virtual void ProcessContextAndOpenUrl(
      GURL url,
      const ui::mojom::WindowOpenDisposition disposition);

  // Opens `url`. An override that navigates the tab hosting this handler must
  // do so with `OpenUrlAsync()`: that navigation can destroy `this`, and
  // callers keep using `this` after `OpenUrl()` returns.
  virtual void OpenUrl(GURL url,
                       const ui::mojom::WindowOpenDisposition disposition,
                       base::OnceCallback<void(content::NavigationHandle&)>
                           navigation_handle_callback);

  virtual contextual_tasks::ContextualTasksUIInterface*
  GetContextualTasksUiInterface();

  void ContextualizeQueryAndOpenUrl(
      const std::string& query_text,
      ui::mojom::WindowOpenDisposition disposition,
      omnibox::ChromeAimEntryPoint aim_entry_point,
      std::map<std::string, std::string> additional_params,
      bool is_voice_search);

  // When dynamic AIM fulfillment is enabled for this handler, opens AIM or the
  // Search results page as the input state model and `additional_params`
  // decide.
  void ComputeAndOpenQueryUrl(
      const std::string& query_text,
      ui::mojom::WindowOpenDisposition disposition,
      omnibox::ChromeAimEntryPoint aim_entry_point,
      std::map<std::string, std::string> additional_params,
      bool is_voice_search);

  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerBrowserTest,
                           CreateTabPreviewEncodingOptions_NotScaled);
  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerBrowserTestDSF2,
                           CreateTabPreviewEncodingOptions_Scaled);
  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerBrowserTest,
                           ResetInputStateModel);
  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerTest,
                           SubmitQuery_DelayUpload);
  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerTest,
                           SubmitQuery_TabAttachmentCount);
  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerTestTabsTest,
                           AddTabContext_DelayUpload);
  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerTestTabsTest,
                           AddTabContext_RecentTab);
  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerTestTabsTest,
                           DeleteContext_DelayUpload);
  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerTest,
                           OpenAutocompleteMatch_ZeroSuggestClick);
  FRIEND_TEST_ALL_PREFIXES(ContextualSearchboxHandlerTest,
                           OpenAutocompleteMatch_TypedSuggestNavigation);

  std::optional<lens::ImageEncodingOptions> CreateTabPreviewEncodingOptions(
      content::WebContents* web_contents);

  // Creates the image encoding options used for uploading images.
  static std::optional<lens::ImageEncodingOptions> CreateImageEncodingOptions();

  contextual_search::ContextualSearchMetricsRecorder* GetMetricsRecorder();

  raw_ptr<contextual_tasks::ContextualTasksService> contextual_tasks_service_;

  // Helper function that uploads the cached tab context if it exists.
  void UploadTabContext(
      const base::UnguessableToken& context_token,
      std::unique_ptr<lens::ContextualInputData> page_content_data);

  void UploadSnapshotTabContextIfPresent();

  // Returns suggest inputs from the contextual search session, or nullopt if
  // none exists.
  std::optional<lens::proto::LensOverlaySuggestInputs> GetSuggestInputs();

  // Records metrics for when a tab is added to the composebox.
  void RecordTabAddedMetric(tabs::TabInterface* const tab,
                            bool is_tab_suggestion_chip);

  virtual void InitializeInputStateModel();

  // Returns true if the user/profile is eligible for tab sharing (cobrowse)
  // in contextual search. Defaults to true. Subclasses (such as the side panel
  // composebox) may override this to enforce profile-level eligibility or to
  // return a cached value captured at initialization to prevent jarring UI
  // state changes mid-session.
  virtual bool IsContextualSearchTabSharingEligible() const;

  // Resolves `tab_id` and returns the tab only if it belongs to `profile_`.
  tabs::TabInterface* GetTabForProfile(int32_t tab_id);

  // Like `GetTabForProfile()`, but also returns null if the tab shows an
  // internal page. Use this to gate reads of the tab's contents (screenshots
  // and page context).
  tabs::TabInterface* GetShareableTabForProfile(int32_t tab_id);

  base::WeakPtr<contextual_search::InputStateModel>
  GetOrCreateInputStateModel();

  void UpdateTabListObservation(TabListInterface* tab_list);

  base::WeakPtr<contextual_search::InputStateModel> input_state_model_;

  void OnInputStateChanged(const contextual_search::InputState& state);

  base::CallbackListSubscription input_state_subscription_;

 private:
  // Helper to get the correct number of tab suggestions. Virtual so it
  // can be overridden for specific implementations.
  virtual int GetContextMenuMaxTabSuggestions();

  void OnGetTabPageContext(
      bool delay_upload,
      const base::UnguessableToken& context_token,
      std::unique_ptr<lens::ContextualInputData> page_content_data);

  struct TabContextFetch {
    int32_t tab_id = 0;
    base::WeakPtr<contextual_search::ContextualSearchSessionHandle> session;
    AddTabContextCallback add_tab_context_callback;
  };

  std::unique_ptr<TabContextFetch> TakeTabContextFetch(
      const base::UnguessableToken& context_token);
  void OnTabContextFetchTimeout(const base::UnguessableToken& context_token);
  void CancelTabContextFetch(const base::UnguessableToken& context_token);
  void CancelAllTabContextFetches();
  void ReleaseTabContextFetchResources(
      const base::UnguessableToken& context_token,
      const TabContextFetch& fetch);
  void ReportTabContextFetchFailure(
      const base::UnguessableToken& context_token);
  void RemoveSelectedTabState(const base::UnguessableToken& context_token);

  // Helper function that handles the caching of the tab context. Once it's
  // successfully cached, we notify the page that the file is uploaded.
  void SnapshotTabContext(
      const base::UnguessableToken& context_token,
      std::unique_ptr<lens::ContextualInputData> page_content_data);

  void OnPreviewReceived(GetTabPreviewCallback callback,
                         const SkBitmap& preview_bitmap);

  void ContextualizeQueryWithRelevantTabsAndOpenUrl(
      const std::string& query_text,
      ui::mojom::WindowOpenDisposition disposition,
      omnibox::ChromeAimEntryPoint aim_entry_point,
      std::map<std::string, std::string> additional_params,
      std::vector<base::WeakPtr<content::WebContents>> relevant_tabs);

  std::optional<base::Uuid> GetTaskId() const;

  std::optional<std::pair<base::UnguessableToken,
                          std::unique_ptr<lens::ContextualInputData>>>
      tab_context_snapshot_;

  std::unique_ptr<contextual_tasks::DesktopQueryContextualizerDelegate>
      desktop_delegate_;
  std::unique_ptr<contextual_tasks::QueryContextualizer> query_contextualizer_;

  class ActiveTabNavigationObserver;
  std::unique_ptr<ActiveTabNavigationObserver> active_tab_nav_observer_;

  void OnActiveTabNavigated();

  class AllTabNavigationObserver;
  std::vector<std::unique_ptr<AllTabNavigationObserver>> all_tab_nav_observers_;
  // Observes the tab list and the active tab of the browser window that
  // embeds the WebUI, if any.
  void ObserveEmbeddingWindowTabs();
  void UpdateAllTabNavigationObservers();
  void OnAnyTabNavigated(content::WebContents* web_contents);

  // Observes tabs last reported to the page as loading, so the page can be
  // told to refresh when they finish (see `TabInfo.is_loading`).
  class TabLoadStopObserver;
  void UpdateTabLoadStopObservers(
      const std::vector<searchbox::mojom::TabInfoPtr>& tab_infos);
  void OnTabStoppedLoading();

  std::vector<std::unique_ptr<TabLoadStopObserver>> tab_load_stop_observers_;
  raw_ptr<contextual_tasks::ContextualTasksContextService>
      contextual_tasks_context_service_;

  // The context controller this searchbox is listening to for file upload
  // status updates.
  base::WeakPtr<contextual_search::ContextualSearchContextController>
      context_controller_;

  std::optional<lens::ContextualInputData> context_input_data_;

  // Callback to get the contextual session handle from WebUI controller.
  GetSessionHandleCallback get_session_callback_;

  base::flat_map<base::UnguessableToken, std::unique_ptr<TabContextFetch>>
      pending_tab_context_fetches_;

  base::ScopedObservation<TabListInterface, TabListInterfaceObserver>
      tab_list_observation_{this};

  std::unique_ptr<ContextualSearchboxTabFaviconHelper> tab_favicon_helper_;
  base::CallbackListSubscription aim_eligibility_subscription_;

  // Passes the server SRP input mode from `AimEligibilityService` to the
  // `InputStateModel` if dynamic AIM fulfillment is enabled.
  void UpdateServerSrpInputMode();

  // Whether `EnableDynamicAimFulfillment()` was called.
  bool dynamic_aim_fulfillment_enabled_ = false;

 protected:
  std::optional<bool> smart_tab_sharing_active_for_thread_;
  std::optional<bool> last_sent_smart_tab_sharing_active_;
  bool has_incremented_sts_activation_count_ = false;

  // Gets the `ActiveTaskContextProvider` to update tab underlines.
  contextual_tasks::ActiveTaskContextProvider* GetActiveTaskContextProvider();

  // Cleans up the drive picker controller and result handler receiver.
  // Declared virtual to allow subclasses (such as OmniboxEverywhereHandler) to
  // hook into the cleanup lifetime and coordinate widget focus/dismissal state.
  virtual void CleanupDrivePicker();

  // Updates `input_state_model_` with platform-specific Drive picker
  // availability.
  void UpdateDrivePickerAvailability();

#if BUILDFLAG(IS_ANDROID)
  // Callback invoked when the user finishes picking files in the Android Drive
  // picker.
  void OnDriveFilesPicked(const jni_zero::JavaRef<jobject>& j_files);
  // Registers picked Drive files for upload and replies to the WebUI callback.
  void ProcessPickedDriveFiles(
      const std::vector<
          contextual_search::ContextualSearchSessionHandle::DriveUploadParams>&
          files);
  void CancelAndroidDrivePicker();
#else
  // Returns true if the user is signed in to the primary account with a valid
  // refresh token that is not in a persistent error state.
  bool IsSignedInWithValidCredentials() const;
  void OnDrivePickerDisconnected();
#endif  // BUILDFLAG(IS_ANDROID)
  void UpdateDriveConsentPref(
      drive_picker::DriveDisclaimerController::DisclaimerStatus status);
  // Starts the Drive picker flow (or bails out if restricted/unavailable).
  void ShowDrivePicker(
      drive_picker::DriveDisclaimerController::DisclaimerStatus status);
  drive_picker::DriveDisclaimerController* GetDriveDisclaimerController();

  std::unique_ptr<drive_picker::DriveDisclaimerController>
      drive_disclaimer_controller_;

#if BUILDFLAG(IS_ANDROID)
  // The Java `DrivePickerBridge` while the Android Drive picker flow is open.
  jni_zero::ScopedJavaGlobalRef<jobject> drive_picker_bridge_;
#else
  mojo::Receiver<drive_picker_host::mojom::DrivePickerResultHandler>
      drive_picker_result_handler_receiver_{this};

  std::unique_ptr<DrivePickerHostController> drive_picker_controller_;

  // Keeps the AIM popup open while the Google Drive picker is active.
  std::unique_ptr<OmniboxPopupDeactivationBlocker>
      drive_picker_deactivation_blocker_;

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::unique_ptr<ComposeboxDriveSignInPromoController>
      composebox_drive_signin_promo_controller_;
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
#endif  // BUILDFLAG(IS_ANDROID)

  std::unique_ptr<ContextualSearchboxScreenshareController>
      screenshare_controller_;
  OnDriveUploadClickedCallback drive_upload_click_callback_;

  base::WeakPtrFactory<ContextualSearchboxHandler> weak_ptr_factory_{this};
};
#endif  // CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_CONTEXTUAL_SEARCHBOX_HANDLER_H_
