// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_EXTENSION_HANDLER_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_EXTENSION_HANDLER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/contextual_tasks.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_types.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/speech/speech_audio_level_observer.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/permissions/permission_prompt_observer.h"
#include "content/public/browser/document_user_data.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "ui/webui/resources/js/tracked_element/tracked_element.mojom-forward.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_tab_favicon_helper.h"
#endif

// Handles Mojo connection requests from the Contextual Tasks extension
// document, implementing composebox and searchbox page handler interfaces.

namespace omnibox {
struct InputState;
}  // namespace omnibox

namespace contextual_search {
class ContextualSearchSessionHandle;
class InputStateModel;
struct TabContextState;
}  // namespace contextual_search

namespace contextual_tasks {
class ContextualTasksWebContentsUserData;
}  // namespace contextual_tasks

namespace ui {
class TrackedElementHandler;
}  // namespace ui

class BrowserWindowInterface;
class LensSearchController;
class ContextualTasksExtensionHandler
    : public content::DocumentUserData<ContextualTasksExtensionHandler>,
      public contextual_tasks::mojom::ExtensionPageHandlerFactory,
      public contextual_tasks::mojom::ExtensionPageHandler,
      public composebox::mojom::PageHandlerFactory,
      public composebox::mojom::PageHandler,
      public searchbox::mojom::PageHandler,
      public permissions::PermissionPromptObserver::Observer,
      public speech::SpeechAudioLevelObserver::Observer {
 public:
  ~ContextualTasksExtensionHandler() override;

  void OnLensOverlayStateChanged(bool is_showing);

  // permissions::PermissionPromptObserver::Observer:
  void OnPermissionPromptChanged(bool is_showing,
                                 const gfx::Size& prompt_size) override;

  // speech::SpeechAudioLevelObserver::Observer:
  void OnSpeechAudioLevelChanged(float level) override;

  void BindContextualTasksFactory(
      mojo::PendingReceiver<
          contextual_tasks::mojom::ExtensionPageHandlerFactory> receiver);

  void BindTrackedElementHandler(
      mojo::PendingReceiver<tracked_element::mojom::TrackedElementHandler>
          receiver);

  // contextual_tasks::mojom::ExtensionPageHandlerFactory:
  void CreateExtensionPageHandler(
      mojo::PendingRemote<contextual_tasks::mojom::ExtensionPage> page,
      mojo::PendingReceiver<contextual_tasks::mojom::ExtensionPageHandler>
          receiver) override;

  // contextual_tasks::mojom::ExtensionPageHandler:
  void SetTaskId(const base::Uuid& uuid) override;
  void OnWebviewMessage(const std::vector<uint8_t>& message,
                        const std::optional<std::string>& document_id) override;
  void GetHandshakeMessage(const std::optional<std::string>& document_id,
                           GetHandshakeMessageCallback callback) override;
  void GetLensCropPreview(GetLensCropPreviewCallback callback) override;
  void RemoveLensCrop() override;
  void OpenDogfoodFeedback() override;

  base::WeakPtr<contextual_search::InputStateModel>
  GetOrCreateInputStateModelForTesting() {
    return GetOrCreateInputStateModel();
  }
  void OnLensThumbnailCreatedForTesting(const std::string& thumbnail_uri) {
    OnLensThumbnailCreated(thumbnail_uri);
  }
  std::optional<base::UnguessableToken> GetLensOverlayTokenForTesting() {
    return GetLensOverlayToken();
  }

  void BindComposeboxFactory(
      mojo::PendingReceiver<composebox::mojom::PageHandlerFactory> receiver);

  // composebox::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingReceiver<composebox::mojom::PageHandler> receiver,
      mojo::PendingRemote<searchbox::mojom::Page> searchbox_page,
      mojo::PendingReceiver<searchbox::mojom::PageHandler> searchbox_handler)
      override;

  // composebox::mojom::PageHandler:
  void HandleLensButtonClick() override;
  void SetSmartTabSharingActive(bool active) override;
  void GetSmartTabSharingActive(
      GetSmartTabSharingActiveCallback callback) override;

  // composebox::mojom::PageHandler stubs:
  void FocusChanged(bool focused) override;
  void StartPlatformVoiceRecognition() override;
  void HandleFileUpload(bool is_image) override;
  void NavigateUrl(const GURL& url) override;
  void CloseLensOverlayFromWebUI(
      composebox::mojom::LensOverlayDismissalSource dismissal_source) override;
  void NotifyComposeboxQuerySubmittedWithContext() override;
  void CanShowNextboxAnimation(
      CanShowNextboxAnimationCallback callback) override;
  void RecordNextboxAnimationImpression(bool shown) override;
  void OnContextMenuOpened() override;

  // searchbox::mojom::PageHandler:
  void SubmitQuery(const std::string& query_text,
                   uint8_t mouse_button,
                   bool alt_key,
                   bool ctrl_key,
                   bool meta_key,
                   bool shift_key,
                   bool is_voice_search) override;

  void SetActiveToolMode(omnibox::ToolMode tool, bool is_set_by_aim) override;
  void SetActiveModelMode(omnibox::ModelMode model,
                          bool is_set_by_aim) override;

  // These are stubs required to implement searchbox::mojom::PageHandler
  // (which is shared with Realbox) but are not used by the extension
  // composebox.
  void OnFocusChanged(bool focused) override;
  void QueryAutocomplete(int32_t query_id,
                         std::optional<int32_t> tab_id,
                         const std::u16string& input,
                         bool prevent_inline_autocomplete,
                         uint32_t cursor_position,
                         omnibox::SuggestInventory suggest_inventory,
                         bool is_on_focus,
                         const std::string& keyword,
                         searchbox::mojom::InputMethod input_method) override;
  void StopAutocomplete(bool clear_result) override;
  void OpenAutocompleteMatch(uint32_t result_sequence_id,
                             uint8_t line,
                             const GURL& url,
                             bool are_matches_showing,
                             uint8_t mouse_button,
                             searchbox::mojom::ActionModifiersPtr modifiers,
                             bool via_keyboard) override;
  void SetSmartComposeStats(
      searchbox::mojom::SmartComposeStatsPtr smart_compose_stats) override;
  void SetPopupSelection(
      searchbox::mojom::OmniboxPopupSelectionPtr selection) override;
  void OpenPopupSelection(
      uint32_t result_sequence_id,
      searchbox::mojom::OmniboxPopupSelectionPtr selection,
      searchbox::mojom::ActionModifiersPtr modifiers) override;
  void OpenPopupSelectionWithDisposition(
      uint32_t result_sequence_id,
      searchbox::mojom::OmniboxPopupSelectionPtr selection,
      ui::mojom::WindowOpenDisposition disposition) override;
  void OnNavigationLikely(
      uint8_t line,
      const GURL& url,
      omnibox::mojom::NavigationPredictor navigation_predictor) override;
  void DeleteAutocompleteMatch(uint8_t line, const GURL& url) override;
  void ActivateKeyword(
      uint8_t line,
      const GURL& url,
      base::TimeTicks match_selection_timestamp,
      searchbox::mojom::KeywordActivationMethod activation_method) override;
  void ExecuteAction(uint8_t line,
                     uint8_t action_index,
                     const GURL& url,
                     base::TimeTicks match_selection_timestamp,
                     uint8_t mouse_button,
                     bool alt_key,
                     bool ctrl_key,
                     bool meta_key,
                     bool shift_key) override;
  void GetCyclingPlaceholderConfig(
      GetCyclingPlaceholderConfigCallback callback) override;
  void GetRecentTabs(GetRecentTabsCallback callback) override;
  void GetTabPreview(int32_t tab_id, GetTabPreviewCallback callback) override;
  void WaitForTabFaviconLoad(int32_t tab_id,
                             WaitForTabFaviconLoadCallback callback) override;
  void GetInputState(GetInputStateCallback callback) override;
  void ResetSmartTabSharing(ResetSmartTabSharingCallback callback) override;
  void NotifySessionStarted() override;
  void NotifySessionAbandoned() override;
  void AddFileContext(searchbox::mojom::SelectedFileInfoPtr file_info,
                      mojo_base::BigBuffer file_bytes,
                      AddFileContextCallback callback) override;
  void AddTabContext(int32_t tab_id,
                     bool delay_upload,
                     searchbox::mojom::TabAttachmentSource source,
                     AddTabContextCallback callback) override;
  void DeleteContext(const base::UnguessableToken& file_token,
                     bool from_automatic_chip) override;
  void DeleteTabContext(int32_t tab_id) override;
  void ClearFiles(bool should_block_auto_suggested_tabs) override;
  void OpenLensSearch() override;
  void RecordToolSelectionAction(omnibox::ToolMode tool) override;
  void RecordModelSelectionAction(omnibox::ModelMode model) override;
  void ActivateMetricsFunnel(const std::string& funnel_name) override;
  void GetDriveDisclaimerStatus(
      GetDriveDisclaimerStatusCallback callback) override;
  void OnDriveDisclaimerAccepted() override;
  void OnDriveUploadClicked(OnDriveUploadClickedCallback callback) override;
  void OpenProfilePicker() override;
  void ShowScreenshotMenu(const gfx::Rect& anchor_rect) override;
  void GetPageClassification(GetPageClassificationCallback callback) override;
  void OnThumbnailRemoved() override;
  void StartScreenshare(bool prefer_entire_screen,
                        StartScreenshareCallback callback) override;
  void CaptureRegionScreenshot(
      CaptureRegionScreenshotCallback callback) override;
  void DismissFre(searchbox::mojom::FreStage stage) override {}
  void RecordFreImpression(searchbox::mojom::FreStage stage) override {}
  void ShowHotkeyDropdown(const gfx::Rect& anchor_bounds,
                          ShowHotkeyDropdownCallback callback) override;
  void OpenHotkeySettings() override {}
  void OnEscapePressed() override {}

 private:
  friend class content::DocumentUserData<ContextualTasksExtensionHandler>;
  explicit ContextualTasksExtensionHandler(content::RenderFrameHost* rfh);
  DOCUMENT_USER_DATA_KEY_DECL();

  contextual_tasks::ContextualTasksWebContentsUserData*
  GetOrCreateWebContentsUserData() const;
  BrowserWindowInterface* GetBrowserWindowInterface() const;
  bool IsEmbeddedInSidePanel() const;

  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateContextualSessionHandle();
  std::optional<base::UnguessableToken> GetLensOverlayToken();
