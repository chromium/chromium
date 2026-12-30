// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_STANDALONE_TRUSTED_VAULT_GPM_PIN_CLIENT_H_
#define COMPONENTS_TRUSTED_VAULT_STANDALONE_TRUSTED_VAULT_GPM_PIN_CLIENT_H_

#include "base/memory/scoped_refptr.h"
#include "components/trusted_vault/trusted_vault_gpm_pin_client.h"

struct CoreAccountInfo;

namespace trusted_vault {

class StandaloneTrustedVaultFrontend;

// Standalone implementation of `TrustedVaultGpmPinClient` backed by a shared
// `StandaloneTrustedVaultFrontend`.
class StandaloneTrustedVaultGpmPinClient : public TrustedVaultGpmPinClient {
 public:
  explicit StandaloneTrustedVaultGpmPinClient(
      scoped_refptr<StandaloneTrustedVaultFrontend> frontend);
  StandaloneTrustedVaultGpmPinClient(
      const StandaloneTrustedVaultGpmPinClient&) = delete;
  StandaloneTrustedVaultGpmPinClient& operator=(
      const StandaloneTrustedVaultGpmPinClient&) = delete;
  ~StandaloneTrustedVaultGpmPinClient() override;

  // TrustedVaultGpmPinClient implementation:
  void GetCachedPinState(const CoreAccountInfo& account_info,
                         GetCachedPinStateCallback callback) override;

 private:
  const scoped_refptr<StandaloneTrustedVaultFrontend> frontend_;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_STANDALONE_TRUSTED_VAULT_GPM_PIN_CLIENT_H_
