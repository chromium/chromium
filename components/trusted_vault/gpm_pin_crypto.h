// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_GPM_PIN_CRYPTO_H_
#define COMPONENTS_TRUSTED_VAULT_GPM_PIN_CRYPTO_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/span.h"

namespace trusted_vault {

// Encrypts a Google Password Manager (GPM) PIN `plaintext` payload (typically
// an encoded CBOR map) with an AES-256-GCM key derived via HKDF-SHA256 from
// `passkeys_domain_key`, returning
// `nonce (12 bytes) || ciphertext || tag (16 bytes)`.
//
// Does not validate `passkeys_domain_key` or `plaintext` (silently accepts
// empty `plaintext`, empty keys, or `GetConstantTrustedVaultKey()` to preserve
// existing `EnclaveManager` behavior). Callers must validate that
// `passkeys_domain_key` is a valid non-constant domain key and `plaintext` is
// non-empty for the output to be decryptable by `DecryptGpmPinPayload()`.
std::vector<uint8_t> EncryptGpmPinPayload(
    base::span<const uint8_t> passkeys_domain_key,
    base::span<const uint8_t> plaintext);

// Decrypts a GPM PIN payload produced by `EncryptGpmPinPayload()` using
// `passkeys_domain_keys`. `passkeys_domain_keys` must be ordered from oldest to
// newest; keys are tried in reverse order (newest to oldest), skipping empty
// keys and the constant trusted vault key (`GetConstantTrustedVaultKey()`).
// Returns `std::nullopt` if `wrapped_payload` is too short to contain a nonce,
// at least one byte of plaintext, and a GCM tag, or if decryption fails for
// every key. Callers should wipe the returned buffer with
// `crypto::SecureZeroBuffer()` once parsed.
std::optional<std::vector<uint8_t>> DecryptGpmPinPayload(
    base::span<const std::vector<uint8_t>> passkeys_domain_keys,
    base::span<const uint8_t> wrapped_payload);

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_GPM_PIN_CRYPTO_H_
