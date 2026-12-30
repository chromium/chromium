// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/enterprise_companion/policy_fetch_response_processor.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "chrome/enterprise_companion/constants.h"
#include "chrome/enterprise_companion/device_management_storage/dm_storage.h"
#include "chrome/enterprise_companion/dm_client.h"
#include "chrome/enterprise_companion/enterprise_companion_status.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_validator.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/policy/core/common/cloud/mock_device_management_service.h"
#include "components/policy/core/common/cloud/policy_value_validator.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_companion {

namespace {

constexpr char kStoredDeviceId[] = "stored-device-id";
constexpr char kDeviceId[] = "test-device-id";
constexpr char kStoredDmToken[] = "stored-dm-token";
// DM token used for policy fetching / validation in
// PolicyFetchResponseProcessor, which may or may not be the same as the
// stored DM token.
constexpr char kDmToken[] = "test-dm-token";
constexpr char kPolicyType1[] = "google/test-policy-type-1";
constexpr char kPolicyValue1[] = "test-policy-value-1";
constexpr char kPolicyType2[] = "google/test-policy-type-2";
constexpr char kPolicyValue2[] = "test-policy-value-2";

using ::testing::_;
using ::testing::IsEmpty;
using ::testing::Pair;
using ::testing::Return;
using ::testing::UnorderedElementsAre;

class TestTokenService
    : public device_management_storage::TokenServiceInterface {
 public:
  std::string GetDeviceID() const override { return kStoredDeviceId; }
  bool IsEnrollmentMandatory() const override { return false; }
  bool StoreEnrollmentToken(const std::string& token) override {
    enrollment_token_ = token;
    return true;
  }
  bool DeleteEnrollmentToken() override {
    enrollment_token_.clear();
    return true;
  }
  std::string GetEnrollmentToken() const override { return enrollment_token_; }
  bool StoreDmToken(const std::string& token) override {
    dm_token_ = token;
    return true;
  }
  bool DeleteDmToken() override {
    dm_token_.clear();
    return true;
  }
  std::string GetDmToken() const override { return dm_token_; }

 private:
  std::string enrollment_token_;
  std::string dm_token_ = kStoredDmToken;
};

class TestDMStorage final : public device_management_storage::DMStorage {
 public:
  TestDMStorage(
      const base::FilePath& policy_cache_root,
      std::unique_ptr<device_management_storage::TokenServiceInterface>
          token_service)
      : storage_(device_management_storage::CreateDMStorage(
            policy_cache_root,
            std::move(token_service))) {
    ON_CALL(*this, PersistPolicies)
        .WillByDefault(
            [this](const device_management_storage::DMPolicyMap& policy_map) {
              return storage_->PersistPolicies(policy_map);
            });
  }

  // device_management_storage::DMStorage:
  std::string GetDeviceID() const override { return storage_->GetDeviceID(); }
  bool IsEnrollmentMandatory() const override {
    return storage_->IsEnrollmentMandatory();
  }
  bool StoreEnrollmentToken(const std::string& token) override {
    return storage_->StoreEnrollmentToken(token);
  }
  bool DeleteEnrollmentToken() override {
    return storage_->DeleteEnrollmentToken();
  }
  std::string GetEnrollmentToken() const override {
    return storage_->GetEnrollmentToken();
  }
  bool StoreDmToken(const std::string& token) override {
    return storage_->StoreDmToken(token);
  }
  std::string GetDmToken() const override { return storage_->GetDmToken(); }
  bool InvalidateDMToken() override { return storage_->InvalidateDMToken(); }
  bool DeleteDMToken() override { return storage_->DeleteDMToken(); }
  bool IsValidDMToken() const override { return storage_->IsValidDMToken(); }
  bool IsDeviceDeregistered() const override {
    return storage_->IsDeviceDeregistered();
  }
  bool CanPersistPolicies() const override {
    return storage_->CanPersistPolicies();
  }
  MOCK_METHOD(bool,
              PersistPolicies,
              (const device_management_storage::DMPolicyMap& policy_map),
              (const, override));
  bool RemoveAllPolicies() const override {
    return storage_->RemoveAllPolicies();
  }
  std::unique_ptr<device_management_storage::CachedPolicyInfo>
  GetCachedPolicyInfo() const override {
    return storage_->GetCachedPolicyInfo();
  }
  std::optional<enterprise_management::PolicyData> ReadPolicyData(
      const std::string& policy_type) override {
    return storage_->ReadPolicyData(policy_type);
  }
  base::FilePath policy_cache_folder() const override {
    return storage_->policy_cache_folder();
  }

