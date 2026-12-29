// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/local_domains_storage.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/trusted_vault/gpm_pin_state.h"
#include "components/trusted_vault/local_recovery_factor.h"
#include "components/trusted_vault/product_key_and_version.h"
#include "components/trusted_vault/proto/local_domains_data.pb.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "crypto/hash.h"
#include "crypto/obsolete/md5.h"
#include "crypto/process_bound_string.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {

namespace {

using base::test::ValueIs;
using testing::_;
using testing::AllOf;
using testing::ContainerEq;
using testing::ElementsAre;
using testing::Eq;
using testing::Field;
using testing::Optional;

std::string MakeValidScryptHash(char fill = 'a') {
  return std::string(HashedGpmPin::kScryptHashSize, fill);
}

GpmPinState MakeValidGpmPinState(
    const std::string& scrypt_hash = MakeValidScryptHash(),
    std::vector<uint8_t> hash_salt = {'s', 'a', 'l', 't'},
    int hash_difficulty = 16384,
    GpmPinForm pin_form = GpmPinForm::kSixDigits,
    int failed_attempts = 0) {
  return GpmPinState(
      HashedGpmPin(crypto::ProcessBoundString(scrypt_hash),
                   std::move(hash_salt), hash_difficulty, pin_form),
      failed_attempts);
}

trusted_vault_pb::GpmPinData MakeValidGpmPinDataProto() {
  trusted_vault_pb::GpmPinData pin;
  pin.set_scrypt_hash(MakeValidScryptHash('a'));
  pin.set_hash_salt(std::string("\x00\x01\xfe\xff", 4));
  pin.set_hash_difficulty(32768);
  pin.set_pin_form(trusted_vault_pb::GpmPinData::SIX_DIGITS);
  pin.set_failed_attempts(2);
  return pin;
}

MATCHER_P(ProcessBoundStringEq, expected, "") {
  return ExplainMatchResult(Eq(expected), std::string_view(arg.secure_value()),
                            result_listener);
}

testing::Matcher<const GpmPinState&> MatchesGpmPinState(
    std::string_view expected_hash,
    const std::vector<uint8_t>& expected_salt,
    int expected_difficulty,
    GpmPinForm expected_form,
    int expected_failed_attempts) {
  return AllOf(
      Field(
          "hashed_pin", &GpmPinState::hashed_pin,
          AllOf(Field("scrypt_hash", &HashedGpmPin::scrypt_hash,
                      ProcessBoundStringEq(std::string(expected_hash))),
                Field("hash_salt", &HashedGpmPin::hash_salt,
                      ContainerEq(expected_salt)),
                Field("hash_difficulty", &HashedGpmPin::hash_difficulty,
                      Eq(expected_difficulty)),
                Field("pin_form", &HashedGpmPin::pin_form, Eq(expected_form)))),
      Field("failed_attempts", &GpmPinState::failed_attempts,
            Eq(expected_failed_attempts)));
}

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
  const std::string kPinScryptHash = MakeValidScryptHash('p');
  const std::vector<uint8_t> kPinSalt = {'p', 'i', 'n', '_',
                                         's', 'a', 'l', 't'};
  storage()->SetGpmPinState(
      test_gaia(),
      MakeValidGpmPinState(kPinScryptHash, kPinSalt,
                           /*hash_difficulty=*/16384, GpmPinForm::kSixDigits,
                           /*failed_attempts=*/2));

  storage()->SetVaultKeys(kOtherGaia, SecurityDomainId::kChromeSync,
                          kOtherSyncKeys, /*last_key_version=*/4);
  storage()->SetRecoveryFactorRegistered(
      kOtherGaia, SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice, true);

  storage()->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{kOtherGaia}, /*primary_account_gaia_id=*/test_gaia());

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

  EXPECT_THAT(storage()->GetGpmPinState(test_gaia()),
              ValueIs(Optional(MatchesGpmPinState(
                  kPinScryptHash, kPinSalt, /*expected_difficulty=*/16384,
                  GpmPinForm::kSixDigits, /*expected_failed_attempts=*/2))));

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
  EXPECT_THAT(storage()->GetGpmPinState(test_gaia()),
              ValueIs(Eq(std::nullopt)));
  EXPECT_EQ(storage()->GetVaultKeys(kOtherGaia, SecurityDomainId::kChromeSync),
            kOtherSyncKeys);
}

TEST_F(LocalDomainsStorageTest,
       ShouldClearDataForUnknownUsersOrMarkForDeletion) {
  GaiaId primary_gaia("primary_user");
  GaiaId secondary_gaia("secondary_user");
  const std::string kPrimaryPinHash = MakeValidScryptHash('1');
  const std::vector<uint8_t> kPinSalt = {'s', 'a', 'l', 't'};

  storage()->SetVaultKeys(primary_gaia, SecurityDomainId::kChromeSync, {{1, 2}},
                          1);
  storage()->SetGpmPinState(
      primary_gaia,
      MakeValidGpmPinState(kPrimaryPinHash, kPinSalt, /*hash_difficulty=*/16384,
                           GpmPinForm::kSixDigits, /*failed_attempts=*/0));
  storage()->SetVaultKeys(secondary_gaia, SecurityDomainId::kChromeSync,
                          {{3, 4}}, 1);
  storage()->SetGpmPinState(secondary_gaia,
                            MakeValidGpmPinState(MakeValidScryptHash('2')));

  // Neither user is in known_gaia_ids. Primary should be marked for deletion,
  // secondary cleared.
  storage()->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{}, /*primary_account_gaia_id=*/primary_gaia);

  EXPECT_FALSE(storage()
                   ->GetVaultKeys(primary_gaia, SecurityDomainId::kChromeSync)
                   .empty());
  EXPECT_THAT(storage()->GetGpmPinState(primary_gaia),
              ValueIs(Optional(MatchesGpmPinState(
                  kPrimaryPinHash, kPinSalt, /*expected_difficulty=*/16384,
                  GpmPinForm::kSixDigits, /*expected_failed_attempts=*/0))));
  EXPECT_TRUE(storage()
                  ->GetVaultKeys(secondary_gaia, SecurityDomainId::kChromeSync)
                  .empty());
  EXPECT_THAT(storage()->GetGpmPinState(secondary_gaia),
              ValueIs(Eq(std::nullopt)));

  // Re-creating the removed user without setting a PIN must not resurrect the
  // cleared GPM PIN state.
  storage()->SetVaultKeys(secondary_gaia, SecurityDomainId::kChromeSync,
                          {{5, 6}}, /*last_key_version=*/1);
  EXPECT_THAT(storage()->GetGpmPinState(secondary_gaia),
              ValueIs(Eq(std::nullopt)));
}

