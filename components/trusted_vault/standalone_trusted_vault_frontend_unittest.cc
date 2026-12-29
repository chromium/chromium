// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/standalone_trusted_vault_frontend.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/scoped_temp_dir.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/gpm_pin_state.h"
#include "components/trusted_vault/local_domains_storage.h"
#include "components/trusted_vault/proto/local_domains_data.pb.h"
#include "components/trusted_vault/standalone_trusted_vault_client.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#if BUILDFLAG(IS_MAC)
#include "crypto/apple/scoped_fake_keychain_v2.h"
#endif
#include "google_apis/gaia/gaia_id.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {
namespace {

using testing::ElementsAre;
using testing::Eq;

constexpr char kTestEmail[] = "test@gmail.com";

#if BUILDFLAG(IS_MAC)
constexpr char kKeychainAccessGroupPrefix[] = "test-access-group-prefix";
constexpr char kKeychainAccessGroup[] =
    "test-access-group-prefix.com.google.common.folsom";
#endif

class MockTrustedVaultClientObserver : public TrustedVaultClient::Observer {
 public:
  MockTrustedVaultClientObserver() = default;
  ~MockTrustedVaultClientObserver() override = default;

  MOCK_METHOD(void,
              OnTrustedVaultKeysChanged,
              (std::optional<TrustedVaultUserActionTriggerForUMA>),
              (override));
  MOCK_METHOD(void, OnTrustedVaultRecoverabilityChanged, (), (override));
};

std::unique_ptr<LocalDomainsStorage> CreateStorageWithGpmPin(
    const GaiaId& gaia_id,
    std::string_view scrypt_hash,
    trusted_vault_pb::GpmPinData::PinForm pin_form =
        trusted_vault_pb::GpmPinData::SIX_DIGITS,
    int failed_attempts = 0) {
  auto file_access = std::make_unique<FakeLocalDomainsStorageFileAccess>();
  trusted_vault_pb::LocalDomainsData data;
  auto* user = data.add_user();
  user->set_gaia_id(gaia_id.ToString());
  auto* pin = user->mutable_gpm_pin_data();
  pin->set_scrypt_hash(std::string(scrypt_hash));
  pin->set_hash_salt("salt");
  pin->set_hash_difficulty(16384);
  pin->set_pin_form(pin_form);
  pin->set_failed_attempts(failed_attempts);
  file_access->SetStoredLocalDomainsData(data);
  return LocalDomainsStorage::CreateForTesting(std::move(file_access));
}

void FlushCurrentSequence() {
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
}

class StandaloneTrustedVaultFrontendTest : public testing::Test {
 public:
  StandaloneTrustedVaultFrontendTest() = default;
  ~StandaloneTrustedVaultFrontendTest() override = default;

  void TearDown() override {
    // Ensure pending backend deletions run on `task_environment_`.
    task_environment_.RunUntilIdle();
  }

