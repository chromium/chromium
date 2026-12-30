// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/test/fake_trusted_vault_gpm_pin_client.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/gpm_pin_state.h"
#include "google_apis/gaia/gaia_id.h"

namespace trusted_vault {
namespace {

GpmPinState ClonePinState(const GpmPinState& state) {
  return GpmPinState(
      HashedGpmPin(state.hashed_pin.scrypt_hash, state.hashed_pin.hash_salt,
                   state.hashed_pin.hash_difficulty, state.hashed_pin.pin_form),
      state.failed_attempts);
}

}  // namespace

FakeTrustedVaultGpmPinClient::FakeTrustedVaultGpmPinClient() = default;

FakeTrustedVaultGpmPinClient::~FakeTrustedVaultGpmPinClient() = default;

void FakeTrustedVaultGpmPinClient::SetCachedPinState(
    const GaiaId& gaia_id,
    std::optional<GpmPinState> state) {
  cached_pin_state_errors_.erase(gaia_id);
  if (state.has_value()) {
    cached_pin_states_.insert_or_assign(gaia_id, std::move(*state));
  } else {
    cached_pin_states_.erase(gaia_id);
  }
}

void FakeTrustedVaultGpmPinClient::SetCachedPinStateError(
    const GaiaId& gaia_id,
    std::optional<CachedPinStateError> error) {
  if (error.has_value()) {
    cached_pin_state_errors_.insert_or_assign(gaia_id, *error);
  } else {
    cached_pin_state_errors_.erase(gaia_id);
  }
}

void FakeTrustedVaultGpmPinClient::GetCachedPinState(
    const CoreAccountInfo& account_info,
    GetCachedPinStateCallback callback) {
  CHECK(callback);
  ++get_cached_pin_state_call_count_;
  GetCachedPinStateResult result = std::nullopt;
  if (const auto err_it = cached_pin_state_errors_.find(account_info.gaia);
      err_it != cached_pin_state_errors_.end()) {
    result = base::unexpected(err_it->second);
  } else if (const auto it = cached_pin_states_.find(account_info.gaia);
             it != cached_pin_states_.end()) {
    result = ClonePinState(it->second);
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), std::move(result)));
}

}  // namespace trusted_vault
