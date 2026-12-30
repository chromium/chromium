// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/enterprise_companion/dm_client.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/enterprise_companion/constants.h"
#include "chrome/enterprise_companion/device_management_storage/dm_storage.h"
#include "chrome/enterprise_companion/enterprise_companion_status.h"
#include "chrome/enterprise_companion/event_logger.h"
#include "chrome/enterprise_companion/proto/enterprise_companion_event.pb.h"
#include "chrome/enterprise_companion/token_renewal_manager.h"
#include "components/policy/core/common/cloud/client_data_delegate.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_client_types.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/cloud/cloud_policy_validator.h"
#include "components/policy/core/common/cloud/device_management_service.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/policy/core/common/cloud/mock_device_management_service.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "net/http/http_status_code.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_companion {

namespace {
constexpr char kFakeDeviceId[] = "test-device-id";
constexpr char kFakeEnrollmentToken[] = "TestEnrollmentToken";
constexpr char kFakeDMToken[] = "test-dm-token";
constexpr char kPolicyType1[] = "google/test-policy-type-1";
constexpr char kPolicyValue1[] = "test policy value 1";
constexpr char kPolicyType2[] = "google/test-policy-type-2";
constexpr char kPolicyValue2[] = "test policy value 2";
constexpr char kPublicKey1[] = "new public key 1";
constexpr char kPolicyValue3[] = "test policy value 3";
constexpr int kPublicKey1Version = 100;
constexpr int kTimestamp1 = 42;
constexpr int kTimestamp2 = 84;

using ::policy::PolicyFetchReason;
using ::testing::_;
using ::testing::ElementsAre;

class TestFailedEnrollmentTokenService : public FailedEnrollmentTokenService {
 public:
  TestFailedEnrollmentTokenService() = default;
  ~TestFailedEnrollmentTokenService() override = default;

  bool StoreFailedEnrollmentToken(const std::string& token) override {
    token_ = token;
    return true;
  }

  bool DeleteFailedEnrollmentToken() override {
    token_.clear();
    return true;
  }

  std::string GetFailedEnrollmentToken() const override { return token_; }

 private:
  std::string token_;
};

// Wraps a real DM storage instance allowing behavior to be augmented by tests.
class TestDMStorage final : public device_management_storage::DMStorage {
 public:
  TestDMStorage(
      const base::FilePath& policy_cache_root,
      std::unique_ptr<device_management_storage::TokenServiceInterface>
          token_service)
      : storage_(device_management_storage::CreateDMStorage(
            policy_cache_root,
            std::move(token_service))) {}

  void SetCanPersistPolicies(bool can_persist_policies) {
    can_persist_policies_ = can_persist_policies;
  }

  void SetWillPersistPolicies(bool will_persist_policies) {
    will_persist_policies_ = will_persist_policies;
  }

  void SetWillStoreDmToken(bool will_store_dm_token) {
    will_store_dm_token_ = will_store_dm_token;
  }

  // Overrides for DMStorage.
  bool CanPersistPolicies() const override { return can_persist_policies_; }

  bool PersistPolicies(
      const device_management_storage::DMPolicyMap& policy_map) const override {
    return will_persist_policies_ ? storage_->PersistPolicies(policy_map)
                                  : false;
  }

  std::string GetDeviceID() const override { return storage_->GetDeviceID(); }

  bool IsEnrollmentMandatory() const override {
    return storage_->IsEnrollmentMandatory();
  }

  bool StoreEnrollmentToken(const std::string& enrollment_token) override {
    return storage_->StoreEnrollmentToken(enrollment_token);
  }

  bool DeleteEnrollmentToken() override {
    return storage_->DeleteEnrollmentToken();
  }

  std::string GetEnrollmentToken() const override {
    return storage_->GetEnrollmentToken();
  }

  bool StoreDmToken(const std::string& dm_token) override {
    return will_store_dm_token_ ? storage_->StoreDmToken(dm_token) : false;
  }

  std::string GetDmToken() const override { return storage_->GetDmToken(); }

  bool InvalidateDMToken() override { return storage_->InvalidateDMToken(); }

  bool DeleteDMToken() override { return storage_->DeleteDMToken(); }

  bool IsValidDMToken() const override { return storage_->IsValidDMToken(); }

  bool IsDeviceDeregistered() const override {
    return storage_->IsDeviceDeregistered();
  }

  bool RemoveAllPolicies() const override {
    return storage_->RemoveAllPolicies();
  }

  int get_cached_policy_info_call_count() const {
    return get_cached_policy_info_call_count_;
  }

  std::unique_ptr<device_management_storage::CachedPolicyInfo>
  GetCachedPolicyInfo() const override {
    ++get_cached_policy_info_call_count_;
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
  bool can_persist_policies_ = true;
  bool will_persist_policies_ = true;
  bool will_store_dm_token_ = true;
  mutable int get_cached_policy_info_call_count_ = 0;
};

class MockCloudPolicyClient : public policy::MockCloudPolicyClient {
 public:
  explicit MockCloudPolicyClient(policy::DeviceManagementService* service)
      : policy::MockCloudPolicyClient(service) {}

  MOCK_METHOD(void,
              RegisterPolicyAgentWithEnrollmentToken,
              (const std::string& token,
               const std::string& client_id,
               const policy::ClientDataDelegate& client_data_delegate),
              (override));
};

class TestTokenService
    : public device_management_storage::TokenServiceInterface {
 public:
  // Overrides for TokenServiceInterface.
  std::string GetDeviceID() const override { return kFakeDeviceId; }

  bool IsEnrollmentMandatory() const override { return false; }

  bool StoreEnrollmentToken(const std::string& enrollment_token) override {
    enrollment_token_ = enrollment_token;
    return true;
  }

  bool DeleteEnrollmentToken() override { return StoreEnrollmentToken(""); }

  std::string GetEnrollmentToken() const override { return enrollment_token_; }

  bool StoreDmToken(const std::string& dm_token) override {
    dm_token_ = dm_token;
    return true;
  }

  bool DeleteDmToken() override {
    dm_token_.clear();
    return true;
  }

  std::string GetDmToken() const override { return dm_token_; }

 private:
  std::string enrollment_token_;
  std::string dm_token_;
};

class TestEventLogger : public EnterpriseCompanionEventLogger {
 public:
  struct RenewalEvent {
    proto::BrowserDmTokenRenewalEvent::Outcome outcome;
    EnterpriseCompanionStatus status;

    bool operator==(const RenewalEvent&) const = default;
  };

  const std::vector<EnterpriseCompanionStatus>& registration_events() {
    return registration_events_;
  }
  const std::vector<EnterpriseCompanionStatus>& policy_fetch_events() {
    return policy_fetch_events_;
  }
  const std::vector<RenewalEvent>& browser_dm_token_renewal_events() const {
    return browser_dm_token_renewal_events_;
  }
  const std::vector<RenewalEvent>& flushed_browser_dm_token_renewal_events()
      const {
    return flushed_browser_dm_token_renewal_events_;
  }
  int flush_count() const { return flush_count_; }
  void set_on_flush(base::OnceClosure on_flush) {
    on_flush_ = std::move(on_flush);
  }

  void LogRegisterPolicyAgentEvent(
      base::Time start_time,
      StatusCallback callback,
      const EnterpriseCompanionStatus& status) override {
    registration_events_.push_back(status);
    std::move(callback).Run(status);
  }

  void LogPolicyFetchEvent(base::Time start_time,
                           StatusCallback callback,
                           const EnterpriseCompanionStatus& status) override {
    policy_fetch_events_.push_back(status);
    std::move(callback).Run(status);
  }

  void LogBrowserDmTokenRenewalEvent(
      base::Time start_time,
      proto::BrowserDmTokenRenewalEvent::Outcome outcome,
      const EnterpriseCompanionStatus& status) override {
    EXPECT_FALSE(start_time.is_null());
    browser_dm_token_renewal_events_.push_back(
        {.outcome = outcome, .status = status});
  }

  void Flush(base::OnceClosure callback) override {
    ++flush_count_;
    flushed_browser_dm_token_renewal_events_ = browser_dm_token_renewal_events_;
    if (on_flush_) {
      std::move(on_flush_).Run();
    }
    std::move(callback).Run();
  }

 private:
  ~TestEventLogger() override = default;

  std::vector<EnterpriseCompanionStatus> registration_events_;
  std::vector<EnterpriseCompanionStatus> policy_fetch_events_;
  std::vector<RenewalEvent> browser_dm_token_renewal_events_;
  std::vector<RenewalEvent> flushed_browser_dm_token_renewal_events_;
  int flush_count_ = 0;
  base::OnceClosure on_flush_;
};

}  // namespace

class DMClientTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(storage_dir_.CreateUniqueTempDir());

