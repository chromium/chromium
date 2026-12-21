// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/icloud_keychain_recovery_factor.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/icloud_recovery_key_mac.h"
#include "components/trusted_vault/local_domains_storage.h"
#include "components/trusted_vault/local_recovery_factor.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/test/mock_trusted_vault_throttling_connection.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_crypto.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "crypto/apple/fake_keychain_v2.h"
#include "crypto/apple/keychain_v2.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {

using testing::_;
using testing::Eq;
using testing::NiceMock;
using testing::NotNull;
using testing::Return;
using testing::SizeIs;

namespace {

constexpr char kKeychainAccessGroupPrefix[] = "accessg_group_prefix";
constexpr char kKeychainAccessGroupSuffix[] = ".com.google.common.folsom";
const std::string kKeychainAccessGroup(
    base::StrCat({kKeychainAccessGroupPrefix, kKeychainAccessGroupSuffix}));

const std::vector<std::vector<uint8_t>> kVaultKeys = {
    GetConstantTrustedVaultKey(),
    {1, 2, 3},
    {4, 5, 6}};
constexpr int kLastKeyVersion = 123;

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

DownloadAuthenticationFactorsRegistrationStateResult
CreateDownloadAuthenticationFactorsRegistrationStateResult(
    DownloadAuthenticationFactorsRegistrationStateResult::State state,
    std::vector<VaultMember>&& icloud_keys) {
  DownloadAuthenticationFactorsRegistrationStateResult result;
  result.state = state;
  result.icloud_keys = std::move(icloud_keys);
  return result;
}

VaultMember CreateVaultMember(const SecureBoxPublicKey& public_key,
                              const std::vector<MemberKeys>& member_keys) {
  std::vector<MemberKeys> member_keys_copy;
  for (const MemberKeys& member_key : member_keys) {
    member_keys_copy.emplace_back(member_key.version, member_key.wrapped_key,
                                  member_key.proof);
  }
  return VaultMember(
      SecureBoxPublicKey::CreateByImport(public_key.ExportToBytes()),
      std::move(member_keys_copy));
}

VaultMember CreateVaultMember(
    const SecureBoxPublicKey& public_key,
    const std::vector<std::vector<uint8_t>>& vault_keys,
    const int last_key_version) {
  std::vector<MemberKeys> member_keys;
  int cur_version = last_key_version - vault_keys.size();
  for (const auto& vault_key : vault_keys) {
    member_keys.emplace_back(
        /*version=*/++cur_version,
        /*wrapped_key=*/ComputeTrustedVaultWrappedKey(public_key, vault_key),
        /*proof=*/std::vector<uint8_t>());
  }
  return CreateVaultMember(public_key, std::move(member_keys));
}

base::test::ScopedFeatureList MakeScopedFeatureList(
    std::optional<bool> enable_clear_local_state_on_reset) {
  base::test::ScopedFeatureList feature_list;
  if (enable_clear_local_state_on_reset.has_value()) {
    feature_list.InitWithFeatureState(kTrustedVaultClearLocalStateOnReset,
                                      *enable_clear_local_state_on_reset);
  }
  return feature_list;
}

class ICloudKeychainRecoveryFactorTest : public testing::Test {
 public:
  explicit ICloudKeychainRecoveryFactorTest(
      std::optional<bool> enable_clear_local_state_on_reset = std::nullopt)
      : feature_list_(
            MakeScopedFeatureList(enable_clear_local_state_on_reset)) {
    ResetRecoveryFactor(account_info());
  }
  ~ICloudKeychainRecoveryFactorTest() override = default;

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

    recovery_factor_ = std::make_unique<ICloudKeychainRecoveryFactor>(
        kKeychainAccessGroupPrefix, storage_.get(), storage_.get(),
        connection_.get(), account_info);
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

  ICloudKeychainRecoveryFactor* recovery_factor() {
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

  std::unique_ptr<ICloudRecoveryKey> CreateICloudKey(
      const trusted_vault::SecurityDomainId security_domain_id) {
    std::unique_ptr<ICloudRecoveryKey> new_key;
    base::RunLoop run_loop;
    ICloudRecoveryKey::Create(
        base::BindLambdaForTesting([&](std::unique_ptr<ICloudRecoveryKey> ret) {
          new_key = std::move(ret);
          run_loop.Quit();
        }),
        security_domain_id, kKeychainAccessGroup);
    run_loop.Run();
    return new_key;
  }

  std::vector<std::unique_ptr<ICloudRecoveryKey>> RetrieveICloudKeys(
      const trusted_vault::SecurityDomainId security_domain_id) {
    std::vector<std::unique_ptr<ICloudRecoveryKey>> keys;
    base::RunLoop run_loop;
    ICloudRecoveryKey::Retrieve(
        base::BindLambdaForTesting(
            [&](std::vector<std::unique_ptr<ICloudRecoveryKey>> ret) {
              keys = std::move(ret);
              run_loop.Quit();
            }),
        security_domain_id, kKeychainAccessGroup);
    run_loop.Run();
    return keys;
  }

  void AttemptRecoveryAndExpectDownloadRegistrationState(
      DownloadAuthenticationFactorsRegistrationStateResult&&
          download_registration_state_result,
      LocalRecoveryFactor::AttemptRecoveryCallback recovery_callback,
      std::optional<bool> expected_force_strong_read = std::nullopt) {
    base::RunLoop run_loop;
    TrustedVaultConnection::
        DownloadAuthenticationFactorsRegistrationStateCallback
            download_state_callback;
    {
      // A dedicated, nested run loop is required for fetching keys from the
      // iCloud Keychain.
      base::RunLoop fetch_icloud_key_run_loop;
      EXPECT_CALL(*connection(),
                  DownloadAuthenticationFactorsRegistrationState(
                      account_info(), Eq(SecurityDomainId::kChromeSync), _,
                      Eq(expected_force_strong_read
                             ? *expected_force_strong_read
                             : base::FeatureList::IsEnabled(
                                   kTrustedVaultClearLocalStateOnReset)),
                      _, _))
          .WillOnce(
              [&](const CoreAccountInfo& account_info, SecurityDomainId,
                  std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
                      recovery_factor_filter,
                  bool force_strong_read,
                  TrustedVaultConnection::
                      DownloadAuthenticationFactorsRegistrationStateCallback
                          callback,
                  base::RepeatingClosure keep_alive_callback) {
                download_state_callback = std::move(callback);
                // Note: Quitting the iCloud Keychain run loop here is somewhat
                // hacky, because DownloadAuthenticationFactorsRegistrationState
                // is only called if there were keys in the iCloud Keychain.
                // However, there's no better way to quit the run loop
                // otherwise.
                fetch_icloud_key_run_loop.Quit();
                return std::make_unique<TrustedVaultConnection::Request>();
              });

      recovery_factor()->AttemptRecovery(
          SecurityDomainId::kChromeSync,
          std::move(recovery_callback).Then(run_loop.QuitClosure()));
      fetch_icloud_key_run_loop.Run();

      CHECK(!download_state_callback.is_null());
    }

    std::move(download_state_callback)
        .Run(std::move(download_registration_state_result));
    run_loop.Run();
  }

  void MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA expected_state) {
    base::MockCallback<LocalRecoveryFactor::RegisterCallback> register_callback;
    EXPECT_CALL(
        register_callback,
        Run(SecurityDomainId::kChromeSync,
            TrustedVaultRegistrationStatus::kRegistrationNotAttempted, _, _));
    base::RunLoop run_loop;
    TrustedVaultRecoveryFactorRegistrationStateForUMA status =
        recovery_factor()->MaybeRegister(
            SecurityDomainId::kChromeSync,
            register_callback.Get().Then(run_loop.QuitClosure()));
    run_loop.Run();
    EXPECT_EQ(status, expected_state);
  }

