// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync/nigori/cryptographer_impl.h"

#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "components/sync/model/crypto/key_derivation_params.h"
#include "components/sync/model/crypto/nigori.h"
#include "components/sync/nigori/cross_user_sharing_public_private_key_pair.h"
#include "components/sync/nigori/nigori_key_bag.h"
#include "components/sync/protocol/encryption.pb.h"
#include "components/sync/protocol/nigori_local_data.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace syncer {
namespace {

using testing::Eq;
using testing::IsNull;
using testing::Ne;
using testing::NotNull;
using testing::UnorderedElementsAre;

MATCHER_P(HasKeyName, name, "") {
  return arg && arg->GetKeyName() == name;
}

}  // namespace

TEST(CryptographerImplTest, ShouldCreateEmpty) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());

  EXPECT_FALSE(cryptographer->CanEncrypt());

  sync_pb::EncryptedData encrypted;
  encrypted.set_key_name("foo");
  encrypted.set_blob("bar");

  EXPECT_FALSE(cryptographer->CanDecrypt(encrypted));

  std::string output;
  EXPECT_FALSE(cryptographer->DecryptToString(encrypted, &output));
}

TEST(CryptographerImplTest, ShouldRotatePrimaryKeyByDerivation) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());
  ASSERT_FALSE(cryptographer->CanEncrypt());

  const std::string key_name = cryptographer->RotatePrimaryKeyByDerivation(
      "password1", KeyDerivationParams::CreateForPbkdf2());
  EXPECT_THAT(key_name, Ne(std::string()));
  EXPECT_TRUE(cryptographer->CanEncrypt());
  EXPECT_THAT(cryptographer->GetPrimaryEncryptionKeyName(), Eq(key_name));

  sync_pb::EncryptedData encrypted;
  EXPECT_TRUE(cryptographer->EncryptString("foo", &encrypted));
  EXPECT_THAT(encrypted.key_name(), Eq(key_name));
  EXPECT_TRUE(cryptographer->CanDecrypt(encrypted));
}

TEST(CryptographerImplTest, ShouldRotatePrimaryKeyByDerivationWithExistingKey) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());

  const std::string key_name = cryptographer->RotatePrimaryKeyByDerivation(
      "password1", KeyDerivationParams::CreateForPbkdf2());
  ASSERT_THAT(key_name, Ne(std::string()));
  EXPECT_THAT(cryptographer->RotatePrimaryKeyByDerivation(
                  "password1", KeyDerivationParams::CreateForPbkdf2()),
              Eq(key_name));
  EXPECT_THAT(cryptographer->GetPrimaryEncryptionKeyName(), Eq(key_name));
}

TEST(CryptographerImplTest, ShouldRotatePrimaryKeyByDerivationToSecondKey) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());

  const std::string key_name1 = cryptographer->RotatePrimaryKeyByDerivation(
      "password1", KeyDerivationParams::CreateForPbkdf2());
  const std::string key_name2 = cryptographer->RotatePrimaryKeyByDerivation(
      "password2", KeyDerivationParams::CreateForPbkdf2());

  EXPECT_THAT(key_name1, Ne(std::string()));
  EXPECT_THAT(key_name2, Ne(std::string()));
  EXPECT_THAT(key_name1, Ne(key_name2));
  EXPECT_THAT(cryptographer->GetPrimaryEncryptionKeyName(), Eq(key_name2));
}

TEST(CryptographerImplTest, ShouldSelectPrimaryCrossUserSharingKey) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());

  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 4);
  cryptographer->SelectPrimaryCrossUserSharingKey(4);

  const std::string plaintext = "Sharing is caring";

  std::optional<Cryptographer::CrossUserSharingAuthEncryptedData>
      encrypted_message = cryptographer->AuthEncryptForCrossUserSharing(
          base::as_byte_span(plaintext),
          CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()
              .GetRawPublicKey());

  ASSERT_TRUE(encrypted_message.has_value());
  EXPECT_EQ(encrypted_message->sender_key_version, 4u);
}

TEST(CryptographerImplTest, ShouldFailOnNonSetEncryptionKeyPair) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());

  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 4);

  const std::string plaintext = "Sharing is caring";

  std::optional<Cryptographer::CrossUserSharingAuthEncryptedData>
      encrypted_message = cryptographer->AuthEncryptForCrossUserSharing(
          base::as_byte_span(plaintext),
          CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()
              .GetRawPublicKey());

  EXPECT_FALSE(encrypted_message.has_value());
}

