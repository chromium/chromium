// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/boca/session_api/session_client_impl.h"

#include "ash/constants/ash_features.h"
#include "base/check.h"
#include "base/task/thread_pool.h"
#include "chromeos/ash/components/boca/session_api/add_students_request.h"
#include "chromeos/ash/components/boca/session_api/constants.h"
#include "chromeos/ash/components/boca/session_api/create_session_request.h"
#include "chromeos/ash/components/boca/session_api/get_session_request.h"
#include "chromeos/ash/components/boca/session_api/join_session_request.h"
#include "chromeos/ash/components/boca/session_api/remove_student_request.h"
#include "chromeos/ash/components/boca/session_api/renotify_student_request.h"
#include "chromeos/ash/components/boca/session_api/update_session_config_request.h"
#include "chromeos/ash/components/boca/session_api/update_session_request.h"
#include "chromeos/ash/components/boca/session_api/update_student_activities_request.h"
#include "chromeos/ash/components/boca/session_api/upload_token_request.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/common/auth_service.h"
#include "google_apis/common/request_sender.h"
#include "student_heartbeat_request.h"

namespace ash::boca {

SessionClientImpl::SessionClientImpl(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::IdentityManager* identity_manager)
    : url_loader_factory_(url_loader_factory),
      identity_manager_(identity_manager),
      sender_(CreateRequestSender(
          signin::OAuthConsumerId::kChromeOsBocaSchoolToolsAuth,
          kTrafficAnnotation)) {}
SessionClientImpl::SessionClientImpl(
    std::unique_ptr<google_apis::RequestSender> sender)
    : sender_(std::move(sender)) {}

SessionClientImpl::~SessionClientImpl() = default;

std::unique_ptr<google_apis::RequestSender>
SessionClientImpl::CreateRequestSender(
    signin::OAuthConsumerId consumer_id,
    const net::NetworkTrafficAnnotationTag& traffic_annotation) {
  CHECK(url_loader_factory_);
  CHECK(identity_manager_);

  auto auth_service = std::make_unique<google_apis::AuthService>(
      identity_manager_,
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin),
      url_loader_factory_, consumer_id);
  return std::make_unique<google_apis::RequestSender>(
      std::move(auth_service), url_loader_factory_,
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(),
           /* `USER_VISIBLE` is because the requested/returned data is visible
               to the user on Web UI surfaces. */
           base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN}),
      /*custom_user_agent=*/"", traffic_annotation);
}

void SessionClientImpl::CreateSession(
    std::unique_ptr<CreateSessionRequest> request) {
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::GetSession(std::unique_ptr<GetSessionRequest> request,
                                   bool can_skip_duplicate_request) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (features::IsBocaSequentialSessionLoadEnabled()) {
    if (has_blocking_get_session_request_) {
      // When `can_skip_duplicate_request` is true and a request is already
      // queued, intentionally drop the duplicate request without invoking its
      // callback (callers that require a response pass false).
      if (!can_skip_duplicate_request ||
          pending_get_session_requests_.size() == 0) {
        pending_get_session_requests_.push(std::move(request));
      }
      return;
    }
    request->set_callback(
        base::BindOnce(&SessionClientImpl::OnGetSessionCompleted,
                       weak_ptr_factory_.GetWeakPtr(), request->callback()));
    has_blocking_get_session_request_ = true;
  }
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::UploadToken(
    std::unique_ptr<UploadTokenRequest> request) {
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::UpdateSession(
    std::unique_ptr<UpdateSessionRequest> request) {
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::UpdateSessionConfig(
    std::unique_ptr<UpdateSessionConfigRequest> request) {
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::UpdateStudentActivity(
    std::unique_ptr<UpdateStudentActivitiesRequest> request) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (features::IsBocaSequentialInsertActivityEnabled()) {
    if (has_blocking_update_activity_request_) {
      // Intentionally supersede any pending update without invoking its
      // callback; only the latest student activity state needs to be sent.
      pending_update_student_activity_request_ = std::move(request);
      return;
    }

    request->set_callback(
        base::BindOnce(&SessionClientImpl::OnInsertStudentActivityCompleted,
                       weak_ptr_factory_.GetWeakPtr(), request->callback()));
    has_blocking_update_activity_request_ = true;
  }
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::RemoveStudent(
    std::unique_ptr<RemoveStudentRequest> request) {
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::AddStudents(
    std::unique_ptr<AddStudentsRequest> request) {
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::JoinSession(
    std::unique_ptr<JoinSessionRequest> request) {
  sender_->StartRequestWithAuthRetry(std::move(request));
}
void SessionClientImpl::StudentHeartbeat(
    std::unique_ptr<StudentHeartbeatRequest> request) {
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::RenotifyStudent(
    std::unique_ptr<RenotifyStudentRequest> request) {
  sender_->StartRequestWithAuthRetry(std::move(request));
}

void SessionClientImpl::OnInsertStudentActivityCompleted(
    UpdateStudentActivitiesCallback callback,
    base::expected<bool, google_apis::ApiErrorCode> result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(has_blocking_update_activity_request_);
  has_blocking_update_activity_request_ = false;
  if (pending_update_student_activity_request_) {
    auto request = std::move(pending_update_student_activity_request_);
    UpdateStudentActivity(std::move(request));
  }
  std::move(callback).Run(std::move(result));
}

void SessionClientImpl::OnGetSessionCompleted(
    GetSessionCallback callback,
    base::expected<std::unique_ptr<::boca::Session>, google_apis::ApiErrorCode>
        result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(has_blocking_get_session_request_);
  has_blocking_get_session_request_ = false;
  if (!pending_get_session_requests_.empty()) {
    auto request = std::move(pending_get_session_requests_.front());
    pending_get_session_requests_.pop();
    GetSession(std::move(request), /*can_skip_duplicate_request=*/false);
  }
  std::move(callback).Run(std::move(result));
}

}  // namespace ash::boca