  TrustedVaultConnection::DownloadAuthenticationFactorsRegistrationStateCallback
  MaybeRegisterAndExpectDownloadRegistrationState(
      LocalRecoveryFactor::RegisterCallback registration_callback,
      std::optional<bool> expected_force_strong_read = std::nullopt) {
    TrustedVaultConnection::
        DownloadAuthenticationFactorsRegistrationStateCallback
            download_state_callback;

    // A dedicated run loop is required for fetching keys from the iCloud
    // Keychain.
    base::RunLoop fetch_icloud_key_run_loop;
    EXPECT_CALL(*connection(),
                DownloadAuthenticationFactorsRegistrationState(
                    account_info(), Eq(SecurityDomainId::kChromeSync), _,
                    Eq(expected_force_strong_read
                           ? *expected_force_strong_read
                           : base::FeatureList::IsEnabled(
                                 kTrustedVaultClearLocalStateOnReset)),
                    _, _))
        .WillOnce(
            [&](const CoreAccountInfo& account_info, SecurityDomainId,
                std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
                    recovery_factor_filter,
                bool force_strong_read,
                TrustedVaultConnection::
                    DownloadAuthenticationFactorsRegistrationStateCallback
                        callback,
                base::RepeatingClosure keep_alive_callback) {
              download_state_callback = std::move(callback);
              // Note: Quitting the iCloud Keychain run loop here is ok-ish,
              // because DownloadAuthenticationFactorsRegistrationState is
              // expected to be called after fetching iCloud Keychain keys.
              fetch_icloud_key_run_loop.Quit();
              return std::make_unique<TrustedVaultConnection::Request>();
            });
    TrustedVaultRecoveryFactorRegistrationStateForUMA status =
        recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                         std::move(registration_callback));
    CHECK_EQ(status, TrustedVaultRecoveryFactorRegistrationStateForUMA::
                         kAttemptingRegistrationWithNewKeyPair);
    fetch_icloud_key_run_loop.Run();

    CHECK(!download_state_callback.is_null());
    return download_state_callback;
  }

  void MaybeRegisterAndExpectDownloadRegistrationState(
      DownloadAuthenticationFactorsRegistrationStateResult&&
          download_registration_state_result,
      LocalRecoveryFactor::RegisterCallback registration_callback,
      std::optional<bool> expected_force_strong_read = std::nullopt) {
    base::RunLoop run_loop;
    TrustedVaultConnection::
        DownloadAuthenticationFactorsRegistrationStateCallback
            download_state_callback =
                MaybeRegisterAndExpectDownloadRegistrationState(
                    std::move(registration_callback)
                        .Then(run_loop.QuitClosure()),
                    expected_force_strong_read);
    std::move(download_state_callback)
        .Run(std::move(download_registration_state_result));
    run_loop.Run();
  }

  std::unique_ptr<SecureBoxPublicKey>
  MaybeRegisterAndExpectDownloadRegistrationStateAndRegisterAuthenticationFactor(
      std::vector<VaultMember>&& vault_members,
      TrustedVaultRegistrationStatus registration_status,
      int registration_key_version,
      LocalRecoveryFactor::RegisterCallback registration_callback) {
    base::RunLoop run_loop;
    TrustedVaultConnection::
        DownloadAuthenticationFactorsRegistrationStateCallback
            download_state_callback =
                MaybeRegisterAndExpectDownloadRegistrationState(
                    std::move(registration_callback)
                        .Then(run_loop.QuitClosure()));

    TrustedVaultConnection::RegisterAuthenticationFactorCallback
        register_authentication_factor_callback;
    std::unique_ptr<SecureBoxPublicKey> registered_public_key;

    {
      // A dedicated run loop is required for creating the key in the iCloud
      // Keychain.
      base::RunLoop create_icloud_key_run_loop;
      EXPECT_CALL(
          *connection(),
          RegisterAuthenticationFactor(
              Eq(account_info()), Eq(SecurityDomainId::kChromeSync),
              MatchTrustedVaultKeyAndVersions(
                  GetTrustedVaultKeysWithVersions(kVaultKeys, kLastKeyVersion)),
              _,
              Eq(AuthenticationFactorTypeAndRegistrationParams(
                  ICloudKeychain())),
              _))
          .WillOnce(
              [&](const CoreAccountInfo&, SecurityDomainId,
                  const MemberKeysSource& member_keys_source,
                  const SecureBoxPublicKey& public_key,
                  AuthenticationFactorTypeAndRegistrationParams,
                  TrustedVaultConnection::RegisterAuthenticationFactorCallback
                      callback) {
                register_authentication_factor_callback = std::move(callback);
                registered_public_key = SecureBoxPublicKey::CreateByImport(
                    public_key.ExportToBytes());
                // Note: Quitting the iCloud Keychain run loop here is ok-ish,
                // because RegisterAuthenticationFactor is called directly after
                // creating the iCloud Keychain key.
                create_icloud_key_run_loop.Quit();
                return std::make_unique<TrustedVaultConnection::Request>();
              });

      std::move(download_state_callback)
          .Run(CreateDownloadAuthenticationFactorsRegistrationStateResult(
              DownloadAuthenticationFactorsRegistrationStateResult::State::
                  kRecoverable,
              std::move(vault_members)));

      create_icloud_key_run_loop.Run();

      CHECK(!register_authentication_factor_callback.is_null());
    }

    std::move(register_authentication_factor_callback)
        .Run(registration_status, registration_key_version);
    run_loop.Run();

    return registered_public_key;
  }