TEST(CryptographerImplTest, ShouldFailOnNonExistentPrimaryEncryptionKeyPair) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());

  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 4);
  cryptographer->SelectPrimaryCrossUserSharingKey(3);

  const std::string plaintext = "Sharing is caring";

  std::optional<Cryptographer::CrossUserSharingAuthEncryptedData>
      encrypted_message = cryptographer->AuthEncryptForCrossUserSharing(
          base::as_byte_span(plaintext),
          CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()
              .GetRawPublicKey());

  EXPECT_FALSE(encrypted_message.has_value());
}

TEST(CryptographerImplTest, ShouldSerializeToAndFromProto) {
  const std::string kText1 = "foo";
  const std::string kText2 = "bar";

  std::unique_ptr<CryptographerImpl> original_cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(original_cryptographer, NotNull());

  const std::string key_name1 =
      original_cryptographer->RotatePrimaryKeyByDerivation(
          "password1", KeyDerivationParams::CreateForPbkdf2());
  sync_pb::EncryptedData encrypted1;
  EXPECT_TRUE(original_cryptographer->EncryptString(kText1, &encrypted1));
  EXPECT_THAT(encrypted1.key_name(), Eq(key_name1));

  const std::string key_name2 =
      original_cryptographer->RotatePrimaryKeyByDerivation(
          "password2", KeyDerivationParams::CreateForPbkdf2());
  sync_pb::EncryptedData encrypted2;
  EXPECT_TRUE(original_cryptographer->EncryptString(kText2, &encrypted2));
  EXPECT_THAT(encrypted2.key_name(), Eq(key_name2));

  original_cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 0);

  // Restore a new cryptographer from proto.
  std::unique_ptr<CryptographerImpl> restored_cryptographer =
      CryptographerImpl::FromLocalProto(
          original_cryptographer->ToLocalProto(),
          /*primary_encryption_key_invalidated=*/false);
  ASSERT_THAT(restored_cryptographer, NotNull());
  EXPECT_TRUE(restored_cryptographer->CanEncrypt());
  EXPECT_TRUE(restored_cryptographer->HasCrossUserSharingKeyPair(0));

  std::string decrypted;
  EXPECT_TRUE(restored_cryptographer->DecryptToString(encrypted1, &decrypted));
  EXPECT_THAT(decrypted, Eq(kText1));
  EXPECT_TRUE(restored_cryptographer->DecryptToString(encrypted2, &decrypted));
  EXPECT_THAT(decrypted, Eq(kText2));
}

TEST(CryptographerImplTest, ShouldExportPrimaryKey) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());

  const std::string key_name = cryptographer->RotatePrimaryKeyByDerivation(
      "password1", KeyDerivationParams::CreateForPbkdf2());
  ASSERT_THAT(key_name, Ne(std::string()));
  ASSERT_TRUE(cryptographer->CanEncrypt());

  sync_pb::NigoriKey exported_key = cryptographer->ExportPrimaryKey();

  // The exported key should be importable, and the resulting key name should
  // match the original.
  EXPECT_THAT(NigoriKeyBag::CreateEmpty().AddKeyFromProto(exported_key),
              Eq(key_name));
}

TEST(CryptographerImplTest, ShouldSetCrossUserSharingKeyPair) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());
  std::optional<CrossUserSharingPublicPrivateKeyPair> key_pair =
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair();
  ASSERT_TRUE(key_pair.has_value());
  ASSERT_FALSE(cryptographer->HasCrossUserSharingKeyPair(0));

  cryptographer->SetCrossUserSharingKeyPair(std::move(key_pair.value()), 0);

  EXPECT_TRUE(cryptographer->HasCrossUserSharingKeyPair(0));
}

TEST(CryptographerImplTest, ShouldFollowRemoteKeyRotationWithKeyContinuity) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  const std::string key_name_1 = cryptographer->RotatePrimaryKeyByDerivation(
      "password1", KeyDerivationParams::CreateForPbkdf2());
  cryptographer->InvalidatePrimaryEncryptionKey();
  ASSERT_FALSE(cryptographer->CanEncrypt());

  NigoriKeyBag key_bag = NigoriKeyBag::CreateEmpty();
  key_bag.AddKey(KeyDerivationParams::CreateForPbkdf2(), "password1");
  const std::string key_name_2 =
      key_bag.AddKey(KeyDerivationParams::CreateForPbkdf2(), "password2");

  EXPECT_TRUE(cryptographer->TryFollowRemoteKeyRotation(
      key_bag, key_name_2, /*enforce_key_continuity=*/true));

  EXPECT_TRUE(cryptographer->HasKey(key_name_1));
  EXPECT_TRUE(cryptographer->HasKey(key_name_2));
  EXPECT_TRUE(cryptographer->CanEncrypt());
  EXPECT_THAT(cryptographer->GetPrimaryEncryptionKeyName(), Eq(key_name_2));
}

