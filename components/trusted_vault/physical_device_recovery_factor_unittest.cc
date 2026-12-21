// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/physical_device_recovery_factor.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/local_domains_storage.h"
#include "components/trusted_vault/local_recovery_factor.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/test/mock_trusted_vault_throttling_connection.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_throttling_connection.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {

using testing::_;
using testing::ElementsAre;
using testing::Eq;
using testing::IsEmpty;
using testing::Mock;
using testing::NiceMock;
using testing::Return;

namespace {

const std::vector<uint8_t> kVaultKey = {1, 2, 3};
constexpr int kLastKeyVersion = 1;

MATCHER_P(MatchTrustedVaultKeyAndVersions, expected, "") {
  const auto* trusted_vault_keys =
      std::get_if<std::vector<TrustedVaultKeyAndVersion>>(&arg);
  if (!trusted_vault_keys) {
    *result_listener << "does not hold a vector of TrustedVaultKeyAndVersion";
    return false;
  }
  return testing::ExplainMatchResult(*trusted_vault_keys, expected,
                                     result_listener);
}

class PhysicalDeviceRecoveryFactorTest : public testing::Test {
 public:
  PhysicalDeviceRecoveryFactorTest() { ResetRecoveryFactor(account_info()); }
  ~PhysicalDeviceRecoveryFactorTest() override = default;

  void ResetRecoveryFactor(const CoreAccountInfo account_info) {
    // Destroy `recovery_factor_`, otherwise it would hold a reference to
    // `storage_` which is destroyed before `recovery_factor_` below.
    recovery_factor_ = nullptr;

    auto file_access = std::make_unique<FakeLocalDomainsStorageFileAccess>();
    if (file_access_) {
      // We only want to reset the recovery factor, not the underlying storage.
      file_access->SetStoredLocalDomainsData(
          file_access_->GetStoredLocalDomainsData());
    }
    file_access_ = file_access.get();
    storage_ = LocalDomainsStorage::CreateForTesting(std::move(file_access));
    storage_->ReadDataFromDisk();

    connection_ =
        std::make_unique<NiceMock<MockTrustedVaultThrottlingConnection>>();

    recovery_factor_ = std::make_unique<PhysicalDeviceRecoveryFactor>(
        storage_.get(), storage_.get(), storage_.get(), connection_.get(),
        account_info);
  }

  CoreAccountInfo account_info() {
    CoreAccountInfo account_info;
    account_info.gaia = GaiaId("user");
    return account_info;
  }

  MockTrustedVaultThrottlingConnection* connection() {
    return connection_.get();
  }

  LocalDomainsStorage* storage() { return storage_.get(); }

  FakeLocalDomainsStorageFileAccess* file_access() { return file_access_; }

  PhysicalDeviceRecoveryFactor* recovery_factor() {
    return recovery_factor_.get();
  }

  // Stores `vault_keys` in storage.
  void StoreKeys(
      CoreAccountInfo account_info,
      const std::vector<std::vector<uint8_t>>& vault_keys,
      int last_vault_key_version,
      SecurityDomainId security_domain_id = SecurityDomainId::kChromeSync) {
    CHECK(!vault_keys.empty());
    storage_->SetVaultKeys(account_info.gaia, security_domain_id, vault_keys,
                           last_vault_key_version);
  }

  // Stores `vault_keys` in storage and mimics successful device registration,
  // returns private device key material.
  std::vector<uint8_t> StoreKeysAndMimicDeviceRegistration(
      CoreAccountInfo account_info,
      const std::vector<std::vector<uint8_t>>& vault_keys,
      int last_vault_key_version,
      SecurityDomainId security_domain_id = SecurityDomainId::kChromeSync) {
    StoreKeys(account_info, vault_keys, last_vault_key_version,
              security_domain_id);

    TrustedVaultConnection::RegisterAuthenticationFactorCallback
        device_registration_callback;

    EXPECT_CALL(
        *connection(),
        RegisterAuthenticationFactor(
            Eq(account_info), Eq(security_domain_id),
            MatchTrustedVaultKeyAndVersions(GetTrustedVaultKeysWithVersions(
                vault_keys, last_vault_key_version)),
            _,
            Eq(AuthenticationFactorTypeAndRegistrationParams(
                LocalPhysicalDevice())),
            _))
        .WillOnce(
            [&](const CoreAccountInfo&, SecurityDomainId,
                const MemberKeysSource& member_keys_source,
                const SecureBoxPublicKey& device_public_key,
                AuthenticationFactorTypeAndRegistrationParams,
                TrustedVaultConnection::RegisterAuthenticationFactorCallback
                    callback) {
              device_registration_callback = std::move(callback);
              // Note: TrustedVaultConnection::Request doesn't support
              // cancellation, so these tests don't cover the contract that
              // caller should store Request object until it's completed or need
              // to be cancelled.
              return std::make_unique<TrustedVaultConnection::Request>();
            });

    recovery_factor_->MaybeRegister(security_domain_id, base::DoNothing());
    Mock::VerifyAndClearExpectations(connection());
    EXPECT_FALSE(device_registration_callback.is_null());

    // Pretend that the registration completed successfully.
    std::move(device_registration_callback)
        .Run(TrustedVaultRegistrationStatus::kSuccess,
             /*key_version=*/last_vault_key_version);

    std::string device_private_key_material =
        storage_->GetPhysicalDeviceRecoveryFactorData(account_info.gaia)
            .private_key_material();
    return ProtoStringToBytes(device_private_key_material);
  }