  std::unique_ptr<SecureBoxPublicKey>
  MaybeRegisterAndExpectRegisterAuthenticationFactor(
      std::vector<VaultMember>&& vault_members,
      TrustedVaultRegistrationStatus registration_status,
      int registration_key_version,
      LocalRecoveryFactor::RegisterCallback registration_callback) {
    base::RunLoop run_loop;
    TrustedVaultConnection::RegisterAuthenticationFactorCallback
        register_authentication_factor_callback;
    std::unique_ptr<SecureBoxPublicKey> registered_public_key;

    {
      // A dedicated run loop is required for fetching keys from the iCloud
      // Keychain and creating a new key.
      base::RunLoop fetch_and_create_icloud_key_run_loop;
      EXPECT_CALL(
          *connection(),
          RegisterAuthenticationFactor(
              Eq(account_info()), Eq(SecurityDomainId::kChromeSync),
              MatchTrustedVaultKeyAndVersions(
                  GetTrustedVaultKeysWithVersions(kVaultKeys, kLastKeyVersion)),
              _,
              Eq(AuthenticationFactorTypeAndRegistrationParams(
                  ICloudKeychain())),
              _))
          .WillOnce(
              [&](const CoreAccountInfo&, SecurityDomainId,
                  const MemberKeysSource& member_keys_source,
                  const SecureBoxPublicKey& public_key,
                  AuthenticationFactorTypeAndRegistrationParams,
                  TrustedVaultConnection::RegisterAuthenticationFactorCallback
                      callback) {
                register_authentication_factor_callback = std::move(callback);
                registered_public_key = SecureBoxPublicKey::CreateByImport(
                    public_key.ExportToBytes());
                // Note: Quitting the iCloud Keychain run loop here is ok-ish,
                // because RegisterAuthenticationFactor is called directly after
                // creating the iCloud Keychain key.
                fetch_and_create_icloud_key_run_loop.Quit();
                return std::make_unique<TrustedVaultConnection::Request>();
              });

      TrustedVaultRecoveryFactorRegistrationStateForUMA status =
          recovery_factor()->MaybeRegister(
              SecurityDomainId::kChromeSync,
              std::move(registration_callback).Then(run_loop.QuitClosure()));
      CHECK_EQ(status, TrustedVaultRecoveryFactorRegistrationStateForUMA::
                           kAttemptingRegistrationWithNewKeyPair);
      fetch_and_create_icloud_key_run_loop.Run();

      CHECK(!register_authentication_factor_callback.is_null());
    }

    std::move(register_authentication_factor_callback)
        .Run(registration_status, registration_key_version);
    run_loop.Run();

    return registered_public_key;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<NiceMock<MockTrustedVaultThrottlingConnection>> connection_ =
      nullptr;
  std::unique_ptr<LocalDomainsStorage> storage_;
  raw_ptr<FakeLocalDomainsStorageFileAccess> file_access_ = nullptr;
  std::unique_ptr<ICloudKeychainRecoveryFactor> recovery_factor_;

  crypto::apple::ScopedFakeKeychainV2 fake_keychain_{kKeychainAccessGroup};
  base::test::TaskEnvironment task_environment_;
};

TEST_F(ICloudKeychainRecoveryFactorTest,
       ShouldNotAttemptKeyRecoveryWithNonConstantKeys) {
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);
  EXPECT_CALL(*connection(),
              DownloadAuthenticationFactorsRegistrationState(_, _, _, _, _, _))
      .Times(0);

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  base::HistogramTester histogram_tester;

  base::RunLoop run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kChromeSync,
      recovery_callback.Get().Then(run_loop.QuitClosure()));
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kICloudKeychain) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/
      TrustedVaultDownloadKeysStatusForUMA::kKeyProofVerificationNotSupported,
      /*expected_bucket_count=*/1);
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       ShouldNotAttemptKeyRecoveryWithNoICloudKeys) {
  EXPECT_CALL(*connection(),
              DownloadAuthenticationFactorsRegistrationState(_, _, _, _, _, _))
      .Times(0);

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  base::HistogramTester histogram_tester;

  base::RunLoop run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kChromeSync,
      recovery_callback.Get().Then(run_loop.QuitClosure()));
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kICloudKeychain) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/
      TrustedVaultDownloadKeysStatusForUMA::kDeviceNotRegistered,
      /*expected_bucket_count=*/1);
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       ShouldNotAttemptKeyRecoveryWhenThrottled) {
  EXPECT_CALL(*connection(),
              AreRequestsThrottled(_, SecurityDomainId::kChromeSync))
      .WillOnce(Return(true));
  EXPECT_CALL(*connection(),
              DownloadAuthenticationFactorsRegistrationState(_, _, _, _, _, _))
      .Times(0);

  CreateICloudKey(SecurityDomainId::kChromeSync);

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  base::HistogramTester histogram_tester;

  base::RunLoop run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kChromeSync,
      recovery_callback.Get().Then(run_loop.QuitClosure()));
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kICloudKeychain) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/
      TrustedVaultDownloadKeysStatusForUMA::kThrottledClientSide,
      /*expected_bucket_count=*/1);
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       AttemptRecoveryShouldFailWithNetworkError) {
  CreateICloudKey(SecurityDomainId::kChromeSync);

  base::HistogramTester histogram_tester;
  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;

  // Mimic failed key downloading, it should record a failed request for
  // throttling.
  EXPECT_CALL(*connection(), RecordFailedRequestForThrottling(
                                 _, SecurityDomainId::kChromeSync));
  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  AttemptRecoveryAndExpectDownloadRegistrationState(
      CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::kError,
          std::vector<VaultMember>()),
      recovery_callback.Get());

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kICloudKeychain) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/
      TrustedVaultDownloadKeysStatusForUMA::kNetworkError,
      /*expected_bucket_count=*/1);
}

