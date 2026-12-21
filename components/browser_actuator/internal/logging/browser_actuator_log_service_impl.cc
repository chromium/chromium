// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_actuator/internal/logging/browser_actuator_log_service_impl.h"

#include <utility>

#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/uuid.h"
#include "components/browser_actuator/internal/logging/record_logs_client.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"

namespace browser_actuator {

BrowserActuatorLogServiceImpl::BrowserActuatorLogServiceImpl(
    std::unique_ptr<RecordLogsClient> client,
    std::string chrome_version,
    signin::IdentityManager* identity_manager,
    MetricsReportingEnabledCallback is_metrics_reporting_enabled)
    : client_(std::move(client)),
      chrome_version_(std::move(chrome_version)),
      is_metrics_reporting_enabled_(std::move(is_metrics_reporting_enabled)) {
  CHECK(client_);
  CHECK(identity_manager);
  CHECK(is_metrics_reporting_enabled_);
  identity_manager_observation_.Observe(identity_manager);
}

BrowserActuatorLogServiceImpl::~BrowserActuatorLogServiceImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ShutdownInternal();
}

void BrowserActuatorLogServiceImpl::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ShutdownInternal();
}

void BrowserActuatorLogServiceImpl::RecordFlows(
    std::string_view session_id,
    std::optional<int32_t> task_id,
    BrowserActuatorClient client,
    std::vector<BrowserActuatorFlow> flows) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!client_ || session_id.empty() || flows.empty() ||
      !is_metrics_reporting_enabled_.Run()) {
    return;
  }

  RecordLogsRequest request;
  // Lets the server drop duplicate uploads of the same request.
  request.set_request_id(base::Uuid::GenerateRandomV4().AsLowercaseString());
  request.set_session_id(session_id);
  if (!chrome_version_.empty()) {
    request.set_chrome_version(chrome_version_);
  }
  if (task_id.has_value()) {
    request.set_task_id(*task_id);
  }
  request.set_browser_actuator_client(client);
  request.mutable_flows()->Reserve(flows.size());
  for (BrowserActuatorFlow& flow : flows) {
    *request.add_flows() = std::move(flow);
  }
  // TODO(crbug.com/593509013): Add a bounded in-memory queue (drop-oldest
  // with UMA) so bursts above the concurrent request cap of
  // `RecordLogsClient` do not drop immediately.
  client_->RecordLogs(request, base::NullCallback());
}

void BrowserActuatorLogServiceImpl::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!client_) {
    return;
  }

  // The primary account is always cleared before a switch to another account.
  if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
      signin::PrimaryAccountChangeEvent::Type::kCleared) {
    client_->CancelPendingRequests();
  }
}

void BrowserActuatorLogServiceImpl::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Account changes are no longer reported, so pending uploads could be sent
  // with the credentials of a stale account.
  ShutdownInternal();
}

void BrowserActuatorLogServiceImpl::ShutdownInternal() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  identity_manager_observation_.Reset();
  // Clears `client_` first, so that calls made during
  // `CancelPendingRequests()` or destruction are dropped.
  if (std::unique_ptr<RecordLogsClient> client = std::move(client_)) {
    client->CancelPendingRequests();
  }
}

}  // namespace browser_actuator