  void MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA expected_state,
      SecurityDomainId security_domain_id = SecurityDomainId::kChromeSync) {
    base::MockCallback<LocalRecoveryFactor::RegisterCallback> register_callback;
    EXPECT_CALL(
        register_callback,
        Run(security_domain_id,
            TrustedVaultRegistrationStatus::kRegistrationNotAttempted, _, _));
    base::RunLoop run_loop;
    TrustedVaultRecoveryFactorRegistrationStateForUMA status =
        recovery_factor()->MaybeRegister(
            security_domain_id,
            register_callback.Get().Then(run_loop.QuitClosure()));
    run_loop.Run();
    EXPECT_EQ(status, expected_state);
  }

 private:
  std::unique_ptr<NiceMock<MockTrustedVaultThrottlingConnection>> connection_ =
      nullptr;
  std::unique_ptr<LocalDomainsStorage> storage_;
  raw_ptr<FakeLocalDomainsStorageFileAccess> file_access_ = nullptr;
  std::unique_ptr<PhysicalDeviceRecoveryFactor> recovery_factor_;
  base::test::SingleThreadTaskEnvironment task_environment_;
};

TEST_F(PhysicalDeviceRecoveryFactorTest, ShouldRegisterDevice) {
  StoreKeys(account_info(), {kVaultKey}, kLastKeyVersion);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      device_registration_callback;
  std::vector<uint8_t> serialized_public_device_key;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kChromeSync),
          MatchTrustedVaultKeyAndVersions(
              GetTrustedVaultKeysWithVersions({kVaultKey}, kLastKeyVersion)),
          _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(
              LocalPhysicalDevice())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&,
                    const SecureBoxPublicKey& device_public_key,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        serialized_public_device_key = device_public_key.ExportToBytes();
        device_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  // Register the device.
  base::MockCallback<LocalRecoveryFactor::RegisterCallback> register_callback;
  TrustedVaultRecoveryFactorRegistrationStateForUMA status =
      recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                       register_callback.Get());
  EXPECT_EQ(status, TrustedVaultRecoveryFactorRegistrationStateForUMA::
                        kAttemptingRegistrationWithNewKeyPair);
  ASSERT_FALSE(device_registration_callback.is_null());

  // Pretend that the registration completed successfully.
  EXPECT_CALL(register_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kSuccess, _, _));
  std::move(device_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);

  // Now the device should be registered.
  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));
  EXPECT_TRUE(storage()->IsRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
  const PhysicalDeviceRecoveryFactorData recovery_factor_data =
      storage()->GetPhysicalDeviceRecoveryFactorData(account_info().gaia);
  EXPECT_TRUE(recovery_factor_data.has_private_key_material());

  std::unique_ptr<SecureBoxKeyPair> key_pair =
      SecureBoxKeyPair::CreateByPrivateKeyImport(
          base::as_byte_span(recovery_factor_data.private_key_material()));
  EXPECT_THAT(key_pair->public_key().ExportToBytes(),
              Eq(serialized_public_device_key));
}