TEST_F(LocalDomainsStorageTest, ShouldClearDataForUsersMarkedForDeletion) {
  GaiaId user_gaia("user_to_delete");
  GaiaId kept_gaia("kept_user");
  const std::string kKeptPinHash = MakeValidScryptHash('k');
  const std::vector<uint8_t> kPinSalt = {'s', 'a', 'l', 't'};

  storage()->SetVaultKeys(user_gaia, SecurityDomainId::kChromeSync, {{1, 2}},
                          1);
  storage()->SetGpmPinState(user_gaia,
                            MakeValidGpmPinState(MakeValidScryptHash('d')));
  storage()->SetGpmPinState(
      kept_gaia,
      MakeValidGpmPinState(kKeptPinHash, kPinSalt, /*hash_difficulty=*/16384,
                           GpmPinForm::kSixDigits, /*failed_attempts=*/0));
  storage()->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{kept_gaia}, /*primary_account_gaia_id=*/user_gaia);

  // Now user_gaia is no longer the primary account.
  storage()->ClearDataForUsersMarkedForDeletion(
      /*primary_account_gaia_id=*/std::nullopt);

  EXPECT_TRUE(storage()
                  ->GetVaultKeys(user_gaia, SecurityDomainId::kChromeSync)
                  .empty());
  EXPECT_THAT(storage()->GetGpmPinState(user_gaia), ValueIs(Eq(std::nullopt)));
  EXPECT_THAT(storage()->GetGpmPinState(kept_gaia),
              ValueIs(Optional(MatchesGpmPinState(
                  kKeptPinHash, kPinSalt, /*expected_difficulty=*/16384,
                  GpmPinForm::kSixDigits, /*expected_failed_attempts=*/0))));
}

TEST_F(LocalDomainsStorageTest, ShouldStoreAndReadGpmPinState) {
  EXPECT_THAT(storage()->GetGpmPinState(test_gaia()),
              ValueIs(Eq(std::nullopt)));

  // Existing user without GPM PIN data still returns `std::nullopt`.
  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync,
                          {{1, 2, 3}}, /*last_key_version=*/1);
  EXPECT_THAT(storage()->GetGpmPinState(test_gaia()),
              ValueIs(Eq(std::nullopt)));

  const std::string kSixDigitHash = MakeValidScryptHash('h');
  const std::vector<uint8_t> kSixDigitSalt = {0x00, 0x01, 0xfe, 0xff};
  storage()->SetGpmPinState(
      test_gaia(),
      MakeValidGpmPinState(kSixDigitHash, kSixDigitSalt,
                           /*hash_difficulty=*/32768, GpmPinForm::kSixDigits,
                           /*failed_attempts=*/2));

  // Reading repeatedly and after reload returns the persisted state.
  EXPECT_THAT(storage()->GetGpmPinState(test_gaia()),
              ValueIs(Optional(MatchesGpmPinState(
                  kSixDigitHash, kSixDigitSalt, /*expected_difficulty=*/32768,
                  GpmPinForm::kSixDigits, /*expected_failed_attempts=*/2))));
  storage()->ReadDataFromDisk();
  EXPECT_THAT(storage()->GetGpmPinState(test_gaia()),
              ValueIs(Optional(MatchesGpmPinState(
                  kSixDigitHash, kSixDigitSalt, /*expected_difficulty=*/32768,
                  GpmPinForm::kSixDigits, /*expected_failed_attempts=*/2))));

  // Overwriting replaces the state and clamps `failed_attempts` to
  // `GpmPinState::kMaxFailedAttempts`.
  const std::string kArbitraryHash = MakeValidScryptHash('a');
  const std::vector<uint8_t> kArbitrarySalt = {0x10, 0x20};
  storage()->SetGpmPinState(
      test_gaia(),
      MakeValidGpmPinState(
          kArbitraryHash, kArbitrarySalt,
          /*hash_difficulty=*/HashedGpmPin::kMaxScryptDifficulty,
          GpmPinForm::kArbitrary, GpmPinState::kMaxFailedAttempts + 10));

  EXPECT_THAT(
      storage()->GetGpmPinState(test_gaia()),
      ValueIs(Optional(MatchesGpmPinState(
          kArbitraryHash, kArbitrarySalt, HashedGpmPin::kMaxScryptDifficulty,
          GpmPinForm::kArbitrary, GpmPinState::kMaxFailedAttempts))));
  storage()->ReadDataFromDisk();
  EXPECT_THAT(
      storage()->GetGpmPinState(test_gaia()),
      ValueIs(Optional(MatchesGpmPinState(
          kArbitraryHash, kArbitrarySalt, HashedGpmPin::kMaxScryptDifficulty,
          GpmPinForm::kArbitrary, GpmPinState::kMaxFailedAttempts))));
}

