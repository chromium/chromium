// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_TEST_FAKE_CRYPTOGRAPHER_H_
#define COMPONENTS_SYNC_TEST_FAKE_CRYPTOGRAPHER_H_

#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/notreached.h"
#include "components/sync/engine/cryptographer.h"
#include "components/sync/nigori/cross_user_sharing_public_private_key_pair.h"

namespace syncer {

// An implementation of Cryptographer that encrypts data by trivially combining
// the input with the encryption key identifier. Multiple keys can be made
// available to the class via AddEncryptionKey(), and data encrypted with any
// of the available keys can be decrypted. The concept of "key name" is simply
// the string identifier used when adding the key.
class FakeCryptographer : public Cryptographer {
 public:
  static std::unique_ptr<FakeCryptographer> FromSinglePrimaryKey(
      const std::string& key_name);

  FakeCryptographer();
  ~FakeCryptographer() override;

  FakeCryptographer(const FakeCryptographer&) = delete;
  FakeCryptographer& operator=(const FakeCryptographer&) = delete;

  // `key_name` is a string able to identify the key consistently. It must not
  // be empty.
  void AddEncryptionKey(const std::string& key_name);
  // `key_name` must have been previously added. Once this is called, `key_name`
  // will be the return value of GetPrimaryEncryptionKeyName();
  void SelectPrimaryEncryptionKey(const std::string& key_name);
  void InvalidatePrimaryEncryptionKey();

  std::array<uint8_t, 32> GetCrossUserSharingRawPublicKey() const;
  void SelectPrimaryCrossUserSharingKeyVersion(uint32_t version);

  // Cryptographer implementation.
  bool CanEncrypt() const override;
  bool CanDecrypt(const sync_pb::EncryptedData& encrypted) const override;
  std::string GetPrimaryEncryptionKeyName() const override;
  bool EncryptString(const std::string& decrypted,
                     sync_pb::EncryptedData* encrypted) const override;
  bool DecryptToString(const sync_pb::EncryptedData& encrypted,
                       std::string* decrypted) const override;
  std::optional<CrossUserSharingAuthEncryptedData>
  AuthEncryptForCrossUserSharing(
      base::span<const uint8_t> plaintext,
      base::span<const uint8_t> recipient_public_key) const override;
  std::optional<std::vector<uint8_t>> AuthDecryptForCrossUserSharing(
      base::span<const uint8_t> encrypted_data,
      base::span<const uint8_t> sender_public_key,
      const uint32_t recipient_key_version) const override;

 private:
  std::set<std::string> known_key_names_;
  // The state with no primary key is encoded with an empty string.
  std::string primary_key_name_;
  CrossUserSharingPublicPrivateKeyPair cross_user_sharing_key_pair_ =
      CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair();
  uint32_t cross_user_sharing_key_version_ = 0;
};

}  // namespace syncer

#endif  // COMPONENTS_SYNC_TEST_FAKE_CRYPTOGRAPHER_H_