TEST_F(PhysicalDeviceRecoveryFactorTest, ShouldNotRegisterIfAlreadyRegistered) {
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion);
  EXPECT_TRUE(storage()->IsRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));

  // No registration attempt should be made, since device is already registered.
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  EXPECT_CALL(*connection(), RegisterLocalDeviceWithoutKeys).Times(0);

  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kAlreadyRegisteredV1);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldNotRegisterAfterResetIfAlreadyRegistered) {
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion);
  ASSERT_TRUE(storage()->IsRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));

  // Simulate restart.
  ResetRecoveryFactor(account_info());

  // No registration attempt should be made.
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  EXPECT_CALL(*connection(), RegisterLocalDeviceWithoutKeys).Times(0);

  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kAlreadyRegisteredV1);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldHandleLocalDataObsoleteAndPersistState) {
  StoreKeys(account_info(), {kVaultKey}, kLastKeyVersion);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      device_registration_callback;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kChromeSync),
          MatchTrustedVaultKeyAndVersions(
              GetTrustedVaultKeysWithVersions({kVaultKey}, kLastKeyVersion)),
          _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(
              LocalPhysicalDevice())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource& member_keys_source,
                    const SecureBoxPublicKey& device_public_key,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        device_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  // Register the device.
  base::MockCallback<LocalRecoveryFactor::RegisterCallback> register_callback;
  TrustedVaultRecoveryFactorRegistrationStateForUMA status =
      recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                       register_callback.Get());
  EXPECT_EQ(status, TrustedVaultRecoveryFactorRegistrationStateForUMA::
                        kAttemptingRegistrationWithNewKeyPair);
  ASSERT_FALSE(device_registration_callback.is_null());

  // Pretend that the registration failed with kLocalDataObsolete.
  EXPECT_CALL(register_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kLocalDataObsolete, _, _));
  std::move(device_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kLocalDataObsolete,
           /*key_version=*/0);

  // Verify persisted file state.
  trusted_vault_pb::LocalDomainsData proto =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_THAT(proto.user_size(), Eq(1));
  // Ensure that the failure is remembered, so there are no retries. This is a
  // regression test for crbug.com/1358015.
  EXPECT_TRUE(storage()->GetLastRegistrationReturnedLocalDataObsolete(
      account_info().gaia, SecurityDomainId::kChromeSync));
  // Additionally ensure that physical device registration state and key
  // material are persisted as expected.
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
  EXPECT_TRUE(storage()
                  ->GetPhysicalDeviceRecoveryFactorData(account_info().gaia)
                  .has_private_key_material());
  // Keys shouldn't be marked as stale: this is exclusively about upper layers
  // invoking MarkLocalKeysAsStale().
  EXPECT_FALSE(storage()->GetKeysMarkedAsStaleByConsumer(
      account_info().gaia, SecurityDomainId::kChromeSync));
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldHandleSecurityDomainCreationNotAllowedAndNotRetry) {
  StoreKeys(account_info(), {kVaultKey}, kLastKeyVersion);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      device_registration_callback;
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor)
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        device_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::RegisterCallback> register_callback;
  EXPECT_EQ(recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                             register_callback.Get()),
            TrustedVaultRecoveryFactorRegistrationStateForUMA::
                kAttemptingRegistrationWithNewKeyPair);
  ASSERT_FALSE(device_registration_callback.is_null());

  EXPECT_CALL(
      register_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed, _,
          _));
  std::move(device_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed,
           /*key_version=*/0);

  EXPECT_TRUE(storage()->GetLastRegistrationReturnedLocalDataObsolete(
      account_info().gaia, SecurityDomainId::kChromeSync));
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));

  // Subsequent registration attempts should not retry until fresh keys arrive.
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  EXPECT_EQ(
      recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                       base::DoNothing()),
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kLocalKeysAreStale);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldTolerateLocalDataObsoleteChange) {
  StoreKeys(account_info(), {kVaultKey}, kLastKeyVersion);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      device_registration_callback;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kChromeSync),
          MatchTrustedVaultKeyAndVersions(
              GetTrustedVaultKeysWithVersions({kVaultKey}, kLastKeyVersion)),
          _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(
              LocalPhysicalDevice())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource& member_keys_source,
                    const SecureBoxPublicKey& device_public_key,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        device_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  // Register the device.
  base::MockCallback<LocalRecoveryFactor::RegisterCallback> register_callback;
  TrustedVaultRecoveryFactorRegistrationStateForUMA status =
      recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                       register_callback.Get());
  EXPECT_EQ(status, TrustedVaultRecoveryFactorRegistrationStateForUMA::
                        kAttemptingRegistrationWithNewKeyPair);
  ASSERT_FALSE(device_registration_callback.is_null());

  // Pretend that the local data obsolete flag changed while the network request
  // was in flight.
  storage()->SetLastRegistrationReturnedLocalDataObsolete(
      account_info().gaia, SecurityDomainId::kChromeSync, true);

  // Pretend that the registration succeeded.
  EXPECT_CALL(register_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kSuccess, _, _));
  std::move(device_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess,
           /*key_version=*/kLastKeyVersion);

  // Verify persisted file state.
  trusted_vault_pb::LocalDomainsData proto =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_THAT(proto.user_size(), Eq(1));
  // Ensure that the failure is cleared, since registration succeeded.
  EXPECT_FALSE(storage()->GetLastRegistrationReturnedLocalDataObsolete(
      account_info().gaia, SecurityDomainId::kChromeSync));
  // Additionally ensure that physical device registration state has correct
  // state.
  EXPECT_TRUE(storage()->IsRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       MarkAsNotRegisteredShouldClearRegistrationData) {
  // Mimic device previously registered with some keys.
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion);
  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));

  recovery_factor()->MarkAsNotRegistered(SecurityDomainId::kChromeSync);

  // Now the device should no longer be registered.
  EXPECT_FALSE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldNotTryToRegisterDeviceIfPreviousAttemptFailed) {
  StoreKeys(account_info(), {kVaultKey}, kLastKeyVersion);
  storage()->SetLastRegistrationReturnedLocalDataObsolete(
      account_info().gaia, SecurityDomainId::kChromeSync, true);

  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  EXPECT_CALL(*connection(), RegisterLocalDeviceWithoutKeys).Times(0);

  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kLocalKeysAreStale);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldNotAttemptDeviceRegistrationWhenThrottled) {
  EXPECT_CALL(*connection(), AreRequestsThrottled).WillOnce(Return(true));
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  EXPECT_CALL(*connection(), RegisterLocalDeviceWithoutKeys).Times(0);

  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kThrottledClientSide);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldNotAttemptKeyRecoveryWhenNotRegistered) {
  EXPECT_CALL(*connection(), DownloadNewKeys).Times(0);

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  EXPECT_CALL(recovery_callback, Run);
  base::HistogramTester histogram_tester;

  base::RunLoop run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kChromeSync,
      recovery_callback.Get().Then(run_loop.QuitClosure()));
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kPhysicalDevice) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/TrustedVaultDownloadKeysStatusForUMA::kDeviceNotRegistered,
      /*expected_bucket_count=*/1);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldNotAttemptKeyRecoveryWhenThrottled) {
  // Mimic device previously registered with some keys.
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion);

  EXPECT_CALL(*connection(), AreRequestsThrottled).WillOnce(Return(true));
  EXPECT_CALL(*connection(), DownloadNewKeys).Times(0);

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  EXPECT_CALL(recovery_callback, Run);
  base::HistogramTester histogram_tester;

  base::RunLoop run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kChromeSync,
      recovery_callback.Get().Then(run_loop.QuitClosure()));
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kPhysicalDevice) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/TrustedVaultDownloadKeysStatusForUMA::kThrottledClientSide,
      /*expected_bucket_count=*/1);
}