TEST_F(LocalDomainsStorageTest,
       ShouldParseArbitraryFormAndClampFailedAttemptsFromProto) {
  for (int difficulty : {HashedGpmPin::kMinScryptDifficulty,
                         HashedGpmPin::kMaxScryptDifficulty}) {
    SCOPED_TRACE(difficulty);
    trusted_vault_pb::LocalDomainsData data;
    trusted_vault_pb::UserDomainData* user = data.add_user();
    user->set_gaia_id(test_gaia().ToString());
    trusted_vault_pb::GpmPinData* pin = user->mutable_gpm_pin_data();
    *pin = MakeValidGpmPinDataProto();
    pin->set_pin_form(trusted_vault_pb::GpmPinData::ARBITRARY);
    pin->set_hash_difficulty(difficulty);
    pin->set_failed_attempts(GpmPinState::kMaxFailedAttempts + 10);
    file_access()->SetStoredLocalDomainsData(data);
    storage()->ReadDataFromDisk();

    EXPECT_THAT(storage()->GetGpmPinState(test_gaia()),
                ValueIs(Optional(MatchesGpmPinState(
                    MakeValidScryptHash('a'),
                    /*expected_salt=*/{0x00, 0x01, 0xfe, 0xff}, difficulty,
                    GpmPinForm::kArbitrary, GpmPinState::kMaxFailedAttempts))));
  }
}

TEST_F(LocalDomainsStorageTest, ShouldReturnNulloptWhenGpmPinProtoInvalid) {
  struct InvalidProtoCase {
    const char* name;
    void (*mutate)(trusted_vault_pb::GpmPinData&);
  };
  constexpr auto kCases = std::to_array<InvalidProtoCase>({
      {"MissingScryptHash", [](auto& p) { p.clear_scrypt_hash(); }},
      {"EmptyScryptHash", [](auto& p) { p.set_scrypt_hash(""); }},
      {"ShortScryptHash",
       [](auto& p) {
         p.set_scrypt_hash(std::string(HashedGpmPin::kScryptHashSize - 1, 'a'));
       }},
      {"LongScryptHash",
       [](auto& p) {
         p.set_scrypt_hash(std::string(HashedGpmPin::kScryptHashSize + 1, 'a'));
       }},
      {"MissingHashSalt", [](auto& p) { p.clear_hash_salt(); }},
      {"EmptyHashSalt", [](auto& p) { p.set_hash_salt(""); }},
      {"MissingHashDifficulty", [](auto& p) { p.clear_hash_difficulty(); }},
      {"NegativeHashDifficulty",
       [](auto& p) { p.set_hash_difficulty(-16384); }},
      {"ZeroHashDifficulty", [](auto& p) { p.set_hash_difficulty(0); }},
      {"OneHashDifficulty", [](auto& p) { p.set_hash_difficulty(1); }},
      {"NonPowerOfTwoHashDifficulty",
       [](auto& p) { p.set_hash_difficulty(12345); }},
      {"OversizedHashDifficulty",
       [](auto& p) {
         p.set_hash_difficulty(HashedGpmPin::kMaxScryptDifficulty * 2);
       }},
      {"MissingFailedAttempts", [](auto& p) { p.clear_failed_attempts(); }},
      {"NegativeFailedAttempts", [](auto& p) { p.set_failed_attempts(-1); }},
      {"MissingPinForm", [](auto& p) { p.clear_pin_form(); }},
      {"UnspecifiedPinForm",
       [](auto& p) {
         p.set_pin_form(trusted_vault_pb::GpmPinData::PIN_FORM_UNSPECIFIED);
       }},
  });

  for (const InvalidProtoCase& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    trusted_vault_pb::LocalDomainsData data;
    trusted_vault_pb::UserDomainData* user = data.add_user();
    user->set_gaia_id(test_gaia().ToString());
    trusted_vault_pb::GpmPinData* pin = user->mutable_gpm_pin_data();
    *pin = MakeValidGpmPinDataProto();
    test_case.mutate(*pin);
    file_access()->SetStoredLocalDomainsData(data);
    storage()->ReadDataFromDisk();

    EXPECT_THAT(storage()->GetGpmPinState(test_gaia()),
                ValueIs(Eq(std::nullopt)));
  }
}

trusted_vault_pb::LocalDomainsData BuildMalformedEmptyGaiaData() {
  trusted_vault_pb::LocalDomainsData data;
  trusted_vault_pb::UserDomainData* user = data.add_user();
  user->set_gaia_id("");
  user->mutable_physical_device_data()->set_private_key_material("key");
  trusted_vault_pb::DomainData* domain = user->add_domain_data();
  domain->set_domain_id(static_cast<int32_t>(SecurityDomainId::kChromeSync));
  domain->set_last_vault_key_version(3);
  domain->add_vault_key()->set_key_material("vault_key");
  trusted_vault_pb::LocalProductKeys* product_keys = domain->add_product_keys();
  product_keys->set_product_name("product");
  trusted_vault_pb::LocalProductKey* product_key = product_keys->add_key();
  product_key->set_version(1);
  product_key->set_key_material("product_key");
  trusted_vault_pb::RecoveryFactorRegistrationInfo* registration =
      domain->add_recovery_factor_registration_info();
  registration->set_factor_type(
      static_cast<int32_t>(LocalRecoveryFactorType::kPhysicalDevice));
  registration->set_registered(true);
  *user->mutable_gpm_pin_data() = MakeValidGpmPinDataProto();
  return data;
}

using LocalDomainsStorageDeathTest = LocalDomainsStorageTest;

TEST_F(LocalDomainsStorageDeathTest, ShouldCheckOnWriteWithEmptyGaiaId) {
  // Use a metadata-only setter that does not touch the key maps so the death
  // test isolates `GetOrCreateUser()`'s `CHECK(!gaia_id.empty())`.
  EXPECT_CHECK_DEATH(storage()->SetLastFailedRequestMillis(
      GaiaId(), SecurityDomainId::kChromeSync,
      /*last_failed_request_millis=*/123));
}

TEST_F(LocalDomainsStorageDeathTest,
       ShouldCheckOnSetGpmPinStateWithInvalidState) {
  EXPECT_CHECK_DEATH(storage()->SetGpmPinState(
      test_gaia(), MakeValidGpmPinState(/*scrypt_hash=*/"short")));
  EXPECT_CHECK_DEATH(storage()->SetGpmPinState(
      test_gaia(),
      MakeValidGpmPinState(MakeValidScryptHash(), /*hash_salt=*/{})));
  EXPECT_CHECK_DEATH(storage()->SetGpmPinState(
      test_gaia(), MakeValidGpmPinState(MakeValidScryptHash(), {'s'},
                                        /*hash_difficulty=*/3)));
  EXPECT_CHECK_DEATH(storage()->SetGpmPinState(
      test_gaia(),
      MakeValidGpmPinState(MakeValidScryptHash(), {'s'},
                           /*hash_difficulty=*/16384, GpmPinForm::kSixDigits,
                           /*failed_attempts=*/-1)));
}