    std::unique_ptr<TestTokenService> test_token_service =
        std::make_unique<TestTokenService>();
    test_token_service_ = test_token_service.get();
    std::unique_ptr<TestFailedEnrollmentTokenService>
        test_failed_enrollment_token_service =
            std::make_unique<TestFailedEnrollmentTokenService>();
    test_failed_enrollment_token_service_ =
        test_failed_enrollment_token_service.get();
    mock_cloud_policy_client_ =
        new MockCloudPolicyClient(&fake_device_management_service_);
    dm_storage_ = base::MakeRefCounted<TestDMStorage>(
        storage_dir_.GetPath(), std::move(test_token_service));
    dm_client_ = CreateDMClient(
        base::BindLambdaForTesting([&](policy::DeviceManagementService*) {
          return base::WrapUnique<policy::CloudPolicyClient>(
              mock_cloud_policy_client_);
        }),
        dm_storage_, mock_policy_fetch_response_validator_.Get(),
        CreateDeviceManagementServiceConfig(),
        /*task_timeout=*/base::Milliseconds(250),
        std::move(test_failed_enrollment_token_service));
  }

  base::test::TaskEnvironment environment_;
  base::ScopedTempDir storage_dir_;
  policy::MockJobCreationHandler mock_job_creation_handler_;
  policy::FakeDeviceManagementService fake_device_management_service_ =
      policy::FakeDeviceManagementService(&mock_job_creation_handler_);
  scoped_refptr<TestDMStorage> dm_storage_;
  // `test_token_service_`, `mock_cloud_policy_client_`, and
  // `test_failed_enrollment_token_service_` are pointers to objects owned by
  // `dm_client_`. They must be destructed before the client to avoid raw_ptr
  // from complaining about dangling pointers.
  std::unique_ptr<DMClient> dm_client_;
  raw_ptr<TestTokenService> test_token_service_ = nullptr;
  raw_ptr<MockCloudPolicyClient> mock_cloud_policy_client_ = nullptr;
  raw_ptr<TestFailedEnrollmentTokenService>
      test_failed_enrollment_token_service_ = nullptr;
  base::MockCallback<PolicyFetchResponseValidator>
      mock_policy_fetch_response_validator_;
  scoped_refptr<TestEventLogger> test_event_logger_ =
      base::MakeRefCounted<TestEventLogger>();

  // Ensure a valid registration state by storing an enrollment token, fake
  // DM token, and configuring the cloud policy client.
  void EnsureRegistered() {
    test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
    test_token_service_->StoreDmToken(kFakeDMToken);
    mock_cloud_policy_client_->dm_token_ = kFakeDMToken;
    ASSERT_TRUE(mock_cloud_policy_client_->is_registered());
  }

  void SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::Status status) {
    EXPECT_CALL(mock_policy_fetch_response_validator_, Run)
        .WillRepeatedly(
            [status](const std::string&, const std::string&, const std::string&,
                     int64_t,
                     const enterprise_management::PolicyFetchResponse&) {
              auto result = std::make_unique<
                  policy::CloudPolicyValidatorBase::ValidationResult>();
              result->status = status;
              return result;
            });
  }

  TokenRenewalManager CreateTokenRenewalManager(
      base::RepeatingCallback<std::unique_ptr<policy::CloudPolicyClient>()>
          cloud_policy_client_factory = {},
      TokenRenewalManager::OnTokenRenewedCallback on_token_renewed = {}) {
    return TokenRenewalManager(std::move(cloud_policy_client_factory),
                               dm_storage_,
                               mock_policy_fetch_response_validator_.Get(),
                               std::move(on_token_renewed));
  }
};

TEST_F(DMClientTest, RegisterDeviceSuccess) {
  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken(kFakeEnrollmentToken,
                                                     kFakeDeviceId, _))
      .WillOnce([&] {
        mock_cloud_policy_client_->SetDMToken(kFakeDMToken);
        mock_cloud_policy_client_->NotifyRegistrationStateChanged();
      });

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_EQ(test_token_service_->GetDmToken(), kFakeDMToken);
  EXPECT_THAT(test_event_logger_->registration_events(),
              ElementsAre(EnterpriseCompanionStatus::Success()));
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, FillRegisterBrowserRequest) {
  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken(kFakeEnrollmentToken,
                                                     kFakeDeviceId, _))
      .WillOnce([&](const std::string&, const std::string&,
                    const policy::ClientDataDelegate& client_data_delegate) {
        enterprise_management::RegisterBrowserRequest request;
        base::RunLoop run_loop;
        client_data_delegate.FillRegisterBrowserRequest(&request,
                                                        run_loop.QuitClosure());
        run_loop.Run();

        EXPECT_EQ(request.os_platform(), policy::GetOSPlatform());
        EXPECT_EQ(request.os_version(), policy::GetOSVersion());
        ASSERT_TRUE(request.has_browser_device_identifier());
        EXPECT_FALSE(
            request.browser_device_identifier().computer_name().empty());

        // Complete the registration for the outer call.
        mock_cloud_policy_client_->SetDMToken(kFakeDMToken);
        mock_cloud_policy_client_->NotifyRegistrationStateChanged();
      });

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_EQ(test_token_service_->GetDmToken(), kFakeDMToken);
  EXPECT_THAT(test_event_logger_->registration_events(),
              ElementsAre(EnterpriseCompanionStatus::Success()));
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, RegisterDeviceFailure) {
  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken(kFakeEnrollmentToken,
                                                     kFakeDeviceId, _))
      .WillOnce([&] {
        mock_cloud_policy_client_->SetStatus(
            policy::DM_STATUS_SERVICE_INVALID_SERIAL_NUMBER);
        mock_cloud_policy_client_->NotifyClientError();
      });

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsDeviceManagementStatus(
            policy::DM_STATUS_SERVICE_INVALID_SERIAL_NUMBER));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_TRUE(test_token_service_->GetDmToken().empty());
  EXPECT_THAT(test_event_logger_->registration_events(),
              ElementsAre(EnterpriseCompanionStatus::FromDeviceManagementStatus(
                  policy::DM_STATUS_SERVICE_INVALID_SERIAL_NUMBER)));
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, RegistrationRemovesPolicies) {
  // Store some policies, a DM token must be preset to serialize the data.
  test_token_service_->StoreDmToken(kFakeDMToken);
  ::enterprise_management::PolicyFetchResponse fake_response;
  ::enterprise_management::PolicyData fake_policy_data;
  fake_policy_data.set_policy_value(kPolicyValue1);
  fake_response.set_policy_data(fake_policy_data.SerializeAsString());
  ASSERT_TRUE(dm_storage_->CanPersistPolicies());
  ASSERT_TRUE(dm_storage_->PersistPolicies(
      {{kPolicyType1, fake_response.SerializeAsString()}}));
  ASSERT_TRUE(dm_storage_->ReadPolicyData(kPolicyType1));

  // Delete the DM token to ensure registration is not skipped.
  test_token_service_->DeleteDmToken();
  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken(kFakeEnrollmentToken,
                                                     kFakeDeviceId, _))
      .WillOnce([&] {
        mock_cloud_policy_client_->SetDMToken(kFakeDMToken);
        mock_cloud_policy_client_->NotifyRegistrationStateChanged();
      });

  // Register the device. All policies should be removed as a side effect.
  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_FALSE(dm_storage_->ReadPolicyData(kPolicyType1));
  EXPECT_THAT(test_event_logger_->registration_events(),
              ElementsAre(EnterpriseCompanionStatus::Success()));
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, RegistrationSkippedNoEnrollmentToken) {
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken)
      .Times(0);

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_TRUE(test_token_service_->GetDmToken().empty());
}

TEST_F(DMClientTest, RegistrationSkippedAlreadyManaged) {
  EnsureRegistered();
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken)
      .Times(0);

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_EQ(test_token_service_->GetDmToken(), kFakeDMToken);
  // Skipping registration should result in no logged events.
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

// If a malformed DM token has been persisted to DM storage, DM client should
// ignore it and attempt to register using the enrollment token.
TEST_F(DMClientTest, MalformedDMTokenCanReregister) {
  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  // Tokens which aren't serializable as HTTP header values are invalid.
  test_token_service_->StoreDmToken("malformed\r\n\0token");
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken(kFakeEnrollmentToken,
                                                     kFakeDeviceId, _))
      .WillOnce([&] {
        mock_cloud_policy_client_->SetDMToken(kFakeDMToken);
        mock_cloud_policy_client_->NotifyRegistrationStateChanged();
      });

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_EQ(test_token_service_->GetDmToken(), kFakeDMToken);
  EXPECT_THAT(test_event_logger_->registration_events(),
              ElementsAre(EnterpriseCompanionStatus::Success()));
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, RegisterDeviceMalformedEnrollmentToken) {
  // Tokens which aren't serializable as HTTP header values are invalid.
  test_token_service_->StoreEnrollmentToken("malformed\r\n\0token");

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsApplicationError(
            ApplicationError::kInvalidEnrollmentToken));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_TRUE(test_token_service_->GetDmToken().empty());
  EXPECT_THAT(test_event_logger_->registration_events(),
              ElementsAre(EnterpriseCompanionStatus(
                  ApplicationError::kInvalidEnrollmentToken)));
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, RegisterDeviceFailureInvalidEnrollmentToken) {
  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken(kFakeEnrollmentToken,
                                                     kFakeDeviceId, _))
      .WillOnce([&] {
        mock_cloud_policy_client_->SetStatus(
            policy::DM_STATUS_SERVICE_MANAGEMENT_TOKEN_INVALID);
        mock_cloud_policy_client_->NotifyClientError();
      });

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsDeviceManagementStatus(
            policy::DM_STATUS_SERVICE_MANAGEMENT_TOKEN_INVALID));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_TRUE(test_token_service_->GetDmToken().empty());
  EXPECT_EQ(test_failed_enrollment_token_service_->GetFailedEnrollmentToken(),
            kFakeEnrollmentToken);
  EXPECT_THAT(test_event_logger_->registration_events(),
              ElementsAre(EnterpriseCompanionStatus::FromDeviceManagementStatus(
                  policy::DM_STATUS_SERVICE_MANAGEMENT_TOKEN_INVALID)));
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, RegisterDeviceEnrollmentBlocked) {
  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  test_failed_enrollment_token_service_->StoreFailedEnrollmentToken(
      kFakeEnrollmentToken);
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken)
      .Times(0);

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsApplicationError(
            ApplicationError::kEnrollmentBlocked));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_TRUE(test_token_service_->GetDmToken().empty());
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, RegisterDeviceRecoverFromFailedEnrollmentToken) {
  constexpr char kDifferentEnrollmentToken[] = "DifferentFakeEnrollmentToken";
  test_token_service_->StoreEnrollmentToken(kDifferentEnrollmentToken);
  test_failed_enrollment_token_service_->StoreFailedEnrollmentToken(
      kFakeEnrollmentToken);
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken(kDifferentEnrollmentToken,
                                                     kFakeDeviceId, _))
      .WillOnce([&] {
        mock_cloud_policy_client_->SetDMToken(kFakeDMToken);
        mock_cloud_policy_client_->NotifyRegistrationStateChanged();
      });

  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_EQ(test_token_service_->GetDmToken(), kFakeDMToken);
  // Verify that the successful enrollment deletes the failed token.
  EXPECT_TRUE(test_failed_enrollment_token_service_->GetFailedEnrollmentToken()
                  .empty());
  EXPECT_THAT(test_event_logger_->registration_events(),
              ElementsAre(EnterpriseCompanionStatus::Success()));
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, PoliciesPersistedThroughSkippedRegistration) {
  EnsureRegistered();

  ::enterprise_management::PolicyFetchResponse fake_response;
  ::enterprise_management::PolicyData fake_policy_data;
  fake_policy_data.set_policy_value(kPolicyValue1);
  fake_response.set_policy_data(fake_policy_data.SerializeAsString());
  ASSERT_TRUE(dm_storage_->CanPersistPolicies());
  ASSERT_TRUE(dm_storage_->PersistPolicies(
      {{kPolicyType1, fake_response.SerializeAsString()}}));
  ASSERT_TRUE(dm_storage_->ReadPolicyData(kPolicyType1));

  // Delete the DM token to ensure registration is not skipped.
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken)
      .Times(0);

  // Registration should be skipped as DM token is still present.
  base::RunLoop run_loop;
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_EQ(test_token_service_->GetDmToken(), kFakeDMToken);
  EXPECT_TRUE(dm_storage_->ReadPolicyData(kPolicyType1));
  // Skipping registration should result in no logged events.
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_TRUE(test_event_logger_->policy_fetch_events().empty());
}

