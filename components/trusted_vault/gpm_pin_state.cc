// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/gpm_pin_state.h"

#include <bit>
#include <cstdint>
#include <utility>
#include <vector>

#include "crypto/process_bound_string.h"

namespace trusted_vault {

HashedGpmPin::HashedGpmPin(crypto::ProcessBoundString scrypt_hash,
                           std::vector<uint8_t> hash_salt,
                           int hash_difficulty,
                           GpmPinForm pin_form)
    : scrypt_hash(std::move(scrypt_hash)),
      hash_salt(std::move(hash_salt)),
      hash_difficulty(hash_difficulty),
      pin_form(pin_form) {}

HashedGpmPin::HashedGpmPin(HashedGpmPin&&) noexcept = default;

HashedGpmPin& HashedGpmPin::operator=(HashedGpmPin&&) noexcept = default;

HashedGpmPin::~HashedGpmPin() = default;

// static
bool HashedGpmPin::IsValidScryptDifficulty(int hash_difficulty) {
  return hash_difficulty >= kMinScryptDifficulty &&
         hash_difficulty <= kMaxScryptDifficulty &&
         std::has_single_bit(static_cast<uint64_t>(hash_difficulty));
}

HashedGpmPin HashedGpmPin::Clone() const {
  return HashedGpmPin(scrypt_hash, hash_salt, hash_difficulty, pin_form);
}

GpmPinState::GpmPinState(HashedGpmPin hashed_pin, int failed_attempts)
    : hashed_pin(std::move(hashed_pin)), failed_attempts(failed_attempts) {}

GpmPinState::GpmPinState(GpmPinState&&) noexcept = default;

GpmPinState& GpmPinState::operator=(GpmPinState&&) noexcept = default;

GpmPinState::~GpmPinState() = default;

GpmPinState GpmPinState::Clone() const {
  return GpmPinState(hashed_pin.Clone(), failed_attempts);
}

bool GpmPinState::IsLocked() const {
  return failed_attempts >= kMaxFailedAttempts;
}

}  // namespace trusted_vault