TEST_F(ICloudKeychainRecoveryFactorTest, ShouldFailWithEmptyMembership) {
  std::unique_ptr<ICloudRecoveryKey> icloud_key =
      CreateICloudKey(SecurityDomainId::kChromeSync);

  base::HistogramTester histogram_tester;
  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;

  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  // Return a single member without any member keys.
  std::vector<VaultMember> vault_members;
  vault_members.emplace_back(CreateVaultMember(icloud_key->key()->public_key(),
                                               std::vector<MemberKeys>()));
  AttemptRecoveryAndExpectDownloadRegistrationState(
      CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          std::move(vault_members)),
      recovery_callback.Get());

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kICloudKeychain) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/
      TrustedVaultDownloadKeysStatusForUMA::kMembershipEmpty,
      /*expected_bucket_count=*/1);
}

TEST_F(ICloudKeychainRecoveryFactorTest, ShouldFailWithCorruptMembership) {
  std::unique_ptr<ICloudRecoveryKey> icloud_key =
      CreateICloudKey(SecurityDomainId::kChromeSync);

  base::HistogramTester histogram_tester;
  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;

  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  // Return a single member with one undecryptable key. Note: proof is not set,
  // because ICloudKeychainRecoveryFactor doesn't use it anyways.
  std::vector<MemberKeys> member_keys;
  member_keys.emplace_back(/*version=*/0,
                           /*wrapped_key=*/std::vector<uint8_t>{7, 8, 9},
                           /*proof=*/std::vector<uint8_t>());
  std::vector<VaultMember> vault_members;
  vault_members.emplace_back(CreateVaultMember(icloud_key->key()->public_key(),
                                               std::move(member_keys)));
  AttemptRecoveryAndExpectDownloadRegistrationState(
      CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          std::move(vault_members)),
      recovery_callback.Get());

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kICloudKeychain) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/
      TrustedVaultDownloadKeysStatusForUMA::kMembershipCorrupted,
      /*expected_bucket_count=*/1);
}

TEST_F(ICloudKeychainRecoveryFactorTest, ShouldSucceedWithSingleMember) {
  std::unique_ptr<ICloudRecoveryKey> icloud_key =
      CreateICloudKey(SecurityDomainId::kChromeSync);

  base::HistogramTester histogram_tester;
  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;

  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kSuccess, kVaultKeys,
                  kLastKeyVersion));
  // Return a single member with decryptable keys.
  std::vector<VaultMember> vault_members;
  vault_members.emplace_back(CreateVaultMember(icloud_key->key()->public_key(),
                                               kVaultKeys, kLastKeyVersion));
  AttemptRecoveryAndExpectDownloadRegistrationState(
      CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          std::move(vault_members)),
      recovery_callback.Get());

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kICloudKeychain) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/
      TrustedVaultDownloadKeysStatusForUMA::kSuccess,
      /*expected_bucket_count=*/1);
}

TEST_F(ICloudKeychainRecoveryFactorTest, ShouldSucceedWithMultipleMembers) {
  // Create two keys for ChromeSync and one for Passkeys, but only the second
  // one for ChromeSync will be member of the security domain.
  CreateICloudKey(SecurityDomainId::kChromeSync);
  std::unique_ptr<ICloudRecoveryKey> local_icloud_key =
      CreateICloudKey(SecurityDomainId::kChromeSync);
  CreateICloudKey(SecurityDomainId::kPasskeys);

  // Unrelated key which is in the security domain, but not available in the
  // iCloud Keychain.
  std::unique_ptr<SecureBoxKeyPair> other_icloud_key =
      SecureBoxKeyPair::GenerateRandom();

  base::HistogramTester histogram_tester;
  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;

  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kSuccess, kVaultKeys,
                  kLastKeyVersion));
  // Return two members, the first one's keys aren't available in the iCloud
  // Keychain.
  std::vector<VaultMember> vault_members;
  vault_members.emplace_back(CreateVaultMember(other_icloud_key->public_key(),
                                               kVaultKeys, kLastKeyVersion));
  vault_members.emplace_back(CreateVaultMember(
      local_icloud_key->key()->public_key(), kVaultKeys, kLastKeyVersion));
  AttemptRecoveryAndExpectDownloadRegistrationState(
      CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          std::move(vault_members)),
      recovery_callback.Get());

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kICloudKeychain) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/
      TrustedVaultDownloadKeysStatusForUMA::kSuccess,
      /*expected_bucket_count=*/1);
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       ShouldNotRegisterWhenAlreadyRegistered) {
  storage()->SetRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kICloudKeychain, true);

  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kAlreadyRegisteredV1);
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       ShouldNotRegisterWhenLocalDataObsolete) {
  storage()->SetLastRegistrationReturnedLocalDataObsolete(
      account_info().gaia, SecurityDomainId::kChromeSync, true);

  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kLocalKeysAreStale);
}

TEST_F(ICloudKeychainRecoveryFactorTest, ShouldNotRegisterWhenThrottled) {
  EXPECT_CALL(*connection(),
              AreRequestsThrottled(_, SecurityDomainId::kChromeSync))
      .WillOnce(Return(true));

  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kThrottledClientSide);
}

TEST_F(ICloudKeychainRecoveryFactorTest, ShouldNotRegisterWithoutKeys) {
  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kRegistrationWithConstantKeyNotSupported);
}

TEST_F(ICloudKeychainRecoveryFactorTest, ShouldNotRegisterWithConstantKeys) {
  StoreKeys(account_info(), {GetConstantTrustedVaultKey()}, kLastKeyVersion);

  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::
          kRegistrationWithConstantKeyNotSupported);
}

