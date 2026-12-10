// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/reporting/encryption/primitives.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "base/check_op.h"
#include "base/strings/string_view_util.h"
#include "crypto/aead.h"
#include "crypto/hash.h"
#include "crypto/kdf.h"
#include "crypto/kex.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"

namespace reporting {

bool ComputeSharedSecret(base::span<const uint8_t, kKeySize> peer_public_value,
                         base::span<uint8_t, kKeySize> shared_secret,
                         base::span<uint8_t, kKeySize> generated_public_value) {
  // Generate new pair of private key and public value.
  const auto key = crypto::keypair::PrivateKey::GenerateX25519();
  generated_public_value.copy_from(key.ToX25519PublicKey());

  // Compute shared secret.
  const auto peer_key =
      crypto::keypair::PublicKey::FromX25519PublicKey(peer_public_value);
  return crypto::kex::X25519(peer_key, key, shared_secret);
}

void ProduceSymmetricKey(base::span<const uint8_t, kKeySize> shared_secret,
                         base::span<uint8_t, kKeySize> symmetric_key) {
  // Produce symmetric key from shared secret using HKDF.
  // Since the original keys were only used once, no salt and context is needed.
  // Since the keys above are only used once, no salt and context is provided.
  crypto::kdf::Hkdf(crypto::hash::kSha256, shared_secret, /*salt=*/{},
                    /*info=*/{}, symmetric_key);
}

bool PerformSymmetricEncryption(base::span<const uint8_t, kKeySize> key,
                                std::string_view input_data,
                                std::string* output_data) {
  // Encrypt the data with symmetric key using AEAD interface.
  CHECK_EQ(kKeySize, crypto::aead::KeySizeFor(crypto::aead::CHACHA20_POLY1305));
  CHECK_EQ(kNonceSize,
           crypto::aead::NonceSizeFor(crypto::aead::CHACHA20_POLY1305));

  // Set nonce to 0s, since a symmetric key is only used once.
  // Note: if we ever start reusing the same symmetric key, we will need
  // to generate new nonce for every record and transfer it to the peer.
  std::array<uint8_t, kNonceSize> nonce = {0};

  std::vector<uint8_t> ciphertext = crypto::aead::Seal(
      crypto::aead::CHACHA20_POLY1305, key, base::as_byte_span(input_data),
      nonce, /*associated_data=*/{});

  *output_data = std::string(base::as_string_view(ciphertext));
  // Success. Attach nonce at the head, for compatibility with Tink.
  output_data->insert(0, base::as_string_view(nonce));
  return true;
}

bool VerifySignature(base::span<const uint8_t, kKeySize> verification_key,
                     std::string_view message,
                     base::span<const uint8_t, kSignatureSize> signature) {
  // Verify message
  const auto key =
      crypto::keypair::PublicKey::FromEd25519PublicKey(verification_key);
  return crypto::sign::Verify(crypto::sign::ED25519, key,
                              base::as_byte_span(message), signature);
}

}  // namespace reporting