TEST(CryptographerImplTest,
     ShouldRejectRemoteKeyRotationWithoutKeyContinuityWhenEnforced) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  const std::string key_name_1 = cryptographer->RotatePrimaryKeyByDerivation(
      "password1", KeyDerivationParams::CreateForPbkdf2());
  cryptographer->InvalidatePrimaryEncryptionKey();
  ASSERT_FALSE(cryptographer->CanEncrypt());

  // Keybag is missing `key_name_1`.
  NigoriKeyBag key_bag = NigoriKeyBag::CreateEmpty();
  const std::string key_name_2 =
      key_bag.AddKey(KeyDerivationParams::CreateForPbkdf2(), "password2");

  EXPECT_FALSE(cryptographer->TryFollowRemoteKeyRotation(
      key_bag, key_name_2, /*enforce_key_continuity=*/true));
  EXPECT_FALSE(cryptographer->HasKey(key_name_2));
  EXPECT_FALSE(cryptographer->CanEncrypt());

  // Without key continuity enforcement, the rotation succeeds.
  EXPECT_TRUE(cryptographer->TryFollowRemoteKeyRotation(
      key_bag, key_name_2, /*enforce_key_continuity=*/false));
  EXPECT_TRUE(cryptographer->HasKey(key_name_1));
  EXPECT_TRUE(cryptographer->HasKey(key_name_2));
  EXPECT_TRUE(cryptographer->CanEncrypt());
  EXPECT_THAT(cryptographer->GetPrimaryEncryptionKeyName(), Eq(key_name_2));
}

TEST(CryptographerImplTest, ShouldEmplaceExistingKeyPair) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());
  ASSERT_FALSE(cryptographer->HasCrossUserSharingKeyPair(0));
  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 0);
  ASSERT_TRUE(cryptographer->HasCrossUserSharingKeyPair(0));

  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 0);

  EXPECT_TRUE(cryptographer->HasCrossUserSharingKeyPair(0));
}

TEST(CryptographerImplTest, ShouldReplaceCrossUserSharingKeys) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());
  ASSERT_FALSE(cryptographer->HasCrossUserSharingKeyPair(0));
  CrossUserSharingKeys keys = CrossUserSharingKeys::CreateEmpty();
  keys.SetKeyPair(CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(),
                  0);
  keys.SetKeyPair(CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(),
                  1);

  cryptographer->ReplaceCrossUserSharingKeys(std::move(keys));

  EXPECT_TRUE(cryptographer->HasCrossUserSharingKeyPair(0));
  EXPECT_TRUE(cryptographer->HasCrossUserSharingKeyPair(1));
}

TEST(CryptographerImplTest, ShouldOverwritePreexistingKeys) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  CrossUserSharingKeys old_keys = CrossUserSharingKeys::CreateEmpty();
  old_keys.SetKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(),
      /*version=*/0);
  old_keys.SetKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(),
      /*version=*/1);
  cryptographer->ReplaceCrossUserSharingKeys(old_keys.Clone());
  cryptographer->SelectPrimaryCrossUserSharingKey(/*version=*/0);
  ASSERT_TRUE(
      cryptographer->HasCrossUserSharingKeyPair(/*key_pair_version=*/0));
  ASSERT_TRUE(
      cryptographer->HasCrossUserSharingKeyPair(/*key_pair_version=*/1));
  const CrossUserSharingPublicPrivateKeyPair recipient_key_pair =
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair();
  ASSERT_TRUE(
      cryptographer
          ->AuthEncryptForCrossUserSharing(base::as_byte_span("plaintext"),
                                           recipient_key_pair.GetRawPublicKey())
          .has_value());

  // Generate a new key pair and replace the pre-existing one with the same
  // version. Version 1 and the selected primary key version should be cleared.
  CrossUserSharingKeys new_keys = CrossUserSharingKeys::CreateEmpty();
  new_keys.SetKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(),
      /*version=*/0);
  cryptographer->ReplaceCrossUserSharingKeys(new_keys.Clone());
  ASSERT_TRUE(
      cryptographer->HasCrossUserSharingKeyPair(/*key_pair_version=*/0));
  ASSERT_FALSE(
      cryptographer->HasCrossUserSharingKeyPair(/*key_pair_version=*/1));
  EXPECT_EQ(cryptographer->GetCrossUserSharingKeyPair(/*version=*/0)
                .GetRawPrivateKey(),
            new_keys.GetKeyPair(/*version=*/0).GetRawPrivateKey());
  EXPECT_NE(cryptographer->GetCrossUserSharingKeyPair(/*version=*/0)
                .GetRawPrivateKey(),
            old_keys.GetKeyPair(/*version=*/0).GetRawPrivateKey());
  EXPECT_FALSE(
      cryptographer
          ->AuthEncryptForCrossUserSharing(base::as_byte_span("plaintext"),
                                           recipient_key_pair.GetRawPublicKey())
          .has_value());

  cryptographer->SelectPrimaryCrossUserSharingKey(/*version=*/0);
  EXPECT_TRUE(
      cryptographer
          ->AuthEncryptForCrossUserSharing(base::as_byte_span("plaintext"),
                                           recipient_key_pair.GetRawPublicKey())
          .has_value());
}