TEST_F(
    ICloudKeychainRecoveryFactorTest,
    RegistrationShouldFailWithNetworkErrorWhenDownloadRegistrationStateFails) {
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);
  CreateICloudKey(SecurityDomainId::kChromeSync);

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      registration_callback;
  EXPECT_CALL(*connection(), RecordFailedRequestForThrottling(
                                 _, SecurityDomainId::kChromeSync));
  EXPECT_CALL(registration_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kNetworkError, _, _));

  // Mimic failed key downloading, it should record a failed request for
  // throttling.
  MaybeRegisterAndExpectDownloadRegistrationState(
      CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::kError,
          std::vector<VaultMember>()),
      registration_callback.Get());
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       RegistrationShouldDetectAlreadyRegisteredKey) {
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);
  std::unique_ptr<ICloudRecoveryKey> icloud_key =
      CreateICloudKey(SecurityDomainId::kChromeSync);

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      registration_callback;
  EXPECT_CALL(registration_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kAlreadyRegistered,
                  kLastKeyVersion, _));

  std::vector<VaultMember> vault_members;
  vault_members.emplace_back(CreateVaultMember(icloud_key->key()->public_key(),
                                               kVaultKeys, kLastKeyVersion));
  MaybeRegisterAndExpectDownloadRegistrationState(
      CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          std::move(vault_members)),
      registration_callback.Get());

  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       RegistrationShouldHandleLocalDataObsolete) {
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      registration_callback;

  EXPECT_CALL(registration_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kLocalDataObsolete, _, _));
  MaybeRegisterAndExpectRegisterAuthenticationFactor(
      std::vector<VaultMember>(),
      TrustedVaultRegistrationStatus::kLocalDataObsolete,
      /*registration_key_version=*/0, registration_callback.Get());

  EXPECT_TRUE(storage()->GetLastRegistrationReturnedLocalDataObsolete(
      account_info().gaia, SecurityDomainId::kChromeSync));
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       RegistrationShouldHandleSecurityDomainCreationNotAllowed) {
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      registration_callback;

  EXPECT_CALL(
      registration_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed, _,
          _));
  MaybeRegisterAndExpectRegisterAuthenticationFactor(
      std::vector<VaultMember>(),
      TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed,
      /*registration_key_version=*/0, registration_callback.Get());

  EXPECT_TRUE(storage()->GetLastRegistrationReturnedLocalDataObsolete(
      account_info().gaia, SecurityDomainId::kChromeSync));
  MaybeRegisterAndExpectNotAttempted(
      TrustedVaultRecoveryFactorRegistrationStateForUMA::kLocalKeysAreStale);
}

TEST_F(ICloudKeychainRecoveryFactorTest, RegistrationShouldSucceed) {
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      registration_callback;
  EXPECT_CALL(
      registration_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion, _));

  std::unique_ptr<SecureBoxPublicKey> registered_public_key =
      MaybeRegisterAndExpectRegisterAuthenticationFactor(
          std::vector<VaultMember>(), TrustedVaultRegistrationStatus::kSuccess,
          kLastKeyVersion, registration_callback.Get());

  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));
  std::vector<std::unique_ptr<ICloudRecoveryKey>> icloud_keys =
      RetrieveICloudKeys(SecurityDomainId::kChromeSync);
  ASSERT_THAT(icloud_keys, SizeIs(1));
  EXPECT_EQ(icloud_keys[0]->key()->public_key().ExportToBytes(),
            registered_public_key->ExportToBytes());
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       RegistrationShouldSucceedWithUnrelatedKeys) {
  // Create some unrelated iCloud Keychain keys.
  CreateICloudKey(SecurityDomainId::kChromeSync);
  CreateICloudKey(SecurityDomainId::kPasskeys);
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      registration_callback;

  EXPECT_CALL(
      registration_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion, _));

  std::vector<VaultMember> vault_members;
  // Return an unrelated iCloud Keychain member.
  vault_members.emplace_back(
      CreateVaultMember(SecureBoxKeyPair::GenerateRandom()->public_key(),
                        kVaultKeys, kLastKeyVersion));
  MaybeRegisterAndExpectDownloadRegistrationStateAndRegisterAuthenticationFactor(
      std::move(vault_members), TrustedVaultRegistrationStatus::kSuccess,
      kLastKeyVersion, registration_callback.Get());

  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));
  std::vector<std::unique_ptr<ICloudRecoveryKey>> icloud_keys =
      RetrieveICloudKeys(SecurityDomainId::kChromeSync);
  // A new key should have been created, in addition to the existing one.
  ASSERT_THAT(icloud_keys, SizeIs(2));
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       RegistrationShouldCreateNewKeyWhenMatchingMemberHasNoKeys) {
  std::unique_ptr<ICloudRecoveryKey> icloud_key =
      CreateICloudKey(SecurityDomainId::kChromeSync);
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      registration_callback;
  EXPECT_CALL(
      registration_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion, _));

  std::vector<VaultMember> vault_members;
  vault_members.emplace_back(CreateVaultMember(icloud_key->key()->public_key(),
                                               std::vector<MemberKeys>()));
  MaybeRegisterAndExpectDownloadRegistrationStateAndRegisterAuthenticationFactor(
      std::move(vault_members), TrustedVaultRegistrationStatus::kSuccess,
      kLastKeyVersion, registration_callback.Get());

  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));
  std::vector<std::unique_ptr<ICloudRecoveryKey>> icloud_keys =
      RetrieveICloudKeys(SecurityDomainId::kChromeSync);
  // The empty membership should be skipped and a new key created.
  EXPECT_THAT(icloud_keys, SizeIs(2));
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       MarkAsNotRegisteredShouldClearRegistrationData) {
  storage()->SetRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kICloudKeychain, true);

  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));

  recovery_factor()->MarkAsNotRegistered(SecurityDomainId::kChromeSync);

  // Now the device should no longer be registered.
  EXPECT_FALSE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      account_info().gaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kICloudKeychain));
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       ShouldCancelOngoingRegistrationWhenNewRegistrationStarted) {
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      first_registration_callback;
  base::RunLoop first_factor_run_loop;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kChromeSync),
          MatchTrustedVaultKeyAndVersions(
              GetTrustedVaultKeysWithVersions(kVaultKeys, kLastKeyVersion)),
          _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(ICloudKeychain())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        first_registration_callback = std::move(callback);
        first_factor_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      first_register_callback;
  base::RunLoop first_cancelled_run_loop;
  recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                   first_register_callback.Get().Then(
                                       first_cancelled_run_loop.QuitClosure()));
  first_factor_run_loop.Run();
  ASSERT_FALSE(first_registration_callback.is_null());

  // Starting a second registration should cancel the first one with
  // kRegistrationCancelled.
  EXPECT_CALL(
      first_register_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kRegistrationCancelled, _, _));

  // The first registration created an iCloud key, so the second registration
  // will first download the registration state to check if that key is in the
  // security domain.
  TrustedVaultConnection::DownloadAuthenticationFactorsRegistrationStateCallback
      download_state_callback;
  base::RunLoop download_state_run_loop;
  EXPECT_CALL(*connection(), DownloadAuthenticationFactorsRegistrationState(
                                 account_info(),
                                 Eq(SecurityDomainId::kChromeSync), _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    std::set<trusted_vault_pb::SecurityDomainMember_MemberType>,
                    bool /*force_strong_read*/,
                    TrustedVaultConnection::
                        DownloadAuthenticationFactorsRegistrationStateCallback
                            callback,
                    base::RepeatingClosure) {
        download_state_callback = std::move(callback);
        download_state_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      second_registration_callback;
  base::RunLoop second_factor_run_loop;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kChromeSync),
          MatchTrustedVaultKeyAndVersions(
              GetTrustedVaultKeysWithVersions(kVaultKeys, kLastKeyVersion)),
          _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(ICloudKeychain())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        second_registration_callback = std::move(callback);
        second_factor_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      second_register_callback;
  base::RunLoop second_register_run_loop;
  recovery_factor()->MaybeRegister(SecurityDomainId::kChromeSync,
                                   second_register_callback.Get().Then(
                                       second_register_run_loop.QuitClosure()));

  // Wait for the first callback to be cancelled and for the download state
  // request to be sent.
  first_cancelled_run_loop.Run();
  download_state_run_loop.Run();
  ASSERT_FALSE(download_state_callback.is_null());

  // Respond that the key is not in the security domain, which triggers
  // creation of a new key and subsequent registration.
  std::move(download_state_callback)
      .Run(CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          /*vault_members=*/{}));

  second_factor_run_loop.Run();
  ASSERT_FALSE(second_registration_callback.is_null());

  // Complete the second registration.
  EXPECT_CALL(
      second_register_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion, _));
  std::move(second_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);
  second_register_run_loop.Run();
}

