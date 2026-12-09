// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/local_domains_storage.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/metrics/histogram_tester.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/trusted_vault/local_recovery_factor.h"
#include "components/trusted_vault/proto/local_domains_data.pb.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "crypto/hash.h"
#include "crypto/obsolete/md5.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {

namespace {

using testing::ElementsAre;

bool WriteLegacyTrustedVaultFile(
    const trusted_vault_pb::LocalTrustedVault& proto,
    const base::FilePath& path) {
  trusted_vault_pb::LocalTrustedVaultFileContent file_proto;
  file_proto.set_serialized_local_trusted_vault(proto.SerializeAsString());
  file_proto.set_md5_digest_hex_string(
      MD5StringForTrustedVault(file_proto.serialized_local_trusted_vault()));
  file_proto.set_sha256_digest_hex_string(
      base::Base64Encode(crypto::hash::Sha256(
          base::as_byte_span(file_proto.serialized_local_trusted_vault()))));
  return base::WriteFile(path, file_proto.SerializeAsString());
}

class LocalDomainsStorageTest : public testing::Test {
 public:
  LocalDomainsStorageTest() {
    EXPECT_TRUE(temp_dir_.CreateUniqueTempDir());
    auto file_access = std::make_unique<FakeLocalDomainsStorageFileAccess>();
    file_access_ = file_access.get();
    storage_ = LocalDomainsStorage::CreateForTesting(std::move(file_access));
    storage_->ReadDataFromDisk();
  }

  LocalDomainsStorage* storage() { return storage_.get(); }
  FakeLocalDomainsStorageFileAccess* file_access() { return file_access_; }
  GaiaId test_gaia() { return GaiaId("test_gaia_id"); }

 private:
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<LocalDomainsStorage> storage_;
  raw_ptr<FakeLocalDomainsStorageFileAccess> file_access_;
};

TEST_F(LocalDomainsStorageTest, ShouldStoreAndRetrieveKeysPerDomain) {
  const std::vector<std::vector<uint8_t>> kSyncKeys = {{1, 2, 3}};
  const std::vector<std::vector<uint8_t>> kPasskeyKeys = {{4, 5, 6}, {7, 8}};

  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync, kSyncKeys,
                          /*last_key_version=*/1);
  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kPasskeys,
                          kPasskeyKeys, /*last_key_version=*/2);

  EXPECT_EQ(storage()->GetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync),
            kSyncKeys);
  EXPECT_EQ(
      storage()->GetLastKeyVersion(test_gaia(), SecurityDomainId::kChromeSync),
      1);

  EXPECT_EQ(storage()->GetVaultKeys(test_gaia(), SecurityDomainId::kPasskeys),
            kPasskeyKeys);
  EXPECT_EQ(
      storage()->GetLastKeyVersion(test_gaia(), SecurityDomainId::kPasskeys),
      2);
}

TEST_F(LocalDomainsStorageTest, ShouldIdentifyNonConstantVaultKeys) {
  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync,
                          {GetConstantTrustedVaultKey()},
                          /*last_key_version=*/1);
  EXPECT_FALSE(
      storage()->HasNonConstantKey(test_gaia(), SecurityDomainId::kChromeSync));

  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync,
                          {GetConstantTrustedVaultKey(), {1, 2, 3}},
                          /*last_key_version=*/2);
  EXPECT_TRUE(
      storage()->HasNonConstantKey(test_gaia(), SecurityDomainId::kChromeSync));
}

TEST_F(LocalDomainsStorageTest, ShouldSharePhysicalDevicePrivateKey) {
  PhysicalDeviceRecoveryFactorData factor_data;
  factor_data.set_private_key_material("shared_private_key");

  storage()->MutatePhysicalDeviceRecoveryFactorData(
      test_gaia(),
      [&](PhysicalDeviceRecoveryFactorData& data) { data = factor_data; });

  const PhysicalDeviceRecoveryFactorData retrieved =
      storage()->GetPhysicalDeviceRecoveryFactorData(test_gaia());
  EXPECT_EQ(retrieved.private_key_material(), "shared_private_key");

  storage()->ReadDataFromDisk();
  EXPECT_EQ(storage()
                ->GetPhysicalDeviceRecoveryFactorData(test_gaia())
                .private_key_material(),
            "shared_private_key");
}