 private:
  ~TestDMStorage() override = default;

  scoped_refptr<device_management_storage::DMStorage> storage_;
};

enterprise_management::PolicyFetchResponse MakePolicyFetchResponse(
    const std::string& policy_type,
    const std::string& policy_value) {
  enterprise_management::PolicyData policy_data;
  policy_data.set_policy_type(policy_type);
  policy_data.set_policy_value(policy_value);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());
  return response;
}

}  // namespace

class PolicyFetchResponseProcessorTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(storage_dir_.CreateUniqueTempDir());
    dm_storage_ = base::MakeRefCounted<TestDMStorage>(
        storage_dir_.GetPath(), std::make_unique<TestTokenService>());
    client_ = std::make_unique<policy::MockCloudPolicyClient>(
        &fake_device_management_service_);
    processor_ = std::make_unique<PolicyFetchResponseProcessor>(
        dm_storage_, mock_validator_.Get());
  }

  base::test::TaskEnvironment environment_;
  base::ScopedTempDir storage_dir_;
  policy::MockJobCreationHandler mock_job_creation_handler_;
  policy::FakeDeviceManagementService fake_device_management_service_{
      &mock_job_creation_handler_};
  scoped_refptr<TestDMStorage> dm_storage_;
  std::unique_ptr<policy::MockCloudPolicyClient> client_;
  base::MockCallback<PolicyFetchResponseValidator> mock_validator_;
  std::unique_ptr<PolicyFetchResponseProcessor> processor_;
};

TEST_F(PolicyFetchResponseProcessorTest, NonSuccessDmStatus) {
  client_->SetStatus(policy::DM_STATUS_REQUEST_FAILED);
  client_->SetPolicy(kPolicyType1, /*settings_entity_id=*/"",
                     MakePolicyFetchResponse(kPolicyType1, kPolicyValue1));

  EXPECT_CALL(mock_validator_, Run).Times(0);
  EXPECT_CALL(*dm_storage_, PersistPolicies).Times(0);

  PolicyFetchResponseProcessor::Result result =
      processor_->Process(*client_, kDmToken, kDeviceId,
                          device_management_storage::CachedPolicyInfo(),
                          {.allow_empty_responses = true});

  EXPECT_EQ(result.outcome,
            PolicyFetchResponseProcessor::Result::Outcome::kFetchFailed);
  EXPECT_TRUE(result.status.EqualsDeviceManagementStatus(
      policy::DM_STATUS_REQUEST_FAILED));
  EXPECT_EQ(result.validation_result, nullptr);
  EXPECT_TRUE(result.persisted_policies.empty());
}

TEST_F(PolicyFetchResponseProcessorTest, EmptyResponsesAllowed) {
  client_->SetStatus(policy::DM_STATUS_SUCCESS);

  EXPECT_CALL(mock_validator_, Run).Times(0);
  EXPECT_CALL(*dm_storage_, PersistPolicies(IsEmpty())).Times(1);

  PolicyFetchResponseProcessor::Result result =
      processor_->Process(*client_, kDmToken, kDeviceId,
                          device_management_storage::CachedPolicyInfo(),
                          {.allow_empty_responses = true});

  EXPECT_EQ(result.outcome,
            PolicyFetchResponseProcessor::Result::Outcome::kSuccess);
  EXPECT_TRUE(result.status.ok());
  EXPECT_EQ(result.validation_result, nullptr);
  EXPECT_TRUE(result.persisted_policies.empty());
}

TEST_F(PolicyFetchResponseProcessorTest, EmptyResponsesDisallowed) {
  client_->SetStatus(policy::DM_STATUS_SUCCESS);

  EXPECT_CALL(mock_validator_, Run).Times(0);
  EXPECT_CALL(*dm_storage_, PersistPolicies).Times(0);

  PolicyFetchResponseProcessor::Result result =
      processor_->Process(*client_, kDmToken, kDeviceId,
                          device_management_storage::CachedPolicyInfo(),
                          {.allow_empty_responses = false});

  EXPECT_EQ(result.outcome,
            PolicyFetchResponseProcessor::Result::Outcome::kFetchFailed);
  EXPECT_TRUE(result.status.EqualsDeviceManagementStatus(
      policy::DM_STATUS_RESPONSE_DECODING_ERROR));
  EXPECT_EQ(result.validation_result, nullptr);
  EXPECT_TRUE(result.persisted_policies.empty());
}