TEST_F(DMClientTest, FetchPoliciesFailsIfNotRegistered) {
  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsApplicationError(
            ApplicationError::kRegistrationPreconditionFailed));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  std::unique_ptr<device_management_storage::CachedPolicyInfo>
      cached_policy_info = dm_storage_->GetCachedPolicyInfo();
  EXPECT_TRUE(cached_policy_info->public_key().empty());
  EXPECT_FALSE(cached_policy_info->has_key_version());
  EXPECT_EQ(cached_policy_info->timestamp(), 0);
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(test_event_logger_->policy_fetch_events(),
              ElementsAre(EnterpriseCompanionStatus(
                  ApplicationError::kRegistrationPreconditionFailed)));
}

TEST_F(DMClientTest, FetchPoliciesFailsIfDMStorageCannotPersist) {
  EnsureRegistered();
  dm_storage_->SetCanPersistPolicies(false);

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsApplicationError(
            ApplicationError::kPolicyPersistenceImpossible));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  std::unique_ptr<device_management_storage::CachedPolicyInfo>
      cached_policy_info = dm_storage_->GetCachedPolicyInfo();
  EXPECT_TRUE(cached_policy_info->public_key().empty());
  EXPECT_FALSE(cached_policy_info->has_key_version());
  EXPECT_EQ(cached_policy_info->timestamp(), 0);
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(test_event_logger_->policy_fetch_events(),
              ElementsAre(EnterpriseCompanionStatus(
                  ApplicationError::kPolicyPersistenceImpossible)));
}

TEST_F(DMClientTest, FetchPoliciesFailsIfCloudPolicyClientFails) {
  EnsureRegistered();

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    EXPECT_FALSE(mock_cloud_policy_client_->public_key_version_valid_);
    mock_cloud_policy_client_->SetStatus(
        policy::DM_STATUS_SERVICE_MANAGEMENT_TOKEN_INVALID);
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsDeviceManagementStatus(
            policy::DM_STATUS_SERVICE_MANAGEMENT_TOKEN_INVALID));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  std::unique_ptr<device_management_storage::CachedPolicyInfo>
      cached_policy_info = dm_storage_->GetCachedPolicyInfo();
  EXPECT_TRUE(cached_policy_info->public_key().empty());
  EXPECT_FALSE(cached_policy_info->has_key_version());
  EXPECT_EQ(cached_policy_info->timestamp(), 0);
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(test_event_logger_->policy_fetch_events(),
              ElementsAre(EnterpriseCompanionStatus::FromDeviceManagementStatus(
                  policy::DM_STATUS_SERVICE_MANAGEMENT_TOKEN_INVALID)));
  EXPECT_TRUE(test_failed_enrollment_token_service_->GetFailedEnrollmentToken()
                  .empty());
}

TEST_F(DMClientTest, FetchPoliciesFailsIfFetchResultInvalid) {
  EnsureRegistered();

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    EXPECT_FALSE(mock_cloud_policy_client_->public_key_version_valid_);
    mock_cloud_policy_client_->SetPolicy(
        kPolicyType1, /*settings_entity_id=*/"",
        enterprise_management::PolicyFetchResponse());
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });
  EXPECT_CALL(*mock_cloud_policy_client_,
              UploadPolicyValidationReport(_, _, _, _, _, _))
      .WillOnce([&](policy::CloudPolicyValidatorBase::Status,
                    const std::vector<policy::ValueValidationIssue>&,
                    policy::ValidationAction, const std::string&,
                    const std::string&,
                    policy::CloudPolicyClient::ResultCallback callback) {
        std::move(callback).Run(policy::CloudPolicyClient::Result(
            policy::DeviceManagementStatus::DM_STATUS_SUCCESS));
      });
  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_POLICY_PARSE_ERROR);

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsCloudPolicyValidationResult(
            policy::CloudPolicyValidatorBase::VALIDATION_POLICY_PARSE_ERROR));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  std::unique_ptr<device_management_storage::CachedPolicyInfo>
      cached_policy_info = dm_storage_->GetCachedPolicyInfo();
  EXPECT_TRUE(cached_policy_info->public_key().empty());
  EXPECT_FALSE(cached_policy_info->has_key_version());
  EXPECT_EQ(cached_policy_info->timestamp(), 0);
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(
      test_event_logger_->policy_fetch_events(),
      ElementsAre(EnterpriseCompanionStatus::FromCloudPolicyValidationResult(
          policy::CloudPolicyValidatorBase::VALIDATION_POLICY_PARSE_ERROR)));
}

// If the fetched policies fail validation, the policy cache should be cleared.
// Subsequent policy fetches are not expected to use a stale value of the public
// key version that no longer matches cached_policy_info_.
TEST_F(DMClientTest, PolicyCacheClearedIfFetchResultInvalid) {
  // Store some policies, a DM token must be preset to serialize the data.
  EnsureRegistered();
  enterprise_management::PublicKeyVerificationData key_verification_data;
  key_verification_data.set_new_public_key(kPublicKey1);
  key_verification_data.set_new_public_key_version(kPublicKey1Version);
  ::enterprise_management::PolicyFetchResponse fake_response;
  ::enterprise_management::PolicyData fake_policy_data;
  fake_policy_data.set_timestamp(kTimestamp1);
  fake_policy_data.set_policy_value(kPolicyValue1);
  fake_response.set_policy_data(fake_policy_data.SerializeAsString());
  fake_response.set_new_public_key_verification_data(
      key_verification_data.SerializeAsString());
  ASSERT_TRUE(dm_storage_->CanPersistPolicies());
  ASSERT_TRUE(dm_storage_->PersistPolicies(
      {{kPolicyType1, fake_response.SerializeAsString()}}));
  ASSERT_TRUE(dm_storage_->ReadPolicyData(kPolicyType1));

  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE);
  EXPECT_CALL(*mock_cloud_policy_client_,
              UploadPolicyValidationReport(_, _, _, _, _, _))
      .WillOnce([&](policy::CloudPolicyValidatorBase::Status,
                    const std::vector<policy::ValueValidationIssue>&,
                    policy::ValidationAction, const std::string&,
                    const std::string&,
                    policy::CloudPolicyClient::ResultCallback callback) {
        std::move(callback).Run(policy::CloudPolicyClient::Result(
            policy::DeviceManagementStatus::DM_STATUS_SUCCESS));
      });
  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy)
      .WillOnce([&] {
        EXPECT_TRUE(mock_cloud_policy_client_->public_key_version_valid_);
        EXPECT_EQ(mock_cloud_policy_client_->public_key_version_,
                  kPublicKey1Version);
        mock_cloud_policy_client_->SetPolicy(
            kPolicyType1, /*settings_entity_id=*/"",
            enterprise_management::PolicyFetchResponse());
        mock_cloud_policy_client_->NotifyPolicyFetched();
      })
      .RetiresOnSaturation();

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsCloudPolicyValidationResult(
            policy::CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_FALSE(dm_storage_->ReadPolicyData(kPolicyType1));
  std::unique_ptr<device_management_storage::CachedPolicyInfo>
      cached_policy_info = dm_storage_->GetCachedPolicyInfo();
  EXPECT_TRUE(cached_policy_info->public_key().empty());
  EXPECT_FALSE(cached_policy_info->has_key_version());
  EXPECT_EQ(cached_policy_info->timestamp(), 0);

  // Subsequent policy fetches should clear the public key version in the client
  // rather than using the stale value that no longer matches
  // cached_policy_info_.
  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    EXPECT_FALSE(mock_cloud_policy_client_->public_key_version_valid_);
    mock_cloud_policy_client_->SetStatus(policy::DM_STATUS_REQUEST_FAILED);
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });

  base::RunLoop second_fetch_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsDeviceManagementStatus(
            policy::DM_STATUS_REQUEST_FAILED));
        test_event_logger_->Flush(second_fetch_loop.QuitClosure());
      }));
  second_fetch_loop.Run();

  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(
      test_event_logger_->policy_fetch_events(),
      ElementsAre(
          EnterpriseCompanionStatus::FromCloudPolicyValidationResult(
              policy::CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE),
          EnterpriseCompanionStatus::FromDeviceManagementStatus(
              policy::DM_STATUS_REQUEST_FAILED)));
}