TEST_F(ICloudKeychainRecoveryFactorTest,
       ShouldCancelOngoingRecoveryWhenNewRecoveryStarted) {
  CreateICloudKey(SecurityDomainId::kChromeSync);

  TrustedVaultConnection::DownloadAuthenticationFactorsRegistrationStateCallback
      first_download_state_callback;
  base::RunLoop first_fetch_icloud_key_run_loop;
  EXPECT_CALL(*connection(), DownloadAuthenticationFactorsRegistrationState(
                                 account_info(),
                                 Eq(SecurityDomainId::kChromeSync), _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    std::set<trusted_vault_pb::SecurityDomainMember_MemberType>,
                    bool /*force_strong_read*/,
                    TrustedVaultConnection::
                        DownloadAuthenticationFactorsRegistrationStateCallback
                            callback,
                    base::RepeatingClosure) {
        first_download_state_callback = std::move(callback);
        first_fetch_icloud_key_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      first_recovery_callback;
  base::RunLoop first_cancelled_run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kChromeSync,
      first_recovery_callback.Get().Then(
          first_cancelled_run_loop.QuitClosure()));
  first_fetch_icloud_key_run_loop.Run();
  ASSERT_FALSE(first_download_state_callback.is_null());

  // Starting a second recovery should cancel the first one with kFailure
  // and record kAborted.
  base::HistogramTester histogram_tester;
  EXPECT_CALL(first_recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));

  TrustedVaultConnection::DownloadAuthenticationFactorsRegistrationStateCallback
      second_download_state_callback;
  base::RunLoop second_fetch_icloud_key_run_loop;
  EXPECT_CALL(*connection(), DownloadAuthenticationFactorsRegistrationState(
                                 account_info(),
                                 Eq(SecurityDomainId::kChromeSync), _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    std::set<trusted_vault_pb::SecurityDomainMember_MemberType>,
                    bool /*force_strong_read*/,
                    TrustedVaultConnection::
                        DownloadAuthenticationFactorsRegistrationStateCallback
                            callback,
                    base::RepeatingClosure) {
        second_download_state_callback = std::move(callback);
        second_fetch_icloud_key_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      second_recovery_callback;
  base::RunLoop second_recovery_run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kChromeSync,
      second_recovery_callback.Get().Then(
          second_recovery_run_loop.QuitClosure()));

  first_cancelled_run_loop.Run();
  second_fetch_icloud_key_run_loop.Run();
  ASSERT_FALSE(second_download_state_callback.is_null());

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus." +
          GetLocalRecoveryFactorNameForUma(
              LocalRecoveryFactorType::kICloudKeychain) +
          "." + GetSecurityDomainNameForUma(SecurityDomainId::kChromeSync),
      /*sample=*/
      TrustedVaultDownloadKeysStatusForUMA::kAborted,
      /*expected_bucket_count=*/1);

  // Complete the second recovery.
  EXPECT_CALL(second_recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  std::move(second_download_state_callback)
      .Run(CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::kError,
          std::vector<VaultMember>()));
  second_recovery_run_loop.Run();
}

TEST_F(ICloudKeychainRecoveryFactorTest, ShouldCancelOngoingRegistrations) {
  // Cancelling when no registration is in flight should be a no-op.
  recovery_factor()->CancelOngoingRegistrations(SecurityDomainId::kChromeSync);

  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion,
            SecurityDomainId::kChromeSync);
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion,
            SecurityDomainId::kPasskeys);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      sync_registration_callback;
  base::RunLoop sync_factor_run_loop;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kChromeSync), _, _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(ICloudKeychain())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        sync_registration_callback = std::move(callback);
        sync_factor_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      passkeys_registration_callback;
  base::RunLoop passkeys_factor_run_loop;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kPasskeys), _, _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(ICloudKeychain())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        passkeys_registration_callback = std::move(callback);
        passkeys_factor_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      sync_register_callback;
  base::RunLoop sync_cancelled_run_loop;
  recovery_factor()->MaybeRegister(
      SecurityDomainId::kChromeSync,
      sync_register_callback.Get().Then(sync_cancelled_run_loop.QuitClosure()));

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      passkeys_register_callback;
  base::RunLoop passkeys_register_run_loop;
  recovery_factor()->MaybeRegister(
      SecurityDomainId::kPasskeys,
      passkeys_register_callback.Get().Then(
          passkeys_register_run_loop.QuitClosure()));

  sync_factor_run_loop.Run();
  passkeys_factor_run_loop.Run();
  ASSERT_FALSE(sync_registration_callback.is_null());
  ASSERT_FALSE(passkeys_registration_callback.is_null());

  // Cancelling `kChromeSync` invokes its callback with `kRegistrationCancelled`
  // and leaves `kPasskeys` registration active.
  EXPECT_CALL(
      sync_register_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kRegistrationCancelled, _, _));
  EXPECT_CALL(passkeys_register_callback, Run).Times(0);
  recovery_factor()->CancelOngoingRegistrations(SecurityDomainId::kChromeSync);
  sync_cancelled_run_loop.Run();
  EXPECT_FALSE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));

  // `kPasskeys` registration can still complete normally.
  testing::Mock::VerifyAndClearExpectations(&passkeys_register_callback);
  EXPECT_CALL(
      passkeys_register_callback,
      Run(SecurityDomainId::kPasskeys, TrustedVaultRegistrationStatus::kSuccess,
          kLastKeyVersion, _));
  std::move(passkeys_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);
  passkeys_register_run_loop.Run();
  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kPasskeys));
}

