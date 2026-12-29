// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_GPM_PIN_DATA_SERIALIZATION_H_
#define COMPONENTS_TRUSTED_VAULT_GPM_PIN_DATA_SERIALIZATION_H_

#include <optional>

#include "components/trusted_vault/gpm_pin_state.h"
#include "crypto/process_bound_string.h"

namespace trusted_vault_pb {
class GpmPinData;
}  // namespace trusted_vault_pb

namespace trusted_vault {

// Parses and validates persisted `GpmPinData` metadata together with its
// separately protected `scrypt_hash` into a `GpmPinState`. Returns
// `std::nullopt` if required fields are missing or invalid. `failed_attempts`
// values above `GpmPinState::kMaxFailedAttempts` are clamped.
std::optional<GpmPinState> ParseGpmPinDataFromProto(
    const trusted_vault_pb::GpmPinData& pin_data,
    crypto::ProcessBoundString scrypt_hash);

// Serializes a `GpmPinState`'s non-secret metadata into a `GpmPinData` proto,
// leaving `scrypt_hash` unset so callers keep the hash protected in a
// `ProcessBoundString` until disk write. CHECKs that `state` has a valid
// scrypt hash size, non-empty salt, valid scrypt difficulty, and non-negative
// `failed_attempts` (clamping values above `GpmPinState::kMaxFailedAttempts`).
trusted_vault_pb::GpmPinData SerializeGpmPinStateToProto(
    const GpmPinState& state);

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_GPM_PIN_DATA_SERIALIZATION_H_
