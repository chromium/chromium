// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/device_authorization_client_desktop.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/trusted_vault/test/fake_trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/webauthn/core/browser/device_authorization/device_authorization_types.h"
#include "components/webauthn/core/browser/device_authorization/proto/device_authorization_key.pb.h"
#include "components/webauthn/core/browser/device_authorization/proto/device_authorization_local_storage.pb.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace webauthn {
namespace {

using ::base::test::TestFuture;
using ::testing::SizeIs;

constexpr char kGaiaId1[] = "gaia_id_1";
constexpr char kGaiaId2[] = "gaia_id_2";
constexpr char kKeyMaterial1[] = "0123456789abcdef0123456789abcdef";
constexpr char kKeyMaterial2[] = "fedcba9876543210fedcba9876543210";

CachedDeviceAuthorizationKeys CreateCachedKeys(int32_t cache_version,
                                               int32_t key_version,
                                               std::string_view key_material) {
  CachedDeviceAuthorizationKeys cached_keys;
  cached_keys.set_cache_version(cache_version);
  DeviceAuthorizationKey* key = cached_keys.mutable_keys()->add_keys();
  key->set_version(key_version);
  key->set_key(std::string(key_material));
  return cached_keys;
}

class DeviceAuthorizationClientDesktopTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    os_crypt_async_ = os_crypt_async::GetTestOSCryptAsyncForTesting();
  }

  base::FilePath profile_path() const { return temp_dir_.GetPath(); }

  // `temp_dir_` must outlive `task_environment_` so background storage tasks
  // finish before the temporary profile directory is deleted.
  base::ScopedTempDir temp_dir_;
  base::test::TaskEnvironment task_environment_;
  signin::IdentityTestEnvironment identity_test_env_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
};

TEST_F(DeviceAuthorizationClientDesktopTest,
       ShouldQueueOperationsInFifoOrderUntilEncryptorArrives) {
  // `GetTestOSCryptAsyncForTesting()` delivers the encryptor asynchronously,
  // so operations enqueued below remain pending until the task loop runs.
  DeviceAuthorizationClientDesktop client(
      profile_path(), os_crypt_async_.get(),
      identity_test_env_.identity_manager(),
      /*passkeys_trusted_vault_client=*/nullptr);

  const GaiaId gaia_1(kGaiaId1);
  const GaiaId gaia_2(kGaiaId2);

  TestFuture<std::optional<CachedDeviceAuthorizationKeys>> initial_get_future;
  client.GetCachedKeys(gaia_1, initial_get_future.GetCallback());

  TestFuture<bool> store_future_1;
  client.StoreKeys(gaia_1, CreateCachedKeys(1, 10, kKeyMaterial1),
                   store_future_1.GetCallback());

  TestFuture<bool> store_future_2;
  client.StoreKeys(gaia_2, CreateCachedKeys(1, 20, kKeyMaterial2),
                   store_future_2.GetCallback());

  client.RetainKeysForAccounts({gaia_1});

  TestFuture<std::optional<CachedDeviceAuthorizationKeys>> get_future_1;
  client.GetCachedKeys(gaia_1, get_future_1.GetCallback());

  TestFuture<std::optional<CachedDeviceAuthorizationKeys>> get_future_2;
  client.GetCachedKeys(gaia_2, get_future_2.GetCallback());

  EXPECT_FALSE(initial_get_future.IsReady());
  EXPECT_FALSE(store_future_1.IsReady());
  EXPECT_FALSE(store_future_2.IsReady());
  EXPECT_FALSE(get_future_1.IsReady());
  EXPECT_FALSE(get_future_2.IsReady());

  EXPECT_FALSE(initial_get_future.Get().has_value());
  EXPECT_TRUE(store_future_1.Get());
  EXPECT_TRUE(store_future_2.Get());
  ASSERT_TRUE(get_future_1.Get().has_value());
  ASSERT_THAT(get_future_1.Get()->keys().keys(), SizeIs(1));
  EXPECT_EQ(get_future_1.Get()->keys().keys(0).key(), kKeyMaterial1);
  EXPECT_FALSE(get_future_2.Get().has_value());
}

TEST_F(DeviceAuthorizationClientDesktopTest,
       ShouldForwardStoreGetAndRetainKeysAsynchronously) {
  const GaiaId gaia_1(kGaiaId1);
  const GaiaId gaia_2(kGaiaId2);
  DeviceAuthorizationClientDesktop client(
      profile_path(), os_crypt_async_.get(),
      identity_test_env_.identity_manager(),
      /*passkeys_trusted_vault_client=*/nullptr);

  TestFuture<bool> store_future_1;
  client.StoreKeys(gaia_1, CreateCachedKeys(2, 7, kKeyMaterial1),
                   store_future_1.GetCallback());
  ASSERT_TRUE(store_future_1.Get());

  TestFuture<bool> store_future_2;
  client.StoreKeys(gaia_2, CreateCachedKeys(2, 8, kKeyMaterial2),
                   store_future_2.GetCallback());
  ASSERT_TRUE(store_future_2.Get());

  TestFuture<std::optional<CachedDeviceAuthorizationKeys>> get_future_1;
  client.GetCachedKeys(gaia_1, get_future_1.GetCallback());
  ASSERT_TRUE(get_future_1.Get().has_value());
  EXPECT_EQ(get_future_1.Get()->cache_version(), 2);
  ASSERT_THAT(get_future_1.Get()->keys().keys(), SizeIs(1));
  EXPECT_EQ(get_future_1.Get()->keys().keys(0).version(), 7);
  EXPECT_EQ(get_future_1.Get()->keys().keys(0).key(), kKeyMaterial1);

  client.RetainKeysForAccounts({gaia_1});

  TestFuture<std::optional<CachedDeviceAuthorizationKeys>> retained_get_1;
  client.GetCachedKeys(gaia_1, retained_get_1.GetCallback());
  TestFuture<std::optional<CachedDeviceAuthorizationKeys>> pruned_get_2;
  client.GetCachedKeys(gaia_2, pruned_get_2.GetCallback());

  EXPECT_TRUE(retained_get_1.Get().has_value());
  EXPECT_FALSE(pruned_get_2.Get().has_value());
}