TEST_F(PhysicalDeviceRecoveryFactorTest, ShouldThrottleKeysDownloading) {
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion);

  TrustedVaultConnection::DownloadNewKeysCallback download_keys_callback;
  ON_CALL(*connection(),
          DownloadNewKeys(account_info(), Eq(SecurityDomainId::kChromeSync), _,
                          _, _))
      .WillByDefault(
          [&](const CoreAccountInfo&, SecurityDomainId,
              const std::vector<TrustedVaultKeyAndVersion>&,
              std::unique_ptr<SecureBoxKeyPair> key_pair,
              TrustedVaultConnection::DownloadNewKeysCallback callback) {
            download_keys_callback = std::move(callback);
            return std::make_unique<TrustedVaultConnection::Request>();
          });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  base::HistogramTester histogram_tester;

  recovery_factor()->AttemptRecovery(SecurityDomainId::kChromeSync,
                                     recovery_callback.Get());

  ASSERT_FALSE(download_keys_callback.is_null());

  // Mimic failed key downloading, it should record a failed request for
  // throttling.
  EXPECT_CALL(*connection(), RecordFailedRequestForThrottling(
                                 _, SecurityDomainId::kChromeSync));
  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  std::move(download_keys_callback)
      .Run(TrustedVaultDownloadKeysStatus::kOtherError,
           std::vector<std::vector<uint8_t>>(), 0);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kPhysicalDevice) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/TrustedVaultDownloadKeysStatusForUMA::kOtherError,
      /*expected_bucket_count=*/1);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldThrottleIfDownloadingReturnedNoNewKeys) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kTrustedVaultClearLocalStateOnReset);
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion);

  TrustedVaultConnection::DownloadNewKeysCallback download_keys_callback;
  ON_CALL(*connection(),
          DownloadNewKeys(account_info(), Eq(SecurityDomainId::kChromeSync), _,
                          _, _))
      .WillByDefault(
          [&](const CoreAccountInfo&, SecurityDomainId,
              const std::vector<TrustedVaultKeyAndVersion>&,
              std::unique_ptr<SecureBoxKeyPair> key_pair,
              TrustedVaultConnection::DownloadNewKeysCallback callback) {
            download_keys_callback = std::move(callback);
            return std::make_unique<TrustedVaultConnection::Request>();
          });

  base::HistogramTester histogram_tester;

  recovery_factor()->AttemptRecovery(SecurityDomainId::kChromeSync,
                                     base::DoNothing());

  ASSERT_FALSE(download_keys_callback.is_null());

  // Mimic the server having no new keys.
  EXPECT_CALL(*connection(), RecordFailedRequestForThrottling(
                                 _, SecurityDomainId::kChromeSync));
  std::move(download_keys_callback)
      .Run(TrustedVaultDownloadKeysStatus::kNoNewKeys,
           std::vector<std::vector<uint8_t>>(), 0);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kPhysicalDevice) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/TrustedVaultDownloadKeysStatusForUMA::kNoNewKeys,
      /*expected_bucket_count=*/1);

  Mock::VerifyAndClearExpectations(connection());
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldNotThrottleIfDownloadingReturnedNoNewKeysWhenEnabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      kTrustedVaultClearLocalStateOnReset);
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion);

  TrustedVaultConnection::DownloadNewKeysCallback download_keys_callback;
  ON_CALL(*connection(),
          DownloadNewKeys(account_info(), Eq(SecurityDomainId::kChromeSync), _,
                          _, _))
      .WillByDefault(
          [&](const CoreAccountInfo&, SecurityDomainId,
              const std::vector<TrustedVaultKeyAndVersion>&,
              std::unique_ptr<SecureBoxKeyPair> key_pair,
              TrustedVaultConnection::DownloadNewKeysCallback callback) {
            download_keys_callback = std::move(callback);
            return std::make_unique<TrustedVaultConnection::Request>();
          });

  base::HistogramTester histogram_tester;
  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  recovery_factor()->AttemptRecovery(SecurityDomainId::kChromeSync,
                                     recovery_callback.Get());
  ASSERT_FALSE(download_keys_callback.is_null());

  EXPECT_CALL(*connection(), RecordFailedRequestForThrottling).Times(0);
  EXPECT_CALL(
      recovery_callback,
      Run(SecurityDomainId::kChromeSync,
          LocalRecoveryFactor::RecoveryStatus::kNoNewKeys, IsEmpty(), 0));
  std::move(download_keys_callback)
      .Run(TrustedVaultDownloadKeysStatus::kNoNewKeys,
           std::vector<std::vector<uint8_t>>(), 0);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kPhysicalDevice) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/TrustedVaultDownloadKeysStatusForUMA::kNoNewKeys,
      /*expected_bucket_count=*/1);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldStillThrottleOtherErrorWhenClearLocalStateOnResetEnabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      kTrustedVaultClearLocalStateOnReset);
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion);

  TrustedVaultConnection::DownloadNewKeysCallback download_keys_callback;
  ON_CALL(*connection(),
          DownloadNewKeys(account_info(), Eq(SecurityDomainId::kChromeSync), _,
                          _, _))
      .WillByDefault(
          [&](const CoreAccountInfo&, SecurityDomainId,
              const std::vector<TrustedVaultKeyAndVersion>&,
              std::unique_ptr<SecureBoxKeyPair> key_pair,
              TrustedVaultConnection::DownloadNewKeysCallback callback) {
            download_keys_callback = std::move(callback);
            return std::make_unique<TrustedVaultConnection::Request>();
          });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  recovery_factor()->AttemptRecovery(SecurityDomainId::kChromeSync,
                                     recovery_callback.Get());
  ASSERT_FALSE(download_keys_callback.is_null());

  EXPECT_CALL(*connection(), RecordFailedRequestForThrottling(
                                 _, SecurityDomainId::kChromeSync));
  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  std::move(download_keys_callback)
      .Run(TrustedVaultDownloadKeysStatus::kOtherError,
           std::vector<std::vector<uint8_t>>(), 0);
}