TEST_F(LocalDomainsStorageTest, ShouldUpdateAndClearPhysicalDevicePrivateKey) {
  storage()->MutatePhysicalDeviceRecoveryFactorData(
      test_gaia(), [](PhysicalDeviceRecoveryFactorData& data) {
        data.set_private_key_material("initial_private_key");
      });
  storage()->MutatePhysicalDeviceRecoveryFactorData(
      test_gaia(), [](PhysicalDeviceRecoveryFactorData& data) {
        data.set_private_key_material("updated_private_key");
      });
  EXPECT_EQ(storage()
                ->GetPhysicalDeviceRecoveryFactorData(test_gaia())
                .private_key_material(),
            "updated_private_key");

  storage()->MutatePhysicalDeviceRecoveryFactorData(
      test_gaia(), [](PhysicalDeviceRecoveryFactorData& data) {
        data.clear_private_key_material();
      });
  EXPECT_FALSE(storage()
                   ->GetPhysicalDeviceRecoveryFactorData(test_gaia())
                   .has_private_key_material());

  storage()->ReadDataFromDisk();
  EXPECT_FALSE(storage()
                   ->GetPhysicalDeviceRecoveryFactorData(test_gaia())
                   .has_private_key_material());
}

TEST_F(LocalDomainsStorageTest,
       ShouldClearPhysicalDevicePrivateKeyOnUserRemoval) {
  PhysicalDeviceRecoveryFactorData factor_data;
  factor_data.set_private_key_material("secret_private_key");

  storage()->MutatePhysicalDeviceRecoveryFactorData(
      test_gaia(),
      [&](PhysicalDeviceRecoveryFactorData& data) { data = factor_data; });

  storage()->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{}, /*primary_account_gaia_id=*/std::nullopt);

  EXPECT_FALSE(storage()
                   ->GetPhysicalDeviceRecoveryFactorData(test_gaia())
                   .has_private_key_material());

  // Re-creating the user without setting a device key must not resurrect the
  // cleared private key.
  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync,
                          {{1, 2, 3}}, /*last_key_version=*/1);
  EXPECT_FALSE(storage()
                   ->GetPhysicalDeviceRecoveryFactorData(test_gaia())
                   .has_private_key_material());
}

TEST_F(LocalDomainsStorageTest,
       ShouldSupportEmptyPhysicalDevicePrivateKeyMaterial) {
  PhysicalDeviceRecoveryFactorData factor_data;
  factor_data.set_private_key_material("");

  storage()->MutatePhysicalDeviceRecoveryFactorData(
      test_gaia(),
      [&](PhysicalDeviceRecoveryFactorData& data) { data = factor_data; });

  const PhysicalDeviceRecoveryFactorData retrieved =
      storage()->GetPhysicalDeviceRecoveryFactorData(test_gaia());
  EXPECT_TRUE(retrieved.has_private_key_material());
  EXPECT_EQ(retrieved.private_key_material(), "");

  storage()->ReadDataFromDisk();
  const PhysicalDeviceRecoveryFactorData reloaded =
      storage()->GetPhysicalDeviceRecoveryFactorData(test_gaia());
  EXPECT_TRUE(reloaded.has_private_key_material());
  EXPECT_EQ(reloaded.private_key_material(), "");
}

TEST_F(LocalDomainsStorageTest,
       ShouldTrackRecoveryFactorRegistrationPerDomain) {
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kPasskeys,
      LocalRecoveryFactorType::kPhysicalDevice));

  storage()->SetRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice, true);

  EXPECT_TRUE(storage()->IsRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kPasskeys,
      LocalRecoveryFactorType::kPhysicalDevice));

  storage()->SetRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kPasskeys,
      LocalRecoveryFactorType::kPhysicalDevice, true);
  EXPECT_TRUE(storage()->IsRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kPasskeys,
      LocalRecoveryFactorType::kPhysicalDevice));
}

TEST_F(LocalDomainsStorageTest, ShouldSupportDomainThrottling) {
  const int64_t kSyncMillis = 2000000;
  const int64_t kPasskeysMillis = 3000000;

  storage()->SetLastFailedRequestMillis(
      test_gaia(), SecurityDomainId::kChromeSync, kSyncMillis);
  storage()->SetLastFailedRequestMillis(
      test_gaia(), SecurityDomainId::kPasskeys, kPasskeysMillis);

  EXPECT_EQ(storage()->GetLastFailedRequestMillis(
                test_gaia(), SecurityDomainId::kChromeSync),
            kSyncMillis);
  EXPECT_EQ(storage()->GetLastFailedRequestMillis(test_gaia(),
                                                  SecurityDomainId::kPasskeys),
            kPasskeysMillis);
}

