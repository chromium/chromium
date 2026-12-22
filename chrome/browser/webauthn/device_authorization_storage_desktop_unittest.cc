// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/device_authorization_storage_desktop.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/bind.h"
#include "components/os_crypt/async/browser/key_provider.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/browser/test_key_provider.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/webauthn/core/browser/device_authorization/device_authorization_types.h"
#include "components/webauthn/core/browser/device_authorization/proto/device_authorization_key.pb.h"
#include "components/webauthn/core/browser/device_authorization/proto/device_authorization_local_storage.pb.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace webauthn {
namespace {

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

scoped_refptr<os_crypt_async::Encryptor> CreateEncryptorWithKeyProviders(
    const std::vector<std::string>& provider_names) {
  std::vector<std::pair<os_crypt_async::OSCryptAsync::Precedence,
                        std::unique_ptr<os_crypt_async::KeyProvider>>>
      providers;
  providers.reserve(provider_names.size());
  for (size_t i = 0; i < provider_names.size(); ++i) {
    const bool use_for_encryption = (i + 1 == provider_names.size());
    providers.emplace_back(i + 1,
                           std::make_unique<os_crypt_async::TestKeyProvider>(
                               provider_names[i], use_for_encryption));
  }

  os_crypt_async::OSCryptAsync os_crypt_async(std::move(providers));
  scoped_refptr<os_crypt_async::Encryptor> encryptor;
  os_crypt_async.GetInstance(base::BindLambdaForTesting(
      [&encryptor](scoped_refptr<os_crypt_async::Encryptor> instance) {
        encryptor = std::move(instance);
      }));
  CHECK(encryptor);
  return encryptor;
}

class DeviceAuthorizationStorageDesktopTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    encryptor_ = os_crypt_async::GetTestEncryptorForTesting();
  }

  base::FilePath storage_file_path() const {
    return temp_dir_.GetPath().Append(kDeviceAuthorizationKeysFileName);
  }

  base::ScopedTempDir temp_dir_;
  scoped_refptr<os_crypt_async::Encryptor> encryptor_;
};

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldStoreAndReadEncryptedKeysAcrossRestarts) {
  const GaiaId gaia_1(kGaiaId1);
  {
    DeviceAuthorizationStorageDesktop storage(storage_file_path(), encryptor_);
    EXPECT_FALSE(storage.GetCachedKeys(gaia_1).has_value());
    EXPECT_TRUE(
        storage.StoreKeys(gaia_1, CreateCachedKeys(2, 7, kKeyMaterial1)));
  }

  ASSERT_TRUE(base::PathExists(storage_file_path()));
  std::string raw_file_bytes;
  ASSERT_TRUE(base::ReadFileToString(storage_file_path(), &raw_file_bytes));
  EXPECT_EQ(raw_file_bytes.find(kGaiaId1), std::string::npos);
  EXPECT_EQ(raw_file_bytes.find(kKeyMaterial1), std::string::npos);

  {
    DeviceAuthorizationStorageDesktop reloaded_storage(storage_file_path(),
                                                       encryptor_);
    const std::optional<CachedDeviceAuthorizationKeys> cached =
        reloaded_storage.GetCachedKeys(gaia_1);
    ASSERT_TRUE(cached.has_value());
    EXPECT_EQ(cached->cache_version(), 2);
    ASSERT_THAT(cached->keys().keys(), SizeIs(1));
    EXPECT_EQ(cached->keys().keys(0).version(), 7);
    EXPECT_EQ(cached->keys().keys(0).key(), kKeyMaterial1);
  }
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldSkipDiskWriteWhenStoringIdenticalKeysAndWriteUpdatedKeys) {
  const GaiaId gaia_1(kGaiaId1);
  DeviceAuthorizationStorageDesktop storage(storage_file_path(), encryptor_);

  ASSERT_TRUE(storage.StoreKeys(gaia_1, CreateCachedKeys(1, 5, kKeyMaterial1)));
  std::string bytes_after_first_store;
  ASSERT_TRUE(
      base::ReadFileToString(storage_file_path(), &bytes_after_first_store));

  // Storing identical keys should skip rewriting the file (which would produce
  // different AES-GCM ciphertext due to a fresh random nonce).
  EXPECT_TRUE(storage.StoreKeys(gaia_1, CreateCachedKeys(1, 5, kKeyMaterial1)));
  std::string bytes_after_identical_store;
  ASSERT_TRUE(base::ReadFileToString(storage_file_path(),
                                     &bytes_after_identical_store));
  EXPECT_EQ(bytes_after_identical_store, bytes_after_first_store);

  // Storing updated keys should rewrite the file and update the cached value.
  EXPECT_TRUE(storage.StoreKeys(gaia_1, CreateCachedKeys(1, 6, kKeyMaterial2)));
  std::string bytes_after_updated_store;
  ASSERT_TRUE(
      base::ReadFileToString(storage_file_path(), &bytes_after_updated_store));
  EXPECT_NE(bytes_after_updated_store, bytes_after_first_store);

  const std::optional<CachedDeviceAuthorizationKeys> cached =
      storage.GetCachedKeys(gaia_1);
  ASSERT_TRUE(cached.has_value());
  ASSERT_THAT(cached->keys().keys(), SizeIs(1));
  EXPECT_EQ(cached->keys().keys(0).version(), 6);
  EXPECT_EQ(cached->keys().keys(0).key(), kKeyMaterial2);
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldRetainKeysOnlyForActiveAccounts) {
  const GaiaId gaia_1(kGaiaId1);
  const GaiaId gaia_2(kGaiaId2);
  {
    DeviceAuthorizationStorageDesktop storage(storage_file_path(), encryptor_);
    ASSERT_TRUE(
        storage.StoreKeys(gaia_1, CreateCachedKeys(1, 1, kKeyMaterial1)));
    ASSERT_TRUE(
        storage.StoreKeys(gaia_2, CreateCachedKeys(1, 2, kKeyMaterial2)));

    std::string bytes_before;
    ASSERT_TRUE(base::ReadFileToString(storage_file_path(), &bytes_before));

    // Retaining both active accounts should not trigger a disk write.
    storage.RetainKeysForAccounts({gaia_1, gaia_2});
    std::string bytes_after_noop;
    ASSERT_TRUE(base::ReadFileToString(storage_file_path(), &bytes_after_noop));
    EXPECT_EQ(bytes_after_noop, bytes_before);

    // Retaining only `gaia_1` should remove `gaia_2` from memory and disk.
    storage.RetainKeysForAccounts({gaia_1});
    EXPECT_TRUE(storage.GetCachedKeys(gaia_1).has_value());
    EXPECT_FALSE(storage.GetCachedKeys(gaia_2).has_value());
  }

  DeviceAuthorizationStorageDesktop reloaded_storage(storage_file_path(),
                                                     encryptor_);
  EXPECT_TRUE(reloaded_storage.GetCachedKeys(gaia_1).has_value());
  EXPECT_FALSE(reloaded_storage.GetCachedKeys(gaia_2).has_value());
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldDeleteFileWhenAllAccountsAreRemoved) {
  const GaiaId gaia_1(kGaiaId1);
  {
    DeviceAuthorizationStorageDesktop storage(storage_file_path(), encryptor_);
    ASSERT_TRUE(
        storage.StoreKeys(gaia_1, CreateCachedKeys(1, 1, kKeyMaterial1)));
    ASSERT_TRUE(base::PathExists(storage_file_path()));

    storage.RetainKeysForAccounts({});
    EXPECT_FALSE(storage.GetCachedKeys(gaia_1).has_value());
    EXPECT_FALSE(base::PathExists(storage_file_path()));
  }

  DeviceAuthorizationStorageDesktop reloaded_storage(storage_file_path(),
                                                     encryptor_);
  EXPECT_FALSE(reloaded_storage.GetCachedKeys(gaia_1).has_value());
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldReencryptFileWhenDecryptFlagsIndicateReencryptionNeeded) {
  const GaiaId gaia_1(kGaiaId1);

  scoped_refptr<os_crypt_async::Encryptor> encryptor_v1 =
      CreateEncryptorWithKeyProviders({"v1"});

  {
    DeviceAuthorizationStorageDesktop storage_v1(storage_file_path(),
                                                 encryptor_v1);
    ASSERT_TRUE(
        storage_v1.StoreKeys(gaia_1, CreateCachedKeys(1, 1, kKeyMaterial1)));
  }

  std::string bytes_before;
  ASSERT_TRUE(base::ReadFileToString(storage_file_path(), &bytes_before));
  EXPECT_TRUE(bytes_before.starts_with("v1"));

  scoped_refptr<os_crypt_async::Encryptor> encryptor_v2 =
      CreateEncryptorWithKeyProviders({"v1", "v2"});

  DeviceAuthorizationStorageDesktop storage_v2(storage_file_path(),
                                               encryptor_v2);
  const std::optional<CachedDeviceAuthorizationKeys> cached =
      storage_v2.GetCachedKeys(gaia_1);
  ASSERT_TRUE(cached.has_value());
  ASSERT_THAT(cached->keys().keys(), SizeIs(1));
  EXPECT_EQ(cached->keys().keys(0).key(), kKeyMaterial1);

  std::string bytes_after;
  ASSERT_TRUE(base::ReadFileToString(storage_file_path(), &bytes_after));
  EXPECT_TRUE(bytes_after.starts_with("v2"));
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldHandleFileReadErrorWhenPathIsDirectory) {
  ASSERT_TRUE(base::CreateDirectory(storage_file_path()));

  DeviceAuthorizationStorageDesktop storage(storage_file_path(), encryptor_);
  EXPECT_FALSE(storage.GetCachedKeys(GaiaId(kGaiaId1)).has_value());
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldHandleDecryptionFailedWhenFileIsNotValidCiphertext) {
  ASSERT_TRUE(base::WriteFile(storage_file_path(), "not_valid_ciphertext"));

  DeviceAuthorizationStorageDesktop storage(storage_file_path(), encryptor_);
  EXPECT_FALSE(storage.GetCachedKeys(GaiaId(kGaiaId1)).has_value());
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldHandleProtoParseErrorWhenDecryptedContentIsNotValidProto) {
  std::string encrypted_invalid_proto;
  ASSERT_TRUE(encryptor_->EncryptString("invalid_proto_bytes",
                                        &encrypted_invalid_proto));
  ASSERT_TRUE(base::WriteFile(storage_file_path(), encrypted_invalid_proto));

  DeviceAuthorizationStorageDesktop storage(storage_file_path(), encryptor_);
  EXPECT_FALSE(storage.GetCachedKeys(GaiaId(kGaiaId1)).has_value());
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldNotCacheKeysInMemoryWhenEncryptorHasNoKeys) {
  DeviceAuthorizationStorageDesktop storage(
      storage_file_path(),
      os_crypt_async::GetTestEncryptorWithoutKeysForTesting());
  const GaiaId gaia_1(kGaiaId1);

  EXPECT_FALSE(
      storage.StoreKeys(gaia_1, CreateCachedKeys(1, 1, kKeyMaterial1)));
  EXPECT_FALSE(storage.GetCachedKeys(gaia_1).has_value());
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldNotCacheKeysInMemoryWhenFileWriteFails) {
  const GaiaId gaia_1(kGaiaId1);
  DeviceAuthorizationStorageDesktop storage(storage_file_path(), encryptor_);

  // Make `storage_file_path()` a non-empty directory so atomic file replacement
  // fails.
  ASSERT_TRUE(base::CreateDirectory(storage_file_path().AppendASCII("subdir")));

  EXPECT_FALSE(
      storage.StoreKeys(gaia_1, CreateCachedKeys(1, 1, kKeyMaterial1)));
  EXPECT_FALSE(storage.GetCachedKeys(gaia_1).has_value());

  // Seed `gaia_1`, then fail an overwrite and verify the cached key stays
  // intact.
  ASSERT_TRUE(base::DeletePathRecursively(storage_file_path()));
  ASSERT_TRUE(storage.StoreKeys(gaia_1, CreateCachedKeys(1, 1, kKeyMaterial1)));
  ASSERT_TRUE(base::DeleteFile(storage_file_path()));
  ASSERT_TRUE(base::CreateDirectory(storage_file_path().AppendASCII("subdir")));

  EXPECT_FALSE(
      storage.StoreKeys(gaia_1, CreateCachedKeys(2, 2, kKeyMaterial2)));
  const std::optional<CachedDeviceAuthorizationKeys> cached =
      storage.GetCachedKeys(gaia_1);
  ASSERT_TRUE(cached.has_value());
  EXPECT_EQ(cached->cache_version(), 1);
  ASSERT_THAT(cached->keys().keys(), SizeIs(1));
  EXPECT_EQ(cached->keys().keys(0).version(), 1);
  EXPECT_EQ(cached->keys().keys(0).key(), kKeyMaterial1);
}

TEST_F(DeviceAuthorizationStorageDesktopTest,
       ShouldRejectEmptyGaiaIdInStoreKeys) {
  DeviceAuthorizationStorageDesktop storage(storage_file_path(), encryptor_);
  EXPECT_FALSE(
      storage.StoreKeys(GaiaId(), CreateCachedKeys(1, 1, kKeyMaterial1)));
  EXPECT_FALSE(base::PathExists(storage_file_path()));
  EXPECT_FALSE(storage.GetCachedKeys(GaiaId()).has_value());
}

}  // namespace
}  // namespace webauthn
