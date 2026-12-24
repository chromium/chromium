// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_OMNIBOX_COMPOSEBOX_QUERY_CONTROLLER_BRIDGE_H_
#define CHROME_BROWSER_ANDROID_OMNIBOX_COMPOSEBOX_QUERY_CONTROLLER_BRIDGE_H_

#include <jni.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <utility>

#include "base/android/jni_string.h"
#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/unguessable_token.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_composebox_handler_interface.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/android/omnibox/jni_headers/ComposeboxQueryControllerBridge_shared_jni.h"
#include "components/contextual_search/contextual_search_context_controller.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/internal/composebox_query_controller.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/lens/proto/server/lens_overlay_response.pb.h"
#include "components/omnibox/common/input_state.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}  //  namespace content

namespace omnibox {
class AimEligibilityResponse;
}  // namespace omnibox

namespace optimization_guide::proto {
class PageContext;
}  // namespace optimization_guide::proto

class Profile;

class ComposeboxQueryControllerBridge
    : public ComposeboxQueryController::ContextUploadStatusObserver,
      public contextual_tasks::ContextualTasksComposeboxHandlerInterface,
      public contextual_tasks::QueryContextualizer::Delegate {
 public:
  explicit ComposeboxQueryControllerBridge(
      jni_zero::JavaRef<JComposeboxQueryControllerBridge> java_obj,
      Profile* profile,
      content::WebContents* web_contents);
  ~ComposeboxQueryControllerBridge() override;
  void NotifySessionStarted();
  void NotifySessionAbandoned();
  std::string AddFile(JNIEnv* env,
                      const std::string& file_name,
                      const std::string& file_type,
                      jni_zero::JavaRef<JArray<int8_t>> file_data);
  std::string AddDriveFile(const std::string& drive_id,
                           const std::optional<std::string>& resource_key,
                           const std::string& file_name,
                           const std::string& mime_type);
  std::string AddTabContext(content::WebContents* web_contents,
                            bool is_suggested_tab);
  std::string AddTabContextFromCache(int64_t tab_id, bool is_suggested_tab);

  // Builds the URL to use for a navigation, supplementing the passed in URL
  // with additional parameters. This will do things such as include the current
  // tool (image gen, deep search, etc). The input state will be polled for this
  // information. This reduces client side knowledge of how to use tools (and
  // soon models), as the information of what parameters to add is coming from
  // the server. With dynamic AIM fulfillment, the URL goes to AI Mode or the
  // Search results page, as the input state model decides.
  void GetAimUrlFromInputState(GURL url,
                               base::OnceCallback<void(GURL)> callback);
  // Sets where `request_info` goes (AIM or SRP) and its params from `model`.
  // Without dynamic AIM fulfillment, it goes to AIM with the tool and model
  // params, as before.
  static void ApplyInputStateToRequest(
      contextual_search::InputStateModel* model,
      ComposeboxQueryController::CreateSearchUrlRequestInfo& request_info);
  // Enables dynamic AIM fulfillment on `InputStateModel` and sets its server
  // SRP input mode from `AimEligibilityResponse`. If the response has no SRP
  // input mode, `InputStateModel` uses the `srp_input_mode` feature param.
  static void EnableDynamicAimFulfillment(
      contextual_search::InputStateModel& model,
      const omnibox::AimEligibilityResponse& response);
  // Refreshes the server SRP input mode on `model` from `response` when dynamic
  // AIM fulfillment is enabled, clearing it to `std::nullopt` if `response` is
  // null or has no SRP input mode.
  static void UpdateServerSrpInputMode(
      contextual_search::InputStateModel& model,
      const omnibox::AimEligibilityResponse* response);
  void RemoveAttachment(const std::string& token);
  // Deletes `token` from `session_handle`, removing any orphaned entry from the
  // uploaded context token list when no controller `FileInfo` exists.
  static void RemoveAttachmentFromSession(
      contextual_search::ContextualSearchSessionHandle& session_handle,
      const base::UnguessableToken& token);
  bool IsFuseboxEligible();
  void SetActiveTool(omnibox::ToolKey tool_mode);
  void SetActiveModel(omnibox::ModelKey model_mode);
  // Enters AI Mode explicitly (e.g. from the AI Mode button). Leaving it needs
  // no separate call: clearing the model with `SetActiveModel()` does that.
  void EnterExplicitAimMode();

  std::unique_ptr<lens::proto::LensOverlaySuggestInputs>
  CreateLensOverlaySuggestInputs() const;

  // ComposeboxQueryController::ContextUploadStatusObserver:
  void OnContextUploadStatusChanged(
      const base::UnguessableToken& context_token,
      lens::MimeType mime_type,
      contextual_search::ContextUploadStatus context_upload_status,
      const std::optional<contextual_search::ContextUploadErrorType>&
          error_type) override;
  void OnControllerDestroyed() override;

  size_t GetAttachmentCount() const;

  // Returns the session's input state model, or null if not initialized.
  const contextual_search::InputStateModel* input_state_model() const {
    return input_state_model_.get();
  }

  static std::unique_ptr<ComposeboxQueryControllerBridge> CreateForTesting(
      Profile* profile,
      content::WebContents* web_contents);

  base::WeakPtr<ComposeboxQueryControllerBridge> AsWeakPtr();

  // contextual_tasks::ContextualTasksComposeboxHandlerInterface:
  void ResetInputStateModel() override;
  void UpdateSuggestedTabContext(
      const contextual_tasks::SuggestedTabInfo* suggested_tab) override;
  void OnTaskChanged() override;
  void InitializeInputStateModel() override;
  void UpdateStateFromUrl(const GURL& url) override;
  std::vector<int32_t> GetSelectedTabIds() const override;

  // contextual_tasks::QueryContextualizer::Delegate:
  GURL GetTabUrl(contextual_tasks::QueryContextualizer::TabId id) override;
  SessionID GetTabSessionId(
      contextual_tasks::QueryContextualizer::TabId id) override;
  void GetPageContext(
      contextual_tasks::QueryContextualizer::TabId id,
      base::OnceCallback<void(std::unique_ptr<lens::ContextualInputData>)>
          callback) override;
  bool IsTabValid(contextual_tasks::QueryContextualizer::TabId id) override;
  std::optional<lens::ImageEncodingOptions>
  GetTabViewportEncodingOptionsForQueryContextualizer() override;
  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateSessionHandleForQueryContextualizer() override;
  void GetRelevantTabsForQuery(
      const std::string& query_text,
      const std::vector<GURL>& attached_context_urls,
      base::OnceCallback<void(
          std::vector<contextual_tasks::QueryContextualizer::TabId>)> callback)
      override;

 protected:
  // Notifies the Java peer that a context upload status changed. Virtual so
  // unit tests can observe the call without a live Java object.
  virtual void NotifyJavaContextUploadStatusChanged(
      const base::UnguessableToken& context_token,
      contextual_search::ContextUploadStatus context_upload_status,
      contextual_search::ContextUploadErrorType error_type);
  void set_input_state_model_for_testing(
      std::unique_ptr<contextual_search::InputStateModel> input_state_model) {
    input_state_model_ = std::move(input_state_model);
  }

 private:
  friend class TestComposeboxQueryControllerBridge;

  // Constructor for unit tests that inject a session handle without JNI or
  // profile initialization.
  explicit ComposeboxQueryControllerBridge(
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle);

  void OnGetPageContentFromCache(
      const base::UnguessableToken& context_token,
      base::TimeTicks start_time,
      std::optional<optimization_guide::proto::PageContext> page_context);
  void StartTabContextUploadFlow(
      const base::UnguessableToken& context_token,
      std::optional<SessionID> tab_session_id,
      bool was_cached,
      base::TimeTicks start_time,
      std::unique_ptr<lens::ContextualInputData> page_content_data);
  // Marks `context_token` as finished capturing and posts resumption of any
  // deferred search URL request when no captures remain.
  void OnTabContextCaptureFinished(const base::UnguessableToken& context_token);
  void RunPendingSearchUrlRequest();
  void OnInputStateChanged(const contextual_search::InputState& state);
  // Refreshes `input_state_model_` identity state, config, and server SRP input
  // mode when AIM eligibility changes.
  void OnAimEligibilityChanged();

  std::unique_ptr<ComposeboxQueryController::CreateSearchUrlRequestInfo>
  CreateSearchUrlRequestInfoFromUrl(GURL url);
  void OnSearchUrlCreated(base::OnceCallback<void(GURL)> callback, GURL url);
  void ContextualizeAndCreateSearchUrl(
      std::unique_ptr<ComposeboxQueryController::CreateSearchUrlRequestInfo>
          search_url_request_info,
      base::OnceCallback<void(GURL)> callback);

  raw_ptr<Profile> profile_;
  // The WebContents of the active tab where the search query was initiated.
  base::WeakPtr<content::WebContents> web_contents_;
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      session_handle_;
  base::ScopedObservation<contextual_search::ContextualSearchContextController,
                          contextual_search::ContextualSearchContextController::
                              ContextUploadStatusObserver>
      controller_observation_{this};
  std::unique_ptr<contextual_search::InputStateModel> input_state_model_;
  base::CallbackListSubscription input_state_subscription_;
  base::CallbackListSubscription aim_eligibility_subscription_;
  std::unique_ptr<contextual_tasks::QueryContextualizer> query_contextualizer_;
  struct PendingSearchUrlRequest {
    PendingSearchUrlRequest(GURL url, base::OnceCallback<void(GURL)> callback);
    PendingSearchUrlRequest(PendingSearchUrlRequest&&) noexcept;
    PendingSearchUrlRequest& operator=(PendingSearchUrlRequest&&) noexcept;
    ~PendingSearchUrlRequest();

    GURL url;
    base::OnceCallback<void(GURL)> callback;
  };

  base::flat_set<base::UnguessableToken> pending_tab_context_tokens_;
  std::optional<PendingSearchUrlRequest> pending_search_url_request_;
  jni_zero::ScopedJavaGlobalRef<JComposeboxQueryControllerBridge> java_obj_;
  base::WeakPtrFactory<ComposeboxQueryControllerBridge> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_ANDROID_OMNIBOX_COMPOSEBOX_QUERY_CONTROLLER_BRIDGE_H_
