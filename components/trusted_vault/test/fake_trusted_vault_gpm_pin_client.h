// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TEST_FAKE_TRUSTED_VAULT_GPM_PIN_CLIENT_H_
#define COMPONENTS_TRUSTED_VAULT_TEST_FAKE_TRUSTED_VAULT_GPM_PIN_CLIENT_H_

#include <map>
#include <optional>

#include "components/trusted_vault/gpm_pin_state.h"
#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"
#include "google_apis/gaia/gaia_id.h"

struct CoreAccountInfo;

namespace trusted_vault {

// Fake in-memory implementation of `TrustedVaultGpmPinClient` that always
// invokes callbacks asynchronously on the current sequence.
class FakeTrustedVaultGpmPinClient : public TrustedVaultGpmPinClient {
 public:
  FakeTrustedVaultGpmPinClient();
  FakeTrustedVaultGpmPinClient(const FakeTrustedVaultGpmPinClient&) = delete;
  FakeTrustedVaultGpmPinClient& operator=(const FakeTrustedVaultGpmPinClient&) =
      delete;
  ~FakeTrustedVaultGpmPinClient() override;

  // Sets (or clears when `state` is `std::nullopt`) the cached PIN state
  // returned for `gaia_id`. Clears any error override previously set for
  // `gaia_id`.
  void SetCachedPinState(const GaiaId& gaia_id,
                         std::optional<GpmPinState> state);

  // Forces `GetCachedPinState()` for `gaia_id` to return `error` (or clears the
  // override when `error` is `std::nullopt`).
  void SetCachedPinStateError(const GaiaId& gaia_id,
                              std::optional<CachedPinStateError> error);

  int get_cached_pin_state_call_count() const {
    return get_cached_pin_state_call_count_;
  }

  // TrustedVaultGpmPinClient implementation:
  void GetCachedPinState(const CoreAccountInfo& account_info,
                         GetCachedPinStateCallback callback) override;

 private:
  std::map<GaiaId, GpmPinState> cached_pin_states_;
  std::map<GaiaId, CachedPinStateError> cached_pin_state_errors_;
  int get_cached_pin_state_call_count_ = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TEST_FAKE_TRUSTED_VAULT_GPM_PIN_CLIENT_H_
