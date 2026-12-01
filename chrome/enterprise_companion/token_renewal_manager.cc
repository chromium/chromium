// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/enterprise_companion/token_renewal_manager.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/enterprise_companion/constants.h"
#include "chrome/enterprise_companion/device_management_storage/dm_storage.h"
#include "chrome/enterprise_companion/dm_client.h"
#include "chrome/enterprise_companion/enterprise_companion_status.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_client_types.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/cloud/cloud_policy_validator.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "net/http/http_util.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace enterprise_companion {

namespace {

// Convert a CloudPolicyClient::ResponseMap to a DMPolicyMap by dropping the
// "settings entity ID" from the key and serializing the fetch response.
device_management_storage::DMPolicyMap ToDMPolicyMap(
    const policy::CloudPolicyClient::ResponseMap& in) {
  device_management_storage::DMPolicyMap out;
  std::ranges::transform(
      in, std::inserter(out, out.end()),
      [](const std::pair<policy::PolicyTypeToFetch,
                         enterprise_management::PolicyFetchResponse>&
             response) {
        return std::make_pair(response.first.policy_type(),
                              response.second.SerializeAsString());
      });
  return out;
}

}  // namespace

// Manages a single-fetch lifecycle for DM token renewal: starts `FetchPolicy`
// on construction, validates and persists policies and the renewed DM token,
// and posts `on_done_` asynchronously.
class TokenRenewalManager::DedicatedPolicyFetcher
    : public policy::CloudPolicyClient::Observer {
 public:
  using OnDoneCallback =
      base::OnceCallback<void(const std::string& new_dm_token,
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
        dm_storage_(dm_storage),
        policy_fetch_response_validator_(policy_fetch_response_validator),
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
    // TODO(b/592159464): extract logic common to both this method and
    // DMClientImpl::OnPolicyFetched into a helper PolicyFetchResponseProcessor.
    if (client_->last_dm_status() !=
        policy::DeviceManagementStatus::DM_STATUS_SUCCESS) {
      Done(EnterpriseCompanionStatus::FromDeviceManagementStatus(
          client_->last_dm_status()));
      return;
    }

    const policy::CloudPolicyClient::ResponseMap& responses =
        client_->last_policy_fetch_responses();
    if (responses.empty()) {
      VLOG(1) << "Parsed policy fetch response contained no policy data";
      Done(EnterpriseCompanionStatus::FromDeviceManagementStatus(
          policy::DM_STATUS_RESPONSE_DECODING_ERROR));
      return;
    }
    for (const auto& [key, response] : responses) {
      std::unique_ptr<policy::CloudPolicyValidatorBase::ValidationResult>
          validation_result = policy_fetch_response_validator_.Run(
              new_dm_token_, dm_storage_->GetDeviceID(),
              cached_policy_info_.public_key(), cached_policy_info_.timestamp(),
              response);
      CHECK(validation_result) << "Policy validation result cannot be null";
      if (validation_result->status !=
          policy::CloudPolicyValidatorBase::VALIDATION_OK) {
        VLOG(1) << "Policy validation failed for " << key.policy_type()
                << " response: "
                << policy::CloudPolicyValidatorBase::StatusToString(
                       validation_result->status);
        Done(EnterpriseCompanionStatus::FromCloudPolicyValidationResult(
            validation_result->status));
        return;
      }
    }

    if (!dm_storage_->PersistPolicies(ToDMPolicyMap(responses))) {
      Done(EnterpriseCompanionStatus(
          ApplicationError::kPolicyPersistenceFailed));
      return;
    }

    if (!dm_storage_->StoreDmToken(new_dm_token_)) {
      Done(EnterpriseCompanionStatus(
          ApplicationError::kDmTokenPersistenceFailed));
      return;
    }

    Done(EnterpriseCompanionStatus::Success());
  }

  void OnClientError(policy::CloudPolicyClient*) override {
    CHECK_NE(client_->last_dm_status(),
             policy::DeviceManagementStatus::DM_STATUS_SUCCESS);
    Done(EnterpriseCompanionStatus::FromDeviceManagementStatus(
        client_->last_dm_status()));
  }

 private:
  void Done(const EnterpriseCompanionStatus& status) {
    if (on_done_) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(std::move(on_done_), new_dm_token_, status));
    }
  }

  std::unique_ptr<policy::CloudPolicyClient> client_;
  const device_management_storage::CachedPolicyInfo cached_policy_info_;
  const std::string new_dm_token_;
  scoped_refptr<device_management_storage::DMStorage> dm_storage_;
  PolicyFetchResponseValidator policy_fetch_response_validator_;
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
    const device_management_storage::CachedPolicyInfo& cached_policy_info) {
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
                     weak_ptr_factory_.GetWeakPtr(), client->types_to_fetch(),
                     cached_policy_info));
}

void TokenRenewalManager::OnRenewDmTokenResponse(
    base::flat_set<policy::PolicyTypeToFetch> types_to_fetch,
    device_management_storage::CachedPolicyInfo cached_policy_info,
    policy::DeviceManagementStatus status,
    const enterprise_management::RenewDmTokenResponse& response) {
  absl::Cleanup reset_is_renewing = [this] { is_renewing_ = false; };

  if (status != policy::DeviceManagementStatus::DM_STATUS_SUCCESS) {
    VLOG(1) << "RenewDmToken request failed: "
            << EnterpriseCompanionStatus::FromDeviceManagementStatus(status)
                   .description();
    return;
  }
  if (!response.has_device_management_token() ||
      response.device_management_token().empty() ||
      !net::HttpUtil::IsValidHeaderValue(response.device_management_token())) {
    VLOG(1) << "RenewDmToken returned invalid DM token";
    return;
  }
  if (!cloud_policy_client_factory_) {
    VLOG(1) << "No cloud policy client factory configured";
    return;
  }

  std::unique_ptr<policy::CloudPolicyClient> dedicated_client =
      cloud_policy_client_factory_.Run();
  if (!dedicated_client) {
    VLOG(1) << "Failed to create dedicated CloudPolicyClient";
    return;
  }

  if (!dm_storage_ || !policy_fetch_response_validator_) {
    VLOG(1) << "DMStorage or policy validator not configured";
    return;
  }

  dedicated_policy_fetcher_ = std::make_unique<DedicatedPolicyFetcher>(
      std::move(dedicated_client), std::move(types_to_fetch),
      std::move(cached_policy_info), response.device_management_token(),
      dm_storage_, policy_fetch_response_validator_,
      base::BindOnce(&TokenRenewalManager::OnDedicatedFetcherDone,
                     weak_ptr_factory_.GetWeakPtr()));
  std::move(reset_is_renewing).Cancel();
}

void TokenRenewalManager::OnDedicatedFetcherDone(
    const std::string& new_dm_token,
    const EnterpriseCompanionStatus& status) {
  VLOG_IF(1, !status.ok())
      << "Dedicated policy fetch for DM token renewal failed: "
      << status.description();
  dedicated_policy_fetcher_.reset();
  is_renewing_ = false;
  if (status.ok() && on_token_renewed_) {
    on_token_renewed_.Run(new_dm_token);
  }
}

}  // namespace enterprise_companion
