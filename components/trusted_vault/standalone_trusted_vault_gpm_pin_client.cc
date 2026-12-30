// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/standalone_trusted_vault_gpm_pin_client.h"

#include <utility>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/standalone_trusted_vault_frontend.h"

namespace trusted_vault {

StandaloneTrustedVaultGpmPinClient::StandaloneTrustedVaultGpmPinClient(
    scoped_refptr<StandaloneTrustedVaultFrontend> frontend)
    : frontend_(std::move(frontend)) {
  CHECK(frontend_);
}

StandaloneTrustedVaultGpmPinClient::~StandaloneTrustedVaultGpmPinClient() =
    default;

void StandaloneTrustedVaultGpmPinClient::GetCachedPinState(
    const CoreAccountInfo& account_info,
    GetCachedPinStateCallback callback) {
  CHECK(callback);
  frontend_->GetCachedGpmPinState(account_info, std::move(callback));
}

}  // namespace trusted_vault
