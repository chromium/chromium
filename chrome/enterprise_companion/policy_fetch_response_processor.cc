// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/enterprise_companion/policy_fetch_response_processor.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/enterprise_companion/constants.h"
#include "chrome/enterprise_companion/device_management_storage/dm_storage.h"
#include "chrome/enterprise_companion/dm_client.h"
#include "chrome/enterprise_companion/enterprise_companion_status.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_client_types.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_validator.h"
#include "components/policy/proto/device_management_backend.pb.h"

namespace enterprise_companion {

namespace {

// Converts a `CloudPolicyClient::ResponseMap` to a `DMPolicyMap` by dropping
// the "settings entity ID" from the key and serializing the fetch response.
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

// static
PolicyFetchResponseProcessor::Result
PolicyFetchResponseProcessor::Result::Success(
    device_management_storage::DMPolicyMap persisted_policies) {
  return Result(Outcome::kSuccess, EnterpriseCompanionStatus::Success(),
                /*validation_result=*/nullptr, std::move(persisted_policies));
}

// static
PolicyFetchResponseProcessor::Result
PolicyFetchResponseProcessor::Result::FetchFailed(
    policy::DeviceManagementStatus dm_status) {
  EnterpriseCompanionStatus status =
      EnterpriseCompanionStatus::FromDeviceManagementStatus(dm_status);
  CHECK(!status.ok());
  return Result(Outcome::kFetchFailed, std::move(status),
                /*validation_result=*/nullptr, /*persisted_policies=*/{});
}

// static
PolicyFetchResponseProcessor::Result
PolicyFetchResponseProcessor::Result::ValidationFailed(
    std::unique_ptr<policy::CloudPolicyValidatorBase::ValidationResult>
        validation_result) {
  EnterpriseCompanionStatus status =
      EnterpriseCompanionStatus::FromCloudPolicyValidationResult(
          CHECK_DEREF(validation_result).status);
  CHECK(!status.ok());
  return Result(Outcome::kValidationFailed, std::move(status),
                std::move(validation_result), /*persisted_policies=*/{});
}

// static
PolicyFetchResponseProcessor::Result
PolicyFetchResponseProcessor::Result::PersistenceFailed() {
  return Result(
      Outcome::kPersistenceFailed,
      EnterpriseCompanionStatus(ApplicationError::kPolicyPersistenceFailed),
      /*validation_result=*/nullptr, /*persisted_policies=*/{});
}

PolicyFetchResponseProcessor::Result::Result(
    Outcome outcome,
    EnterpriseCompanionStatus status,
    std::unique_ptr<policy::CloudPolicyValidatorBase::ValidationResult>
        validation_result,
    device_management_storage::DMPolicyMap persisted_policies)
    : outcome(outcome),
      status(std::move(status)),
      validation_result(std::move(validation_result)),
      persisted_policies(std::move(persisted_policies)) {}

PolicyFetchResponseProcessor::Result::Result(Result&&) noexcept = default;

PolicyFetchResponseProcessor::Result::~Result() = default;

PolicyFetchResponseProcessor::PolicyFetchResponseProcessor(
    scoped_refptr<device_management_storage::DMStorage> dm_storage,
    PolicyFetchResponseValidator policy_fetch_response_validator)
    : dm_storage_(std::move(dm_storage)),
      policy_fetch_response_validator_(
          std::move(policy_fetch_response_validator)) {
  CHECK(dm_storage_);
  CHECK(policy_fetch_response_validator_);
}

PolicyFetchResponseProcessor::~PolicyFetchResponseProcessor() = default;

PolicyFetchResponseProcessor::Result PolicyFetchResponseProcessor::Process(
    const policy::CloudPolicyClient& client,
    const std::string& dm_token,
    const std::string& device_id,
    const device_management_storage::CachedPolicyInfo& cached_policy_info,
    Options options) const {
  if (client.last_dm_status() !=
      policy::DeviceManagementStatus::DM_STATUS_SUCCESS) {
    return Result::FetchFailed(client.last_dm_status());
  }

  const policy::CloudPolicyClient::ResponseMap& responses =
      client.last_policy_fetch_responses();
  if (!options.allow_empty_responses && responses.empty()) {
    VLOG(1) << "Parsed policy fetch response contained no policy data";
    return Result::FetchFailed(policy::DM_STATUS_RESPONSE_DECODING_ERROR);
  }

  for (const auto& [key, response] : responses) {
    std::unique_ptr<policy::CloudPolicyValidatorBase::ValidationResult>
        validation_result = policy_fetch_response_validator_.Run(
            dm_token, device_id, cached_policy_info.public_key(),
            cached_policy_info.timestamp(), response);
    CHECK(validation_result) << "Policy validation result cannot be null";
    if (validation_result->status !=
        policy::CloudPolicyValidatorBase::VALIDATION_OK) {
      VLOG(1) << "Policy validation failed for " << key.policy_type()
              << " response: "
              << policy::CloudPolicyValidatorBase::StatusToString(
                     validation_result->status);
      return Result::ValidationFailed(std::move(validation_result));
    }
  }

  device_management_storage::DMPolicyMap policy_map = ToDMPolicyMap(responses);
  if (!dm_storage_->PersistPolicies(policy_map)) {
    return Result::PersistenceFailed();
  }

  return Result::Success(std::move(policy_map));
}

}  // namespace enterprise_companion