TEST_F(PhysicalDeviceRecoveryFactorTest, ShouldDownloadNewKeys) {
  const std::vector<std::vector<uint8_t>> kInitialVaultKeys = {{1, 2, 3},
                                                               {4, 5, 6}};
  constexpr int kInitialLastKeyVersion = 2;

  // Mimic device previously registered with some keys.
  StoreKeysAndMimicDeviceRegistration(account_info(), kInitialVaultKeys,
                                      kInitialLastKeyVersion);

  TrustedVaultConnection::DownloadNewKeysCallback download_keys_callback;
  ON_CALL(*connection(),
          DownloadNewKeys(account_info(), Eq(SecurityDomainId::kChromeSync),
                          ElementsAre(TrustedVaultKeyAndVersion({1, 2, 3}, 1),
                                      TrustedVaultKeyAndVersion({4, 5, 6}, 2)),
                          _, _))
      .WillByDefault(
          [&](const CoreAccountInfo&, SecurityDomainId,
              const std::vector<TrustedVaultKeyAndVersion>&,
              std::unique_ptr<SecureBoxKeyPair> key_pair,
              TrustedVaultConnection::DownloadNewKeysCallback callback) {
            download_keys_callback = std::move(callback);
            return std::make_unique<TrustedVaultConnection::Request>();
          });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  base::HistogramTester histogram_tester;

  recovery_factor()->AttemptRecovery(SecurityDomainId::kChromeSync,
                                     recovery_callback.Get());

  ASSERT_FALSE(download_keys_callback.is_null());

  // Mimic successful key downloading, it should make fetch keys attempt
  // completed.
  const std::vector<std::vector<uint8_t>> kNewVaultKeys = {
      {1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
  const int kServerLastKeyVersion = kInitialLastKeyVersion + 1;

  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kSuccess, kNewVaultKeys,
                  kServerLastKeyVersion));
  std::move(download_keys_callback)
      .Run(TrustedVaultDownloadKeysStatus::kSuccess, kNewVaultKeys,
           kServerLastKeyVersion);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kPhysicalDevice) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/TrustedVaultDownloadKeysStatusForUMA::kSuccess,
      /*expected_bucket_count=*/1);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldRegisterWithConstantKeyAndDownloadNewKeys) {
  const int kInitialLastKeyVersion = 1;
  // Perform pre-enrollment.
  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      device_registration_callback;
  std::vector<uint8_t> serialized_public_device_key;
  EXPECT_CALL(*connection(),
              RegisterLocalDeviceWithoutKeys(
                  Eq(account_info()), Eq(SecurityDomainId::kChromeSync), _, _))
      .WillOnce([&](const CoreAccountInfo& account_info, SecurityDomainId,
                    const SecureBoxPublicKey& device_public_key,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        serialized_public_device_key = device_public_key.ExportToBytes();
        device_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  // Attempt device registration.
  base::MockCallback<LocalRecoveryFactor::RegisterCallback> register_callback;
  TrustedVaultRecoveryFactorRegistrationStateForUMA status =
      recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                       register_callback.Get());
  EXPECT_EQ(status, TrustedVaultRecoveryFactorRegistrationStateForUMA::
                        kAttemptingRegistrationWithNewKeyPair);

  // Mimic successful device registration and verify the state.
  EXPECT_CALL(register_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kSuccess, _, _));
  std::move(device_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kInitialLastKeyVersion);

  // The logic using LocalRecoveryFactor is expected to store the pre-enrollment
  // key. Mimic that behavior.
  StoreKeys(account_info(), {GetConstantTrustedVaultKey()},
            kInitialLastKeyVersion);

  // Attempt recovery of new keys.
  TrustedVaultConnection::DownloadNewKeysCallback download_keys_callback;
  ON_CALL(*connection(),
          DownloadNewKeys(
              account_info(), Eq(SecurityDomainId::kChromeSync),
              Eq(GetTrustedVaultKeysWithVersions({GetConstantTrustedVaultKey()},
                                                 kInitialLastKeyVersion)),
              _, _))
      .WillByDefault(
          [&](const CoreAccountInfo&, SecurityDomainId,
              const std::vector<TrustedVaultKeyAndVersion>&,
              std::unique_ptr<SecureBoxKeyPair> key_pair,
              TrustedVaultConnection::DownloadNewKeysCallback callback) {
            download_keys_callback = std::move(callback);
            return std::make_unique<TrustedVaultConnection::Request>();
          });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  recovery_factor()->AttemptRecovery(SecurityDomainId::kChromeSync,
                                     recovery_callback.Get());

  ASSERT_FALSE(download_keys_callback.is_null());

  // Mimic successful key downloading, it should make fetch keys attempt
  // completed.
  const std::vector<std::vector<uint8_t>> kNewVaultKeys = {
      GetConstantTrustedVaultKey(), {4, 5, 6}};
  const int kServerLastKeyVersion = kInitialLastKeyVersion + 1;

  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kSuccess, kNewVaultKeys,
                  kServerLastKeyVersion));
  std::move(download_keys_callback)
      .Run(TrustedVaultDownloadKeysStatus::kSuccess, kNewVaultKeys,
           kServerLastKeyVersion);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldCancelOngoingRegistrationWhenNewRegistrationStarted) {
  StoreKeys(account_info(), {kVaultKey}, kLastKeyVersion);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      first_device_registration_callback;
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor)
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        first_device_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  // Start first registration.
  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      first_register_callback;
  base::RunLoop first_cancelled_run_loop;
  recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                   first_register_callback.Get().Then(
                                       first_cancelled_run_loop.QuitClosure()));
  ASSERT_FALSE(first_device_registration_callback.is_null());

  // Starting a second registration should cancel the first one with
  // kRegistrationCancelled.
  EXPECT_CALL(
      first_register_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kRegistrationCancelled, _, _));

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      second_device_registration_callback;
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor)
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        second_device_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      second_register_callback;
  recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                   second_register_callback.Get());
  first_cancelled_run_loop.Run();
  ASSERT_FALSE(second_device_registration_callback.is_null());

  // Complete the second registration.
  EXPECT_CALL(second_register_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kSuccess, _, _));
  std::move(second_device_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldNotRegisterWithConstantKeyWhenNotSupportedByDomain) {
  // No keys in storage for kPasskeys (which does not support constant key
  // pre-enrollment).
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor).Times(0);
  EXPECT_CALL(*connection(), RegisterLocalDeviceWithoutKeys).Times(0);

  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kRegistrationWithConstantKeyNotSupported,
      SecurityDomainId::kPasskeys);

  // Even if the constant key is explicitly stored, kPasskeys should not attempt
  // registration without a non-constant key.
  StoreKeys(account_info(), {GetConstantTrustedVaultKey()},
            /*last_vault_key_version=*/0, SecurityDomainId::kPasskeys);
  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kRegistrationWithConstantKeyNotSupported,
      SecurityDomainId::kPasskeys);
}

