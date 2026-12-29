// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_GPM_PIN_RECOVERY_FACTOR_IMPL_H_
#define COMPONENTS_TRUSTED_VAULT_GPM_PIN_RECOVERY_FACTOR_IMPL_H_

#include "base/memory/raw_ref.h"
#include "components/trusted_vault/gpm_pin_recovery_factor.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "google_apis/gaia/gaia_id.h"

struct CoreAccountInfo;

namespace trusted_vault {

struct HashedGpmPin;
class KeyStorage;
class RecoveryKeyStoreConnection;
class TrustedVaultConnection;

// Production implementation of `GpmPinRecoveryFactor` used on
// `StandaloneTrustedVaultBackend`'s sequence.
//
// TODO(crbug.com/570170982): Implement failed-attempt tracking, SDS sync, Vault
// upload, and periodic Vault cohort renewal.
class GpmPinRecoveryFactorImpl : public GpmPinRecoveryFactor {
 public:
  // `pin_storage` and `key_storage` must not be null and must outlive this
  // object. `connection` and `recovery_key_store_connection` may be null if
  // network operations are disabled; if non-null, they must outlive this
  // object.
  GpmPinRecoveryFactorImpl(
      const CoreAccountInfo& primary_account,
      GpmPinStorage* pin_storage,
      KeyStorage* key_storage,
      TrustedVaultConnection* connection,
      RecoveryKeyStoreConnection* recovery_key_store_connection);
  GpmPinRecoveryFactorImpl(const GpmPinRecoveryFactorImpl&) = delete;
  GpmPinRecoveryFactorImpl& operator=(const GpmPinRecoveryFactorImpl&) = delete;
  ~GpmPinRecoveryFactorImpl() override;

  // GpmPinRecoveryFactor:
  GpmPinStorage::ReadResult GetCachedPinState() const override;
  void FetchPinState(FetchPinStateCallback callback) override;
  void UploadPin(HashedGpmPin hashed_pin, UploadPinCallback callback) override;
  int RecordFailedAttempt() override;
  void ResetFailedAttempts() override;

 private:
  const GaiaId gaia_id_;
  const raw_ref<GpmPinStorage> pin_storage_;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_GPM_PIN_RECOVERY_FACTOR_IMPL_H_