 protected:
  scoped_refptr<StandaloneTrustedVaultFrontend> CreateFrontend() {
    return StandaloneTrustedVaultFrontend::CreateForTesting(
#if BUILDFLAG(IS_MAC)
        kKeychainAccessGroupPrefix,
#endif
        identity_test_env_.identity_manager(),
        test_url_loader_factory_.GetSafeWeakWrapper());
  }

#if BUILDFLAG(IS_MAC)
  crypto::apple::ScopedFakeKeychainV2 fake_keychain_{kKeychainAccessGroup};
#endif
  base::test::TaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  signin::IdentityTestEnvironment identity_test_env_;
};

TEST_F(StandaloneTrustedVaultFrontendTest,
       ShouldQueueTasksUntilBackendInitialized) {
  const std::vector<uint8_t> kKey = {1, 2, 3, 4};
  const CoreAccountInfo account_info =
      identity_test_env_
          .MakePrimaryAccountAvailable(kTestEmail,
                                       signin::ConsentLevel::kSignin)
          .GetCoreAccountInfo();

  scoped_refptr<StandaloneTrustedVaultFrontend> frontend =
      StandaloneTrustedVaultFrontend::CreateForTesting(
#if BUILDFLAG(IS_MAC)
          kKeychainAccessGroupPrefix,
#endif
          identity_test_env_.identity_manager(),
          test_url_loader_factory_.GetSafeWeakWrapper());

  StandaloneTrustedVaultClient client(SecurityDomainId::kChromeSync, frontend);
  testing::StrictMock<MockTrustedVaultClientObserver> observer;
  base::ScopedObservation<TrustedVaultClient, TrustedVaultClient::Observer>
      observation(&observer);
  observation.Observe(&client);

  // Issue `StoreKeys()`, `FetchKeys()`, `IsEnrolled()`, `CanEnroll()`, and
  // `Enroll()` before the backend is initialized. (`ClearLocalDataForAccount()`
  // is omitted here because clearing keys before a subsequent `FetchKeys()` can
  // trigger macOS iCloud Keychain recovery, which hangs on unmocked
  // auth/network fakes. `IsEnrolled()` uses a non-primary account so it will
  // not issue a server request that hangs on unmocked auth/network fakes once
  // implemented.)
  EXPECT_CALL(observer, OnTrustedVaultKeysChanged).Times(0);
  frontend->StoreKeys(account_info.gaia, SecurityDomainId::kChromeSync, {kKey},
                      /*last_key_version=*/1,
                      TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  base::test::TestFuture<const std::vector<TrustedVaultKeyAndVersion>&>
      fetch_keys_future;
  frontend->FetchKeys(account_info, SecurityDomainId::kChromeSync,
                      fetch_keys_future.GetCallback());
  CoreAccountInfo other_account;
  other_account.gaia = GaiaId("other_user");
  base::test::TestFuture<bool, TrustedVaultClient::Staleness>
      is_enrolled_future;
  frontend->IsEnrolled(other_account, SecurityDomainId::kChromeSync,
                       is_enrolled_future.GetCallback());
  base::test::TestFuture<bool> can_enroll_future;
  frontend->CanEnroll(account_info, SecurityDomainId::kChromeSync,
                      can_enroll_future.GetCallback());
  base::test::TestFuture<const std::vector<uint8_t>&, int> enroll_future;
  frontend->Enroll(account_info, SecurityDomainId::kChromeSync,
                   enroll_future.GetCallback());

  task_environment_.RunUntilIdle();
  // `FetchKeys()`, `IsEnrolled()`, `CanEnroll()`, and `Enroll()` must not
  // complete before `InitializeBackendForTesting()` is called.
  EXPECT_FALSE(fetch_keys_future.IsReady());
  EXPECT_FALSE(is_enrolled_future.IsReady());
  EXPECT_FALSE(can_enroll_future.IsReady());
  EXPECT_FALSE(enroll_future.IsReady());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Initialize the backend; `ReadDataFromDisk()` and the queued `StoreKeys()`,
  // `FetchKeys()`, `IsEnrolled()`, `CanEnroll()`, and `Enroll()` tasks should
  // now run in FIFO order, and the queued trigger should be propagated to
  // observers.
  EXPECT_CALL(observer,
              OnTrustedVaultKeysChanged(
                  Eq(TrustedVaultUserActionTriggerForUMA::kProfileMenu)));
  frontend->InitializeBackendForTesting(LocalDomainsStorage::CreateForTesting(
      std::make_unique<FakeLocalDomainsStorageFileAccess>()));
  EXPECT_THAT(fetch_keys_future.Get(),
              ElementsAre(TrustedVaultKeyAndVersion(kKey, 1)));
  EXPECT_FALSE(is_enrolled_future.Get<0>());
  EXPECT_EQ(is_enrolled_future.Get<1>(),
            TrustedVaultClient::Staleness::kUnknown);
  EXPECT_FALSE(can_enroll_future.Get());
  EXPECT_TRUE(enroll_future.Get<0>().empty());
  EXPECT_EQ(enroll_future.Get<1>(), -1);
}

TEST_F(StandaloneTrustedVaultFrontendTest,
       ShouldInitializeBackendAndExecutePendingTasksOnceOSCryptAsyncIsReady) {
  base::test::ScopedFeatureList scoped_feature_list{
      kTrustedVaultSharedRecoveryFactorsAndEncryption};
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async =
      os_crypt_async::GetTestOSCryptAsyncForTesting();
  const std::vector<uint8_t> kKey = {5, 6, 7, 8};
  const CoreAccountInfo account_info =
      identity_test_env_
          .MakePrimaryAccountAvailable(kTestEmail,
                                       signin::ConsentLevel::kSignin)
          .GetCoreAccountInfo();

  scoped_refptr<StandaloneTrustedVaultFrontend> frontend =
      base::MakeRefCounted<StandaloneTrustedVaultFrontend>(
          os_crypt_async.get(),
#if BUILDFLAG(IS_MAC)
          kKeychainAccessGroupPrefix,
#endif
          temp_dir.GetPath(), identity_test_env_.identity_manager(),
          test_url_loader_factory_.GetSafeWeakWrapper());

  frontend->StoreKeys(account_info.gaia, SecurityDomainId::kChromeSync, {kKey},
                      /*last_key_version=*/2, /*trigger=*/std::nullopt);
  base::test::TestFuture<const std::vector<TrustedVaultKeyAndVersion>&>
      fetch_keys_future;
  frontend->FetchKeys(account_info, SecurityDomainId::kChromeSync,
                      fetch_keys_future.GetCallback());

  EXPECT_THAT(fetch_keys_future.Get(),
              ElementsAre(TrustedVaultKeyAndVersion(kKey, 2)));
}

TEST_F(StandaloneTrustedVaultFrontendTest,
       ShouldInitializeBackendWhenFeatureDisabledAndOSCryptIsNull) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kTrustedVaultSharedRecoveryFactorsAndEncryption);
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const std::vector<uint8_t> kKey = {5, 6, 7, 8};
  const CoreAccountInfo account_info =
      identity_test_env_
          .MakePrimaryAccountAvailable(kTestEmail,
                                       signin::ConsentLevel::kSignin)
          .GetCoreAccountInfo();

