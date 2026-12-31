// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_GPM_PIN_STATE_H_
#define COMPONENTS_TRUSTED_VAULT_GPM_PIN_STATE_H_

// Shared value types representing a Google Password Manager (GPM) PIN's
// scrypt-derived hash, format, and local failed-attempt state. Kept separate
// from `GpmPinRecoveryFactor` so storage, frontend, client, and higher-level
// `//chrome/browser/webauthn` layers can exchange PIN metadata without
// depending on the recovery-factor implementation interface. Raw PINs never
// enter `//components/trusted_vault`.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "crypto/process_bound_string.h"

namespace trusted_vault {

// Format of the user's GPM PIN, used to select the PIN entry UI and validate
// input.
enum class GpmPinForm {
  // Fixed 6-digit numeric PIN.
  kSixDigits,
  // Alphanumeric PIN of arbitrary length.
  kArbitrary,
};

// The scrypt-derived hash of a GPM PIN together with the KDF and format
// parameters needed by `webauthn::GpmPinService` to recompute the hash when
// verifying a user's PIN entry, or by `GpmPinRecoveryFactor` to wrap and upload
// a newly set PIN. The raw PIN itself never enters
// `//components/trusted_vault`.
struct HashedGpmPin {
  // Expected scrypt hash output length and supported scrypt cost (`N`) range,
  // matching `webauthn::VerifyGpmPinSlowly()` (power-of-two cost fitting within
  // 256 MiB for r=8, p=1).
  static constexpr size_t kScryptHashSize = 32;
  static constexpr int kMinScryptDifficulty = 2;
  static constexpr int kMaxScryptDifficulty = 1 << 17;

  HashedGpmPin(crypto::ProcessBoundString scrypt_hash,
               std::vector<uint8_t> hash_salt,
               int hash_difficulty,
               GpmPinForm pin_form);
  HashedGpmPin(const HashedGpmPin&) = delete;
  HashedGpmPin& operator=(const HashedGpmPin&) = delete;
  HashedGpmPin(HashedGpmPin&&) noexcept;
  HashedGpmPin& operator=(HashedGpmPin&&) noexcept;
  ~HashedGpmPin();

  // Returns true if `hash_difficulty` is a power of two within
  // [`kMinScryptDifficulty`, `kMaxScryptDifficulty`].
  static bool IsValidScryptDifficulty(int hash_difficulty);

  HashedGpmPin Clone() const;

  crypto::ProcessBoundString scrypt_hash;
  std::vector<uint8_t> hash_salt;
  int hash_difficulty = 0;
  GpmPinForm pin_form = GpmPinForm::kSixDigits;
};

// Current GPM PIN state for an account: the unwrapped `HashedGpmPin` synced
// from SDS (or cached locally) together with the local consecutive
// failed-attempt counter.
struct GpmPinState {
  // Maximum consecutive failed local PIN verification attempts before the PIN
  // is locked locally.
  static constexpr int kMaxFailedAttempts = 5;

  explicit GpmPinState(HashedGpmPin hashed_pin, int failed_attempts = 0);
  GpmPinState(const GpmPinState&) = delete;
  GpmPinState& operator=(const GpmPinState&) = delete;
  GpmPinState(GpmPinState&&) noexcept;
  GpmPinState& operator=(GpmPinState&&) noexcept;
  ~GpmPinState();

  GpmPinState Clone() const;
  bool IsLocked() const;

  HashedGpmPin hashed_pin;
  int failed_attempts = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_GPM_PIN_STATE_H_
