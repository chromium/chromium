// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_GPM_PIN_CLIENT_H_
#define COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_GPM_PIN_CLIENT_H_

#include <optional>

#include "base/functional/callback_forward.h"
#include "base/types/expected.h"
#include "components/trusted_vault/gpm_pin_state.h"

struct CoreAccountInfo;

namespace trusted_vault {

// UI-thread interface for accessing Google Password Manager (GPM) PIN state
// managed by Trusted Vault.
//
// Callbacks are never run synchronously and are invoked on the caller's
// sequence.
class TrustedVaultGpmPinClient {
 public:
  // Reason a cached GPM PIN state read could not determine whether a PIN is
  // cached.
  enum class CachedPinStateError {
    // The requested account is empty or not the current primary account.
    kNotPrimaryAccount,
    // Local GPM PIN storage is unavailable (e.g. legacy storage is active or
    // there is no Trusted Vault connection).
    kStorageUnavailable,
  };

  // Outcome of reading cached GPM PIN state without contacting the server:
  // - `GpmPinState`: a valid cached PIN is present for the primary account.
  // - `std::nullopt`: storage is available and confirmed no valid PIN is
  //   cached.
  // - `CachedPinStateError`: the cached state could not be determined.
  using GetCachedPinStateResult =
      base::expected<std::optional<GpmPinState>, CachedPinStateError>;

  using GetCachedPinStateCallback =
      base::OnceCallback<void(GetCachedPinStateResult)>;

  TrustedVaultGpmPinClient() = default;
  TrustedVaultGpmPinClient(const TrustedVaultGpmPinClient&) = delete;
  TrustedVaultGpmPinClient& operator=(const TrustedVaultGpmPinClient&) = delete;
  virtual ~TrustedVaultGpmPinClient() = default;

  // Asynchronously retrieves the locally cached GPM PIN state for
  // `account_info` without contacting the server. Invokes `callback` with
  // `std::nullopt` if storage is available and no valid cached PIN state is
  // stored, or `CachedPinStateError` if `account_info` is not the current
  // primary account or storage is unavailable.
  //
  // `callback` is never run synchronously.
  virtual void GetCachedPinState(const CoreAccountInfo& account_info,
                                 GetCachedPinStateCallback callback) = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_GPM_PIN_CLIENT_H_