  scoped_refptr<StandaloneTrustedVaultFrontend> frontend =
      base::MakeRefCounted<StandaloneTrustedVaultFrontend>(
          /*os_crypt_async=*/nullptr,
#if BUILDFLAG(IS_MAC)
          kKeychainAccessGroupPrefix,
#endif
          temp_dir.GetPath(), identity_test_env_.identity_manager(),
          test_url_loader_factory_.GetSafeWeakWrapper());

  frontend->StoreKeys(account_info.gaia, SecurityDomainId::kChromeSync, {kKey},
                      /*last_key_version=*/2, /*trigger=*/std::nullopt);
  base::test::TestFuture<const std::vector<TrustedVaultKeyAndVersion>&>
      fetch_keys_future;
  frontend->FetchKeys(account_info, SecurityDomainId::kChromeSync,
                      fetch_keys_future.GetCallback());

  EXPECT_THAT(fetch_keys_future.Get(),
              ElementsAre(TrustedVaultKeyAndVersion(kKey, 2)));
}

TEST_F(StandaloneTrustedVaultFrontendTest,
       ShouldQueueGetCachedGpmPinStateUntilBackendInitialized) {
  const std::string kScryptHash(HashedGpmPin::kScryptHashSize, 'q');
  const CoreAccountInfo primary_account =
      identity_test_env_
          .MakePrimaryAccountAvailable(kTestEmail,
                                       signin::ConsentLevel::kSignin)
          .GetCoreAccountInfo();
  scoped_refptr<StandaloneTrustedVaultFrontend> frontend = CreateFrontend();

  base::test::TestFuture<TrustedVaultGpmPinClient::GetCachedPinStateResult>
      queued_future;
  frontend->GetCachedGpmPinState(primary_account, queued_future.GetCallback());
  FlushCurrentSequence();

  EXPECT_FALSE(queued_future.IsReady());

  frontend->InitializeBackendForTesting(CreateStorageWithGpmPin(
      primary_account.gaia, kScryptHash,
      trusted_vault_pb::GpmPinData::ARBITRARY, /*failed_attempts=*/3));
  TrustedVaultGpmPinClient::GetCachedPinStateResult result =
      queued_future.Take();

  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE(result->has_value());
  EXPECT_EQ(std::string_view((*result)->hashed_pin.scrypt_hash.secure_value()),
            kScryptHash);
  EXPECT_EQ((*result)->hashed_pin.pin_form, GpmPinForm::kArbitrary);
  EXPECT_EQ((*result)->failed_attempts, 3);
}

TEST_F(StandaloneTrustedVaultFrontendTest,
       ShouldReturnNotPrimaryAccountAsynchronouslyAfterBackendInitialized) {
  identity_test_env_.MakePrimaryAccountAvailable(kTestEmail,
                                                 signin::ConsentLevel::kSignin);
  const CoreAccountInfo other_account =
      identity_test_env_.MakeAccountAvailable("other@gmail.com")
          .GetCoreAccountInfo();
  scoped_refptr<StandaloneTrustedVaultFrontend> frontend = CreateFrontend();
  frontend->InitializeBackendForTesting(LocalDomainsStorage::CreateForTesting(
      std::make_unique<FakeLocalDomainsStorageFileAccess>()));

  base::test::TestFuture<TrustedVaultGpmPinClient::GetCachedPinStateResult>
      future;
  frontend->GetCachedGpmPinState(other_account, future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(
      future.Take(),
      base::unexpected(
          TrustedVaultGpmPinClient::CachedPinStateError::kNotPrimaryAccount));
}

}  // namespace
}  // namespace trusted_vault