TEST_F(DMClientTest, FetchPoliciesFailsIfResultCannotBePersisted) {
  EnsureRegistered();
  dm_storage_->SetWillPersistPolicies(false);

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    EXPECT_FALSE(mock_cloud_policy_client_->public_key_version_valid_);
    mock_cloud_policy_client_->SetPolicy(
        kPolicyType1, /*settings_entity_id=*/"",
        enterprise_management::PolicyFetchResponse());
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });
  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_OK);

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsApplicationError(
            ApplicationError::kPolicyPersistenceFailed));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  std::unique_ptr<device_management_storage::CachedPolicyInfo>
      cached_policy_info = dm_storage_->GetCachedPolicyInfo();
  EXPECT_TRUE(cached_policy_info->public_key().empty());
  EXPECT_FALSE(cached_policy_info->has_key_version());
  EXPECT_EQ(cached_policy_info->timestamp(), 0);
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(test_event_logger_->policy_fetch_events(),
              ElementsAre(EnterpriseCompanionStatus(
                  ApplicationError::kPolicyPersistenceFailed)));
}

TEST_F(DMClientTest, FetchPoliciesSuccess) {
  EnsureRegistered();

  enterprise_management::PublicKeyVerificationData key_verification_data;
  key_verification_data.set_new_public_key(kPublicKey1);
  key_verification_data.set_new_public_key_version(kPublicKey1Version);
  enterprise_management::PolicyData data1;
  data1.set_timestamp(kTimestamp1);
  data1.set_policy_type(kPolicyType1);
  data1.set_policy_value(kPolicyValue1);
  enterprise_management::PolicyFetchResponse response1;
  response1.set_policy_data(data1.SerializeAsString());
  response1.set_new_public_key_verification_data(
      key_verification_data.SerializeAsString());

  enterprise_management::PolicyData data2;
  data2.set_timestamp(kTimestamp1);
  data2.set_policy_type(kPolicyType2);
  data2.set_policy_value(kPolicyValue2);
  enterprise_management::PolicyFetchResponse response2;
  response2.set_policy_data(data2.SerializeAsString());

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    EXPECT_FALSE(mock_cloud_policy_client_->public_key_version_valid_);
    mock_cloud_policy_client_->SetPolicy(kPolicyType1, "", response1);
    mock_cloud_policy_client_->SetPolicy(kPolicyType2, "", response2);
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });
  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_OK);

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  std::unique_ptr<device_management_storage::CachedPolicyInfo>
      cached_policy_info = dm_storage_->GetCachedPolicyInfo();
  EXPECT_EQ(cached_policy_info->public_key(), kPublicKey1);
  EXPECT_EQ(cached_policy_info->key_version(), kPublicKey1Version);
  EXPECT_EQ(cached_policy_info->timestamp(), kTimestamp1);

  std::optional<enterprise_management::PolicyData> read_data1 =
      dm_storage_->ReadPolicyData(kPolicyType1);
  ASSERT_TRUE(read_data1);
  EXPECT_EQ(read_data1->SerializeAsString(), data1.SerializeAsString());

  std::optional<enterprise_management::PolicyData> read_data2 =
      dm_storage_->ReadPolicyData(kPolicyType2);
  ASSERT_TRUE(read_data2);
  EXPECT_EQ(read_data2->SerializeAsString(), data2.SerializeAsString());

  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(test_event_logger_->policy_fetch_events(),
              ElementsAre(EnterpriseCompanionStatus::Success()));
}

TEST_F(DMClientTest, FetchPoliciesOverwrite) {
  EnsureRegistered();

  // The responses from the first policy fetch will populate cached info.
  enterprise_management::PublicKeyVerificationData key_verification_data;
  key_verification_data.set_new_public_key(kPublicKey1);
  key_verification_data.set_new_public_key_version(kPublicKey1Version);
  enterprise_management::PolicyData data1;
  data1.set_timestamp(kTimestamp1);
  data1.set_policy_type(kPolicyType1);
  data1.set_policy_value(kPolicyValue1);
  enterprise_management::PolicyFetchResponse response1;
  response1.set_policy_data(data1.SerializeAsString());
  response1.set_new_public_key_verification_data(
      key_verification_data.SerializeAsString());

  enterprise_management::PolicyData data2;
  data2.set_timestamp(kTimestamp1);
  data2.set_policy_type(kPolicyType2);
  data2.set_policy_value(kPolicyValue2);
  enterprise_management::PolicyFetchResponse response2;
  response2.set_policy_data(data2.SerializeAsString());

  // The response from a subsequence policy fetch whose response does not
  // contain a new public key. The cached information should not change.
  enterprise_management::PolicyData data3;
  data3.set_timestamp(kTimestamp2);
  data3.set_policy_type(kPolicyType1);
  data3.set_policy_value(kPolicyValue3);
  enterprise_management::PolicyFetchResponse response3;
  response3.set_policy_data(data3.SerializeAsString());

  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_OK);

  testing::InSequence expect_calls_in_sequence;
  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    EXPECT_FALSE(mock_cloud_policy_client_->public_key_version_valid_);
    mock_cloud_policy_client_->SetPolicy(kPolicyType1, "", response1);
    mock_cloud_policy_client_->SetPolicy(kPolicyType2, "", response2);
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });
  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    EXPECT_TRUE(mock_cloud_policy_client_->public_key_version_valid_);
    EXPECT_EQ(mock_cloud_policy_client_->public_key_version_,
              kPublicKey1Version);
    mock_cloud_policy_client_->SetPolicy(kPolicyType1, "", response3);
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });

  base::RunLoop first_fetch_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(first_fetch_loop.QuitClosure());
      }));
  first_fetch_loop.Run();

  std::unique_ptr<device_management_storage::CachedPolicyInfo>
      cached_policy_info = dm_storage_->GetCachedPolicyInfo();
  EXPECT_EQ(cached_policy_info->public_key(), kPublicKey1);
  EXPECT_EQ(cached_policy_info->key_version(), kPublicKey1Version);
  EXPECT_EQ(cached_policy_info->timestamp(), kTimestamp1);

  base::RunLoop second_fetch_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(second_fetch_loop.QuitClosure());
      }));
  second_fetch_loop.Run();

  cached_policy_info = dm_storage_->GetCachedPolicyInfo();
  EXPECT_EQ(cached_policy_info->public_key(), kPublicKey1);
  EXPECT_EQ(cached_policy_info->key_version(), kPublicKey1Version);
  EXPECT_EQ(cached_policy_info->timestamp(), kTimestamp1);

  std::optional<enterprise_management::PolicyData> read_data1 =
      dm_storage_->ReadPolicyData(kPolicyType1);
  ASSERT_TRUE(read_data1);
  EXPECT_EQ(read_data1->SerializeAsString(), data3.SerializeAsString());

  std::optional<enterprise_management::PolicyData> read_data2 =
      dm_storage_->ReadPolicyData(kPolicyType2);
  ASSERT_TRUE(read_data2);
  EXPECT_EQ(read_data2->SerializeAsString(), data2.SerializeAsString());

  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(test_event_logger_->policy_fetch_events(),
              ElementsAre(EnterpriseCompanionStatus::Success(),
                          EnterpriseCompanionStatus::Success()));
}

// Tests that the DM token is removed if the server requests the device to be
// reset.
TEST_F(DMClientTest, FetchPoliciesReset) {
  EnsureRegistered();

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    EXPECT_FALSE(mock_cloud_policy_client_->public_key_version_valid_);
    mock_cloud_policy_client_->SetStatus(
        policy::DM_STATUS_SERVICE_DEVICE_NEEDS_RESET);
    mock_cloud_policy_client_->dm_token_.clear();
    mock_cloud_policy_client_->NotifyClientError();
    mock_cloud_policy_client_->NotifyRegistrationStateChanged();
  });

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kScheduled, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsDeviceManagementStatus(
            policy::DM_STATUS_SERVICE_DEVICE_NEEDS_RESET));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_TRUE(test_token_service_->GetDmToken().empty());
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(test_event_logger_->policy_fetch_events(),
              ElementsAre(EnterpriseCompanionStatus::FromDeviceManagementStatus(
                  policy::DM_STATUS_SERVICE_DEVICE_NEEDS_RESET)));
}

// Tests that the DM token is replaced with the invalid token if the server
// indicates that the device is not found.
TEST_F(DMClientTest, FetchPoliciesInvalidation) {
  EnsureRegistered();

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    EXPECT_FALSE(mock_cloud_policy_client_->public_key_version_valid_);
    mock_cloud_policy_client_->SetStatus(
        policy::DM_STATUS_SERVICE_DEVICE_NOT_FOUND);
    mock_cloud_policy_client_->dm_token_.clear();
    mock_cloud_policy_client_->NotifyClientError();
    mock_cloud_policy_client_->NotifyRegistrationStateChanged();
  });

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsDeviceManagementStatus(
            policy::DM_STATUS_SERVICE_DEVICE_NOT_FOUND));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();

  EXPECT_TRUE(dm_storage_->IsDeviceDeregistered());
  EXPECT_TRUE(test_event_logger_->registration_events().empty());
  EXPECT_THAT(test_event_logger_->policy_fetch_events(),
              ElementsAre(EnterpriseCompanionStatus::FromDeviceManagementStatus(
                  policy::DM_STATUS_SERVICE_DEVICE_NOT_FOUND)));
}