TEST_F(
    PhysicalDeviceRecoveryFactorTest,
    ShouldSupportConcurrentRegistrationAcrossDomainsAndDomainScopedCancellation) {
  const std::vector<uint8_t> kPasskeyVaultKey = {4, 5, 6};
  StoreKeys(account_info(), {kVaultKey}, kLastKeyVersion,
            SecurityDomainId::kChromeSync);
  StoreKeys(account_info(), {kPasskeyVaultKey}, kLastKeyVersion,
            SecurityDomainId::kPasskeys);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      first_sync_registration_callback;
  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      passkeys_registration_callback;

  EXPECT_CALL(*connection(), RegisterAuthenticationFactor(
                                 _, SecurityDomainId::kChromeSync, _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        first_sync_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor(
                                 _, SecurityDomainId::kPasskeys, _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        passkeys_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      first_sync_register_callback;
  base::RunLoop first_sync_cancelled_run_loop;
  recovery_factor()->MaybeRegister(
      SecurityDomainId::kChromeSync,
      first_sync_register_callback.Get().Then(
          first_sync_cancelled_run_loop.QuitClosure()));

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      passkeys_register_callback;
  recovery_factor()->MaybeRegister(SecurityDomainId::kPasskeys,
                                   passkeys_register_callback.Get());

  ASSERT_FALSE(first_sync_registration_callback.is_null());
  ASSERT_FALSE(passkeys_registration_callback.is_null());

  // Starting a second registration for kChromeSync should cancel ONLY the first
  // kChromeSync registration, leaving kPasskeys in flight.
  EXPECT_CALL(
      first_sync_register_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kRegistrationCancelled, _, _));
  EXPECT_CALL(passkeys_register_callback, Run).Times(0);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      second_sync_registration_callback;
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor(
                                 _, SecurityDomainId::kChromeSync, _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        second_sync_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      second_sync_register_callback;
  recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                   second_sync_register_callback.Get());
  first_sync_cancelled_run_loop.Run();
  Mock::VerifyAndClearExpectations(&passkeys_register_callback);
  ASSERT_FALSE(second_sync_registration_callback.is_null());

  // Partial failure: kPasskeys fails with kOtherError while kChromeSync
  // succeeds.
  EXPECT_CALL(passkeys_register_callback,
              Run(SecurityDomainId::kPasskeys,
                  TrustedVaultRegistrationStatus::kOtherError, _, _));
  std::move(passkeys_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kOtherError, kLastKeyVersion);

  EXPECT_CALL(second_sync_register_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kSuccess, _, _));
  std::move(second_sync_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);

  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));
  EXPECT_FALSE(recovery_factor()->IsRegistered(SecurityDomainId::kPasskeys));
}

