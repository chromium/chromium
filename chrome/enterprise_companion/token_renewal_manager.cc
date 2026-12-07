// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/enterprise_companion/token_renewal_manager.h"

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/enterprise_companion/constants.h"
#include "chrome/enterprise_companion/device_management_storage/dm_storage.h"
#include "chrome/enterprise_companion/dm_client.h"
#include "chrome/enterprise_companion/enterprise_companion_status.h"
#include "chrome/enterprise_companion/event_logger.h"
#include "chrome/enterprise_companion/policy_fetch_response_processor.h"
#include "chrome/enterprise_companion/proto/enterprise_companion_event.pb.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_client_types.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "net/http/http_util.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace enterprise_companion {

namespace {

void LogRenewalOutcome(EnterpriseCompanionEventLogger* event_logger,
                       base::Time start_time,
                       proto::BrowserDmTokenRenewalEvent::Outcome outcome,
                       const EnterpriseCompanionStatus& status) {
  if (event_logger) {
    event_logger->LogBrowserDmTokenRenewalEvent(start_time, outcome, status);
    event_logger->Flush(base::DoNothing());
  }
}

}  // namespace

// Manages a single-fetch lifecycle for DM token renewal: starts `FetchPolicy`
// on construction, validates and persists policies and the renewed DM token,
// and posts `on_done_` asynchronously.
class TokenRenewalManager::DedicatedPolicyFetcher
    : public policy::CloudPolicyClient::Observer {
 public:
  using OnDoneCallback = base::OnceCallback<void(
      const std::string& new_dm_token,
      proto::BrowserDmTokenRenewalEvent::Outcome outcome,
      const EnterpriseCompanionStatus& status)>;

  DedicatedPolicyFetcher(
      std::unique_ptr<policy::CloudPolicyClient> client,
      base::flat_set<policy::PolicyTypeToFetch> types_to_fetch,
      device_management_storage::CachedPolicyInfo cached_policy_info,
      const std::string& new_dm_token,
      scoped_refptr<device_management_storage::DMStorage> dm_storage,
      PolicyFetchResponseValidator policy_fetch_response_validator,
      OnDoneCallback on_done)
      : client_(std::move(client)),
        cached_policy_info_(std::move(cached_policy_info)),
        new_dm_token_(new_dm_token),
        dm_storage_(std::move(dm_storage)),
        policy_fetch_response_processor_(
            dm_storage_,
            std::move(policy_fetch_response_validator)),
        on_done_(std::move(on_done)) {
    client_->AddObserver(this);
    client_->SetupRegistration(new_dm_token_, dm_storage_->GetDeviceID(),
                               /*user_affiliation_ids=*/{});
    if (cached_policy_info_.has_key_version()) {
      client_->set_public_key_version(cached_policy_info_.key_version());
    }
    for (const auto& type_to_fetch : types_to_fetch) {
      client_->AddPolicyTypeToFetch(type_to_fetch);
    }
    client_->FetchPolicy(policy::PolicyFetchReason::kDmTokenRenewal);
  }

  ~DedicatedPolicyFetcher() override {
    if (client_) {
      client_->RemoveObserver(this);
    }
  }

  // Overrides for policy::CloudPolicyClient::Observer.
  void OnPolicyFetched(policy::CloudPolicyClient*) override {
    PolicyFetchResponseProcessor::Result result =
        policy_fetch_response_processor_.Process(
            *client_, new_dm_token_, dm_storage_->GetDeviceID(),
            cached_policy_info_, {.allow_empty_responses = false});
    switch (result.outcome) {
      case PolicyFetchResponseProcessor::Result::Outcome::kFetchFailed:
        Done(proto::BrowserDmTokenRenewalEvent::POLICY_FETCH_FAILED,
             result.status);
        return;
      case PolicyFetchResponseProcessor::Result::Outcome::kValidationFailed:
        Done(proto::BrowserDmTokenRenewalEvent::POLICY_VALIDATION_FAILED,
             result.status);
        return;
      case PolicyFetchResponseProcessor::Result::Outcome::kPersistenceFailed:
        Done(proto::BrowserDmTokenRenewalEvent::POLICY_PERSISTENCE_FAILED,
             result.status);
        return;
      case PolicyFetchResponseProcessor::Result::Outcome::kSuccess:
        break;
    }

    if (!dm_storage_->StoreDmToken(new_dm_token_)) {
      Done(proto::BrowserDmTokenRenewalEvent::DM_TOKEN_PERSISTENCE_FAILED,
           EnterpriseCompanionStatus(
               ApplicationError::kDmTokenPersistenceFailed));
      return;
    }

    Done(proto::BrowserDmTokenRenewalEvent::SUCCESS,
         EnterpriseCompanionStatus::Success());
  }

  void OnClientError(policy::CloudPolicyClient*) override {
    CHECK_NE(client_->last_dm_status(),
             policy::DeviceManagementStatus::DM_STATUS_SUCCESS);
    Done(proto::BrowserDmTokenRenewalEvent::POLICY_FETCH_FAILED,
         EnterpriseCompanionStatus::FromDeviceManagementStatus(
             client_->last_dm_status()));
  }

 private:
  void Done(proto::BrowserDmTokenRenewalEvent::Outcome outcome,
            const EnterpriseCompanionStatus& status) {
    if (on_done_) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(std::move(on_done_), new_dm_token_, outcome, status));
    }
  }

  std::unique_ptr<policy::CloudPolicyClient> client_;
  const device_management_storage::CachedPolicyInfo cached_policy_info_;
  const std::string new_dm_token_;
  scoped_refptr<device_management_storage::DMStorage> dm_storage_;
  PolicyFetchResponseProcessor policy_fetch_response_processor_;
  OnDoneCallback on_done_;
};