// Tests that the client is able to sequence multiple concurrent requests.
TEST_F(DMClientTest, OverlappingCallsSequenced) {
  using enum PolicyFetchReason;

  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  auto respond_to_enroll = [&] {
    mock_cloud_policy_client_->SetDMToken(kFakeDMToken);
    mock_cloud_policy_client_->NotifyRegistrationStateChanged();
  };
  auto respond_to_fetch = [&] {
    mock_cloud_policy_client_->SetStatus(policy::DM_STATUS_SUCCESS);
    mock_cloud_policy_client_->NotifyPolicyFetched();
  };
  testing::InSequence expect_calls_in_sequence;
  EXPECT_CALL(*mock_cloud_policy_client_,
              RegisterPolicyAgentWithEnrollmentToken)
      .WillOnce(respond_to_enroll);
  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy(kScheduled))
      .WillOnce(respond_to_fetch);
  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy(kUserRequest))
      .WillOnce(respond_to_fetch);
  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy(kUnspecified))
      .WillOnce(respond_to_fetch);

  base::RunLoop wait_for_all_tasks_complete;
  base::RepeatingClosure barrier =
      base::BarrierClosure(4, wait_for_all_tasks_complete.QuitClosure());
  dm_client_->RegisterPolicyAgent(
      test_event_logger_,
      base::BindLambdaForTesting(
          [&barrier](const EnterpriseCompanionStatus& status) {
            barrier.Run();
          }));
  for (const PolicyFetchReason reason : {
           kScheduled,
           kUserRequest,
           kUnspecified,
       }) {
    dm_client_->FetchPolicies(
        reason, test_event_logger_,
        base::BindLambdaForTesting(
            [&barrier](const EnterpriseCompanionStatus& status) {
              barrier.Run();
            }));
  }
  wait_for_all_tasks_complete.Run();
}

// Tests that the client can avoid hanging if CloudPolicyClient doesn't respond.
TEST_F(DMClientTest, HandlesTaskTimeout) {
  using enum PolicyFetchReason;

  EnsureRegistered();

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy(kScheduled));

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      kScheduled, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsApplicationError(
            ApplicationError::kCloudPolicyClientTimeout));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();
}

// If a task times out, future tasks shouldn't be broken.
TEST_F(DMClientTest, HandlesTasksAfterTimeout) {
  using enum PolicyFetchReason;

  EnsureRegistered();

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy(kScheduled));
  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy(kUserRequest))
      .WillOnce([&] {
        mock_cloud_policy_client_->SetStatus(policy::DM_STATUS_SUCCESS);
        mock_cloud_policy_client_->NotifyPolicyFetched();
      });

  {
    base::RunLoop run_loop;
    dm_client_->FetchPolicies(
        kScheduled, test_event_logger_,
        base::BindLambdaForTesting(
            [&](const EnterpriseCompanionStatus& status) {
              EXPECT_TRUE(status.EqualsApplicationError(
                  ApplicationError::kCloudPolicyClientTimeout));
              test_event_logger_->Flush(run_loop.QuitClosure());
            }));
    run_loop.Run();
  }

  {
    base::RunLoop run_loop;
    dm_client_->FetchPolicies(
        kUserRequest, test_event_logger_,
        base::BindLambdaForTesting(
            [&](const EnterpriseCompanionStatus& status) {
              EXPECT_TRUE(status.ok());
              test_event_logger_->Flush(run_loop.QuitClosure());
            }));
    run_loop.Run();
  }
}

TEST_F(DMClientTest, TokenRenewalManagerIgnoresWhenRenewalNotRequired) {
  TokenRenewalManager manager = CreateTokenRenewalManager();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(false);

  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken).Times(0);

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);
  EXPECT_TRUE(test_event_logger_->browser_dm_token_renewal_events().empty());
  EXPECT_EQ(test_event_logger_->flush_count(), 0);
}

TEST_F(DMClientTest, TokenRenewalManagerIgnoresNonBrowserPolicyTypes) {
  TokenRenewalManager manager = CreateTokenRenewalManager();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);

  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kGoogleUpdateMachineLevelOmahaPolicyType,
      /*settings_entity_id=*/"", response);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken).Times(0);

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);
  EXPECT_TRUE(test_event_logger_->browser_dm_token_renewal_events().empty());
  EXPECT_EQ(test_event_logger_->flush_count(), 0);
}

TEST_F(DMClientTest,
       TokenRenewalManagerCompletesRenewalAndUpdatesTokenAndCache) {
  constexpr char kNewDmToken[] = "new-dm-token";
  auto dedicated_mock_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_dedicated_client = dedicated_mock_client.get();

  enterprise_management::PublicKeyVerificationData key_verification_data;
  key_verification_data.set_new_public_key(kPublicKey1);
  key_verification_data.set_new_public_key_version(kPublicKey1Version);
  enterprise_management::PolicyData policy_data;
  policy_data.set_timestamp(kTimestamp1);
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());
  response.set_new_public_key_verification_data(
      key_verification_data.SerializeAsString());

  device_management_storage::CachedPolicyInfo cached_policy_info;
  ASSERT_TRUE(cached_policy_info.Populate(response.SerializeAsString()));

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  enterprise_management::PolicyData new_policy_data;
  new_policy_data.set_timestamp(kTimestamp1);
  new_policy_data.set_policy_type(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType);
  new_policy_data.set_policy_value(kPolicyValue1);
  enterprise_management::PolicyFetchResponse new_response;
  new_response.set_policy_data(new_policy_data.SerializeAsString());

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        enterprise_management::RenewDmTokenResponse renew_response;
        renew_response.set_device_management_token(kNewDmToken);
        std::move(callback).Run(policy::DM_STATUS_SUCCESS, renew_response);
      });

  EXPECT_CALL(*raw_dedicated_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));
  EXPECT_CALL(*raw_dedicated_client,
              FetchPolicy(PolicyFetchReason::kDmTokenRenewal))
      .WillOnce([&] {
        EXPECT_TRUE(raw_dedicated_client->public_key_version_valid_);
        EXPECT_EQ(raw_dedicated_client->public_key_version_,
                  kPublicKey1Version);
        EXPECT_EQ(raw_dedicated_client->types_to_fetch(),
                  mock_cloud_policy_client_->types_to_fetch());
        EXPECT_THAT(raw_dedicated_client->types_to_fetch(), testing::SizeIs(2));
        raw_dedicated_client->SetStatus(policy::DM_STATUS_SUCCESS);
        raw_dedicated_client->SetPolicy(
            policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType, "",
            new_response);
        raw_dedicated_client->NotifyPolicyFetched();
      });

  EXPECT_CALL(mock_policy_fetch_response_validator_,
              Run(kNewDmToken, kFakeDeviceId, kPublicKey1, kTimestamp1, _))
      .WillOnce([] {
        auto result = std::make_unique<
            policy::CloudPolicyValidatorBase::ValidationResult>();
        result->status = policy::CloudPolicyValidatorBase::VALIDATION_OK;
        return result;
      });

  base::MockCallback<TokenRenewalManager::OnTokenRenewedCallback>
      mock_on_token_renewed;
  EXPECT_CALL(mock_on_token_renewed, Run(kNewDmToken));

  TokenRenewalManager manager(
      base::BindLambdaForTesting([&] {
        return std::unique_ptr<policy::CloudPolicyClient>(
            std::move(dedicated_mock_client));
      }),
      dm_storage_, mock_policy_fetch_response_validator_.Get(),
      mock_on_token_renewed.Get());

  const int cached_info_reads_before =
      dm_storage_->get_cached_policy_info_call_count();
  manager.MaybeRenewDmToken(mock_cloud_policy_client_, cached_policy_info,
                            test_event_logger_);
  environment_.RunUntilIdle();

  EXPECT_EQ(dm_storage_->get_cached_policy_info_call_count(),
            cached_info_reads_before);
  EXPECT_EQ(dm_storage_->GetDmToken(), kNewDmToken);
  std::optional<enterprise_management::PolicyData> read_data =
      dm_storage_->ReadPolicyData(
          policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType);
  ASSERT_TRUE(read_data);
  EXPECT_EQ(read_data->SerializeAsString(),
            new_policy_data.SerializeAsString());
  EXPECT_THAT(test_event_logger_->browser_dm_token_renewal_events(),
              ElementsAre(TestEventLogger::RenewalEvent{
                  .outcome = proto::BrowserDmTokenRenewalEvent::SUCCESS,
                  .status = EnterpriseCompanionStatus::Success()}));
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
}

TEST_F(DMClientTest, TokenRenewalManagerFailsIfRenewDmTokenFails) {
  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        enterprise_management::RenewDmTokenResponse renew_response;
        std::move(callback).Run(policy::DM_STATUS_REQUEST_FAILED,
                                renew_response);
      });

  base::MockCallback<
      base::RepeatingCallback<std::unique_ptr<policy::CloudPolicyClient>()>>
      mock_client_factory;
  EXPECT_CALL(mock_client_factory, Run).Times(0);

  base::MockCallback<TokenRenewalManager::OnTokenRenewedCallback>
      mock_on_token_renewed;
  EXPECT_CALL(mock_on_token_renewed, Run).Times(0);

  TokenRenewalManager manager(mock_client_factory.Get(), dm_storage_,
                              mock_policy_fetch_response_validator_.Get(),
                              mock_on_token_renewed.Get());

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);
  environment_.RunUntilIdle();

  EXPECT_THAT(
      test_event_logger_->browser_dm_token_renewal_events(),
      ElementsAre(TestEventLogger::RenewalEvent{
          .outcome =
              proto::BrowserDmTokenRenewalEvent::RENEW_DM_TOKEN_REQUEST_FAILED,
          .status = EnterpriseCompanionStatus::FromDeviceManagementStatus(
              policy::DM_STATUS_REQUEST_FAILED)}));
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
}