TEST_F(LocalDomainsStorageTest, ShouldIgnoreEmptyGaiaIdOnReads) {
  trusted_vault_pb::LocalDomainsData data = BuildMalformedEmptyGaiaData();
  // Add a valid user after the malformed entry to verify `ReadDataFromDisk()`
  // skips rather than aborts on an empty `gaia_id`.
  trusted_vault_pb::UserDomainData* valid_user = data.add_user();
  valid_user->set_gaia_id(test_gaia().ToString());
  trusted_vault_pb::DomainData* valid_domain = valid_user->add_domain_data();
  valid_domain->set_domain_id(
      static_cast<int32_t>(SecurityDomainId::kChromeSync));
  valid_domain->set_last_vault_key_version(2);
  valid_domain->add_vault_key()->set_key_material("valid_key");
  file_access()->SetStoredLocalDomainsData(data);
  storage()->ReadDataFromDisk();

  EXPECT_TRUE(
      storage()->GetVaultKeys(GaiaId(), SecurityDomainId::kChromeSync).empty());
  EXPECT_TRUE(
      storage()
          ->GetProductKeys(GaiaId(), SecurityDomainId::kChromeSync, "product")
          .empty());
  EXPECT_EQ(
      storage()->GetLastKeyVersion(GaiaId(), SecurityDomainId::kChromeSync), 0);
  EXPECT_FALSE(storage()->IsRecoveryFactorRegistered(
      GaiaId(), SecurityDomainId::kChromeSync,
      LocalRecoveryFactorType::kPhysicalDevice));
  EXPECT_FALSE(storage()
                   ->GetPhysicalDeviceRecoveryFactorData(GaiaId())
                   .has_private_key_material());
  EXPECT_THAT(storage()->GetGpmPinState(GaiaId()), ValueIs(Eq(std::nullopt)));

  EXPECT_EQ(
      storage()->GetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync),
      std::vector<std::vector<uint8_t>>({ProtoStringToBytes("valid_key")}));
  EXPECT_EQ(
      storage()->GetLastKeyVersion(test_gaia(), SecurityDomainId::kChromeSync),
      2);
}

TEST_F(LocalDomainsStorageTest, ShouldIgnoreEmptyGaiaIdOnClear) {
  file_access()->SetStoredLocalDomainsData(BuildMalformedEmptyGaiaData());
  storage()->ReadDataFromDisk();

  storage()->ClearDomainDataForUser(GaiaId(), SecurityDomainId::kChromeSync);
  storage()->SetProductKeys(GaiaId(), SecurityDomainId::kChromeSync, "product",
                            {});
  const trusted_vault_pb::LocalDomainsData stored_after_clear =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_EQ(stored_after_clear.user_size(), 1);
  EXPECT_EQ(stored_after_clear.user(0).domain_data_size(), 1);
}

TEST_F(LocalDomainsStorageTest,
       ShouldAllowWritesForValidUserWhenEmptyGaiaIdExistsOnDisk) {
  file_access()->SetStoredLocalDomainsData(BuildMalformedEmptyGaiaData());
  storage()->ReadDataFromDisk();

  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync,
                          {{1, 2, 3}}, /*last_key_version=*/1);
  EXPECT_EQ(storage()->GetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync),
            std::vector<std::vector<uint8_t>>({{1, 2, 3}}));

  // The malformed empty-`gaia_id` entry was dropped in `ReadDataFromDisk()` and
  // is not re-persisted when writing valid data.
  const trusted_vault_pb::LocalDomainsData stored_after_write =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_EQ(stored_after_write.user_size(), 1);
  EXPECT_EQ(stored_after_write.user(0).gaia_id(), test_gaia().ToString());
}

TEST_F(LocalDomainsStorageTest,
       ShouldIgnoreEmptyPrimaryGaiaIdInClearDataForUnknownUsers) {
  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync,
                          {{1, 2, 3}}, /*last_key_version=*/1);
  storage()->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{test_gaia()},
      /*primary_account_gaia_id=*/GaiaId());
  EXPECT_EQ(storage()->GetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync),
            std::vector<std::vector<uint8_t>>({{1, 2, 3}}));
}

TEST_F(LocalDomainsStorageTest,
       ShouldPreserveGpmPinScryptHashAcrossUnrelatedWrites) {
  trusted_vault_pb::LocalDomainsData data;
  auto* user = data.add_user();
  user->set_gaia_id(test_gaia().ToString());
  user->mutable_gpm_pin_data()->set_scrypt_hash("secret_pin_hash");
  file_access()->SetStoredLocalDomainsData(data);
  storage()->ReadDataFromDisk();

  // An unrelated write re-injects `scrypt_hash` into the persisted proto.
  storage()->SetKeysMarkedAsStaleByConsumer(
      test_gaia(), SecurityDomainId::kChromeSync, true);

  const trusted_vault_pb::LocalDomainsData stored =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_EQ(stored.user_size(), 1);
  EXPECT_EQ(stored.user(0).gpm_pin_data().scrypt_hash(), "secret_pin_hash");
}