TokenRenewalManager::TokenRenewalManager(
    base::RepeatingCallback<std::unique_ptr<policy::CloudPolicyClient>()>
        cloud_policy_client_factory,
    scoped_refptr<device_management_storage::DMStorage> dm_storage,
    PolicyFetchResponseValidator policy_fetch_response_validator,
    OnTokenRenewedCallback on_token_renewed)
    : cloud_policy_client_factory_(std::move(cloud_policy_client_factory)),
      dm_storage_(dm_storage),
      policy_fetch_response_validator_(policy_fetch_response_validator),
      on_token_renewed_(std::move(on_token_renewed)) {}

TokenRenewalManager::~TokenRenewalManager() = default;

void TokenRenewalManager::MaybeRenewDmToken(
    policy::CloudPolicyClient* client,
    const device_management_storage::CachedPolicyInfo& cached_policy_info,
    scoped_refptr<EnterpriseCompanionEventLogger> event_logger) {
  CHECK(client);
  if (is_renewing_) {
    return;
  }
  const enterprise_management::PolicyFetchResponse* response =
      client->GetPolicyFor(
          policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
          /*settings_entity_id=*/"");
  if (!response || !response->has_policy_data()) {
    return;
  }
  enterprise_management::PolicyData policy_data;
  if (!policy_data.ParseFromString(response->policy_data())) {
    return;
  }
  if (!policy_data.has_client_action_required() ||
      !policy_data.client_action_required().renew_dm_token()) {
    return;
  }
  is_renewing_ = true;
  enterprise_management::RenewDmTokenRequest request;
  request.set_allocated_browser_device_identifier(
      policy::GetBrowserDeviceIdentifier().release());
  client->RenewDmToken(
      std::move(request),
      base::BindOnce(&TokenRenewalManager::OnRenewDmTokenResponse,
                     weak_ptr_factory_.GetWeakPtr(), base::Time::Now(),
                     client->types_to_fetch(), cached_policy_info,
                     std::move(event_logger)));
}