TEST_F(DMClientTest,
       TokenRenewalManagerFailsIfRenewDmTokenReturnsInvalidToken) {
  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([](enterprise_management::RenewDmTokenRequest,
                   policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        enterprise_management::RenewDmTokenResponse renew_response;
        renew_response.set_device_management_token("invalid\r\ntoken");
        std::move(callback).Run(policy::DM_STATUS_SUCCESS, renew_response);
      });

  base::MockCallback<
      base::RepeatingCallback<std::unique_ptr<policy::CloudPolicyClient>()>>
      mock_client_factory;
  EXPECT_CALL(mock_client_factory, Run).Times(0);

  base::MockCallback<TokenRenewalManager::OnTokenRenewedCallback>
      mock_on_token_renewed;
  EXPECT_CALL(mock_on_token_renewed, Run).Times(0);

  TokenRenewalManager manager(mock_client_factory.Get(), dm_storage_,
                              mock_policy_fetch_response_validator_.Get(),
                              mock_on_token_renewed.Get());

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);

  EXPECT_THAT(
      test_event_logger_->browser_dm_token_renewal_events(),
      ElementsAre(TestEventLogger::RenewalEvent{
          .outcome =
              proto::BrowserDmTokenRenewalEvent::RENEW_DM_TOKEN_REQUEST_FAILED,
          .status = EnterpriseCompanionStatus::FromDeviceManagementStatus(
              policy::DM_STATUS_RESPONSE_DECODING_ERROR)}));
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
}

TEST_F(DMClientTest, TokenRenewalManagerFailsIfDedicatedFetchFails) {
  constexpr char kNewDmToken[] = "new-dm-token";
  auto dedicated_mock_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_dedicated_client = dedicated_mock_client.get();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        enterprise_management::RenewDmTokenResponse renew_response;
        renew_response.set_device_management_token(kNewDmToken);
        std::move(callback).Run(policy::DM_STATUS_SUCCESS, renew_response);
      });

  EXPECT_CALL(*raw_dedicated_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));
  EXPECT_CALL(*raw_dedicated_client,
              FetchPolicy(PolicyFetchReason::kDmTokenRenewal))
      .WillOnce([&] {
        EXPECT_EQ(raw_dedicated_client->types_to_fetch(),
                  mock_cloud_policy_client_->types_to_fetch());
        raw_dedicated_client->SetStatus(policy::DM_STATUS_REQUEST_FAILED);
        raw_dedicated_client->NotifyClientError();
      });

  base::MockCallback<TokenRenewalManager::OnTokenRenewedCallback>
      mock_on_token_renewed;
  EXPECT_CALL(mock_on_token_renewed, Run).Times(0);

  TokenRenewalManager manager(
      base::BindLambdaForTesting([&] {
        return std::unique_ptr<policy::CloudPolicyClient>(
            std::move(dedicated_mock_client));
      }),
      dm_storage_, mock_policy_fetch_response_validator_.Get(),
      mock_on_token_renewed.Get());

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);
  environment_.RunUntilIdle();

  EXPECT_NE(dm_storage_->GetDmToken(), kNewDmToken);
  EXPECT_THAT(
      test_event_logger_->browser_dm_token_renewal_events(),
      ElementsAre(TestEventLogger::RenewalEvent{
          .outcome = proto::BrowserDmTokenRenewalEvent::POLICY_FETCH_FAILED,
          .status = EnterpriseCompanionStatus::FromDeviceManagementStatus(
              policy::DM_STATUS_REQUEST_FAILED)}));
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
}

TEST_F(DMClientTest, TokenRenewalManagerFailsIfValidationFails) {
  constexpr char kNewDmToken[] = "new-dm-token";
  auto dedicated_mock_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_dedicated_client = dedicated_mock_client.get();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  enterprise_management::PolicyFetchResponse new_response;
  new_response.set_policy_data("some policy data");

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        enterprise_management::RenewDmTokenResponse renew_response;
        renew_response.set_device_management_token(kNewDmToken);
        std::move(callback).Run(policy::DM_STATUS_SUCCESS, renew_response);
      });

  EXPECT_CALL(*raw_dedicated_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));
  EXPECT_CALL(*raw_dedicated_client,
              FetchPolicy(PolicyFetchReason::kDmTokenRenewal))
      .WillOnce([&] {
        EXPECT_EQ(raw_dedicated_client->types_to_fetch(),
                  mock_cloud_policy_client_->types_to_fetch());
        EXPECT_THAT(raw_dedicated_client->types_to_fetch(), testing::SizeIs(2));
        raw_dedicated_client->SetStatus(policy::DM_STATUS_SUCCESS);
        raw_dedicated_client->SetPolicy(
            policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType, "",
            new_response);
        raw_dedicated_client->NotifyPolicyFetched();
      });

  EXPECT_CALL(mock_policy_fetch_response_validator_,
              Run(kNewDmToken, kFakeDeviceId, _, _, _))
      .WillOnce([] {
        auto result = std::make_unique<
            policy::CloudPolicyValidatorBase::ValidationResult>();
        result->status =
            policy::CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE;
        return result;
      });

  base::MockCallback<TokenRenewalManager::OnTokenRenewedCallback>
      mock_on_token_renewed;
  EXPECT_CALL(mock_on_token_renewed, Run).Times(0);

  TokenRenewalManager manager(
      base::BindLambdaForTesting([&] {
        return std::unique_ptr<policy::CloudPolicyClient>(
            std::move(dedicated_mock_client));
      }),
      dm_storage_, mock_policy_fetch_response_validator_.Get(),
      mock_on_token_renewed.Get());

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);
  environment_.RunUntilIdle();

  EXPECT_NE(dm_storage_->GetDmToken(), kNewDmToken);
  EXPECT_THAT(
      test_event_logger_->browser_dm_token_renewal_events(),
      ElementsAre(TestEventLogger::RenewalEvent{
          .outcome =
              proto::BrowserDmTokenRenewalEvent::POLICY_VALIDATION_FAILED,
          .status = EnterpriseCompanionStatus::FromCloudPolicyValidationResult(
              policy::CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE)}));
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
}

TEST_F(DMClientTest, TokenRenewalManagerFailsIfResponsesEmpty) {
  constexpr char kNewDmToken[] = "new-dm-token";
  auto dedicated_mock_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_dedicated_client = dedicated_mock_client.get();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        enterprise_management::RenewDmTokenResponse renew_response;
        renew_response.set_device_management_token(kNewDmToken);
        std::move(callback).Run(policy::DM_STATUS_SUCCESS, renew_response);
      });

  EXPECT_CALL(*raw_dedicated_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));
  EXPECT_CALL(*raw_dedicated_client,
              FetchPolicy(PolicyFetchReason::kDmTokenRenewal))
      .WillOnce([&] {
        EXPECT_EQ(raw_dedicated_client->types_to_fetch(),
                  mock_cloud_policy_client_->types_to_fetch());
        raw_dedicated_client->SetStatus(policy::DM_STATUS_SUCCESS);
        raw_dedicated_client->NotifyPolicyFetched();
      });

  EXPECT_CALL(mock_policy_fetch_response_validator_, Run).Times(0);

  base::MockCallback<TokenRenewalManager::OnTokenRenewedCallback>
      mock_on_token_renewed;
  EXPECT_CALL(mock_on_token_renewed, Run).Times(0);

  TokenRenewalManager manager(
      base::BindLambdaForTesting([&] {
        return std::unique_ptr<policy::CloudPolicyClient>(
            std::move(dedicated_mock_client));
      }),
      dm_storage_, mock_policy_fetch_response_validator_.Get(),
      mock_on_token_renewed.Get());

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);
  environment_.RunUntilIdle();

  EXPECT_NE(dm_storage_->GetDmToken(), kNewDmToken);
  EXPECT_THAT(
      test_event_logger_->browser_dm_token_renewal_events(),
      ElementsAre(TestEventLogger::RenewalEvent{
          .outcome = proto::BrowserDmTokenRenewalEvent::POLICY_FETCH_FAILED,
          .status = EnterpriseCompanionStatus::FromDeviceManagementStatus(
              policy::DM_STATUS_RESPONSE_DECODING_ERROR)}));
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
}

TEST_F(DMClientTest, TokenRenewalManagerFailsIfDedicatedFetchReturnsDmError) {
  constexpr char kNewDmToken[] = "new-dm-token";
  auto dedicated_mock_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_dedicated_client = dedicated_mock_client.get();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        enterprise_management::RenewDmTokenResponse renew_response;
        renew_response.set_device_management_token(kNewDmToken);
        std::move(callback).Run(policy::DM_STATUS_SUCCESS, renew_response);
      });

  EXPECT_CALL(*raw_dedicated_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));
  EXPECT_CALL(*raw_dedicated_client,
              FetchPolicy(PolicyFetchReason::kDmTokenRenewal))
      .WillOnce([&] {
        raw_dedicated_client->SetStatus(policy::DM_STATUS_REQUEST_FAILED);
        raw_dedicated_client->NotifyPolicyFetched();
      });

  EXPECT_CALL(mock_policy_fetch_response_validator_, Run).Times(0);

  base::MockCallback<TokenRenewalManager::OnTokenRenewedCallback>
      mock_on_token_renewed;
  EXPECT_CALL(mock_on_token_renewed, Run).Times(0);

  TokenRenewalManager manager(
      base::BindLambdaForTesting([&] {
        return std::unique_ptr<policy::CloudPolicyClient>(
            std::move(dedicated_mock_client));
      }),
      dm_storage_, mock_policy_fetch_response_validator_.Get(),
      mock_on_token_renewed.Get());

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);
  environment_.RunUntilIdle();

  EXPECT_NE(dm_storage_->GetDmToken(), kNewDmToken);
  EXPECT_THAT(
      test_event_logger_->browser_dm_token_renewal_events(),
      ElementsAre(TestEventLogger::RenewalEvent{
          .outcome = proto::BrowserDmTokenRenewalEvent::POLICY_FETCH_FAILED,
          .status = EnterpriseCompanionStatus::FromDeviceManagementStatus(
              policy::DM_STATUS_REQUEST_FAILED)}));
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
}