TEST_F(LocalDomainsStorageTest, ShouldClearGpmPinScryptHashOnUserRemoval) {
  const GaiaId kOtherGaia("other_gaia_id");
  trusted_vault_pb::LocalDomainsData data;
  auto* user = data.add_user();
  user->set_gaia_id(test_gaia().ToString());
  user->mutable_gpm_pin_data()->set_scrypt_hash("secret_pin_hash");
  auto* other_user = data.add_user();
  other_user->set_gaia_id(kOtherGaia.ToString());
  other_user->set_should_delete_keys_when_non_primary(true);
  other_user->mutable_gpm_pin_data()->set_scrypt_hash("other_secret_pin_hash");
  file_access()->SetStoredLocalDomainsData(data);
  storage()->ReadDataFromDisk();

  // Removing marked and unknown users clears their `scrypt_hash` so re-creating
  // the user neither triggers a CHECK nor resurrects the old hash.
  storage()->ClearDataForUsersMarkedForDeletion(
      /*primary_account_gaia_id=*/std::nullopt);
  storage()->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{}, /*primary_account_gaia_id=*/std::nullopt);
  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync,
                          {{1, 2, 3}}, /*last_key_version=*/1);

  const trusted_vault_pb::LocalDomainsData stored =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_EQ(stored.user_size(), 1);
  EXPECT_FALSE(stored.user(0).has_gpm_pin_data());
}

TEST_F(LocalDomainsStorageTest,
       ShouldClearGpmPinScryptHashOnReloadWithoutGpmPinData) {
  trusted_vault_pb::LocalDomainsData data;
  auto* user = data.add_user();
  user->set_gaia_id(test_gaia().ToString());
  user->mutable_gpm_pin_data()->set_scrypt_hash("secret_pin_hash");
  file_access()->SetStoredLocalDomainsData(data);
  storage()->ReadDataFromDisk();

  file_access()->SetStoredLocalDomainsData(
      trusted_vault_pb::LocalDomainsData());
  storage()->ReadDataFromDisk();
  storage()->SetVaultKeys(test_gaia(), SecurityDomainId::kChromeSync,
                          {{1, 2, 3}}, /*last_key_version=*/1);

  const trusted_vault_pb::LocalDomainsData stored =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_EQ(stored.user_size(), 1);
  EXPECT_FALSE(stored.user(0).has_gpm_pin_data());
}

TEST_F(LocalDomainsStorageTest,
       ShouldNotWriteToDiskWhenClearingGpmPinStateForMissingOrEmptyGaiaId) {
  storage()->SetGpmPinState(test_gaia(), MakeValidGpmPinState());
  const int writes_after_setup = file_access()->write_count();

  storage()->ClearGpmPinState(GaiaId());
  storage()->ClearGpmPinState(GaiaId("unknown_user"));

  EXPECT_EQ(file_access()->write_count(), writes_after_setup);
  EXPECT_THAT(storage()->GetGpmPinState(test_gaia()), ValueIs(Optional(_)));
}

TEST_F(LocalDomainsStorageTest, ShouldClearGpmPinStateOnlyForTargetUser) {
  const GaiaId kOtherGaia("other_gaia_id");
  const std::string kOtherHash = MakeValidScryptHash('b');
  const std::vector<uint8_t> kSalt = {'s', 'a', 'l', 't'};
  storage()->SetGpmPinState(test_gaia(), MakeValidGpmPinState());
  storage()->SetGpmPinState(
      kOtherGaia,
      MakeValidGpmPinState(kOtherHash, kSalt, /*hash_difficulty=*/16384,
                           GpmPinForm::kSixDigits, /*failed_attempts=*/0));
  const int writes_after_setup = file_access()->write_count();

  storage()->ClearGpmPinState(test_gaia());

  EXPECT_EQ(file_access()->write_count(), writes_after_setup + 1);
  EXPECT_THAT(storage()->GetGpmPinState(test_gaia()),
              ValueIs(Eq(std::nullopt)));
  EXPECT_THAT(storage()->GetGpmPinState(kOtherGaia),
              ValueIs(Optional(MatchesGpmPinState(
                  kOtherHash, kSalt, /*expected_difficulty=*/16384,
                  GpmPinForm::kSixDigits, /*expected_failed_attempts=*/0))));
  const trusted_vault_pb::LocalDomainsData stored =
      file_access()->GetStoredLocalDomainsData();
  ASSERT_EQ(stored.user_size(), 2);
  EXPECT_FALSE(stored.user(0).has_gpm_pin_data());
}