void TokenRenewalManager::OnRenewDmTokenResponse(
    base::Time start_time,
    base::flat_set<policy::PolicyTypeToFetch> types_to_fetch,
    device_management_storage::CachedPolicyInfo cached_policy_info,
    scoped_refptr<EnterpriseCompanionEventLogger> event_logger,
    policy::DeviceManagementStatus status,
    const enterprise_management::RenewDmTokenResponse& response) {
  absl::Cleanup reset_is_renewing = [this] { is_renewing_ = false; };

  if (status != policy::DeviceManagementStatus::DM_STATUS_SUCCESS) {
    const EnterpriseCompanionStatus renewal_status =
        EnterpriseCompanionStatus::FromDeviceManagementStatus(status);
    VLOG(1) << "RenewDmToken request failed: " << renewal_status.description();
    LogRenewalOutcome(
        event_logger.get(), start_time,
        proto::BrowserDmTokenRenewalEvent::RENEW_DM_TOKEN_REQUEST_FAILED,
        renewal_status);
    return;
  }
  if (!response.has_device_management_token() ||
      response.device_management_token().empty() ||
      !net::HttpUtil::IsValidHeaderValue(response.device_management_token())) {
    VLOG(1) << "RenewDmToken returned invalid DM token";
    LogRenewalOutcome(
        event_logger.get(), start_time,
        proto::BrowserDmTokenRenewalEvent::RENEW_DM_TOKEN_REQUEST_FAILED,
        EnterpriseCompanionStatus::FromDeviceManagementStatus(
            policy::DM_STATUS_RESPONSE_DECODING_ERROR));
    return;
  }
  if (!cloud_policy_client_factory_) {
    VLOG(1) << "No cloud policy client factory configured";
    LogRenewalOutcome(event_logger.get(), start_time,
                      proto::BrowserDmTokenRenewalEvent::POLICY_FETCH_FAILED,
                      EnterpriseCompanionStatus::FromDeviceManagementStatus(
                          policy::DM_STATUS_REQUEST_FAILED));
    return;
  }

  std::unique_ptr<policy::CloudPolicyClient> dedicated_client =
      cloud_policy_client_factory_.Run();
  if (!dedicated_client) {
    VLOG(1) << "Failed to create dedicated CloudPolicyClient";
    LogRenewalOutcome(event_logger.get(), start_time,
                      proto::BrowserDmTokenRenewalEvent::POLICY_FETCH_FAILED,
                      EnterpriseCompanionStatus::FromDeviceManagementStatus(
                          policy::DM_STATUS_REQUEST_FAILED));
    return;
  }

  if (!dm_storage_ || !policy_fetch_response_validator_) {
    VLOG(1) << "DMStorage or policy validator not configured";
    LogRenewalOutcome(event_logger.get(), start_time,
                      proto::BrowserDmTokenRenewalEvent::POLICY_FETCH_FAILED,
                      EnterpriseCompanionStatus::FromDeviceManagementStatus(
                          policy::DM_STATUS_REQUEST_FAILED));
    return;
  }

  dedicated_policy_fetcher_ = std::make_unique<DedicatedPolicyFetcher>(
      std::move(dedicated_client), std::move(types_to_fetch),
      std::move(cached_policy_info), response.device_management_token(),
      dm_storage_, policy_fetch_response_validator_,
      base::BindOnce(&TokenRenewalManager::OnDedicatedFetcherDone,
                     weak_ptr_factory_.GetWeakPtr(), start_time,
                     std::move(event_logger)));
  std::move(reset_is_renewing).Cancel();
}

void TokenRenewalManager::OnDedicatedFetcherDone(
    base::Time start_time,
    scoped_refptr<EnterpriseCompanionEventLogger> event_logger,
    const std::string& new_dm_token,
    proto::BrowserDmTokenRenewalEvent::Outcome outcome,
    const EnterpriseCompanionStatus& status) {
  VLOG_IF(1, !status.ok())
      << "Dedicated policy fetch for DM token renewal failed: "
      << status.description();
  dedicated_policy_fetcher_.reset();
  is_renewing_ = false;
  LogRenewalOutcome(event_logger.get(), start_time, outcome, status);
  if (status.ok() && on_token_renewed_) {
    on_token_renewed_.Run(new_dm_token);
  }
}

}  // namespace enterprise_companion
