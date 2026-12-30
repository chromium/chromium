// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm_pin_service.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "components/device_event_log/device_event_log.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"

namespace webauthn {

GpmPinService::GpmPinService(
    signin::IdentityManager* identity_manager,
    std::unique_ptr<trusted_vault::TrustedVaultGpmPinClient>
        trusted_vault_gpm_pin_client)
    : identity_manager_(identity_manager),
      trusted_vault_gpm_pin_client_(std::move(trusted_vault_gpm_pin_client)) {}

GpmPinService::~GpmPinService() = default;

void GpmPinService::Shutdown() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  trusted_vault_gpm_pin_client_.reset();
  identity_manager_ = nullptr;
}

void GpmPinService::FetchPinState(const CoreAccountInfo& account,
                                  PinStateCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
}

void GpmPinService::VerifyPin(const CoreAccountInfo& account,
                              GpmPin pin,
                              VerifyPinCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), VerifyPinResult::kError,
                                /*remaining_attempts=*/0));
}

void GpmPinService::SetPin(const CoreAccountInfo& account,
                           GpmPin new_pin,
                           SetPinCallback callback) {
  // TODO(crbug.com/595921399): Replace placeholder implementation that
  // simulates the happy case.
  FIDO_LOG(EVENT) << "GpmPinService::SetPin called";
  CHECK(callback);
  // Reports failure asynchronously after `Shutdown()`, sign-out, or invalid
  // input.
  if (!IsCurrentPrimaryAccount(account) || new_pin->empty()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), /*success=*/false));
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), /*success=*/true));
}

void GpmPinService::HasCachedPin(const CoreAccountInfo& account,
                                 HasCachedPinCallback callback) {
  CHECK(callback);
  if (!trusted_vault_gpm_pin_client_ || !IsCurrentPrimaryAccount(account)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
    return;
  }
  trusted_vault_gpm_pin_client_->GetCachedPinState(
      account, base::BindOnce(&GpmPinService::OnGetCachedPinState,
                              weak_ptr_factory_.GetWeakPtr(), account,
                              std::move(callback)));
}

void GpmPinService::OnGetCachedPinState(
    const CoreAccountInfo& account,
    HasCachedPinCallback callback,
    trusted_vault::TrustedVaultGpmPinClient::GetCachedPinStateResult result) {
  // Failed to read cached PIN state (e.g. account mismatch or storage
  // unavailable), or primary account changed while the read was in flight;
  // propagate unknown state to callers.
  if (!IsCurrentPrimaryAccount(account) || !result.has_value()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  // True if a cached PIN is present, false if storage confirmed no PIN is
  // cached.
  std::move(callback).Run(result->has_value());
}

bool GpmPinService::IsCurrentPrimaryAccount(
    const CoreAccountInfo& account) const {
  if (!identity_manager_ || account.gaia.empty() ||
      account.account_id.empty()) {
    return false;
  }
  CoreAccountInfo primary =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  return !primary.gaia.empty() && !primary.account_id.empty() &&
         primary.gaia == account.gaia &&
         primary.account_id == account.account_id;
}

}  // namespace webauthn
