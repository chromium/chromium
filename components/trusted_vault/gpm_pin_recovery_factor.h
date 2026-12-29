// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_GPM_PIN_RECOVERY_FACTOR_H_
#define COMPONENTS_TRUSTED_VAULT_GPM_PIN_RECOVERY_FACTOR_H_

#include <optional>

#include "base/functional/callback_forward.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"

namespace trusted_vault {

struct GpmPinState;
struct HashedGpmPin;

// Interface for managing the Google Password Manager (GPM) PIN state in local
// Trusted Vault storage, tracking the local failed-attempt counter, syncing PIN
// state from the Security Domain Service (SDS), and uploading new hashed PINs
// to Vault and SDS for a single primary account.
//
// Interactive PIN hashing and verification live in `webauthn::GpmPinService`.
// Does not implement `LocalRecoveryFactor` yet because GPM PIN recovery is
// interactive via MagicArch and only registered in
// `SecurityDomainId::kPasskeys` today.
//
// All operations must be performed on the same sequence as
// `StandaloneTrustedVaultBackend`, and callbacks are never run synchronously.
class GpmPinRecoveryFactor {
 public:
  // Result status of `FetchPinState()`.
  enum class FetchPinStatus {
    // A usable PIN was fetched from SDS (or loaded from local cache when
    // offline); `state` is populated.
    kPinSet,
    // The account has no GPM PIN registered.
    kNoPin,
    // PIN state could not be determined (e.g. SDS unreachable with no local
    // cache, or missing passkey domain keys).
    kError,
  };

  using FetchPinStateCallback =
      base::OnceCallback<void(FetchPinStatus status,
                              std::optional<GpmPinState> state)>;
  using UploadPinCallback = base::OnceCallback<void(bool success)>;

  GpmPinRecoveryFactor() = default;
  GpmPinRecoveryFactor(const GpmPinRecoveryFactor&) = delete;
  GpmPinRecoveryFactor& operator=(const GpmPinRecoveryFactor&) = delete;
  virtual ~GpmPinRecoveryFactor() = default;

  // Returns the primary account's cached PIN state without contacting SDS,
  // `std::nullopt` if storage is available and there is no valid cached PIN, or
  // `GpmPinStorage::Error::kStorageUnavailable` if local GPM PIN storage is
  // unavailable.
  virtual GpmPinStorage::ReadResult GetCachedPinState() const = 0;

  // Fetches the latest GPM PIN member from SDS, unwraps it with the `kPasskeys`
  // domain secret, updates local storage (preserving `failed_attempts` if the
  // hashed PIN is unchanged), and returns the resulting `GpmPinState`. Falls
  // back to cached local state if SDS is unreachable.
  virtual void FetchPinState(FetchPinStateCallback callback) = 0;

  // Uploads a double-wrapped Folsom `Vault` entry, registers the GPM PIN member
  // on SDS, and persists `hashed_pin` locally with `failed_attempts` reset to
  // 0.
  virtual void UploadPin(HashedGpmPin hashed_pin,
                         UploadPinCallback callback) = 0;

  // Increments the consecutive failed local verification counter (clamped to
  // `GpmPinState::kMaxFailedAttempts`) and returns the updated count.
  virtual int RecordFailedAttempt() = 0;

  // Resets the consecutive failed local verification counter to 0.
  virtual void ResetFailedAttempts() = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_GPM_PIN_RECOVERY_FACTOR_H_