TEST(CryptographerImplTest, ShouldOverwriteOnlyOneKeyPair) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer, NotNull());

  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 0);
  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 1);

  // Replace only one key with a new value.
  auto raw_existing_private_key0 =
      cryptographer->GetCrossUserSharingKeyPair(/*version=*/0)
          .GetRawPrivateKey();
  auto raw_existing_private_key1 =
      cryptographer->GetCrossUserSharingKeyPair(/*version=*/1)
          .GetRawPrivateKey();
  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 0);

  EXPECT_NE(raw_existing_private_key0,
            cryptographer->GetCrossUserSharingKeyPair(/*version=*/0)
                .GetRawPrivateKey());
  EXPECT_EQ(raw_existing_private_key1,
            cryptographer->GetCrossUserSharingKeyPair(/*version=*/1)
                .GetRawPrivateKey());
}

TEST(CryptographerImplTest, ShouldEncryptAndDecryptForCrossUserSharing) {
  std::unique_ptr<CryptographerImpl> cryptographer_sender =
      CryptographerImpl::CreateEmpty();
  ASSERT_THAT(cryptographer_sender, NotNull());
  cryptographer_sender->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 0);
  cryptographer_sender->SelectPrimaryCrossUserSharingKey(0);
  std::unique_ptr<CryptographerImpl> cryptographer_recipient =
      CryptographerImpl::CreateEmpty();

  ASSERT_THAT(cryptographer_recipient, NotNull());
  cryptographer_recipient->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 0);
  cryptographer_recipient->SelectPrimaryCrossUserSharingKey(0);

  const std::string plaintext = "Sharing is caring";

  std::optional<Cryptographer::CrossUserSharingAuthEncryptedData>
      encrypted_message = cryptographer_sender->AuthEncryptForCrossUserSharing(
          base::as_byte_span(plaintext),
          cryptographer_recipient->GetCrossUserSharingKeyPair(0)
              .GetRawPublicKey());

  ASSERT_TRUE(encrypted_message.has_value());
  EXPECT_EQ(encrypted_message->sender_key_version, 0u);

  std::optional<std::vector<uint8_t>> decrypted_message =
      cryptographer_recipient->AuthDecryptForCrossUserSharing(
          encrypted_message->ciphertext,
          cryptographer_sender->GetCrossUserSharingKeyPair(0).GetRawPublicKey(),
          0);

  EXPECT_TRUE(decrypted_message.has_value());
  EXPECT_THAT(decrypted_message.value(), testing::ElementsAreArray(plaintext));
}

TEST(CryptographerImplTest, ShouldClearCrossUserSharingKeys) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();

  ASSERT_THAT(cryptographer, NotNull());

  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 0);
  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 1);

  cryptographer->ClearAllKeys();

  EXPECT_FALSE(cryptographer->HasCrossUserSharingKeyPair(0));
  EXPECT_FALSE(cryptographer->HasCrossUserSharingKeyPair(1));
}