TEST_F(DMClientTest, TokenRenewalManagerFailsIfPersistPoliciesFails) {
  constexpr char kNewDmToken[] = "new-dm-token";
  dm_storage_->SetWillPersistPolicies(false);
  auto dedicated_mock_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_dedicated_client = dedicated_mock_client.get();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  enterprise_management::PolicyFetchResponse new_response;
  new_response.set_policy_data("some policy data");

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        enterprise_management::RenewDmTokenResponse renew_response;
        renew_response.set_device_management_token(kNewDmToken);
        std::move(callback).Run(policy::DM_STATUS_SUCCESS, renew_response);
      });

  EXPECT_CALL(*raw_dedicated_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));
  EXPECT_CALL(*raw_dedicated_client,
              FetchPolicy(PolicyFetchReason::kDmTokenRenewal))
      .WillOnce([&] {
        raw_dedicated_client->SetStatus(policy::DM_STATUS_SUCCESS);
        raw_dedicated_client->SetPolicy(
            policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType, "",
            new_response);
        raw_dedicated_client->NotifyPolicyFetched();
      });

  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_OK);

  base::MockCallback<TokenRenewalManager::OnTokenRenewedCallback>
      mock_on_token_renewed;
  EXPECT_CALL(mock_on_token_renewed, Run).Times(0);

  TokenRenewalManager manager(
      base::BindLambdaForTesting([&] {
        return std::unique_ptr<policy::CloudPolicyClient>(
            std::move(dedicated_mock_client));
      }),
      dm_storage_, mock_policy_fetch_response_validator_.Get(),
      mock_on_token_renewed.Get());

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);
  environment_.RunUntilIdle();

  EXPECT_NE(dm_storage_->GetDmToken(), kNewDmToken);
  EXPECT_THAT(
      test_event_logger_->browser_dm_token_renewal_events(),
      ElementsAre(TestEventLogger::RenewalEvent{
          .outcome =
              proto::BrowserDmTokenRenewalEvent::POLICY_PERSISTENCE_FAILED,
          .status = EnterpriseCompanionStatus(
              ApplicationError::kPolicyPersistenceFailed)}));
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
}

TEST_F(DMClientTest, TokenRenewalManagerFailsIfStoreDmTokenFails) {
  constexpr char kNewDmToken[] = "new-dm-token";
  dm_storage_->SetWillStoreDmToken(false);
  auto dedicated_mock_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_dedicated_client = dedicated_mock_client.get();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  mock_cloud_policy_client_->AddPolicyTypeToFetch(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"");
  mock_cloud_policy_client_->SetPolicy(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
      /*settings_entity_id=*/"", response);

  enterprise_management::PolicyData new_policy_data;
  new_policy_data.set_policy_type(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType);
  new_policy_data.set_policy_value(kPolicyValue1);
  enterprise_management::PolicyFetchResponse new_response;
  new_response.set_policy_data(new_policy_data.SerializeAsString());

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        enterprise_management::RenewDmTokenResponse renew_response;
        renew_response.set_device_management_token(kNewDmToken);
        std::move(callback).Run(policy::DM_STATUS_SUCCESS, renew_response);
      });

  EXPECT_CALL(*raw_dedicated_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));
  EXPECT_CALL(*raw_dedicated_client,
              FetchPolicy(PolicyFetchReason::kDmTokenRenewal))
      .WillOnce([&] {
        raw_dedicated_client->SetStatus(policy::DM_STATUS_SUCCESS);
        raw_dedicated_client->SetPolicy(
            policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType, "",
            new_response);
        raw_dedicated_client->NotifyPolicyFetched();
      });

  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_OK);

  base::MockCallback<TokenRenewalManager::OnTokenRenewedCallback>
      mock_on_token_renewed;
  EXPECT_CALL(mock_on_token_renewed, Run).Times(0);

  TokenRenewalManager manager(
      base::BindLambdaForTesting([&] {
        return std::unique_ptr<policy::CloudPolicyClient>(
            std::move(dedicated_mock_client));
      }),
      dm_storage_, mock_policy_fetch_response_validator_.Get(),
      mock_on_token_renewed.Get());

  manager.MaybeRenewDmToken(mock_cloud_policy_client_,
                            device_management_storage::CachedPolicyInfo(),
                            test_event_logger_);
  environment_.RunUntilIdle();

  EXPECT_NE(dm_storage_->GetDmToken(), kNewDmToken);
  EXPECT_THAT(
      test_event_logger_->browser_dm_token_renewal_events(),
      ElementsAre(TestEventLogger::RenewalEvent{
          .outcome =
              proto::BrowserDmTokenRenewalEvent::DM_TOKEN_PERSISTENCE_FAILED,
          .status = EnterpriseCompanionStatus(
              ApplicationError::kDmTokenPersistenceFailed)}));
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
}

TEST_F(DMClientTest,
       FetchPoliciesDoesNotTriggerTokenRenewalOnValidationFailure) {
  EnsureRegistered();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    mock_cloud_policy_client_->SetPolicy(
        policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
        /*settings_entity_id=*/"", response);
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });
  EXPECT_CALL(*mock_cloud_policy_client_,
              UploadPolicyValidationReport(_, _, _, _, _, _))
      .WillOnce([&](policy::CloudPolicyValidatorBase::Status,
                    const std::vector<policy::ValueValidationIssue>&,
                    policy::ValidationAction, const std::string&,
                    const std::string&,
                    policy::CloudPolicyClient::ResultCallback callback) {
        std::move(callback).Run(policy::CloudPolicyClient::Result(
            policy::DeviceManagementStatus::DM_STATUS_SUCCESS));
      });
  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_POLICY_PARSE_ERROR);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken).Times(0);

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsCloudPolicyValidationResult(
            policy::CloudPolicyValidatorBase::VALIDATION_POLICY_PARSE_ERROR));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();
  EXPECT_TRUE(test_event_logger_->browser_dm_token_renewal_events().empty());
}

TEST_F(DMClientTest,
       FetchPoliciesDoesNotTriggerTokenRenewalOnPersistenceFailure) {
  EnsureRegistered();
  dm_storage_->SetWillPersistPolicies(false);

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    mock_cloud_policy_client_->SetPolicy(
        policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
        /*settings_entity_id=*/"", response);
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });
  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_OK);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken).Times(0);

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.EqualsApplicationError(
            ApplicationError::kPolicyPersistenceFailed));
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();
  EXPECT_TRUE(test_event_logger_->browser_dm_token_renewal_events().empty());
}

TEST_F(DMClientTest,
       FetchPoliciesTriggersTokenRenewalAfterValidationAndPersistence) {
  EnsureRegistered();

  enterprise_management::PolicyData policy_data;
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  EXPECT_CALL(*mock_cloud_policy_client_, FetchPolicy).WillOnce([&] {
    mock_cloud_policy_client_->SetPolicy(
        policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
        /*settings_entity_id=*/"", response);
    mock_cloud_policy_client_->NotifyPolicyFetched();
  });
  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_OK);

  EXPECT_CALL(*mock_cloud_policy_client_, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        std::move(callback).Run(policy::DM_STATUS_REQUEST_FAILED, {});
      });

  base::RunLoop run_loop;
  dm_client_->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();
  EXPECT_THAT(
      test_event_logger_->browser_dm_token_renewal_events(),
      ElementsAre(TestEventLogger::RenewalEvent{
          .outcome =
              proto::BrowserDmTokenRenewalEvent::RENEW_DM_TOKEN_REQUEST_FAILED,
          .status = EnterpriseCompanionStatus::FromDeviceManagementStatus(
              policy::DM_STATUS_REQUEST_FAILED)}));
}

