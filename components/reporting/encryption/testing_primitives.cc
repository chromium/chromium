// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/reporting/encryption/testing_primitives.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "base/check_op.h"
#include "base/strings/string_view_util.h"
#include "components/reporting/encryption/primitives.h"
#include "crypto/aead.h"
#include "crypto/kex.h"
#include "crypto/keypair.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace reporting {
namespace test {

void GenerateEncryptionKeyPair(base::span<uint8_t, kKeySize> private_key,
                               base::span<uint8_t, kKeySize> public_value) {
  const auto key = crypto::keypair::PrivateKey::GenerateX25519();
  private_key.copy_from(key.ToX25519PrivateKey());
  public_value.copy_from(key.ToX25519PublicKey());
}

void RestoreSharedSecret(base::span<const uint8_t, kKeySize> private_key,
                         base::span<const uint8_t, kKeySize> peer_public_value,
                         base::span<uint8_t, kKeySize> shared_secret) {
  const auto priv =
      crypto::keypair::PrivateKey::FromX25519PrivateKey(private_key);
  const auto pub =
      crypto::keypair::PublicKey::FromX25519PublicKey(peer_public_value);
  ASSERT_TRUE(crypto::kex::X25519(pub, priv, shared_secret));
}

void PerformSymmetricDecryption(base::span<const uint8_t, kKeySize> key,
                                std::string_view input_data,
                                std::string* output_data) {
  // Decrypt the data with symmetric key using AEAD interface.
  CHECK_EQ(kKeySize, crypto::aead::KeySizeFor(crypto::aead::CHACHA20_POLY1305));
  CHECK_EQ(kNonceSize,
           crypto::aead::NonceSizeFor(crypto::aead::CHACHA20_POLY1305));

  // Get nonce at the head of input_data.
  std::string_view nonce = input_data.substr(0, kNonceSize);

  // Decrypt collected record.
  std::optional<std::vector<uint8_t>> decrypted =
      crypto::aead::Open(crypto::aead::CHACHA20_POLY1305, key,
                         base::as_byte_span(input_data.substr(kNonceSize)),
                         base::as_byte_span(nonce), /*associated_data=*/{});

  ASSERT_TRUE(decrypted.has_value());
  *output_data = std::string(base::as_string_view(*decrypted));
}

}  // namespace test
}  // namespace reporting