TEST_F(LocalDomainsStorageTest,
       ShouldClearDomainDataForUserPreservingOtherDomainsAndSharedState) {
  const GaiaId kOtherGaia("other_user");
  const std::vector<std::vector<uint8_t>> kSyncKeys = {{1, 2, 3}};
  const std::vector<std::vector<uint8_t>> kPasskeysKeys = {{4, 5, 6}};
  const std::vector<std::vector<uint8_t>> kOtherSyncKeys = {{7, 8, 9}};
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState degraded_state;
  degraded_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);

  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync, kSyncKeys,
                          /*last_key_version=*/3);
  storage()->SetKeysMarkedAsStaleByConsumer(
      test_gaia(), SecurityDomainId::kChromeSync, true);
  storage()->SetRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice, true);
  storage()->SetLastRegistrationReturnedLocalDataObsolete(
      test_gaia(), SecurityDomainId::kChromeSync, true);
  storage()->SetLastFailedRequestMillis(test_gaia(),
                                        SecurityDomainId::kChromeSync, 1000);
  storage()->SetDegradedRecoverabilityState(
      test_gaia(), SecurityDomainId::kChromeSync, degraded_state);

  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kPasskeys,
                          kPasskeysKeys, /*last_key_version=*/7);
  storage()->SetRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kPasskeys,
      LocalRecoveryFactorType::kPhysicalDevice, true);
  storage()->MutatePhysicalDeviceRecoveryFactorData(
      test_gaia(), [](PhysicalDeviceRecoveryFactorData& data) {
        data.set_private_key_material("shared_private_key");
      });

  storage()->SetVaultKeys(kOtherGaia, SecurityDomainId::kChromeSync,
                          kOtherSyncKeys, /*last_key_version=*/4);
  storage()->SetRecoveryFactorRegistered(
      kOtherGaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice, true);

  storage()->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{kOtherGaia}, /*primary_account_gaia_id=*/test_gaia());

  trusted_vault_pb::LocalDomainsData stored_data =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_EQ(stored_data.user_size(), 2);
  trusted_vault_pb::UserDomainData* test_user_data = nullptr;
  for (trusted_vault_pb::UserDomainData& user : *stored_data.mutable_user()) {
    if (user.gaia_id() == test_gaia().ToString()) {
      test_user_data = &user;
      break;
    }
  }
  ASSERT_NE(test_user_data, nullptr);
  trusted_vault_pb::GpmPinData* seeded_gpm_pin =
      test_user_data->mutable_gpm_pin_data();
  seeded_gpm_pin->set_scrypt_hash("pin_scrypt_hash");
  seeded_gpm_pin->set_hash_salt("pin_salt");
  seeded_gpm_pin->set_hash_difficulty(16384);
  seeded_gpm_pin->set_pin_form(trusted_vault_pb::GpmPinData::SIX_DIGITS);
  seeded_gpm_pin->set_failed_attempts(2);
  file_access()->SetStoredLocalDomainsData(stored_data);
  storage()->ReadDataFromDisk();

  storage()->ClearDomainDataForUser(test_gaia(), SecurityDomainId::kChromeSync);

  // All `kChromeSync` state is cleared for `test_gaia()`.
  EXPECT_TRUE(storage()
                  ->GetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync)
                  .empty());
  EXPECT_EQ(
      storage()->GetLastKeyVersion(test_gaia(), SecurityDomainId::kChromeSync),
      0);
  EXPECT_FALSE(
      storage()->HasNonConstantKey(test_gaia(), SecurityDomainId::kChromeSync));
  EXPECT_FALSE(storage()->GetKeysMarkedAsStaleByConsumer(
      test_gaia(), SecurityDomainId::kChromeSync));
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
  EXPECT_FALSE(storage()->GetLastRegistrationReturnedLocalDataObsolete(
      test_gaia(), SecurityDomainId::kChromeSync));
  EXPECT_EQ(storage()->GetLastFailedRequestMillis(
                test_gaia(), SecurityDomainId::kChromeSync),
            0);
  EXPECT_EQ(storage()
                ->GetDegradedRecoverabilityState(test_gaia(),
                                                 SecurityDomainId::kChromeSync)
                .degraded_recoverability_value(),
            trusted_vault_pb::DegradedRecoverabilityValue::kUnknown);

  // `kPasskeys` state, shared physical device key material, GPM PIN data, and
  // other users' data are preserved.
  EXPECT_EQ(storage()->GetVaultKeys(test_gaia(), SecurityDomainId::kPasskeys),
            kPasskeysKeys);
  EXPECT_EQ(
      storage()->GetLastKeyVersion(test_gaia(), SecurityDomainId::kPasskeys),
      7);
  EXPECT_TRUE(storage()->IsRecoveryFactorRegistered(
      test_gaia(), SecurityDomainId::kPasskeys,
      LocalRecoveryFactorType::kPhysicalDevice));
  EXPECT_EQ(storage()
                ->GetPhysicalDeviceRecoveryFactorData(test_gaia())
                .private_key_material(),
            "shared_private_key");

  EXPECT_EQ(storage()->GetVaultKeys(kOtherGaia, SecurityDomainId::kChromeSync),
            kOtherSyncKeys);
  EXPECT_EQ(
      storage()->GetLastKeyVersion(kOtherGaia, SecurityDomainId::kChromeSync),
      4);
  EXPECT_TRUE(storage()->IsRecoveryFactorRegistered(
      kOtherGaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));

  const trusted_vault_pb::LocalDomainsData post_clear_data =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_EQ(post_clear_data.user_size(), 2);
  const trusted_vault_pb::UserDomainData* post_clear_test_user = nullptr;
  for (const trusted_vault_pb::UserDomainData& user : post_clear_data.user()) {
    if (user.gaia_id() == test_gaia().ToString()) {
      post_clear_test_user = &user;
      break;
    }
  }
  ASSERT_NE(post_clear_test_user, nullptr);
  const trusted_vault_pb::GpmPinData& persisted_gpm_pin =
      post_clear_test_user->gpm_pin_data();
  EXPECT_EQ(persisted_gpm_pin.scrypt_hash(), "pin_scrypt_hash");
  EXPECT_EQ(persisted_gpm_pin.hash_salt(), "pin_salt");
  EXPECT_EQ(persisted_gpm_pin.hash_difficulty(), 16384);
  EXPECT_EQ(persisted_gpm_pin.pin_form(),
            trusted_vault_pb::GpmPinData::SIX_DIGITS);
  EXPECT_EQ(persisted_gpm_pin.failed_attempts(), 2);

  // Deferred primary-account deletion flag on the user entry is also preserved,
  // while the other user remains untouched.
  storage()->ClearDataForUsersMarkedForDeletion(
      /*primary_account_gaia_id=*/std::nullopt);
  EXPECT_TRUE(storage()
                  ->GetVaultKeys(test_gaia(), SecurityDomainId::kPasskeys)
                  .empty());
  EXPECT_FALSE(storage()
                   ->GetPhysicalDeviceRecoveryFactorData(test_gaia())
                   .has_private_key_material());
  EXPECT_EQ(storage()->GetVaultKeys(kOtherGaia, SecurityDomainId::kChromeSync),
            kOtherSyncKeys);
}

