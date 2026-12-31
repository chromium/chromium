// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/gpm_pin_crypto.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <vector>

#include "base/containers/span.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "crypto/aead.h"
#include "crypto/hash.h"
#include "crypto/kdf.h"
#include "crypto/random.h"
#include "crypto/secure_util.h"

namespace trusted_vault {

namespace {

constexpr size_t kGpmPinDerivedKeySize = 32;
constexpr size_t kGpmPinNonceSize = 12;
constexpr size_t kGpmPinTagSize = 16;

void DerivePinDataKey(base::span<const uint8_t> passkeys_domain_key,
                      base::span<uint8_t, kGpmPinDerivedKeySize> out_key) {
  static constexpr char kKeyPurposePinDataKey[] =
      "KeychainApplicationKey:chrome:GPM PIN data wrapping key";
  crypto::kdf::Hkdf(crypto::hash::kSha256, passkeys_domain_key,
                    /*salt=*/base::span<const uint8_t>(),
                    base::byte_span_from_cstring(kKeyPurposePinDataKey),
                    out_key);
}

}  // namespace

std::vector<uint8_t> EncryptGpmPinPayload(
    base::span<const uint8_t> passkeys_domain_key,
    base::span<const uint8_t> plaintext) {
  std::array<uint8_t, kGpmPinDerivedKeySize> derived_key = {};
  DerivePinDataKey(passkeys_domain_key, derived_key);
  const std::array<uint8_t, kGpmPinNonceSize> nonce =
      crypto::RandBytesAsArray<kGpmPinNonceSize>();
  std::vector<uint8_t> wrapped = crypto::aead::Seal(
      crypto::aead::AES_256_GCM, derived_key, plaintext, nonce,
      /*associated_data=*/base::span<const uint8_t>());
  crypto::SecureZeroBuffer(derived_key);
  wrapped.insert(wrapped.begin(), nonce.begin(), nonce.end());
  return wrapped;
}

std::optional<std::vector<uint8_t>> DecryptGpmPinPayload(
    base::span<const std::vector<uint8_t>> passkeys_domain_keys,
    base::span<const uint8_t> wrapped_payload) {
  if (wrapped_payload.size() < kGpmPinNonceSize + 1 + kGpmPinTagSize) {
    return std::nullopt;
  }

  const auto [nonce, ciphertext] = wrapped_payload.split_at<kGpmPinNonceSize>();
  const std::vector<uint8_t> constant_key = GetConstantTrustedVaultKey();

  for (const std::vector<uint8_t>& domain_key :
       std::views::reverse(passkeys_domain_keys)) {
    if (domain_key.empty() || domain_key == constant_key) {
      continue;
    }
    std::array<uint8_t, kGpmPinDerivedKeySize> derived_key = {};
    DerivePinDataKey(domain_key, derived_key);
    std::optional<std::vector<uint8_t>> plaintext = crypto::aead::Open(
        crypto::aead::AES_256_GCM, derived_key, ciphertext, nonce,
        /*associated_data=*/base::span<const uint8_t>());
    crypto::SecureZeroBuffer(derived_key);
    if (plaintext.has_value()) {
      return plaintext;
    }
  }
  return std::nullopt;
}

}  // namespace trusted_vault
