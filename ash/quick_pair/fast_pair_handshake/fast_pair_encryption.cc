// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/quick_pair/fast_pair_handshake/fast_pair_encryption.h"

#include <algorithm>
#include <array>
#include <optional>

#include "ash/quick_pair/fast_pair_handshake/fast_pair_key_pair.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "chromeos/ash/services/quick_pair/public/cpp/fast_pair_message_type.h"
#include "components/cross_device/logging/logging.h"
#include "crypto/aes_ctr.h"
#include "crypto/hash.h"
#include "crypto/hmac.h"
#include "crypto/kex.h"
#include "crypto/keypair.h"
#include "third_party/boringssl/src/include/openssl/aes.h"

namespace ash {
namespace quick_pair {
namespace fast_pair_encryption {

std::optional<KeyPair> GenerateKeysWithEcdhKeyAgreement(
    const std::string& decoded_public_anti_spoofing) {
  if (decoded_public_anti_spoofing.size() != kPublicKeyByteSize) {
    CD_LOG(WARNING, Feature::FP) << "Expected " << kPublicKeyByteSize
                                 << " byte value for anti-spoofing key. Got:"
                                 << decoded_public_anti_spoofing.size();
    return std::nullopt;
  }

  std::array<uint8_t, kPublicKeyByteSize + 1> peer_point;
  peer_point[0] = 0x04;
  base::span(peer_point)
      .subspan<1>()
      .copy_from(base::as_byte_span(decoded_public_anti_spoofing));
  std::optional<crypto::keypair::PublicKey> peer_key =
      crypto::keypair::PublicKey::FromEcP256Point(peer_point);
  if (!peer_key) {
    CD_LOG(WARNING, Feature::FP)
        << __func__
        << ": Failed to convert Public Anti-Spoofing key to EC_POINT";
    return std::nullopt;
  }

  // Generate the secp256r1 key-pair.
  const auto key = crypto::keypair::PrivateKey::GenerateEcP256();

  // The ultimate goal here is to get a 64-byte public key. We accomplish this
  // by converting the generated public key into the uncompressed X9.62 format,
  // which is 0x04 followed by padded x and y coordinates.
  const std::vector<uint8_t> uncompressed_public_key =
      key.ToUncompressedX962Point();
  CHECK_EQ(uncompressed_public_key.size(), size_t{kPublicKeyByteSize + 1});

  std::array<uint8_t, 32> shared_secret;
  crypto::kex::EcdhP256(*peer_key, key, shared_secret);

  const std::array<uint8_t, crypto::hash::kSha256Size> secret =
      crypto::hash::Sha256(shared_secret);

  // Take first 16 bytes from secret as the private key.
  std::array<uint8_t, kPrivateKeyByteSize> private_key;
  base::span(private_key)
      .copy_from(base::span(secret).first<kPrivateKeyByteSize>());

  // Ignore the first byte since it is 0x04, from the above uncompressed X9 .62
  // format.
  std::array<uint8_t, kPublicKeyByteSize> public_key;
  base::span(public_key)
      .copy_from(base::span(uncompressed_public_key).subspan<1>());

  return KeyPair(private_key, public_key);
}

const std::array<uint8_t, kHmacSizeBytes> GenerateHmacSha256(
    const std::array<uint8_t, kSecretKeySizeBytes>& secret_key,
    std::array<uint8_t, kNonceSizeBytes> nonce,
    const std::vector<uint8_t>& data) {
  std::array<uint8_t, kHmacKeySizeBytes> K = {};
  base::span(K).first<kSecretKeySizeBytes>().copy_from(secret_key);

  crypto::hmac::HmacSigner signer(crypto::hash::kSha256, K);
  signer.Update(nonce);
  signer.Update(data);
  std::array<uint8_t, kHmacSizeBytes> output;
  signer.Finish(output);
  return output;
}

const std::array<uint8_t, kBlockSizeBytes> EncryptBytes(
    const std::array<uint8_t, kBlockSizeBytes>& aes_key_bytes,
    const std::array<uint8_t, kBlockSizeBytes>& bytes_to_encrypt) {
  AES_KEY aes_key;
  int aes_key_was_set = AES_set_encrypt_key(aes_key_bytes.data(),
                                            aes_key_bytes.size() * 8, &aes_key);
  DCHECK(aes_key_was_set == 0) << "Invalid AES key size.";
  std::array<uint8_t, kBlockSizeBytes> encrypted_bytes;
  AES_encrypt(bytes_to_encrypt.data(), encrypted_bytes.data(), &aes_key);
  return encrypted_bytes;
}

const std::vector<uint8_t> EncryptAdditionalData(
    const std::array<uint8_t, kSecretKeySizeBytes>& secret_key,
    std::array<uint8_t, kNonceSizeBytes> nonce,
    const std::vector<uint8_t>& data) {
  if (data.empty()) {
    return {};
  }

  std::array<uint8_t, crypto::aes_ctr::kCounterSize> ivec = {};
  constexpr size_t kNonceOffsetBytes = 8;

  std::vector<uint8_t> encrypted_data(data.size());

  // The Fast Pair Spec AES-CTR version increments the first byte of the
  // initialization vector; the typical AES-CTR algorithm increments the
  // last byte. So, instead of calling AES-CTR once on all of `data`, it is
  // called on each 128-bit block of `data` and the counter is incremented
  // manually.
  size_t bytes_to_encrypt = data.size();
  size_t i = 0;
  while (bytes_to_encrypt > 0) {
    const size_t block_size =
        std::min(bytes_to_encrypt, crypto::aes_ctr::kCounterSize);
    ivec.fill(0);
    base::span(ivec).subspan<kNonceOffsetBytes, kNonceSizeBytes>().copy_from(
        nonce);
    ivec.front() = static_cast<uint8_t>(i);
    const size_t offset = data.size() - bytes_to_encrypt;
    const base::span<const uint8_t> input =
        base::span(data).subspan(offset, block_size);
    base::span<uint8_t> output =
        base::span(encrypted_data).subspan(offset, block_size);
    crypto::aes_ctr::Encrypt(secret_key, ivec, input, output);

    bytes_to_encrypt -= block_size;
    i++;
  }

  CHECK(!bytes_to_encrypt);

  return encrypted_data;
}

}  // namespace fast_pair_encryption
}  // namespace quick_pair
}  // namespace ash