TEST_F(LocalDomainsStorageTest,
       ShouldClearDataForUnknownUsersOrMarkForDeletion) {
  GaiaId primary_gaia("primary_user");
  GaiaId secondary_gaia("secondary_user");

  storage()->SetVaultKeys(primary_gaia, SecurityDomainId::kChromeSync, {{1, 2}},
                          1);
  storage()->SetVaultKeys(secondary_gaia, SecurityDomainId::kChromeSync,
                          {{3, 4}}, 1);

  // Neither user is in known_gaia_ids. Primary should be marked for deletion,
  // secondary cleared.
  storage()->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{}, /*primary_account_gaia_id=*/primary_gaia);

  EXPECT_FALSE(storage()
                   ->GetVaultKeys(primary_gaia, SecurityDomainId::kChromeSync)
                   .empty());
  EXPECT_TRUE(storage()
                  ->GetVaultKeys(secondary_gaia, SecurityDomainId::kChromeSync)
                  .empty());
}

TEST_F(LocalDomainsStorageTest, ShouldClearDataForUsersMarkedForDeletion) {
  GaiaId user_gaia("user_to_delete");

  storage()->SetVaultKeys(user_gaia, SecurityDomainId::kChromeSync, {{1, 2}},
                          1);
  storage()->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{}, /*primary_account_gaia_id=*/user_gaia);

  // Now user_gaia is no longer the primary account.
  storage()->ClearDataForUsersMarkedForDeletion(
      /*primary_account_gaia_id=*/std::nullopt);

  EXPECT_TRUE(storage()
                  ->GetVaultKeys(user_gaia, SecurityDomainId::kChromeSync)
                  .empty());
}

class LocalDomainsStorageDiskTest : public testing::Test {
 public:
  LocalDomainsStorageDiskTest() {
    EXPECT_TRUE(temp_dir_.CreateUniqueTempDir());
  }

  const base::FilePath& base_dir() const { return temp_dir_.GetPath(); }
  base::FilePath local_domains_file_path() const {
    return base_dir().Append(FILE_PATH_LITERAL("local_domains_data.pb"));
  }
  base::FilePath legacy_file_path() const {
    return base_dir().Append(FILE_PATH_LITERAL("trusted_vault.pb"));
  }
  scoped_refptr<const os_crypt_async::Encryptor> encryptor() const {
    return encryptor_;
  }