TEST_F(
    ICloudKeychainRecoveryFactorTest,
    ShouldSupportConcurrentRegistrationAcrossDomainsAndDomainScopedCancellation) {
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion,
            SecurityDomainId::kChromeSync);
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion,
            SecurityDomainId::kPasskeys);

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      first_sync_registration_callback;
  base::RunLoop first_sync_factor_run_loop;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kChromeSync), _, _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(ICloudKeychain())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        first_sync_registration_callback = std::move(callback);
        first_sync_factor_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      passkeys_registration_callback;
  base::RunLoop passkeys_factor_run_loop;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kPasskeys), _, _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(ICloudKeychain())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        passkeys_registration_callback = std::move(callback);
        passkeys_factor_run_loop.Quit();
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
  base::RunLoop passkeys_register_run_loop;
  recovery_factor()->MaybeRegister(
      SecurityDomainId::kPasskeys,
      passkeys_register_callback.Get().Then(
          passkeys_register_run_loop.QuitClosure()));

  first_sync_factor_run_loop.Run();
  passkeys_factor_run_loop.Run();
  ASSERT_FALSE(first_sync_registration_callback.is_null());
  ASSERT_FALSE(passkeys_registration_callback.is_null());

  // Starting a second registration for kChromeSync cancels ONLY the first
  // kChromeSync registration, leaving kPasskeys registration in flight.
  EXPECT_CALL(
      first_sync_register_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kRegistrationCancelled, _, _));
  EXPECT_CALL(passkeys_register_callback, Run).Times(0);

  TrustedVaultConnection::DownloadAuthenticationFactorsRegistrationStateCallback
      sync_download_state_callback;
  base::RunLoop sync_download_state_run_loop;
  EXPECT_CALL(*connection(), DownloadAuthenticationFactorsRegistrationState(
                                 account_info(),
                                 Eq(SecurityDomainId::kChromeSync), _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    std::set<trusted_vault_pb::SecurityDomainMember_MemberType>,
                    bool /*force_strong_read*/,
                    TrustedVaultConnection::
                        DownloadAuthenticationFactorsRegistrationStateCallback
                            callback,
                    base::RepeatingClosure) {
        sync_download_state_callback = std::move(callback);
        sync_download_state_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  TrustedVaultConnection::RegisterAuthenticationFactorCallback
      second_sync_registration_callback;
  base::RunLoop second_sync_factor_run_loop;
  EXPECT_CALL(
      *connection(),
      RegisterAuthenticationFactor(
          Eq(account_info()), Eq(SecurityDomainId::kChromeSync), _, _,
          Eq(AuthenticationFactorTypeAndRegistrationParams(ICloudKeychain())),
          _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    const MemberKeysSource&, const SecureBoxPublicKey&,
                    AuthenticationFactorTypeAndRegistrationParams,
                    TrustedVaultConnection::RegisterAuthenticationFactorCallback
                        callback) {
        second_sync_registration_callback = std::move(callback);
        second_sync_factor_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      second_sync_register_callback;
  base::RunLoop second_sync_register_run_loop;
  recovery_factor()->MaybeRegister(
      SecurityDomainId::kChromeSync,
      second_sync_register_callback.Get().Then(
          second_sync_register_run_loop.QuitClosure()));

  first_sync_cancelled_run_loop.Run();
  sync_download_state_run_loop.Run();
  ASSERT_FALSE(sync_download_state_callback.is_null());

  std::move(sync_download_state_callback)
      .Run(CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          /*vault_members=*/{}));
  second_sync_factor_run_loop.Run();
  ASSERT_FALSE(second_sync_registration_callback.is_null());

  // Partial failure: kPasskeys fails with kOtherError while kChromeSync
  // succeeds.
  EXPECT_CALL(passkeys_register_callback,
              Run(SecurityDomainId::kPasskeys,
                  TrustedVaultRegistrationStatus::kOtherError, _, _));
  std::move(passkeys_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kOtherError, kLastKeyVersion);
  passkeys_register_run_loop.Run();

  EXPECT_CALL(
      second_sync_register_callback,
      Run(SecurityDomainId::kChromeSync,
          TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion, _));
  std::move(second_sync_registration_callback)
      .Run(TrustedVaultRegistrationStatus::kSuccess, kLastKeyVersion);
  second_sync_register_run_loop.Run();

  EXPECT_TRUE(recovery_factor()->IsRegistered(SecurityDomainId::kChromeSync));
  EXPECT_FALSE(recovery_factor()->IsRegistered(SecurityDomainId::kPasskeys));
}

TEST_F(
    ICloudKeychainRecoveryFactorTest,
    ShouldSupportConcurrentRecoveryAcrossDomainsAndDomainScopedCancellation) {
  std::unique_ptr<ICloudRecoveryKey> sync_icloud_key =
      CreateICloudKey(SecurityDomainId::kChromeSync);
  CreateICloudKey(SecurityDomainId::kPasskeys);

  TrustedVaultConnection::DownloadAuthenticationFactorsRegistrationStateCallback
      first_sync_download_state_callback;
  base::RunLoop first_sync_fetch_run_loop;
  EXPECT_CALL(*connection(), DownloadAuthenticationFactorsRegistrationState(
                                 account_info(),
                                 Eq(SecurityDomainId::kChromeSync), _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    std::set<trusted_vault_pb::SecurityDomainMember_MemberType>,
                    bool /*force_strong_read*/,
                    TrustedVaultConnection::
                        DownloadAuthenticationFactorsRegistrationStateCallback
                            callback,
                    base::RepeatingClosure) {
        first_sync_download_state_callback = std::move(callback);
        first_sync_fetch_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  TrustedVaultConnection::DownloadAuthenticationFactorsRegistrationStateCallback
      passkeys_download_state_callback;
  base::RunLoop passkeys_fetch_run_loop;
  EXPECT_CALL(*connection(),
              DownloadAuthenticationFactorsRegistrationState(
                  account_info(), Eq(SecurityDomainId::kPasskeys), _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    std::set<trusted_vault_pb::SecurityDomainMember_MemberType>,
                    bool /*force_strong_read*/,
                    TrustedVaultConnection::
                        DownloadAuthenticationFactorsRegistrationStateCallback
                            callback,
                    base::RepeatingClosure) {
        passkeys_download_state_callback = std::move(callback);
        passkeys_fetch_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      first_sync_recovery_callback;
  base::RunLoop first_sync_cancelled_run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kChromeSync,
      first_sync_recovery_callback.Get().Then(
          first_sync_cancelled_run_loop.QuitClosure()));

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      passkeys_recovery_callback;
  base::RunLoop passkeys_recovery_run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kPasskeys,
      passkeys_recovery_callback.Get().Then(
          passkeys_recovery_run_loop.QuitClosure()));

  first_sync_fetch_run_loop.Run();
  passkeys_fetch_run_loop.Run();
  ASSERT_FALSE(first_sync_download_state_callback.is_null());
  ASSERT_FALSE(passkeys_download_state_callback.is_null());

  // Starting a second recovery for kChromeSync cancels ONLY the first
  // kChromeSync recovery, leaving kPasskeys recovery in flight.
  EXPECT_CALL(first_sync_recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  EXPECT_CALL(passkeys_recovery_callback, Run).Times(0);

  TrustedVaultConnection::DownloadAuthenticationFactorsRegistrationStateCallback
      second_sync_download_state_callback;
  base::RunLoop second_sync_fetch_run_loop;
  EXPECT_CALL(*connection(), DownloadAuthenticationFactorsRegistrationState(
                                 account_info(),
                                 Eq(SecurityDomainId::kChromeSync), _, _, _, _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    std::set<trusted_vault_pb::SecurityDomainMember_MemberType>,
                    bool /*force_strong_read*/,
                    TrustedVaultConnection::
                        DownloadAuthenticationFactorsRegistrationStateCallback
                            callback,
                    base::RepeatingClosure) {
        second_sync_download_state_callback = std::move(callback);
        second_sync_fetch_run_loop.Quit();
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      second_sync_recovery_callback;
  base::RunLoop second_sync_recovery_run_loop;
  recovery_factor()->AttemptRecovery(
      SecurityDomainId::kChromeSync,
      second_sync_recovery_callback.Get().Then(
          second_sync_recovery_run_loop.QuitClosure()));

  first_sync_cancelled_run_loop.Run();
  second_sync_fetch_run_loop.Run();
  ASSERT_FALSE(second_sync_download_state_callback.is_null());

  // Partial failure: kPasskeys fails with kError while kChromeSync succeeds.
  EXPECT_CALL(passkeys_recovery_callback,
              Run(SecurityDomainId::kPasskeys,
                  LocalRecoveryFactor::RecoveryStatus::kFailure, _, _));
  std::move(passkeys_download_state_callback)
      .Run(CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::kError,
          std::vector<VaultMember>()));
  passkeys_recovery_run_loop.Run();

  std::vector<VaultMember> sync_members;
  sync_members.emplace_back(CreateVaultMember(
      sync_icloud_key->key()->public_key(), kVaultKeys, kLastKeyVersion));
  EXPECT_CALL(second_sync_recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kSuccess, kVaultKeys,
                  kLastKeyVersion));
  std::move(second_sync_download_state_callback)
      .Run(CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          std::move(sync_members)));
  second_sync_recovery_run_loop.Run();
}

class ICloudKeychainRecoveryFactorStrongReadTest
    : public ICloudKeychainRecoveryFactorTest,
      public testing::WithParamInterface<bool> {
 public:
  ICloudKeychainRecoveryFactorStrongReadTest()
      : ICloudKeychainRecoveryFactorTest(
            /*enable_clear_local_state_on_reset=*/GetParam()) {}
};

TEST_P(ICloudKeychainRecoveryFactorStrongReadTest,
       RecoverySetsForceStrongReadBasedOnFeature) {
  std::unique_ptr<ICloudRecoveryKey> icloud_key =
      CreateICloudKey(SecurityDomainId::kChromeSync);

  base::MockCallback<LocalRecoveryFactor::AttemptRecoveryCallback>
      recovery_callback;
  EXPECT_CALL(recovery_callback,
              Run(SecurityDomainId::kChromeSync,
                  LocalRecoveryFactor::RecoveryStatus::kSuccess, kVaultKeys,
                  kLastKeyVersion));
  std::vector<VaultMember> vault_members;
  vault_members.emplace_back(CreateVaultMember(icloud_key->key()->public_key(),
                                               kVaultKeys, kLastKeyVersion));
  AttemptRecoveryAndExpectDownloadRegistrationState(
      CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          std::move(vault_members)),
      recovery_callback.Get(), /*expected_force_strong_read=*/GetParam());
}

TEST_P(ICloudKeychainRecoveryFactorStrongReadTest,
       RegistrationSetsForceStrongReadBasedOnFeature) {
  StoreKeys(account_info(), kVaultKeys, kLastKeyVersion);
  std::unique_ptr<ICloudRecoveryKey> icloud_key =
      CreateICloudKey(SecurityDomainId::kChromeSync);

  base::MockCallback<LocalRecoveryFactor::RegisterCallback>
      registration_callback;
  EXPECT_CALL(registration_callback,
              Run(SecurityDomainId::kChromeSync,
                  TrustedVaultRegistrationStatus::kAlreadyRegistered,
                  kLastKeyVersion, _));
  std::vector<VaultMember> vault_members;
  vault_members.emplace_back(CreateVaultMember(icloud_key->key()->public_key(),
                                               kVaultKeys, kLastKeyVersion));
  MaybeRegisterAndExpectDownloadRegistrationState(
      CreateDownloadAuthenticationFactorsRegistrationStateResult(
          DownloadAuthenticationFactorsRegistrationStateResult::State::
              kRecoverable,
          std::move(vault_members)),
      registration_callback.Get(), /*expected_force_strong_read=*/GetParam());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ICloudKeychainRecoveryFactorStrongReadTest,
                         testing::Bool());

}  // namespace

}  // namespace trusted_vault
