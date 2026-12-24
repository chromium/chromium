// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/gpm_pin_state.h"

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

GpmPinState::GpmPinState(HashedGpmPin hashed_pin, int failed_attempts)
    : hashed_pin(std::move(hashed_pin)), failed_attempts(failed_attempts) {}

GpmPinState::GpmPinState(GpmPinState&&) noexcept = default;

GpmPinState& GpmPinState::operator=(GpmPinState&&) noexcept = default;

GpmPinState::~GpmPinState() = default;

}  // namespace trusted_vault