 private:
  base::ScopedTempDir temp_dir_;
  scoped_refptr<os_crypt_async::TestEncryptor> encryptor_ =
      os_crypt_async::GetTestEncryptorForTesting();
};

TEST_F(LocalDomainsStorageDiskTest,
       ShouldRecordNotFoundAndNoLegacyFileAndWriteEmptyFile) {
  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  base::HistogramTester histogram_tester;
  storage->ReadDataFromDisk();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileReadStatus",
      TrustedVaultFileReadStatusForUMA::kNotFound, 1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.LocalDomainsMigrationStatus",
      TrustedVaultLocalDomainsMigrationStatusForUMA::kNoLegacyFile, 1);
  EXPECT_TRUE(base::PathExists(local_domains_file_path()));
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldRecordDecryptionFailedWhenReadingUnencryptedOrCorruptedFile) {
  ASSERT_TRUE(
      base::WriteFile(local_domains_file_path(), "unencrypted_or_corrupted"));

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  base::HistogramTester histogram_tester;
  storage->ReadDataFromDisk();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileReadStatus",
      TrustedVaultFileReadStatusForUMA::kDecryptionFailed, 1);
  histogram_tester.ExpectTotalCount("TrustedVault.LocalDomainsMigrationStatus",
                                    0);
  EXPECT_TRUE(base::PathExists(local_domains_file_path()));
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldRecordDataProtoDeserializationFailedWhenReadingFile) {
  std::string encrypted_corrupted_proto;
  ASSERT_TRUE(encryptor()->EncryptString("corrupted_data_proto",
                                         &encrypted_corrupted_proto));
  ASSERT_TRUE(
      base::WriteFile(local_domains_file_path(), encrypted_corrupted_proto));

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  base::HistogramTester histogram_tester;
  storage->ReadDataFromDisk();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileReadStatus",
      TrustedVaultFileReadStatusForUMA::kDataProtoDeserializationFailed, 1);
  histogram_tester.ExpectTotalCount("TrustedVault.LocalDomainsMigrationStatus",
                                    0);
}

TEST_F(LocalDomainsStorageDiskTest, ShouldWriteAndReadLocalDomainsDataOnDisk) {
  const GaiaId kGaiaId("user1");
  const std::vector<std::vector<uint8_t>> kKeys = {{1, 2, 3}, {4, 5, 6}};

  {
    auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
    storage->ReadDataFromDisk();

    base::HistogramTester write_histogram_tester;
    storage->SetVaultKeys(kGaiaId, SecurityDomainId::kPasskeys, kKeys,
                          /*last_key_version=*/5);
    storage->MutatePhysicalDeviceRecoveryFactorData(
        kGaiaId, [](PhysicalDeviceRecoveryFactorData& data) {
          data.set_private_key_material("secret_device_key");
        });
    write_histogram_tester.ExpectUniqueSample("TrustedVault.FileWriteSuccess",
                                              true, 2);
    write_histogram_tester.ExpectUniqueSample(
        "TrustedVault.FileWriteStatus",
        TrustedVaultFileWriteStatusForUMA::kSuccess, 2);
  }

  ASSERT_TRUE(base::PathExists(local_domains_file_path()));

  // Verify on-disk content is encrypted and not readable as plaintext.
  std::string on_disk_bytes;
  ASSERT_TRUE(
      base::ReadFileToString(local_domains_file_path(), &on_disk_bytes));
  EXPECT_EQ(on_disk_bytes.find("user1"), std::string::npos);
  EXPECT_EQ(on_disk_bytes.find("secret_device_key"), std::string::npos);

  auto reloaded_storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  base::HistogramTester read_histogram_tester;
  reloaded_storage->ReadDataFromDisk();

  read_histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileReadStatus", TrustedVaultFileReadStatusForUMA::kSuccess,
      1);
  read_histogram_tester.ExpectTotalCount(
      "TrustedVault.LocalDomainsMigrationStatus", 0);

  EXPECT_EQ(
      reloaded_storage->GetVaultKeys(kGaiaId, SecurityDomainId::kPasskeys),
      kKeys);
  EXPECT_EQ(
      reloaded_storage->GetLastKeyVersion(kGaiaId, SecurityDomainId::kPasskeys),
      5);
  EXPECT_EQ(reloaded_storage->GetPhysicalDeviceRecoveryFactorData(kGaiaId)
                .private_key_material(),
            "secret_device_key");
}