TEST(CryptographerImplTest, ShouldClonePrimaryCrossUserSharingKeyVersion) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  cryptographer->SetCrossUserSharingKeyPair(
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair(), 4);
  cryptographer->SelectPrimaryCrossUserSharingKey(4);

  std::unique_ptr<CryptographerImpl> cloned = cryptographer->Clone();
  ASSERT_THAT(cloned, NotNull());

  const std::string plaintext = "Sharing is caring";
  std::optional<Cryptographer::CrossUserSharingAuthEncryptedData>
      encrypted_message = cloned->AuthEncryptForCrossUserSharing(
          base::as_byte_span(plaintext),
          CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()
              .GetRawPublicKey());

  ASSERT_TRUE(encrypted_message.has_value());
  EXPECT_EQ(encrypted_message->sender_key_version, 4u);
}

TEST(CryptographerImplTest, ShouldSerializeToLocalProto) {
  std::unique_ptr<CryptographerImpl> original =
      CryptographerImpl::CreateEmpty();
  const std::string key_name = original->RotatePrimaryKeyByDerivation(
      "password", KeyDerivationParams::CreateForPbkdf2());

  sync_pb::CryptographerData proto = original->ToLocalProto();
  EXPECT_THAT(proto.primary_key_name(), Eq(key_name));
  EXPECT_TRUE(proto.key_bag().key_size() > 0);

  std::unique_ptr<CryptographerImpl> restored =
      CryptographerImpl::FromLocalProto(
          proto,
          /*primary_encryption_key_invalidated=*/false);
  ASSERT_THAT(restored, NotNull());
  EXPECT_THAT(restored->GetPrimaryEncryptionKeyName(), Eq(key_name));
  EXPECT_TRUE(restored->CanEncrypt());
}

TEST(CryptographerImplTest, ShouldReturnNullOnInvalidLocalProto) {
  sync_pb::CryptographerData proto;
  proto.set_primary_key_name("non_existent_key");
  // The key bag is empty, so "non_existent_key" is missing.

  std::unique_ptr<CryptographerImpl> restored =
      CryptographerImpl::FromLocalProto(
          proto,
          /*primary_encryption_key_invalidated=*/false);
  EXPECT_THAT(restored, IsNull());
}

TEST(CryptographerImplTest,
     ShouldReturnNullOnLocalProtoWithKeysButNoPrimaryKey) {
  std::unique_ptr<CryptographerImpl> original =
      CryptographerImpl::CreateEmpty();
  original->RotatePrimaryKeyByDerivation(
      "password", KeyDerivationParams::CreateForPbkdf2());

  sync_pb::CryptographerData proto = original->ToLocalProto();
  proto.clear_primary_key_name();
  ASSERT_TRUE(proto.primary_key_name().empty());
  ASSERT_GT(proto.key_bag().key_size(), 0);

  EXPECT_THAT(CryptographerImpl::FromLocalProto(
                  proto, /*primary_encryption_key_invalidated=*/false),
              IsNull());
  EXPECT_THAT(CryptographerImpl::FromLocalProto(
                  proto, /*primary_encryption_key_invalidated=*/true),
              IsNull());
}

TEST(CryptographerImplTest, ShouldExportEncryptedKeyBagWithOneKey) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();

  const std::string key_name = cryptographer->RotatePrimaryKeyByDerivation(
      "password", KeyDerivationParams::CreateForPbkdf2());

  sync_pb::EncryptedData exported = cryptographer->ExportEncryptedKeyBag();
  EXPECT_TRUE(exported.has_blob());
  EXPECT_THAT(exported.key_name(), Eq(key_name));

  sync_pb::EncryptionKeys decrypted_keys_proto;
  ASSERT_TRUE(cryptographer->Decrypt(exported, &decrypted_keys_proto));

  ASSERT_EQ(decrypted_keys_proto.key_size(), 1);
  std::unique_ptr<Nigori> decrypted_key = Nigori::CreateByImport(
      NigoriPassKey::ForTesting(), decrypted_keys_proto.key(0).encryption_key(),
      decrypted_keys_proto.key(0).mac_key());
  EXPECT_THAT(decrypted_key, HasKeyName(key_name));
}