TEST_F(LocalDomainsStorageTest,
       ShouldNotWriteToDiskWhenClearingAlreadyClearedGpmPinState) {
  storage()->SetGpmPinState(test_gaia(), MakeValidGpmPinState());
  storage()->ClearGpmPinState(test_gaia());
  const int writes_after_first_clear = file_access()->write_count();

  storage()->ClearGpmPinState(test_gaia());

  EXPECT_EQ(file_access()->write_count(), writes_after_first_clear);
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
  std::unique_ptr<LocalDomainsStorage> CreateAndLoadStorage() const {
    auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
    storage->ReadDataFromDisk();
    return storage;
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
  const std::string kPinScryptHash = MakeValidScryptHash('z');
  const std::string kPinSalt = "unique_pin_salt_bytes";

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
    storage->SetGpmPinState(
        kGaiaId,
        MakeValidGpmPinState(kPinScryptHash, ProtoStringToBytes(kPinSalt),
                             /*hash_difficulty=*/16384, GpmPinForm::kSixDigits,
                             /*failed_attempts=*/2));
    write_histogram_tester.ExpectUniqueSample("TrustedVault.FileWriteSuccess",
                                              true, 3);
    write_histogram_tester.ExpectUniqueSample(
        "TrustedVault.FileWriteStatus",
        TrustedVaultFileWriteStatusForUMA::kSuccess, 3);
  }

  ASSERT_TRUE(base::PathExists(local_domains_file_path()));

  // Verify on-disk content is encrypted and not readable as plaintext.
  std::string on_disk_bytes;
  ASSERT_TRUE(
      base::ReadFileToString(local_domains_file_path(), &on_disk_bytes));
  EXPECT_EQ(on_disk_bytes.find("user1"), std::string::npos);
  EXPECT_EQ(on_disk_bytes.find("secret_device_key"), std::string::npos);
  EXPECT_EQ(on_disk_bytes.find(kPinScryptHash), std::string::npos);
  EXPECT_EQ(on_disk_bytes.find(kPinSalt), std::string::npos);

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
  EXPECT_THAT(reloaded_storage->GetGpmPinState(kGaiaId),
              ValueIs(Optional(MatchesGpmPinState(
                  kPinScryptHash, ProtoStringToBytes(kPinSalt),
                  /*expected_difficulty=*/16384, GpmPinForm::kSixDigits,
                  /*expected_failed_attempts=*/2))));
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldPersistClearedGpmPinStateWithoutAffectingVaultKeys) {
  const GaiaId kGaiaId("user1");
  const std::vector<std::vector<uint8_t>> kKeys = {{1, 2, 3}, {4, 5, 6}};

  {
    std::unique_ptr<LocalDomainsStorage> storage = CreateAndLoadStorage();
    storage->SetVaultKeys(kGaiaId, SecurityDomainId::kPasskeys, kKeys,
                          /*last_key_version=*/5);
    storage->SetGpmPinState(kGaiaId, MakeValidGpmPinState());
  }

  {
    std::unique_ptr<LocalDomainsStorage> storage = CreateAndLoadStorage();
    ASSERT_THAT(storage->GetGpmPinState(kGaiaId), ValueIs(Optional(_)));
    storage->ClearGpmPinState(kGaiaId);
  }

  std::unique_ptr<LocalDomainsStorage> reloaded_storage =
      CreateAndLoadStorage();
  EXPECT_THAT(reloaded_storage->GetGpmPinState(kGaiaId),
              ValueIs(Eq(std::nullopt)));
  EXPECT_EQ(
      reloaded_storage->GetVaultKeys(kGaiaId, SecurityDomainId::kPasskeys),
      kKeys);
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

TEST_F(LocalDomainsStorageDiskTest, ShouldPersistAndReloadProductKeysOnDisk) {
  const GaiaId kGaiaId("user1");
  constexpr char kProductA[] = "test_product";
  constexpr char kProductB[] = "other_product";
  const std::vector<uint8_t> kSecretKey1 = {'s', 'e', 'c', 'r', 'e', 't',
                                            '_', 'p', 'k', '_', '1'};
  const std::vector<uint8_t> kSecretKey2 = {'s', 'e', 'c', 'r', 'e', 't',
                                            '_', 'p', 'k', '_', '2'};
  const std::vector<uint8_t> kOtherKey = {9, 8, 7, 6};

  {
    auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
    storage->ReadDataFromDisk();

    EXPECT_TRUE(
        storage
            ->GetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductA)
            .empty());

    // Pass keys out of version order; storage must sort ascending.
    storage->SetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductA,
                            {ProductKeyAndVersion(kSecretKey2, /*version=*/5),
                             ProductKeyAndVersion(kSecretKey1, /*version=*/2)});
    storage->SetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductB,
                            {ProductKeyAndVersion(kOtherKey, /*version=*/1)});
    storage->SetProductKeys(kGaiaId, SecurityDomainId::kPasskeys, kProductA,
                            {ProductKeyAndVersion(kOtherKey, /*version=*/3)});

    const std::vector<ProductKeyAndVersion> in_memory = storage->GetProductKeys(
        kGaiaId, SecurityDomainId::kChromeSync, kProductA);
    ASSERT_EQ(in_memory.size(), 2u);
    EXPECT_EQ(in_memory[0].version, 2);
    EXPECT_EQ(in_memory[0].key, kSecretKey1);
    EXPECT_EQ(in_memory[1].version, 5);
    EXPECT_EQ(in_memory[1].key, kSecretKey2);
  }

  // On-disk content must be encrypted (plaintext key bytes must not appear).
  std::string on_disk_bytes;
  ASSERT_TRUE(
      base::ReadFileToString(local_domains_file_path(), &on_disk_bytes));
  EXPECT_EQ(on_disk_bytes.find("secret_pk_1"), std::string::npos);
  EXPECT_EQ(on_disk_bytes.find("secret_pk_2"), std::string::npos);

  auto reloaded = LocalDomainsStorage::Create(base_dir(), encryptor());
  reloaded->ReadDataFromDisk();

  const std::vector<ProductKeyAndVersion> reloaded_a = reloaded->GetProductKeys(
      kGaiaId, SecurityDomainId::kChromeSync, kProductA);
  ASSERT_EQ(reloaded_a.size(), 2u);
  EXPECT_EQ(reloaded_a[0].version, 2);
  EXPECT_EQ(reloaded_a[0].key, kSecretKey1);
  EXPECT_EQ(reloaded_a[1].version, 5);
  EXPECT_EQ(reloaded_a[1].key, kSecretKey2);

  const std::vector<ProductKeyAndVersion> reloaded_b = reloaded->GetProductKeys(
      kGaiaId, SecurityDomainId::kChromeSync, kProductB);
  ASSERT_EQ(reloaded_b.size(), 1u);
  EXPECT_EQ(reloaded_b[0].version, 1);
  EXPECT_EQ(reloaded_b[0].key, kOtherKey);

  const std::vector<ProductKeyAndVersion> reloaded_passkeys =
      reloaded->GetProductKeys(kGaiaId, SecurityDomainId::kPasskeys, kProductA);
  ASSERT_EQ(reloaded_passkeys.size(), 1u);
  EXPECT_EQ(reloaded_passkeys[0].version, 3);
  EXPECT_EQ(reloaded_passkeys[0].key, kOtherKey);

  // Overwriting an existing product with a new non-empty key vector replaces
  // the previous keys both in memory and across disk reload.
  const std::vector<uint8_t> kReplacementKey = {10, 20, 30, 40};
  reloaded->SetProductKeys(
      kGaiaId, SecurityDomainId::kChromeSync, kProductA,
      {ProductKeyAndVersion(kReplacementKey, /*version=*/9)});
  const std::vector<ProductKeyAndVersion> overwritten_in_memory =
      reloaded->GetProductKeys(kGaiaId, SecurityDomainId::kChromeSync,
                               kProductA);
  ASSERT_EQ(overwritten_in_memory.size(), 1u);
  EXPECT_EQ(overwritten_in_memory[0].version, 9);
  EXPECT_EQ(overwritten_in_memory[0].key, kReplacementKey);

  auto reloaded_after_overwrite =
      LocalDomainsStorage::Create(base_dir(), encryptor());
  reloaded_after_overwrite->ReadDataFromDisk();
  const std::vector<ProductKeyAndVersion> overwritten_on_disk =
      reloaded_after_overwrite->GetProductKeys(
          kGaiaId, SecurityDomainId::kChromeSync, kProductA);
  ASSERT_EQ(overwritten_on_disk.size(), 1u);
  EXPECT_EQ(overwritten_on_disk[0].version, 9);
  EXPECT_EQ(overwritten_on_disk[0].key, kReplacementKey);

  // Clearing a single product removes only that product, both in memory and on
  // disk.
  reloaded_after_overwrite->SetProductKeys(
      kGaiaId, SecurityDomainId::kChromeSync, kProductA, {});
  EXPECT_TRUE(
      reloaded_after_overwrite
          ->GetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductA)
          .empty());
  EXPECT_EQ(
      reloaded_after_overwrite
          ->GetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductB)
          .size(),
      1u);

  auto reloaded_after_clear =
      LocalDomainsStorage::Create(base_dir(), encryptor());
  reloaded_after_clear->ReadDataFromDisk();
  EXPECT_TRUE(
      reloaded_after_clear
          ->GetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductA)
          .empty());
  const std::vector<ProductKeyAndVersion> persisted_b =
      reloaded_after_clear->GetProductKeys(
          kGaiaId, SecurityDomainId::kChromeSync, kProductB);
  ASSERT_EQ(persisted_b.size(), 1u);
  EXPECT_EQ(persisted_b[0].version, 1);
  EXPECT_EQ(persisted_b[0].key, kOtherKey);
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldPersistVaultKeysAndProductKeysTogetherInSameDomain) {
  const GaiaId kGaiaId("user1");
  constexpr char kProduct[] = "test_product";
  const std::vector<std::vector<uint8_t>> kVaultKeys = {{1, 2, 3}, {4, 5, 6}};
  const std::vector<uint8_t> kProductKey = {7, 8, 9, 10};

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  storage->ReadDataFromDisk();
  storage->BatchMutateStorage([&] {
    storage->SetVaultKeys(kGaiaId, SecurityDomainId::kChromeSync, kVaultKeys,
                          /*last_key_version=*/4);
    storage->SetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProduct,
                            {ProductKeyAndVersion(kProductKey, /*version=*/2)});
  });

  auto reloaded = LocalDomainsStorage::Create(base_dir(), encryptor());
  reloaded->ReadDataFromDisk();
  EXPECT_EQ(reloaded->GetVaultKeys(kGaiaId, SecurityDomainId::kChromeSync),
            kVaultKeys);
  EXPECT_EQ(reloaded->GetLastKeyVersion(kGaiaId, SecurityDomainId::kChromeSync),
            4);
  const std::vector<ProductKeyAndVersion> reloaded_product_keys =
      reloaded->GetProductKeys(kGaiaId, SecurityDomainId::kChromeSync,
                               kProduct);
  ASSERT_EQ(reloaded_product_keys.size(), 1u);
  EXPECT_EQ(reloaded_product_keys[0].version, 2);
  EXPECT_EQ(reloaded_product_keys[0].key, kProductKey);
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldNotWriteToDiskOnNoOpClearProductKeys) {
  const GaiaId kGaiaId("user1");
  constexpr char kProductA[] = "product_a";
  constexpr char kProductB[] = "product_b";
  const std::vector<ProductKeyAndVersion> kKeys = {
      ProductKeyAndVersion({1, 2, 3}, /*version=*/1)};

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  storage->ReadDataFromDisk();

  // Clearing a product for an unknown user/domain must not write to disk.
  {
    base::HistogramTester histogram_tester;
    storage->SetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductA,
                            {});
    histogram_tester.ExpectTotalCount("TrustedVault.FileWriteSuccess", 0);
  }

  storage->SetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductA,
                          kKeys);

  // Clearing an absent product or domain must not write to disk.
  {
    base::HistogramTester histogram_tester;
    storage->SetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductB,
                            {});
    storage->SetProductKeys(kGaiaId, SecurityDomainId::kPasskeys, kProductA,
                            {});
    histogram_tester.ExpectTotalCount("TrustedVault.FileWriteSuccess", 0);
  }

  // Clearing an existing product writes once; repeating the clear is a no-op.
  {
    base::HistogramTester histogram_tester;
    storage->SetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductA,
                            {});
    histogram_tester.ExpectUniqueSample("TrustedVault.FileWriteSuccess", true,
                                        1);
  }
  {
    base::HistogramTester histogram_tester;
    storage->SetProductKeys(kGaiaId, SecurityDomainId::kChromeSync, kProductA,
                            {});
    histogram_tester.ExpectTotalCount("TrustedVault.FileWriteSuccess", 0);
  }
}