TEST_F(LocalDomainsStorageDiskTest, ShouldClearDataOnVersionMismatch) {
  const GaiaId kGaiaId("user1");

  // Write data with a higher version than supported (e.g., after a Chrome
  // downgrade).
  trusted_vault_pb::LocalDomainsData future_data;
  future_data.set_data_version(2);
  trusted_vault_pb::UserDomainData* user = future_data.add_user();
  user->set_gaia_id(kGaiaId.ToString());
  trusted_vault_pb::DomainData* domain = user->add_domain_data();
  domain->set_domain_id(static_cast<int32_t>(SecurityDomainId::kChromeSync));
  domain->set_last_vault_key_version(5);
  domain->add_vault_key()->set_key_material("key");
  std::string encrypted_future_data;
  ASSERT_TRUE(encryptor()->EncryptString(future_data.SerializeAsString(),
                                         &encrypted_future_data));
  ASSERT_TRUE(
      base::WriteFile(local_domains_file_path(), encrypted_future_data));

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  base::HistogramTester histogram_tester;
  storage->ReadDataFromDisk();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileReadStatus",
      TrustedVaultFileReadStatusForUMA::kUnsupportedVersion, 1);
  histogram_tester.ExpectTotalCount("TrustedVault.LocalDomainsMigrationStatus",
                                    0);
  EXPECT_TRUE(
      storage->GetVaultKeys(kGaiaId, SecurityDomainId::kChromeSync).empty());
  EXPECT_EQ(storage->GetLastKeyVersion(kGaiaId, SecurityDomainId::kChromeSync),
            0);
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldRecordEncryptionFailedWhenEncryptorHasNoKeys) {
  auto keyless_encryptor =
      os_crypt_async::GetTestEncryptorWithoutKeysForTesting();
  auto storage = LocalDomainsStorage::Create(base_dir(), keyless_encryptor);
  storage->ReadDataFromDisk();

  base::HistogramTester histogram_tester;
  storage->SetVaultKeys(GaiaId("user1"), SecurityDomainId::kChromeSync,
                        {{1, 2, 3}}, /*last_key_version=*/1);

  histogram_tester.ExpectUniqueSample("TrustedVault.FileWriteSuccess", false,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileWriteStatus",
      TrustedVaultFileWriteStatusForUMA::kEncryptionFailed, 1);
  EXPECT_FALSE(base::PathExists(local_domains_file_path()));
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldUseLegacyDataWhenMigrationEncryptionFails) {
  trusted_vault_pb::LocalTrustedVault legacy_data;
  legacy_data.set_data_version(4);
  auto* user = legacy_data.add_user();
  user->set_gaia_id("migrated_user");
  user->set_last_vault_key_version(10);
  ASSERT_TRUE(WriteLegacyTrustedVaultFile(legacy_data, legacy_file_path()));

  auto keyless_encryptor =
      os_crypt_async::GetTestEncryptorWithoutKeysForTesting();
  auto storage = LocalDomainsStorage::Create(base_dir(), keyless_encryptor);
  base::HistogramTester histogram_tester;
  storage->ReadDataFromDisk();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.LocalDomainsMigrationStatus",
      TrustedVaultLocalDomainsMigrationStatusForUMA::kNewFileWriteFailed, 1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileWriteStatus",
      TrustedVaultFileWriteStatusForUMA::kEncryptionFailed, 1);
  EXPECT_FALSE(base::PathExists(local_domains_file_path()));
  EXPECT_EQ(storage->GetLastKeyVersion(GaiaId("migrated_user"),
                                       SecurityDomainId::kChromeSync),
            10);
}