TEST(CryptographerImplTest, ShouldExportEncryptedKeyBagWithMultipleKeys) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();

  const std::string key_name1 = cryptographer->RotatePrimaryKeyByDerivation(
      "password1", KeyDerivationParams::CreateForPbkdf2());
  const std::string key_name2 = cryptographer->RotatePrimaryKeyByDerivation(
      "password2", KeyDerivationParams::CreateForPbkdf2());

  sync_pb::EncryptedData exported = cryptographer->ExportEncryptedKeyBag();
  EXPECT_TRUE(exported.has_blob());
  EXPECT_THAT(exported.key_name(), Eq(key_name2));

  sync_pb::EncryptionKeys decrypted_keys_proto;
  ASSERT_TRUE(cryptographer->Decrypt(exported, &decrypted_keys_proto));

  std::vector<std::unique_ptr<Nigori>> decrypted_keys;
  for (const sync_pb::NigoriKey& decrypted_key : decrypted_keys_proto.key()) {
    decrypted_keys.push_back(Nigori::CreateByImport(
        NigoriPassKey::ForTesting(), decrypted_key.encryption_key(),
        decrypted_key.mac_key()));
  }

  EXPECT_THAT(decrypted_keys, UnorderedElementsAre(HasKeyName(key_name1),
                                                   HasKeyName(key_name2)));
}

TEST(CryptographerImplTest, ShouldDisableAndEnablePrimaryKey) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  const std::string key_name = cryptographer->RotatePrimaryKeyByDerivation(
      "password", KeyDerivationParams::CreateForPbkdf2());

  ASSERT_TRUE(cryptographer->CanEncrypt());
  ASSERT_THAT(cryptographer->GetPrimaryEncryptionKeyName(), Eq(key_name));

  // Disable primary key.
  cryptographer->InvalidatePrimaryEncryptionKey();
  EXPECT_FALSE(cryptographer->CanEncrypt());
  EXPECT_THAT(cryptographer->GetPrimaryEncryptionKeyName(), Eq(""));
  // Keys should still exist (we can still decrypt).
  EXPECT_TRUE(cryptographer->HasKey(key_name));

  // Re-enable by deriving/selecting it again.
  cryptographer->RotatePrimaryKeyByDerivation(
      "password", KeyDerivationParams::CreateForPbkdf2());
  EXPECT_TRUE(cryptographer->CanEncrypt());
  EXPECT_THAT(cryptographer->GetPrimaryEncryptionKeyName(), Eq(key_name));
}

TEST(CryptographerImplTest, ShouldResetInvalidatedStateOnClearAllKeys) {
  std::unique_ptr<CryptographerImpl> cryptographer =
      CryptographerImpl::CreateEmpty();
  cryptographer->RotatePrimaryKeyByDerivation(
      "password", KeyDerivationParams::CreateForPbkdf2());

  ASSERT_TRUE(cryptographer->CanEncrypt());

  // Invalidate it.
  cryptographer->InvalidatePrimaryEncryptionKey();
  ASSERT_FALSE(cryptographer->CanEncrypt());

  // Clear all keys (reverts to empty, resets invalidation flag to false).
  cryptographer->ClearAllKeys();
  ASSERT_FALSE(cryptographer->CanEncrypt());  // Still false because empty.

  // Rotate primary key again -> should CanEncrypt.
  const std::string new_key_name = cryptographer->RotatePrimaryKeyByDerivation(
      "password", KeyDerivationParams::CreateForPbkdf2());
  EXPECT_TRUE(cryptographer->CanEncrypt());
  EXPECT_THAT(cryptographer->GetPrimaryEncryptionKeyName(), Eq(new_key_name));
}

TEST(CryptographerImplTest, ShouldRestoreDisabledPrimaryKey) {
  std::unique_ptr<CryptographerImpl> original =
      CryptographerImpl::CreateEmpty();
  const std::string key_name = original->RotatePrimaryKeyByDerivation(
      "password", KeyDerivationParams::CreateForPbkdf2());

  // Invalidate it.
  original->InvalidatePrimaryEncryptionKey();
  ASSERT_FALSE(original->CanEncrypt());

  sync_pb::CryptographerData proto = original->ToLocalProto();
  // Under option 2, this should STILL have primary_key_name set to key_name!
  EXPECT_THAT(proto.primary_key_name(), Eq(key_name));

  // Restore with invalidated primary key.
  std::unique_ptr<CryptographerImpl> restored =
      CryptographerImpl::FromLocalProto(
          proto,
          /*primary_encryption_key_invalidated=*/true);
  ASSERT_THAT(restored, NotNull());
  EXPECT_FALSE(restored->CanEncrypt());
  EXPECT_THAT(restored->GetPrimaryEncryptionKeyName(), Eq(""));
  EXPECT_THAT(restored->ToLocalProto().primary_key_name(), Eq(key_name));
  EXPECT_TRUE(restored->HasKey(key_name));
}

}  // namespace syncer
