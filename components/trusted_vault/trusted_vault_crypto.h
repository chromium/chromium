// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_CRYPTO_H_
#define COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_CRYPTO_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "components/trusted_vault/securebox.h"
#include "crypto/hash.h"

namespace trusted_vault {

class SecureBoxPrivateKey;
class SecureBoxPublicKey;

// Decrypts |wrapped_key| using securebox. Returns decrypted key if successful
// and std::nullopt otherwise.
std::optional<std::vector<uint8_t>> DecryptTrustedVaultWrappedKey(
    const SecureBoxPrivateKey& private_key,
    base::span<const uint8_t> wrapped_key);

// Encrypts |trusted_vault_key| using securebox.
std::vector<uint8_t> ComputeTrustedVaultWrappedKey(
    const SecureBoxPublicKey& public_key,
    base::span<const uint8_t> trusted_vault_key);

// Signs |key| with |trusted_vault_key| using HMAC-SHA-256.
std::array<uint8_t, crypto::hash::kSha256Size> ComputeMemberProof(
    const SecureBoxPublicKey& key,
    base::span<const uint8_t> trusted_vault_key);

// Returns whether |member_proof| is |key| signed with |trusted_vault_key|.
bool VerifyMemberProof(const SecureBoxPublicKey& key,
                       base::span<const uint8_t> trusted_vault_key,
                       base::span<const uint8_t> member_proof);

// Signs |trusted_vault_key| with |prev_trusted_vault_key| using SecureBox
// symmetric encryption.
std::vector<uint8_t> ComputeRotationProof(
    const std::vector<uint8_t>& trusted_vault_key,
    const std::vector<uint8_t>& prev_trusted_vault_key);

// Returns whether |rotation_proof| is |trusted_vault_key| signed with
// |prev_trusted_vault_key|.
bool VerifyRotationProof(const std::vector<uint8_t>& trusted_vault_key,
                         const std::vector<uint8_t>& prev_trusted_vault_key,
                         const std::vector<uint8_t>& rotation_proof);

// Encrypts `product_key` using AES-GCM with `domain_key` (16 or 32 bytes) and
// a random 12-byte IV, returning `[12-byte IV || ciphertext || 16-byte tag]`
// with empty AAD. Returns `std::nullopt` if `product_key` is empty or
// `domain_key` has an unsupported length or is all zeros.
std::optional<std::vector<uint8_t>> WrapProductKey(
    base::span<const uint8_t> domain_key,
    base::span<const uint8_t> product_key);

// Decrypts `wrapped_product_key` (`[12-byte IV || ciphertext || 16-byte tag]`)
// using AES-GCM with `domain_key` (16 or 32 bytes) and empty AAD. Returns
// `std::nullopt` if `domain_key` is invalid, `wrapped_product_key` is too
// short, authentication fails, or the decrypted key is empty.
std::optional<std::vector<uint8_t>> UnwrapProductKey(
    base::span<const uint8_t> domain_key,
    base::span<const uint8_t> wrapped_product_key);

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_CRYPTO_H_
