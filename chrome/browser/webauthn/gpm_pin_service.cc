// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm_pin_service.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "components/device_event_log/device_event_log.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"

namespace webauthn {

GpmPinService::GpmPinService(signin::IdentityManager* identity_manager)
    : identity_manager_(identity_manager) {}

GpmPinService::~GpmPinService() = default;

void GpmPinService::Shutdown() {
  identity_manager_ = nullptr;
}

void GpmPinService::SyncPinState(const CoreAccountInfo& account,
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

void GpmPinService::DoesPinExist(const CoreAccountInfo& account,
                                 DoesPinExistCallback callback) {
  // TODO(crbug.com/595921399): Replace placeholder implementation that
  // simulates the happy case.
  FIDO_LOG(EVENT) << "GpmPinService::DoesPinExist called";
  // Reports `std::nullopt` asynchronously after `Shutdown()` or sign-out.
  if (!IsCurrentPrimaryAccount(account)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), /*pin_exists=*/true));
}

bool GpmPinService::IsCurrentPrimaryAccount(
    const CoreAccountInfo& account) const {
  if (!identity_manager_ || account.IsEmpty()) {
    return false;
  }
  CoreAccountInfo primary =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  return !primary.IsEmpty() && primary.gaia == account.gaia &&
         primary.account_id == account.account_id;
}

}  // namespace webauthn