TEST_F(PolicyFetchResponseProcessorTest, ValidationFailureReturnsDetails) {
  static constexpr char kPolicyToken[] = "test-policy-token";

  client_->SetStatus(policy::DM_STATUS_SUCCESS);
  client_->SetPolicy(kPolicyType1, /*settings_entity_id=*/"",
                     MakePolicyFetchResponse(kPolicyType1, kPolicyValue1));

  EXPECT_CALL(mock_validator_, Run(kDmToken, kDeviceId, "", 0, _)).WillOnce([] {
    auto validation_result =
        std::make_unique<policy::CloudPolicyValidatorBase::ValidationResult>();
    validation_result->status =
        policy::CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE;
    validation_result->policy_token = kPolicyToken;
    validation_result->value_validation_issues.push_back(
        {.policy_name = "policy_name",
         .severity = policy::ValueValidationIssue::kError,
         .message = "bad value"});
    return validation_result;
  });
  EXPECT_CALL(*dm_storage_, PersistPolicies).Times(0);

  PolicyFetchResponseProcessor::Result result =
      processor_->Process(*client_, kDmToken, kDeviceId,
                          device_management_storage::CachedPolicyInfo(),
                          {.allow_empty_responses = true});

  EXPECT_EQ(result.outcome,
            PolicyFetchResponseProcessor::Result::Outcome::kValidationFailed);
  EXPECT_TRUE(result.status.EqualsCloudPolicyValidationResult(
      policy::CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE));
  ASSERT_NE(result.validation_result, nullptr);
  EXPECT_EQ(result.validation_result->status,
            policy::CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE);
  EXPECT_EQ(result.validation_result->policy_token, kPolicyToken);
  EXPECT_EQ(result.validation_result->value_validation_issues.size(), 1u);
  EXPECT_TRUE(result.persisted_policies.empty());
  EXPECT_FALSE(dm_storage_->ReadPolicyData(kPolicyType1).has_value());
}

TEST_F(PolicyFetchResponseProcessorTest,
       ValidationShortCircuitsOnFirstFailure) {
  client_->SetStatus(policy::DM_STATUS_SUCCESS);
  client_->SetPolicy(kPolicyType1, /*settings_entity_id=*/"",
                     MakePolicyFetchResponse(kPolicyType1, kPolicyValue1));
  client_->SetPolicy(kPolicyType2, /*settings_entity_id=*/"",
                     MakePolicyFetchResponse(kPolicyType2, kPolicyValue2));

  EXPECT_CALL(mock_validator_, Run).WillOnce([] {
    auto validation_result =
        std::make_unique<policy::CloudPolicyValidatorBase::ValidationResult>();
    validation_result->status =
        policy::CloudPolicyValidatorBase::VALIDATION_POLICY_PARSE_ERROR;
    return validation_result;
  });
  EXPECT_CALL(*dm_storage_, PersistPolicies).Times(0);

  PolicyFetchResponseProcessor::Result result =
      processor_->Process(*client_, kDmToken, kDeviceId,
                          device_management_storage::CachedPolicyInfo(),
                          {.allow_empty_responses = false});

  EXPECT_EQ(result.outcome,
            PolicyFetchResponseProcessor::Result::Outcome::kValidationFailed);
  EXPECT_TRUE(result.status.EqualsCloudPolicyValidationResult(
      policy::CloudPolicyValidatorBase::VALIDATION_POLICY_PARSE_ERROR));
  ASSERT_NE(result.validation_result, nullptr);
}

