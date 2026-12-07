// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_ENTERPRISE_COMPANION_POLICY_FETCH_RESPONSE_PROCESSOR_H_
#define CHROME_ENTERPRISE_COMPANION_POLICY_FETCH_RESPONSE_PROCESSOR_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/enterprise_companion/device_management_storage/dm_storage.h"
#include "chrome/enterprise_companion/dm_client.h"
#include "chrome/enterprise_companion/enterprise_companion_status.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_validator.h"

namespace policy {
class CloudPolicyClient;
}  // namespace policy

namespace enterprise_companion {

// Validates and persists policy fetch responses returned by a
// `policy::CloudPolicyClient`.
class PolicyFetchResponseProcessor {
 public:
  struct Options {
    // If false, an empty response map fails with
    // `policy::DM_STATUS_RESPONSE_DECODING_ERROR`.
    bool allow_empty_responses = false;
  };

  struct Result {
    enum class Outcome {
      kSuccess,
      kFetchFailed,
      kValidationFailed,
      kPersistenceFailed,
    };

    Result(const Result&) = delete;
    Result& operator=(const Result&) = delete;
    Result(Result&&) noexcept;
    Result& operator=(Result&&) = delete;
    ~Result();

    Outcome outcome;
    EnterpriseCompanionStatus status;
    // Set when `outcome == Outcome::kValidationFailed`.
    std::unique_ptr<policy::CloudPolicyValidatorBase::ValidationResult>
        validation_result;
    // Set when `outcome == Outcome::kSuccess` with the serialized policies
    // persisted to `DMStorage`.
    device_management_storage::DMPolicyMap persisted_policies;

   private:
    friend class PolicyFetchResponseProcessor;

    static Result Success(
        device_management_storage::DMPolicyMap persisted_policies);
    static Result FetchFailed(policy::DeviceManagementStatus dm_status);
    static Result ValidationFailed(
        std::unique_ptr<policy::CloudPolicyValidatorBase::ValidationResult>
            validation_result);
    static Result PersistenceFailed();

    Result(Outcome outcome,
           EnterpriseCompanionStatus status,
           std::unique_ptr<policy::CloudPolicyValidatorBase::ValidationResult>
               validation_result,
           device_management_storage::DMPolicyMap persisted_policies);
  };

  // `dm_storage` and `policy_fetch_response_validator` must be non-null.
  PolicyFetchResponseProcessor(
      scoped_refptr<device_management_storage::DMStorage> dm_storage,
      PolicyFetchResponseValidator policy_fetch_response_validator);
  PolicyFetchResponseProcessor(const PolicyFetchResponseProcessor&) = delete;
  PolicyFetchResponseProcessor& operator=(const PolicyFetchResponseProcessor&) =
      delete;
  ~PolicyFetchResponseProcessor();

  // Checks `client.last_dm_status()`, optionally rejects empty responses,
  // validates each response in `client.last_policy_fetch_responses()` against
  // `dm_token`, `device_id`, and `cached_policy_info`, and persists the
  // serialized policies to `DMStorage`.
  Result Process(
      const policy::CloudPolicyClient& client,
      const std::string& dm_token,
      const std::string& device_id,
      const device_management_storage::CachedPolicyInfo& cached_policy_info,
      Options options) const;

 private:
  scoped_refptr<device_management_storage::DMStorage> dm_storage_;
  PolicyFetchResponseValidator policy_fetch_response_validator_;
};

}  // namespace enterprise_companion

#endif  // CHROME_ENTERPRISE_COMPANION_POLICY_FETCH_RESPONSE_PROCESSOR_H_