#if !BUILDFLAG(IS_ANDROID)
  LensSearchController* GetLensSearchController() const;
#endif

  void InitializeInputStateModel();
  void OnInputStateChanged(const omnibox::InputState& state);
  base::WeakPtr<contextual_search::InputStateModel>
  GetOrCreateInputStateModel();
  void UpdateInputStateModelContext();
  void OnSessionChanged(
      contextual_search::ContextualSearchSessionHandle* session_handle);
  // Updates the tab context subscription callback if there is a new session.
  // Otherwise, return early.
  void MaybeRefreshTabContextSubscription(
      contextual_search::ContextualSearchSessionHandle* session_handle);
  // Sends tab context state as a tab list (of attached and restored tabs)
  // to the extension page. Duplicates are skipped.
  void SendTabContextToExtensionPage(
      const contextual_search::TabContextState& state);
  // Notifies the extension page of the current tab context when user data
  // changes.
  void OnTabContextUpdatedFromUserData();
  bool IsSmartTabSharingActive();
  // Triggers tab embedding pre-flighting for Smart Tab Sharing.
  void PreflightSmartTabSharingEmbeddings();
  void OnLensThumbnailCreated(const std::string& thumbnail_uri);
  void OnLensCropUpdated(const GURL& data_uri);

  mojo::Receiver<contextual_tasks::mojom::ExtensionPageHandlerFactory>
      contextual_tasks_factory_receiver_{this};
  mojo::Receiver<contextual_tasks::mojom::ExtensionPageHandler>
      contextual_tasks_handler_receiver_{this};
  mojo::Remote<contextual_tasks::mojom::ExtensionPage> contextual_tasks_page_;
  mojo::Receiver<composebox::mojom::PageHandlerFactory>
      composebox_factory_receiver_{this};
  mojo::Receiver<composebox::mojom::PageHandler> composebox_handler_receiver_{
      this};
  mojo::Receiver<searchbox::mojom::PageHandler> searchbox_handler_receiver_{
      this};

  mojo::Remote<searchbox::mojom::Page> searchbox_page_;

  base::WeakPtr<contextual_search::InputStateModel> input_state_model_;
  base::CallbackListSubscription input_state_subscription_;
  base::CallbackListSubscription session_changed_subscription_;
  base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
      subscribed_session_handle_;
  base::CallbackListSubscription tab_context_subscription_;

  base::ScopedObservation<permissions::PermissionPromptObserver,
                          permissions::PermissionPromptObserver::Observer>
      permission_prompt_observation_{this};
  base::ScopedObservation<speech::SpeechAudioLevelObserver,
                          speech::SpeechAudioLevelObserver::Observer>
      speech_audio_level_observation_{this};

  omnibox::ToolMode active_tool_ = omnibox::TOOL_MODE_UNSPECIFIED;
  omnibox::ModelMode active_model_ = omnibox::MODEL_MODE_UNSPECIFIED;

  std::unique_ptr<ui::TrackedElementHandler> tracked_element_handler_;
#if !BUILDFLAG(IS_ANDROID)
  ContextualSearchboxTabFaviconHelper tab_favicon_helper_;
#endif

  base::WeakPtrFactory<ContextualTasksExtensionHandler> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_EXTENSION_HANDLER_H_
