// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_WEBUI_BOCA_UI_BOCA_APP_PAGE_HANDLER_H_
#define ASH_WEBUI_BOCA_UI_BOCA_APP_PAGE_HANDLER_H_

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "ash/webui/boca_ui/mojom/boca.mojom-shared.h"
#include "ash/webui/boca_ui/mojom/boca.mojom.h"
#include "ash/webui/boca_ui/provider/classroom_page_handler_impl.h"
#include "ash/webui/boca_ui/provider/content_settings_handler.h"
#include "ash/webui/boca_ui/provider/network_info_provider.h"
#include "ash/webui/boca_ui/provider/tab_info_collector.h"
#include "base/containers/queue.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/timer/timer.h"
#include "chromeos/ash/components/boca/boca_session_manager.h"
#include "chromeos/ash/components/boca/on_task/on_task_system_web_app_manager.h"
#include "chromeos/ash/components/boca/proto/roster.pb.h"
#include "chromeos/ash/components/boca/proto/session.pb.h"
#include "chromeos/ash/components/boca/session_api/session_client_impl.h"
#include "chromeos/ash/components/boca/session_api/update_session_request.h"
#include "chromeos/ash/components/boca/spotlight/spotlight_constants.h"
#include "chromeos/ash/components/boca/spotlight/spotlight_service.h"
#include "components/account_id/account_id.h"
#include "content/public/browser/web_ui.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "third_party/skia/include/core/SkBitmap.h"

class SessionID;

namespace webrtc {
class DesktopFrame;
}