TEST_F(LocalDomainsStorageTest,
       ShouldNotCreatePhantomUserOnNoOpClearProductKeys) {
  storage()->SetProductKeys(test_gaia(), SecurityDomainId::kChromeSync,
                            "product_a", {});
  EXPECT_TRUE(file_access()->GetStoredLocalDomainsData().user().empty());
}

TEST_F(LocalDomainsStorageTest,
       ShouldIgnoreCorruptedAndDuplicateProductKeysOnReadFromDisk) {
  trusted_vault_pb::LocalDomainsData data;
  data.set_data_version(1);
  trusted_vault_pb::UserDomainData* user = data.add_user();
  user->set_gaia_id(test_gaia().ToString());
  trusted_vault_pb::DomainData* domain = user->add_domain_data();
  domain->set_domain_id(static_cast<int32_t>(SecurityDomainId::kChromeSync));

  // Entry with empty product name should be skipped.
  trusted_vault_pb::LocalProductKeys* empty_name = domain->add_product_keys();
  trusted_vault_pb::LocalProductKey* ignored_key = empty_name->add_key();
  ignored_key->set_version(1);
  ignored_key->set_key_material("ignored");

  // Entry with a valid product name whose keys are all invalid should be
  // skipped without creating an empty entry.
  trusted_vault_pb::LocalProductKeys* all_invalid = domain->add_product_keys();
  all_invalid->set_product_name("product_all_invalid");
  trusted_vault_pb::LocalProductKey* invalid_only = all_invalid->add_key();
  invalid_only->set_version(0);
  invalid_only->set_key_material("bad");

  // Entry with invalid keys (non-positive version, empty key material) and
  // duplicate versions should keep only valid deduplicated entries sorted by
  // version.
  trusted_vault_pb::LocalProductKeys* product = domain->add_product_keys();
  product->set_product_name("product_a");
  trusted_vault_pb::LocalProductKey* zero_version = product->add_key();
  zero_version->set_version(0);
  zero_version->set_key_material("zero");
  trusted_vault_pb::LocalProductKey* negative_version = product->add_key();
  negative_version->set_version(-2);
  negative_version->set_key_material("neg");
  trusted_vault_pb::LocalProductKey* empty_material = product->add_key();
  empty_material->set_version(3);
  empty_material->set_key_material("");
  trusted_vault_pb::LocalProductKey* valid_5 = product->add_key();
  valid_5->set_version(5);
  valid_5->set_key_material("key5");
  trusted_vault_pb::LocalProductKey* valid_2 = product->add_key();
  valid_2->set_version(2);
  valid_2->set_key_material("key2");
  trusted_vault_pb::LocalProductKey* dup_2 = product->add_key();
  dup_2->set_version(2);
  dup_2->set_key_material("key2_dup");

  file_access()->SetStoredLocalDomainsData(data);
  storage()->ReadDataFromDisk();

  EXPECT_TRUE(storage()
                  ->GetProductKeys(test_gaia(), SecurityDomainId::kChromeSync,
                                   "product_all_invalid")
                  .empty());
  const std::vector<ProductKeyAndVersion> loaded = storage()->GetProductKeys(
      test_gaia(), SecurityDomainId::kChromeSync, "product_a");
  ASSERT_EQ(loaded.size(), 2u);
  EXPECT_EQ(loaded[0].version, 2);
  EXPECT_EQ(loaded[0].key, std::vector<uint8_t>({'k', 'e', 'y', '2'}));
  EXPECT_EQ(loaded[1].version, 5);
  EXPECT_EQ(loaded[1].key, std::vector<uint8_t>({'k', 'e', 'y', '5'}));
}