TEST_F(
    PhysicalDeviceRecoveryFactorTest,
    ShouldSupportConcurrentRecoveryAcrossDomainsAndDomainScopedCancellation) {
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion,
                                      SecurityDomainId::kChromeSync);
  StoreKeysAndMimicDeviceRegistration(account_info(), {kVaultKey},
                                      kLastKeyVersion,
                                      SecurityDomainId::kPasskeys);

  TrustedVaultConnection::DownloadNewKeysCallback first_sync_download_callback;
  TrustedVaultConnection::DownloadNewKeysCallback passkeys_download_callback;

  EXPECT_CALL(*connection(),
              DownloadNewKeys(Eq(account_info()),
                              Eq(SecurityDomainId::kChromeSync), _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const std::vector<TrustedVaultKeyAndVersion>&,
                    std::unique_ptr<SecureBoxKeyPair>,
                    TrustedVaultConnection::DownloadNewKeysCallback callback) {
        first_sync_download_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  EXPECT_CALL(*connection(),
              DownloadNewKeys(Eq(account_info()),
                              Eq(SecurityDomainId::kPasskeys), _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const std::vector<TrustedVaultKeyAndVersion>&,
                    std::unique_ptr<SecureBoxKeyPair>,
                    TrustedVaultConnection::DownloadNewKeysCallback callback) {
        passkeys_download_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      first_sync_recovery_callback;
  recovery_factor()->AttemptRecovery(SecurityDomainId::kChromeSync,
                                     first_sync_recovery_callback.Get());

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      passkeys_recovery_callback;
  recovery_factor()->AttemptRecovery(SecurityDomainId::kPasskeys,
                                     passkeys_recovery_callback.Get());

  ASSERT_FALSE(first_sync_download_callback.is_null());
  ASSERT_FALSE(passkeys_download_callback.is_null());

  // Starting a second recovery for kChromeSync replaces ONLY the first
  // kChromeSync recovery, leaving kPasskeys recovery in flight. Note that
  // unlike `MaybeRegister`, `AttemptRecovery` simply overwrites the ongoing
  // recovery in the map without invoking the previous callback.
  EXPECT_CALL(first_sync_recovery_callback, Run).Times(0);
  EXPECT_CALL(passkeys_recovery_callback, Run).Times(0);

  TrustedVaultConnection::DownloadNewKeysCallback second_sync_download_callback;
  EXPECT_CALL(*connection(),
              DownloadNewKeys(Eq(account_info()),
                              Eq(SecurityDomainId::kChromeSync), _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const std::vector<TrustedVaultKeyAndVersion>&,
                    std::unique_ptr<SecureBoxKeyPair>,
                    TrustedVaultConnection::DownloadNewKeysCallback callback) {
        second_sync_download_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      second_sync_recovery_callback;
  recovery_factor()->AttemptRecovery(SecurityDomainId::kChromeSync,
                                     second_sync_recovery_callback.Get());
  Mock::VerifyAndClearExpectations(&passkeys_recovery_callback);
  ASSERT_FALSE(second_sync_download_callback.is_null());

  // Partial failure: kPasskeys fails with kOtherError while kChromeSync
  // succeeds with new keys.
  EXPECT_CALL(passkeys_recovery_callback,
              Run(SecurityDomainId::kPasskeys,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  std::move(passkeys_download_callback)
      .Run(TrustedVaultDownloadKeysStatus::kOtherError, {}, 0);

  const std::vector<std::vector<uint8_t>> kNewSyncKeys = {kVaultKey, {7, 8, 9}};
  const int kNewSyncVersion = kLastKeyVersion + 1;
  EXPECT_CALL(second_sync_recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kSuccess, kNewSyncKeys,
                  kNewSyncVersion));
  std::move(second_sync_download_callback)
      .Run(TrustedVaultDownloadKeysStatus::kSuccess, kNewSyncKeys,
           kNewSyncVersion);
}

TEST_F(PhysicalDeviceRecoveryFactorTest, ShouldCancelOngoingRegistrations) {
  StoreKeys(account_info(), {kVaultKey}, kLastKeyVersion,
            SecurityDomainId::kChromeSync);
  StoreKeys(account_info(), {kVaultKey}, kLastKeyVersion,
            SecurityDomainId::kPasskeys);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      sync_registration_callback;
  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      passkeys_registration_callback;
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor(
                                 Eq(account_info()),
                                 Eq(SecurityDomainId::kChromeSync), _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        sync_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  EXPECT_CALL(*connection(), RegisterAuthenticationFactor(
                                 Eq(account_info()),
                                 Eq(SecurityDomainId::kPasskeys), _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        passkeys_registration_callback = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::RegisterCallback> sync_cb;
  base::MockCallback<LocalRecoveryFactor::RegisterCallback> passkeys_cb;
  recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                   sync_cb.Get());
  recovery_factor()->MaybeRegister(SecurityDomainId::kPasskeys,
                                   passkeys_cb.Get());
  ASSERT_FALSE(sync_registration_callback.is_null());
  ASSERT_FALSE(passkeys_registration_callback.is_null());

  // Cancelling `kChromeSync` invokes its callback with `kRegistrationCancelled`
  // and leaves `kPasskeys` registration active.
  base::RunLoop run_loop;
  EXPECT_CALL(sync_cb,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kRegistrationCancelled, _, _))
      .WillOnce([&]() { run_loop.Quit(); });
  EXPECT_CALL(passkeys_cb, Run).Times(0);
  recovery_factor()->CancelOngoingRegistrations(SecurityDomainId::kChromeSync);
  run_loop.Run();

  EXPECT_FALSE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));

  // `kPasskeys` registration can still complete normally.
  Mock::VerifyAndClearExpectations(&passkeys_cb);
  EXPECT_CALL(passkeys_cb, Run(SecurityDomainId::kPasskeys,
                               TrustedVaultRegistrationStatus::kSuccess,
                               kLastKeyVersion, _));
  std::move(passkeys_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);
  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kPasskeys));
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       GetOrCreatePhysicalDeviceKeyPairGeneratesReusesAndRecoversCorrupted) {
  // Absent in storage -> generates and persists a new key pair.
  PhysicalDeviceKeyPairResult generated =
      GetOrCreatePhysicalDeviceKeyPair(storage(), account_info().gaia);
  ASSERT_TRUE(generated.key_pair);
  EXPECT_FALSE(generated.had_existing_key_pair);
  const std::vector<uint8_t> generated_public_key =
      generated.key_pair->public_key().ExportToBytes();

  // Subsequent call loads and reuses the same persisted key pair.
  PhysicalDeviceKeyPairResult reused =
      GetOrCreatePhysicalDeviceKeyPair(storage(), account_info().gaia);
  ASSERT_TRUE(reused.key_pair);
  EXPECT_TRUE(reused.had_existing_key_pair);
  EXPECT_EQ(reused.key_pair->public_key().ExportToBytes(),
            generated_public_key);

  // Corrupted persisted bytes -> generates and persists a fresh key pair.
  storage()->MutatePhysicalDeviceRecoveryFactorData(
      account_info().gaia, [](PhysicalDeviceRecoveryFactorData& data) {
        data.set_private_key_material("corrupted-bytes");
      });
  PhysicalDeviceKeyPairResult recovered =
      GetOrCreatePhysicalDeviceKeyPair(storage(), account_info().gaia);
  ASSERT_TRUE(recovered.key_pair);
  EXPECT_FALSE(recovered.had_existing_key_pair);
  EXPECT_NE(recovered.key_pair->public_key().ExportToBytes(),
            generated_public_key);
}

TEST_F(PhysicalDeviceRecoveryFactorTest,
       ShouldHandleEmptyVaultKeysGracefullyWhenRegistered) {
  // Simulate persisted state where the device is marked registered with a valid
  // key pair, but no vault keys are present for the domain.
  GetOrCreatePhysicalDeviceKeyPair(storage(), account_info().gaia);
  storage()->SetRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kPasskeys,
      LocalRecoveryFactorType::kPhysicalDevice, true);
  ASSERT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kPasskeys));

  base::HistogramTester histogram_tester;
  EXPECT_CALL(*connection(), DownloadNewKeys).Times(0);

  base::RunLoop run_loop;
  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback> recovery_cb;
  EXPECT_CALL(recovery_cb,
              Run(SecurityDomainId::kPasskeys,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, IsEmpty(), 0));

  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kPasskeys,
      recovery_cb.Get().Then(run_loop.QuitClosure()));
  run_loop.Run();

  EXPECT_FALSE(recovery_factor()->IsRegistered(SecurityDomainId::kPasskeys));
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus.PhysicalDevice.HwProtected",
      TrustedVaultDownloadKeysStatusForUMA::kCorruptedLocalDeviceRegistration,
      /*expected_bucket_count=*/1);
}

}  // namespace

}  // namespace trusted_vault
