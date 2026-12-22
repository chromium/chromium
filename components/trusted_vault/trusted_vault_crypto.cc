// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/trusted_vault_crypto.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "components/trusted_vault/securebox.h"
#include "crypto/aead.h"
#include "crypto/hash.h"
#include "crypto/hmac.h"
#include "crypto/random.h"

namespace trusted_vault {

namespace {

const size_t kHMACDigestLength = 32;
const uint8_t kWrappedKeyHeader[] = {'V', '1', ' ', 's', 'h', 'a', 'r',
                                     'e', 'd', '_', 'k', 'e', 'y'};
constexpr size_t kProductKeyIvSize = 12;

std::optional<crypto::aead::Algorithm> GetProductKeyAeadAlgorithm(
    base::span<const uint8_t> domain_key) {
  const bool is_aes_128 =
      domain_key.size() == crypto::aead::KeySizeFor(crypto::aead::AES_128_GCM);
  const bool is_aes_256 =
      domain_key.size() == crypto::aead::KeySizeFor(crypto::aead::AES_256_GCM);
  if ((!is_aes_128 && !is_aes_256) ||
      std::ranges::all_of(domain_key, [](uint8_t byte) { return byte == 0; })) {
    // Reject unsupported lengths and all-zero keys (including the constant
    // trusted vault key).
    return std::nullopt;
  }
  return is_aes_128 ? crypto::aead::AES_128_GCM : crypto::aead::AES_256_GCM;
}

}  // namespace

std::optional<std::vector<uint8_t>> DecryptTrustedVaultWrappedKey(
    const SecureBoxPrivateKey& private_key,
    base::span<const uint8_t> wrapped_key) {
  return private_key.Decrypt(
      /*shared_secret=*/base::span<const uint8_t>(), kWrappedKeyHeader,
      /*encrypted_payload=*/wrapped_key);
}

std::vector<uint8_t> ComputeTrustedVaultWrappedKey(
    const SecureBoxPublicKey& public_key,
    base::span<const uint8_t> trusted_vault_key) {
  return public_key.Encrypt(
      /*shared_secret=*/base::span<const uint8_t>(), kWrappedKeyHeader,
      /*payload=*/trusted_vault_key);
}

std::array<uint8_t, crypto::hash::kSha256Size> ComputeMemberProof(
    const SecureBoxPublicKey& key,
    base::span<const uint8_t> trusted_vault_key) {
  return crypto::hmac::SignSha256(trusted_vault_key, key.ExportToBytes());
}

bool VerifyMemberProof(const SecureBoxPublicKey& key,
                       base::span<const uint8_t> trusted_vault_key,
                       base::span<const uint8_t> member_proof) {
  auto proof = member_proof.to_fixed_extent<kHMACDigestLength>();
  if (!proof) {
    return false;
  }
  return crypto::hmac::VerifySha256(trusted_vault_key, key.ExportToBytes(),
                                    *proof);
}

std::vector<uint8_t> ComputeRotationProof(
    const std::vector<uint8_t>& trusted_vault_key,
    const std::vector<uint8_t>& prev_trusted_vault_key) {
  // This constant payload is added because of crbug.com/192545331, and to stay
  // consistent with rotation proof computation on other platforms.
  // The payload is irrelevant for validating the rotation proof.
  const uint8_t kPayload[] = {0x00};
  return SecureBoxSymmetricEncrypt(
      /*shared_secret=*/prev_trusted_vault_key,
      /*header=*/trusted_vault_key,
      /*payload=*/kPayload);
}

bool VerifyRotationProof(const std::vector<uint8_t>& trusted_vault_key,
                         const std::vector<uint8_t>& prev_trusted_vault_key,
                         const std::vector<uint8_t>& rotation_proof) {
  return SecureBoxSymmetricDecrypt(
             /*shared_secret=*/prev_trusted_vault_key,
             /*header=*/trusted_vault_key, /*encrypted_payload=*/rotation_proof)
      .has_value();
}

std::optional<std::vector<uint8_t>> WrapProductKey(
    base::span<const uint8_t> domain_key,
    base::span<const uint8_t> product_key) {
  if (product_key.empty()) {
    return std::nullopt;
  }
  std::optional<crypto::aead::Algorithm> algorithm =
      GetProductKeyAeadAlgorithm(domain_key);
  if (!algorithm.has_value()) {
    return std::nullopt;
  }

  std::array<uint8_t, kProductKeyIvSize> iv =
      crypto::RandBytesAsArray<kProductKeyIvSize>();
  std::vector<uint8_t> ciphertext =
      crypto::aead::Seal(*algorithm, domain_key, product_key, iv,
                         /*associated_data=*/{});

  std::vector<uint8_t> wrapped;
  wrapped.reserve(iv.size() + ciphertext.size());
  wrapped.insert(wrapped.end(), iv.begin(), iv.end());
  wrapped.insert(wrapped.end(), ciphertext.begin(), ciphertext.end());
  return wrapped;
}

std::optional<std::vector<uint8_t>> UnwrapProductKey(
    base::span<const uint8_t> domain_key,
    base::span<const uint8_t> wrapped_product_key) {
  if (wrapped_product_key.size() <= kProductKeyIvSize) {
    return std::nullopt;
  }
  std::optional<crypto::aead::Algorithm> algorithm =
      GetProductKeyAeadAlgorithm(domain_key);
  if (!algorithm.has_value()) {
    return std::nullopt;
  }

  base::span<const uint8_t> iv = wrapped_product_key.first<kProductKeyIvSize>();
  base::span<const uint8_t> ciphertext =
      wrapped_product_key.subspan<kProductKeyIvSize>();
  std::optional<std::vector<uint8_t>> plaintext =
      crypto::aead::Open(*algorithm, domain_key, ciphertext, iv,
                         /*associated_data=*/{});
  if (!plaintext.has_value() || plaintext->empty()) {
    return std::nullopt;
  }
  return plaintext;
}

}  // namespace trusted_vault