TEST_F(LocalDomainsStorageDiskTest,
       ShouldClearProductKeysOnDomainAndUserRemoval) {
  const GaiaId kUser1("user1");
  const GaiaId kUser2("user2");
  constexpr char kProduct[] = "test_product";
  const std::vector<ProductKeyAndVersion> kKeys = {
      ProductKeyAndVersion({1, 2, 3, 4}, /*version=*/1)};

  auto storage = LocalDomainsStorage::Create(base_dir(), encryptor());
  storage->ReadDataFromDisk();

  storage->BatchMutateStorage([&] {
    storage->SetProductKeys(kUser1, SecurityDomainId::kChromeSync, kProduct,
                            kKeys);
    storage->SetProductKeys(kUser1, SecurityDomainId::kPasskeys, kProduct,
                            kKeys);
    storage->SetProductKeys(kUser2, SecurityDomainId::kChromeSync, kProduct,
                            kKeys);
  });

  // Clearing `kChromeSync` for `kUser1` clears only `kChromeSync` product keys
  // for `kUser1`.
  storage->ClearDomainDataForUser(kUser1, SecurityDomainId::kChromeSync);
  EXPECT_TRUE(
      storage->GetProductKeys(kUser1, SecurityDomainId::kChromeSync, kProduct)
          .empty());
  EXPECT_EQ(
      storage->GetProductKeys(kUser1, SecurityDomainId::kPasskeys, kProduct)
          .size(),
      1u);
  EXPECT_EQ(
      storage->GetProductKeys(kUser2, SecurityDomainId::kChromeSync, kProduct)
          .size(),
      1u);

  // Removing `kUser2` clears its product keys in memory and on disk.
  storage->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{kUser1}, /*primary_account_gaia_id=*/kUser1);
  EXPECT_TRUE(
      storage->GetProductKeys(kUser2, SecurityDomainId::kChromeSync, kProduct)
          .empty());
  EXPECT_EQ(
      storage->GetProductKeys(kUser1, SecurityDomainId::kPasskeys, kProduct)
          .size(),
      1u);

  // Marking `kUser1` for deletion retains its product keys while it is the
  // primary account, then `ClearDataForUsersMarkedForDeletion` removes them
  // once `kUser1` is no longer primary.
  storage->ClearDataForUnknownUsersOrMarkForDeletion(
      /*known_gaia_ids=*/{}, /*primary_account_gaia_id=*/kUser1);
  EXPECT_EQ(
      storage->GetProductKeys(kUser1, SecurityDomainId::kPasskeys, kProduct)
          .size(),
      1u);
  storage->ClearDataForUsersMarkedForDeletion(
      /*primary_account_gaia_id=*/std::nullopt);
  EXPECT_TRUE(
      storage->GetProductKeys(kUser1, SecurityDomainId::kPasskeys, kProduct)
          .empty());

  auto reloaded = LocalDomainsStorage::Create(base_dir(), encryptor());
  reloaded->ReadDataFromDisk();
  EXPECT_TRUE(
      reloaded->GetProductKeys(kUser1, SecurityDomainId::kChromeSync, kProduct)
          .empty());
  EXPECT_TRUE(
      reloaded->GetProductKeys(kUser1, SecurityDomainId::kPasskeys, kProduct)
          .empty());
  EXPECT_TRUE(
      reloaded->GetProductKeys(kUser2, SecurityDomainId::kChromeSync, kProduct)
          .empty());
}

}  // namespace

}  // namespace trusted_vault