TEST_F(DeviceAuthorizationClientDesktopTest,
       ShouldPassRequestThroughUnchangedWhenTrustedVaultClientIsNull) {
  const AccountInfo account_info =
      identity_test_env_.MakePrimaryAccountAvailable(
          "user@gmail.com", signin::ConsentLevel::kSignin);
  DeviceAuthorizationClientDesktop client(
      profile_path(), os_crypt_async_.get(),
      identity_test_env_.identity_manager(),
      /*passkeys_trusted_vault_client=*/nullptr);
  sync_pb::GetDeviceAuthorizationKeyRequest request;
  request.set_reauth_proof_token("test_rapt_token");

  TestFuture<sync_pb::GetDeviceAuthorizationKeyRequest> future;
  client.PopulatePlatformData(account_info.GetGaiaId(), std::move(request),
                              future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Get().reauth_proof_token(), "test_rapt_token");
  EXPECT_TRUE(future.Get().trusted_vault_key_availability().empty());
}

TEST_F(DeviceAuthorizationClientDesktopTest,
       ShouldPassRequestThroughUnchangedWhenAccountNotFound) {
  trusted_vault::FakeTrustedVaultClient trusted_vault_client(
      /*auto_complete_requests=*/true);

  DeviceAuthorizationClientDesktop client(profile_path(), os_crypt_async_.get(),
                                          identity_test_env_.identity_manager(),
                                          &trusted_vault_client);

  sync_pb::GetDeviceAuthorizationKeyRequest request;
  request.set_reauth_proof_token("test_rapt_token");

  TestFuture<sync_pb::GetDeviceAuthorizationKeyRequest> future;
  client.PopulatePlatformData(GaiaId(kGaiaId1), std::move(request),
                              future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Get().reauth_proof_token(), "test_rapt_token");
  EXPECT_TRUE(future.Get().trusted_vault_key_availability().empty());
  EXPECT_EQ(trusted_vault_client.fetch_count(), 0);
}

TEST_F(DeviceAuthorizationClientDesktopTest,
       ShouldPopulateTrustedVaultKeyAvailability) {
  const AccountInfo account_info =
      identity_test_env_.MakePrimaryAccountAvailable(
          "user@gmail.com", signin::ConsentLevel::kSignin);
  trusted_vault::FakeTrustedVaultClient trusted_vault_client(
      /*auto_complete_requests=*/true);

  DeviceAuthorizationClientDesktop client(profile_path(), os_crypt_async_.get(),
                                          identity_test_env_.identity_manager(),
                                          &trusted_vault_client);

  // Before storing keys, `key_available` should be reported as false.
  {
    TestFuture<sync_pb::GetDeviceAuthorizationKeyRequest> future;
    client.PopulatePlatformData(account_info.GetGaiaId(),
                                sync_pb::GetDeviceAuthorizationKeyRequest{},
                                future.GetCallback());
    const sync_pb::GetDeviceAuthorizationKeyRequest& populated = future.Get();
    ASSERT_THAT(populated.trusted_vault_key_availability(), SizeIs(1));
    EXPECT_EQ(populated.trusted_vault_key_availability(0).security_domain(),
              trusted_vault::kPasskeysSecurityDomainName);
    EXPECT_TRUE(
        populated.trusted_vault_key_availability(0).has_key_available());
    EXPECT_FALSE(populated.trusted_vault_key_availability(0).key_available());
    EXPECT_EQ(trusted_vault_client.fetch_count(), 1);
  }

  // Once passkeys security domain keys are stored, `key_available` should be
  // reported as true while preserving existing request fields.
  trusted_vault_client.StoreKeys(account_info.GetGaiaId(), {{1, 2, 3}},
                                 /*last_key_version=*/1,
                                 /*trigger=*/std::nullopt);
  {
    sync_pb::GetDeviceAuthorizationKeyRequest request;
    request.set_reauth_proof_token("test_rapt_token");
    TestFuture<sync_pb::GetDeviceAuthorizationKeyRequest> future;
    client.PopulatePlatformData(account_info.GetGaiaId(), std::move(request),
                                future.GetCallback());
    const sync_pb::GetDeviceAuthorizationKeyRequest& populated = future.Get();
    EXPECT_EQ(populated.reauth_proof_token(), "test_rapt_token");
    ASSERT_THAT(populated.trusted_vault_key_availability(), SizeIs(1));
    EXPECT_EQ(populated.trusted_vault_key_availability(0).security_domain(),
              trusted_vault::kPasskeysSecurityDomainName);
    EXPECT_TRUE(populated.trusted_vault_key_availability(0).key_available());
    EXPECT_EQ(trusted_vault_client.fetch_count(), 2);
  }
}

}  // namespace
}  // namespace webauthn