namespace ash::boca {

class StudentScreenPresenter;
class TeacherScreenPresenter;
class GeminiStatusFetcher;

// TODO(crbug.com/399923859): Remove `mojom::Page` implementation.
class BocaAppHandler : public mojom::PageHandler,
                       public mojom::Page,
                       public BocaSessionManager::Observer {
 public:
  // `boca_session_manager` must not be nullptr and must outlive this.
  BocaAppHandler(
      mojo::PendingReceiver<mojom::PageHandler> receiver,
      mojo::PendingRemote<mojom::Page> remote,
      content::WebUI* webui,
      BocaSessionManager* boca_session_manager,
      std::unique_ptr<ClassroomPageHandlerImpl> classroom_client_impl,
      std::unique_ptr<ContentSettingsHandler> content_settings_handler,
      std::unique_ptr<TabInfoCollector> tab_info_collector,
      OnTaskSystemWebAppManager* system_web_app_manager,
      SessionClientImpl* session_client_impl,
      std::unique_ptr<GeminiStatusFetcher> gemini_status_fetcher,
      bool is_producer);

  BocaAppHandler(const BocaAppHandler&) = delete;
  BocaAppHandler& operator=(const BocaAppHandler&) = delete;

  ~BocaAppHandler() override;

  // Static
  static void SetFloatModeAndBoundsForWindow(bool is_float_mode,
                                             aura::Window* window,
                                             SetFloatModeCallback callback);

  using GetWindowsTabsListCallback =
      mojom::PageHandler::GetWindowsTabsListCallback;

  // mojom::PageHandler:
  void GetWindowsTabsList(GetWindowsTabsListCallback callback) override;
  void ListCourses(ListCoursesCallback callback) override;
  void ListStudents(const std::string& course_id,
                    ListStudentsCallback callback) override;
  void ListAssignments(const std::string& course_id,
                       ListAssignmentsCallback callback) override;
  void CreateSession(mojom::ConfigPtr config,
                     CreateSessionCallback callback) override;
  void GetSession(GetSessionCallback callback) override;
  void EndSession(EndSessionCallback callback) override;
  void ExtendSessionDuration(base::TimeDelta extended_duration,
                             ExtendSessionDurationCallback callback) override;
  void RemoveStudent(const std::string& id,
                     RemoveStudentCallback callback) override;
  void RenotifyStudent(const std::string& id,
                       RenotifyStudentCallback callback) override;
  void AddStudents(const std::vector<mojom::IdentityPtr> students,
                   AddStudentsCallback callback) override;
  void UpdateOnTaskConfig(mojom::OnTaskConfigPtr config,
                          UpdateOnTaskConfigCallback callback) override;
  void UpdateCaptionConfig(mojom::CaptionConfigPtr config,
                           UpdateCaptionConfigCallback callback) override;
  void SetFloatMode(bool is_float_mode, SetFloatModeCallback callback) override;

  // Submits an access code to join an active class session. Only valid for
  // consumers.
  void SubmitAccessCode(const std::string& access_code,
                        SubmitAccessCodeCallback callback) override;

  void ViewStudentScreen(const std::string& id,
                         ViewStudentScreenCallback callback) override;
  void EndViewScreenSession(const std::string& id,
                            EndViewScreenSessionCallback callback) override;
  void SetViewScreenSessionActive(
      const std::string& id,
      SetViewScreenSessionActiveCallback callback) override;
  void GetUserPref(mojom::BocaValidPref pref,
                   GetUserPrefCallback callback) override;
  void SetUserPref(mojom::BocaValidPref pref,
                   base::Value value,
                   SetUserPrefCallback callback) override;
  void SetSitePermission(const std::string& url,
                         mojom::Permission permission,
                         mojom::PermissionSetting setting,
                         SetSitePermissionCallback callback) override;
  void OpenFeedbackDialog(OpenFeedbackDialogCallback callback) override;
  void RefreshWorkbook(RefreshWorkbookCallback callback) override;
  void GetSpeechRecognitionInstallationStatus(
      GetSpeechRecognitionInstallationStatusCallback callback) override;
  void StartSpotlight(const std::string& crd_connection_code,
                      StartSpotlightCallback callback) override;
  void PresentStudentScreen(mojom::IdentityPtr student,
                            const std::string& receiver_id,
                            PresentStudentScreenCallback callback) override;
  void StopPresentingStudentScreen(
      StopPresentingStudentScreenCallback callback) override;
  void PresentOwnScreen(const std::string& receiver_id,
                        PresentOwnScreenCallback callback) override;
  void StopPresentingOwnScreen(
      StopPresentingOwnScreenCallback callback) override;
  void GetGeminiStatus(GetGeminiStatusCallback callback) override;
  void SwitchToTab(int32_t tab_id, SwitchToTabCallback callback) override;
  void CloseAppWindow(CloseAppWindowCallback callback) override;

  // mojom::Page:
  void OnStudentActivityUpdated(
      std::vector<mojom::IdentifiedActivityPtr> activities) override;
  void OnSessionConfigUpdated(mojom::ConfigResultPtr config) override;
  void OnActiveNetworkStateChanged(
      std::vector<mojom::NetworkInfoPtr> active_networks) override;
  void OnLocalCaptionDisabled() override;
  void OnSpeechRecognitionInstallStateUpdated(
      mojom::SpeechRecognitionInstallState state) override;
  void OnSessionCaptionDisabled(bool is_error) override;
  void OnFrameDataReceived(const SkBitmap& frame_data) override;
  void OnSpotlightCrdSessionStatusUpdated(
      mojom::CrdConnectionState state) override;
  void OnPresentStudentScreenEnded() override;

  // BocaSessionManager::Observer
  void OnConsumerActivityUpdated(
      const std::map<std::string, ::boca::StudentStatus>& activities) override;

  void OnSessionStarted(const std::string& session_id,
                        const ::boca::UserIdentity& producer) override;
  void OnSessionMetadataUpdated(const std::string& session_id) override;
  void OnSessionEnded(const std::string& session_id) override;
  void OnBundleUpdated(const ::boca::Bundle& bundle) override;
  void OnSessionCaptionConfigUpdated(
      const std::string& group_name,
      const ::boca::CaptionsConfig& config,
      const std::string& tachyon_group_id) override;
  void OnSessionRosterUpdated(const ::boca::Roster& roster) override;
  void OnLocalCaptionClosed() override;
  void OnSodaStatusUpdate(BocaSessionManager::SodaStatus status) override;
  void OnSessionCaptionClosed(bool is_error) override;
  void OnReceiverInvalidation() override;
  void OnPresentStudentScreenDisconnected() override;

  // Receives a `webrtc::Desktopframe` and an `SkBitmap` containing the 2D-array
  // representation of the frame. `SkBitmap` requires the caller to keep the
  // pixel data alive, so this method owns the frame and releases it after
  // the Boca UI has processed the frame.
  void OnCrdFrameReceived(SkBitmap bitmap,
                          std::unique_ptr<webrtc::DesktopFrame> frame);

  void OnCrdConnectionStateUpdated(CrdConnectionState state);

  void NotifyLocalCaptionConfigUpdate(mojom::CaptionConfigPtr config);

  void SetSpotlightService(SpotlightService* spotlight_service);

  // For testing.
  void SetSpotlightServiceForTesting(std::unique_ptr<SpotlightService> service);
  void SetPrefForTesting(PrefService* pref_service) {
    pref_service_ = pref_service;
  }

 protected:
  virtual std::vector<mojom::WindowPtr> GetWindowTabInfoSync();

 private:
  using UpdateSessionCallback =
      base::OnceCallback<void(std::optional<mojom::UpdateSessionError>)>;

  void UpdateSessionConfig();

  void OnGetSession(GetSessionCallback callback,
                    base::expected<std::unique_ptr<::boca::Session>,
                                   google_apis::ApiErrorCode> result);

  void OnUpdatedCaptionConfig(const std::string& session_id,
                              UpdateCaptionConfigCallback callback,
                              ::boca::CaptionsConfig captions_config,
                              base::expected<std::unique_ptr<::boca::Session>,
                                             google_apis::ApiErrorCode> result);
  void OnUpdatedSession(const std::string& session_id,
                        UpdateSessionCallback callback,
                        base::expected<std::unique_ptr<::boca::Session>,
                                       google_apis::ApiErrorCode> result);

  void OnStudentRemoved(RemoveStudentCallback callback,
                        ::boca::Session* current_session,
                        std::string id,
                        base::expected<bool, google_apis::ApiErrorCode> result);

  void OnRenotifiedStudent(
      RenotifyStudentCallback callback,
      base::expected<bool, google_apis::ApiErrorCode> result);

  void OnStudentsAdded(AddStudentsCallback callback,
                       ::boca::Session* current_session,
                       base::expected<bool, google_apis::ApiErrorCode> result);

  void OnAccessCodeSubmitted(SubmitAccessCodeCallback callback,
                             base::expected<std::unique_ptr<::boca::Session>,
                                            google_apis::ApiErrorCode> result);

  void OnCreateSessionResponse(
      CreateSessionCallback callback,
      base::expected<std::unique_ptr<::boca::Session>,
                     std::pair<google_apis::ApiErrorCode, std::string>> result);

  void OnEndSessionResponse(EndSessionCallback callback,
                            base::expected<std::unique_ptr<::boca::Session>,
                                           google_apis::ApiErrorCode> result);

  void UpdateCaptionConfigInternal(const std::string& session_id,
                                   mojom::CaptionConfigPtr config,
                                   UpdateCaptionConfigCallback callback,
                                   bool can_proceed);

  void ResetProducerSessionCaptionConfig();

  void SendUpdateSessionRequestForExtendSession(
      const std::string& session_id,
      base::TimeDelta extended_duration,
      ExtendSessionDurationCallback callback);

  void SendUpdateSessionRequestForOnTaskConfig(
      const std::string& session_id,
      mojom::OnTaskConfigPtr config,
      UpdateOnTaskConfigCallback callback);

  void SendUpdateSessionRequestForCaptionConfig(
      const std::string& session_id,
      mojom::CaptionConfigPtr config,
      UpdateCaptionConfigCallback callback);

  void SendUpdateSessionRequestAndBlock(
      std::unique_ptr<UpdateSessionRequest> request);

  bool IsActiveSession(const std::string& session_id);

  void OnUpdateSessionBlockingRequestCompleted();

  BocaSessionManager& GetBocaSessionManager();

  // TODO(crbug.com/399923859): remove only the override keyword when the
  // inheritance from `mojom::Page` is removed.
  void OnPresentOwnScreenEnded() override;

  void OnViewStudentScreenSubmitted(
      const std::string& student_id,
      ViewStudentScreenCallback callback,
      base::expected<bool, google_apis::ApiErrorCode> result);

  void EndViewScreenSessionInternal(const std::string& id,
                                    EndViewScreenSessionCallback callback);

  void PresentStudentScreenInternal(const std::string& session_id,
                                    mojom::IdentityPtr student,
                                    const std::string& receiver_id,
                                    PresentStudentScreenCallback callback);

  void CloseAppWindowInternal(SessionID window_id,
                              CloseAppWindowCallback callback);

  void OnEndViewScreenResponseForPresentStudentScreen(
      const std::string& session_id,
      mojom::IdentityPtr student,
      const std::string& receiver_id,
      PresentStudentScreenCallback callback,
      std::optional<mojom::EndViewScreenSessionError> end_view_screen_error);

  TeacherScreenPresenter* teacher_screen_presenter();
  StudentScreenPresenter* student_screen_presenter();

  std::optional<mojom::UrlType> GetTabUrlType(int32_t tab_id);

  SEQUENCE_CHECKER(sequence_checker_);
  const bool is_producer_;
  std::string base_url_;
  const std::unique_ptr<TabInfoCollector> tab_info_collector_;
  std::unique_ptr<ClassroomPageHandlerImpl> class_room_page_handler_;
  const std::unique_ptr<ContentSettingsHandler> content_settings_handler_;
  // Update session requests should run in sequence to avoid race conditions
  // between different updates.
  base::queue<base::OnceClosure> pending_update_requests_
      GUARDED_BY_CONTEXT(sequence_checker_);
  bool has_blocking_request_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  std::unique_ptr<NetworkInfoProvider> network_info_provider_;
  // Track the identity of the current app user.
  ::boca::UserIdentity user_identity_;
  mojo::Receiver<boca::mojom::PageHandler> receiver_;
  mojo::Remote<boca::mojom::Page> remote_;
  raw_ptr<SpotlightService> spotlight_service_;
  const raw_ptr<OnTaskSystemWebAppManager> system_web_app_manager_;
  raw_ptr<SessionClientImpl> session_client_impl_;
  raw_ptr<content::WebUI> web_ui_;
  raw_ptr<PrefService> pref_service_;
  mojom::CaptionConfigPtr producer_current_session_caption_config_;
  const raw_ref<BocaSessionManager> boca_session_manager_;
  std::unique_ptr<GeminiStatusFetcher> gemini_status_fetcher_;
  base::WeakPtrFactory<BocaAppHandler> weak_ptr_factory_{this};
};

}  // namespace ash::boca

#endif  // ASH_WEBUI_BOCA_UI_BOCA_APP_PAGE_HANDLER_H_