TEST_F(PolicyFetchResponseProcessorTest, PersistenceFailure) {
  client_->SetStatus(policy::DM_STATUS_SUCCESS);
  client_->SetPolicy(kPolicyType1, /*settings_entity_id=*/"",
                     MakePolicyFetchResponse(kPolicyType1, kPolicyValue1));

  EXPECT_CALL(mock_validator_, Run).WillOnce([] {
    auto validation_result =
        std::make_unique<policy::CloudPolicyValidatorBase::ValidationResult>();
    validation_result->status = policy::CloudPolicyValidatorBase::VALIDATION_OK;
    return validation_result;
  });
  EXPECT_CALL(*dm_storage_, PersistPolicies).WillOnce(Return(false));

  PolicyFetchResponseProcessor::Result result =
      processor_->Process(*client_, kDmToken, kDeviceId,
                          device_management_storage::CachedPolicyInfo(),
                          {.allow_empty_responses = false});

  EXPECT_EQ(result.outcome,
            PolicyFetchResponseProcessor::Result::Outcome::kPersistenceFailed);
  EXPECT_TRUE(result.status.EqualsApplicationError(
      ApplicationError::kPolicyPersistenceFailed));
  EXPECT_EQ(result.validation_result, nullptr);
  EXPECT_TRUE(result.persisted_policies.empty());
}

TEST_F(PolicyFetchResponseProcessorTest, SuccessPersistsAndReturnsPolicies) {
  static constexpr char kPublicKey[] = "test-public-key";
  static constexpr int kPublicKeyVersion = 42;
  static constexpr int64_t kTimestamp = 12345;

  enterprise_management::PublicKeyVerificationData key_verification_data;
  key_verification_data.set_new_public_key(kPublicKey);
  key_verification_data.set_new_public_key_version(kPublicKeyVersion);
  enterprise_management::PolicyData cached_policy_data;
  cached_policy_data.set_timestamp(kTimestamp);
  enterprise_management::PolicyFetchResponse cached_response;
  cached_response.set_policy_data(cached_policy_data.SerializeAsString());
  cached_response.set_new_public_key_verification_data(
      key_verification_data.SerializeAsString());
  device_management_storage::CachedPolicyInfo cached_policy_info;
  ASSERT_TRUE(cached_policy_info.Populate(cached_response.SerializeAsString()));

  enterprise_management::PolicyFetchResponse response1 =
      MakePolicyFetchResponse(kPolicyType1, kPolicyValue1);
  enterprise_management::PolicyFetchResponse response2 =
      MakePolicyFetchResponse(kPolicyType2, kPolicyValue2);

  client_->SetStatus(policy::DM_STATUS_SUCCESS);
  client_->SetPolicy(kPolicyType1, /*settings_entity_id=*/"entity-1",
                     response1);
  client_->SetPolicy(kPolicyType2, /*settings_entity_id=*/"", response2);

  EXPECT_CALL(mock_validator_,
              Run(kDmToken, kDeviceId, kPublicKey, kTimestamp, _))
      .Times(2)
      .WillRepeatedly([] {
        auto validation_result = std::make_unique<
            policy::CloudPolicyValidatorBase::ValidationResult>();
        validation_result->status =
            policy::CloudPolicyValidatorBase::VALIDATION_OK;
        return validation_result;
      });
  EXPECT_CALL(*dm_storage_, PersistPolicies).Times(1);

  PolicyFetchResponseProcessor::Result result =
      processor_->Process(*client_, kDmToken, kDeviceId, cached_policy_info,
                          {.allow_empty_responses = false});

  EXPECT_EQ(result.outcome,
            PolicyFetchResponseProcessor::Result::Outcome::kSuccess);
  EXPECT_TRUE(result.status.ok());
  EXPECT_EQ(result.validation_result, nullptr);
  EXPECT_THAT(
      result.persisted_policies,
      UnorderedElementsAre(Pair(kPolicyType1, response1.SerializeAsString()),
                           Pair(kPolicyType2, response2.SerializeAsString())));

  std::optional<enterprise_management::PolicyData> read_data1 =
      dm_storage_->ReadPolicyData(kPolicyType1);
  ASSERT_TRUE(read_data1);
  EXPECT_EQ(read_data1->policy_value(), kPolicyValue1);

  std::optional<enterprise_management::PolicyData> read_data2 =
      dm_storage_->ReadPolicyData(kPolicyType2);
  ASSERT_TRUE(read_data2);
  EXPECT_EQ(read_data2->policy_value(), kPolicyValue2);
}

}  // namespace enterprise_companion