TEST_F(DMClientTest, FetchPoliciesTokenRenewalReusesUpdatedCachedPolicyInfo) {
  constexpr char kNewDmToken[] = "new-dm-token";
  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  test_token_service_->StoreDmToken(kFakeDMToken);

  auto initial_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  initial_client->dm_token_ = kFakeDMToken;
  MockCloudPolicyClient* raw_initial_client = initial_client.get();

  auto dedicated_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_dedicated_client = dedicated_client.get();

  auto replacement_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_replacement_client = replacement_client.get();

  std::vector<std::unique_ptr<policy::CloudPolicyClient>> clients;
  clients.push_back(std::move(initial_client));
  clients.push_back(std::move(dedicated_client));
  clients.push_back(std::move(replacement_client));
  size_t next_client_index = 0;

  EXPECT_CALL(*raw_initial_client,
              SetupRegistration(kFakeDMToken, kFakeDeviceId, _));

  std::unique_ptr<DMClient> dm_client = CreateDMClient(
      base::BindLambdaForTesting(
          [&](policy::DeviceManagementService*)
              -> std::unique_ptr<policy::CloudPolicyClient> {
            if (next_client_index >= clients.size()) {
              ADD_FAILURE() << "Unexpected CloudPolicyClient creation";
              return nullptr;
            }
            return std::move(clients[next_client_index++]);
          }),
      dm_storage_, mock_policy_fetch_response_validator_.Get(),
      CreateDeviceManagementServiceConfig(),
      /*task_timeout=*/base::Milliseconds(250),
      std::make_unique<TestFailedEnrollmentTokenService>());

  enterprise_management::PublicKeyVerificationData key_verification_data;
  key_verification_data.set_new_public_key(kPublicKey1);
  key_verification_data.set_new_public_key_version(kPublicKey1Version);
  enterprise_management::PolicyData policy_data;
  policy_data.set_timestamp(kTimestamp1);
  policy_data.set_policy_type(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType);
  policy_data.set_policy_value(kPolicyValue1);
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());
  response.set_new_public_key_verification_data(
      key_verification_data.SerializeAsString());

  enterprise_management::PolicyData renewed_policy_data;
  renewed_policy_data.set_timestamp(kTimestamp2);
  renewed_policy_data.set_policy_type(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType);
  renewed_policy_data.set_policy_value(kPolicyValue2);
  enterprise_management::PolicyFetchResponse renewed_response;
  renewed_response.set_policy_data(renewed_policy_data.SerializeAsString());

  int cached_info_reads_at_renewal_start = 0;
  EXPECT_CALL(*raw_initial_client, FetchPolicy(PolicyFetchReason::kTest))
      .WillOnce([&] {
        EXPECT_FALSE(raw_initial_client->public_key_version_valid_);
        raw_initial_client->SetPolicy(
            policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
            /*settings_entity_id=*/"", response);
        raw_initial_client->NotifyPolicyFetched();
      });

  EXPECT_CALL(*raw_initial_client, RenewDmToken)
      .WillOnce([&](enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        cached_info_reads_at_renewal_start =
            dm_storage_->get_cached_policy_info_call_count();
        enterprise_management::RenewDmTokenResponse renew_response;
        renew_response.set_device_management_token(kNewDmToken);
        std::move(callback).Run(policy::DM_STATUS_SUCCESS, renew_response);
      });

  EXPECT_CALL(*raw_dedicated_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));
  EXPECT_CALL(*raw_dedicated_client,
              FetchPolicy(PolicyFetchReason::kDmTokenRenewal))
      .WillOnce([&] {
        EXPECT_EQ(dm_storage_->get_cached_policy_info_call_count(),
                  cached_info_reads_at_renewal_start);
        EXPECT_TRUE(raw_dedicated_client->public_key_version_valid_);
        EXPECT_EQ(raw_dedicated_client->public_key_version_,
                  kPublicKey1Version);
        raw_dedicated_client->SetStatus(policy::DM_STATUS_SUCCESS);
        raw_dedicated_client->SetPolicy(
            policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType, "",
            renewed_response);
        raw_dedicated_client->NotifyPolicyFetched();
        EXPECT_EQ(dm_storage_->get_cached_policy_info_call_count(),
                  cached_info_reads_at_renewal_start);
      });

  EXPECT_CALL(*raw_replacement_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));

  {
    testing::InSequence expect_validations;
    EXPECT_CALL(mock_policy_fetch_response_validator_,
                Run(kFakeDMToken, kFakeDeviceId, "", 0, _))
        .WillOnce([] {
          auto result = std::make_unique<
              policy::CloudPolicyValidatorBase::ValidationResult>();
          result->status = policy::CloudPolicyValidatorBase::VALIDATION_OK;
          return result;
        });
    EXPECT_CALL(mock_policy_fetch_response_validator_,
                Run(kNewDmToken, kFakeDeviceId, kPublicKey1, kTimestamp1, _))
        .WillOnce([] {
          auto result = std::make_unique<
              policy::CloudPolicyValidatorBase::ValidationResult>();
          result->status = policy::CloudPolicyValidatorBase::VALIDATION_OK;
          return result;
        });
  }

  base::RunLoop run_loop;
  dm_client->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      base::BindLambdaForTesting([&](const EnterpriseCompanionStatus& status) {
        EXPECT_TRUE(status.ok());
        test_event_logger_->Flush(run_loop.QuitClosure());
      }));
  run_loop.Run();
  environment_.RunUntilIdle();

  EXPECT_EQ(dm_storage_->GetDmToken(), kNewDmToken);
  EXPECT_TRUE(raw_replacement_client->public_key_version_valid_);
  EXPECT_EQ(raw_replacement_client->public_key_version_, kPublicKey1Version);
  EXPECT_THAT(test_event_logger_->browser_dm_token_renewal_events(),
              ElementsAre(TestEventLogger::RenewalEvent{
                  .outcome = proto::BrowserDmTokenRenewalEvent::SUCCESS,
                  .status = EnterpriseCompanionStatus::Success()}));
}

TEST_F(DMClientTest,
       FetchPoliciesFlushesEventLoggerAfterAsyncTokenRenewalCompletes) {
  static constexpr char kNewDmToken[] = "new-dm-token";
  test_token_service_->StoreEnrollmentToken(kFakeEnrollmentToken);
  test_token_service_->StoreDmToken(kFakeDMToken);

  auto initial_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  initial_client->dm_token_ = kFakeDMToken;
  MockCloudPolicyClient* raw_initial_client = initial_client.get();

  auto dedicated_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_dedicated_client = dedicated_client.get();

  auto replacement_client =
      std::make_unique<MockCloudPolicyClient>(&fake_device_management_service_);
  MockCloudPolicyClient* raw_replacement_client = replacement_client.get();

  EXPECT_CALL(*raw_initial_client,
              SetupRegistration(kFakeDMToken, kFakeDeviceId, _));

  base::MockCallback<CloudPolicyClientProvider> mock_client_provider;
  EXPECT_CALL(mock_client_provider, Run(_))
      .WillOnce([client = std::move(initial_client)](
                    policy::DeviceManagementService*) mutable {
        return std::move(client);
      })
      .WillOnce([client = std::move(dedicated_client)](
                    policy::DeviceManagementService*) mutable {
        return std::move(client);
      })
      .WillOnce([client = std::move(replacement_client)](
                    policy::DeviceManagementService*) mutable {
        return std::move(client);
      });

  std::unique_ptr<DMClient> dm_client =
      CreateDMClient(mock_client_provider.Get(), dm_storage_,
                     mock_policy_fetch_response_validator_.Get(),
                     CreateDeviceManagementServiceConfig(),
                     /*task_timeout=*/base::Milliseconds(250),
                     std::make_unique<TestFailedEnrollmentTokenService>());

  enterprise_management::PolicyData policy_data;
  policy_data.set_policy_type(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType);
  policy_data.set_policy_value(kPolicyValue1);
  policy_data.mutable_client_action_required()->set_renew_dm_token(true);
  enterprise_management::PolicyFetchResponse response;
  response.set_policy_data(policy_data.SerializeAsString());

  enterprise_management::PolicyData renewed_policy_data;
  renewed_policy_data.set_policy_type(
      policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType);
  renewed_policy_data.set_policy_value(kPolicyValue2);
  enterprise_management::PolicyFetchResponse renewed_response;
  renewed_response.set_policy_data(renewed_policy_data.SerializeAsString());

  EXPECT_CALL(*raw_initial_client, FetchPolicy(PolicyFetchReason::kTest))
      .WillOnce([raw_initial_client, response] {
        raw_initial_client->SetPolicy(
            policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
            /*settings_entity_id=*/"", response);
        raw_initial_client->NotifyPolicyFetched();
      });

  policy::CloudPolicyClient::RenewDmTokenCallback pending_renew_callback;
  EXPECT_CALL(*raw_initial_client, RenewDmToken)
      .WillOnce([&pending_renew_callback](
                    enterprise_management::RenewDmTokenRequest,
                    policy::CloudPolicyClient::RenewDmTokenCallback callback) {
        pending_renew_callback = std::move(callback);
      });

  EXPECT_CALL(*raw_dedicated_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));
  EXPECT_CALL(*raw_dedicated_client,
              FetchPolicy(PolicyFetchReason::kDmTokenRenewal))
      .WillOnce([raw_dedicated_client, renewed_response] {
        raw_dedicated_client->SetStatus(policy::DM_STATUS_SUCCESS);
        raw_dedicated_client->SetPolicy(
            policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType, "",
            renewed_response);
        raw_dedicated_client->NotifyPolicyFetched();
      });

  EXPECT_CALL(*raw_replacement_client,
              SetupRegistration(kNewDmToken, kFakeDeviceId, _));

  SetMockPolicyFetchResponseValidatorResult(
      policy::CloudPolicyValidatorBase::VALIDATION_OK);

  base::test::TestFuture<EnterpriseCompanionStatus> fetch_status;
  dm_client->FetchPolicies(
      PolicyFetchReason::kTest, test_event_logger_,
      fetch_status.GetCallback<const EnterpriseCompanionStatus&>());
  ASSERT_TRUE(fetch_status.Get().ok());

  // Mirror `EnterpriseCompanionServiceImpl::OnRegistrationCompleted`, which
  // flushes the event logger as soon as `FetchPolicies` finishes — before
  // async token renewal completes.
  base::test::TestFuture<void> initial_flush_done;
  test_event_logger_->Flush(initial_flush_done.GetCallback());
  ASSERT_TRUE(initial_flush_done.Wait());
  EXPECT_EQ(test_event_logger_->flush_count(), 1);
  EXPECT_TRUE(test_event_logger_->browser_dm_token_renewal_events().empty());
  ASSERT_TRUE(pending_renew_callback);

  base::test::TestFuture<void> renewal_flushed;
  test_event_logger_->set_on_flush(renewal_flushed.GetCallback());

  enterprise_management::RenewDmTokenResponse renew_response;
  renew_response.set_device_management_token(kNewDmToken);
  std::move(pending_renew_callback)
      .Run(policy::DM_STATUS_SUCCESS, renew_response);

  ASSERT_TRUE(renewal_flushed.Wait());
  EXPECT_EQ(test_event_logger_->flush_count(), 2);
  EXPECT_THAT(test_event_logger_->flushed_browser_dm_token_renewal_events(),
              ElementsAre(TestEventLogger::RenewalEvent{
                  .outcome = proto::BrowserDmTokenRenewalEvent::SUCCESS,
                  .status = EnterpriseCompanionStatus::Success()}));
  EXPECT_EQ(dm_storage_->GetDmToken(), kNewDmToken);
}

}  // namespace enterprise_companion