TEST_F(LocalDomainsStorageDiskTest, ShouldMigrateLegacyTrustedVaultData) {
  trusted_vault_pb::LocalTrustedVault legacy_data;
  legacy_data.set_data_version(4);
  auto* user = legacy_data.add_user();
  user->set_gaia_id("migrated_user");
  user->set_last_vault_key_version(10);
  user->set_last_failed_request_millis_since_unix_epoch(1122334455);
  user->mutable_local_device_registration_info()->set_private_key_material(
      "migrated_private_key");
  user->mutable_local_device_registration_info()->set_device_registered(true);
  user->mutable_local_device_registration_info()->set_device_registered_version(
      1);

  ASSERT_TRUE(WriteLegacyTrustedVaultFile(legacy_data, legacy_file_path()));

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  base::HistogramTester histogram_tester;
  storage->ReadDataFromDisk();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileReadStatus",
      TrustedVaultFileReadStatusForUMA::kNotFound, 1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileReadStatus.ChromeSync",
      TrustedVaultFileReadStatusForUMA::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.LocalDomainsMigrationStatus",
      TrustedVaultLocalDomainsMigrationStatusForUMA::kMigrated, 1);
  histogram_tester.ExpectUniqueSample("TrustedVault.FileWriteSuccess", true, 1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileWriteStatus",
      TrustedVaultFileWriteStatusForUMA::kSuccess, 1);
  EXPECT_TRUE(base::PathExists(local_domains_file_path()));

  GaiaId gaia_id("migrated_user");
  EXPECT_EQ(storage->GetLastKeyVersion(gaia_id, SecurityDomainId::kChromeSync),
            10);
  EXPECT_EQ(storage->GetLastFailedRequestMillis(gaia_id,
                                                SecurityDomainId::kChromeSync),
            1122334455);

  const PhysicalDeviceRecoveryFactorData factor_data =
      storage->GetPhysicalDeviceRecoveryFactorData(gaia_id);
  EXPECT_EQ(factor_data.private_key_material(), "migrated_private_key");
  EXPECT_TRUE(storage->IsRecoveryFactorRegistered(
      gaia_id, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));

  // Verify subsequent reads load from `local_domains_data.pb` without
  // re-migrating.
  auto reloaded_storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  base::HistogramTester reload_histogram_tester;
  reloaded_storage->ReadDataFromDisk();
  reload_histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileReadStatus", TrustedVaultFileReadStatusForUMA::kSuccess,
      1);
  reload_histogram_tester.ExpectTotalCount(
      "TrustedVault.LocalDomainsMigrationStatus", 0);
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldRecordLegacyFileReadFailedWhenLegacyFileIsCorrupted) {
  trusted_vault_pb::LocalTrustedVaultFileContent corrupted_legacy_file;
  corrupted_legacy_file.set_md5_digest_hex_string("wrong_md5");
  ASSERT_TRUE(base::WriteFile(legacy_file_path(),
                              corrupted_legacy_file.SerializeAsString()));

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  base::HistogramTester histogram_tester;
  storage->ReadDataFromDisk();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.FileReadStatus.ChromeSync",
      TrustedVaultFileReadStatusForUMA::kMD5DigestMismatch, 1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.LocalDomainsMigrationStatus",
      TrustedVaultLocalDomainsMigrationStatusForUMA::kLegacyFileReadFailed, 1);
  EXPECT_TRUE(base::PathExists(local_domains_file_path()));
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldRecordLegacyFileEmptyWhenLegacyFileHasNoUsers) {
  trusted_vault_pb::LocalTrustedVault empty_legacy_data;
  ASSERT_TRUE(
      WriteLegacyTrustedVaultFile(empty_legacy_data, legacy_file_path()));

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  base::HistogramTester histogram_tester;
  storage->ReadDataFromDisk();

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.LocalDomainsMigrationStatus",
      TrustedVaultLocalDomainsMigrationStatusForUMA::kLegacyFileEmpty, 1);
  EXPECT_TRUE(base::PathExists(local_domains_file_path()));
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldApplyLegacyVersionUpgradesDuringMigration) {
  // Create a version 0 legacy file with a single non-constant key, stale keys
  // set to true, device_registered_version = 0, and deprecated obsolete flag.
  trusted_vault_pb::LocalTrustedVault legacy_data;
  legacy_data.set_data_version(0);
  auto* user = legacy_data.add_user();
  user->set_gaia_id("legacy_v0_user");
  const std::vector<uint8_t> kNonConstantKey = {9, 8, 7};
  AssignBytesToProtoString(kNonConstantKey,
                           user->add_vault_key()->mutable_key_material());
  user->set_keys_marked_as_stale_by_consumer(true);
  user->mutable_local_device_registration_info()->set_device_registered(true);
  user->mutable_local_device_registration_info()->set_device_registered_version(
      0);
  user->mutable_local_device_registration_info()
      ->set_deprecated_last_registration_returned_local_data_obsolete(true);

  ASSERT_TRUE(WriteLegacyTrustedVaultFile(legacy_data, legacy_file_path()));

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  storage->ReadDataFromDisk();

  const GaiaId gaia_id("legacy_v0_user");
  // UpgradeToVersion1 injects the constant key before the single non-constant
  // key.
  EXPECT_THAT(storage->GetVaultKeys(gaia_id, SecurityDomainId::kChromeSync),
              ElementsAre(GetConstantTrustedVaultKey(), kNonConstantKey));
  // UpgradeToVersion2 resets keys_marked_as_stale_by_consumer to false.
  EXPECT_FALSE(storage->GetKeysMarkedAsStaleByConsumer(
      gaia_id, SecurityDomainId::kChromeSync));
  // UpgradeToVersion3 resets device_registered to false when
  // device_registered_version == 0.
  EXPECT_FALSE(storage->IsRecoveryFactorRegistered(
      gaia_id, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
  // UpgradeToVersion4 migrates
  // deprecated_last_registration_returned_local_data_obsolete.
  EXPECT_TRUE(storage->GetLastRegistrationReturnedLocalDataObsolete(
      gaia_id, SecurityDomainId::kChromeSync));
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldSkipDiskWriteWhenClearDomainDataForUserIsNoOp) {
  const GaiaId kGaiaId("user1");
  const GaiaId kOtherGaiaId("user2");
  const std::vector<std::vector<uint8_t>> kPasskeysKeys = {{7, 8, 9}};
  const std::vector<std::vector<uint8_t>> kOtherPasskeysKeys = {{10, 11, 12}};

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  storage->ReadDataFromDisk();
  storage->SetVaultKeys(kOtherGaiaId, SecurityDomainId::kPasskeys,
                        kOtherPasskeysKeys, /*last_key_version=*/3);

  // Unknown user: no disk write.
  {
    base::HistogramTester histogram_tester;
    storage->ClearDomainDataForUser(kGaiaId, SecurityDomainId::kChromeSync);
    histogram_tester.ExpectTotalCount("TrustedVault.FileWriteSuccess", 0);
  }

  storage->SetVaultKeys(kGaiaId, SecurityDomainId::kPasskeys, kPasskeysKeys,
                        /*last_key_version=*/2);

  // Known user without `kChromeSync` data: no disk write.
  {
    base::HistogramTester histogram_tester;
    storage->ClearDomainDataForUser(kGaiaId, SecurityDomainId::kChromeSync);
    histogram_tester.ExpectTotalCount("TrustedVault.FileWriteSuccess", 0);
  }

  // Clearing populated `kPasskeys` data writes once and persists across reload,
  // leaving other users' data untouched.
  {
    base::HistogramTester histogram_tester;
    storage->ClearDomainDataForUser(kGaiaId, SecurityDomainId::kPasskeys);
    histogram_tester.ExpectUniqueSample("TrustedVault.FileWriteSuccess", true,
                                        1);
  }

  auto reloaded_storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  reloaded_storage->ReadDataFromDisk();
  EXPECT_TRUE(
      reloaded_storage->GetVaultKeys(kGaiaId, SecurityDomainId::kPasskeys)
          .empty());
  EXPECT_EQ(
      reloaded_storage->GetVaultKeys(kOtherGaiaId, SecurityDomainId::kPasskeys),
      kOtherPasskeysKeys);
}

TEST_F(LocalDomainsStorageDiskTest, ShouldBatchMutationsIntoSingleDiskWrite) {
  const GaiaId kGaiaId("user1");
  const std::vector<std::vector<uint8_t>> kKeys = {{1, 2, 3}};

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  storage->ReadDataFromDisk();

  // Empty / no-op batch must not write to disk.
  {
    base::HistogramTester histogram_tester;
    storage->BatchMutateStorage([&] {
      storage->ClearDomainDataForUser(kGaiaId, SecurityDomainId::kChromeSync);
    });
    histogram_tester.ExpectTotalCount("TrustedVault.FileWriteSuccess", 0);
  }

  // Multiple and nested mutations coalesce into a single disk write.
  {
    base::HistogramTester histogram_tester;
    storage->BatchMutateStorage([&] {
      storage->SetKeysMarkedAsStaleByConsumer(
          kGaiaId, SecurityDomainId::kChromeSync, true);
      storage->BatchMutateStorage([&] {
        storage->SetVaultKeys(kGaiaId, SecurityDomainId::kChromeSync, kKeys,
                              /*last_key_version=*/4);
      });
      storage->SetLastFailedRequestMillis(kGaiaId,
                                          SecurityDomainId::kChromeSync, 12345);
    });
    histogram_tester.ExpectUniqueSample("TrustedVault.FileWriteSuccess", true,
                                        1);
  }

  auto reloaded_storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  reloaded_storage->ReadDataFromDisk();
  EXPECT_EQ(
      reloaded_storage->GetVaultKeys(kGaiaId, SecurityDomainId::kChromeSync),
      kKeys);
  EXPECT_EQ(reloaded_storage->GetLastKeyVersion(kGaiaId,
                                                SecurityDomainId::kChromeSync),
            4);
  EXPECT_TRUE(reloaded_storage->GetKeysMarkedAsStaleByConsumer(
      kGaiaId, SecurityDomainId::kChromeSync));
  EXPECT_EQ(reloaded_storage->GetLastFailedRequestMillis(
                kGaiaId, SecurityDomainId::kChromeSync),
            12345);
}

}  // namespace

}  // namespace trusted_vault
