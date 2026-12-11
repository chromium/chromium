// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/device_reauth/chromeos/device_authenticator_chromeos.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/not_fatal_until.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/browser_process.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"

DeviceAuthenticatorChromeOS::DeviceAuthenticatorChromeOS(
    std::unique_ptr<AuthenticatorChromeOSInterface> authenticator,
    DeviceAuthenticatorProxy* proxy,
    const device_reauth::DeviceAuthParams& params)
    : DeviceAuthenticatorCommon(proxy,
                                params.GetAuthenticationValidityPeriod(),
                                params.GetAuthResultHistogram()),
      authenticator_(std::move(authenticator)),
      source_(params.GetDeviceAuthSource()) {}

DeviceAuthenticatorChromeOS::~DeviceAuthenticatorChromeOS() = default;

bool DeviceAuthenticatorChromeOS::CanAuthenticateWithBiometrics() {
  BiometricsStatusChromeOS status =
      authenticator_->CheckIfBiometricsAvailable();
  bool is_available = status == BiometricsStatusChromeOS::kAvailable;

  CHECK(g_browser_process);
  CHECK(g_browser_process->local_state());

  if (is_available) {
    // If biometrics is available, we should record that at one point in time
    // biometrics was available on this device. This will never be set to false
    // after setting to true here as we only record this when biometrics is
    // available.
    g_browser_process->local_state()->SetBoolean(
        password_manager::prefs::kHadBiometricsAvailable, /*value=*/true);
  }

  base::UmaHistogramEnumeration("PasswordManager.BiometricAvailabilityChromeOS",
                                status);
  return is_available;
}

bool DeviceAuthenticatorChromeOS::CanAuthenticateWithBiometricOrScreenLock() {
  // Check for biometrics availability.
  bool has_biometrics = CanAuthenticateWithBiometrics();
  // Read the cached value for PIN availability.
  bool has_pin = g_browser_process->local_state()->GetBoolean(
      password_manager::prefs::kPinAuthenticationAvailableOnChromeOS);
  return has_biometrics || has_pin;
}

void DeviceAuthenticatorChromeOS::AuthenticateWithMessage(
    const std::u16string& message,
    AuthenticateCallback callback) {
  // Callers must ensure that previous authentication is finished or canceled.
  CHECK(!callback_, base::NotFatalUntil::M165);
  if (callback_) {
    return;
  }

  callback_ = std::move(callback);
  if (!NeedsToAuthenticate()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &DeviceAuthenticatorChromeOS::OnSkippedAuthenticationCompleted,
            weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  authenticator_->AuthenticateUser(
      message, source_,
      base::BindOnce(&DeviceAuthenticatorChromeOS::OnAuthenticationCompleted,
                     weak_ptr_factory_.GetWeakPtr()));
}

void DeviceAuthenticatorChromeOS::Cancel() {
  // TODO(b/292097975): Cancel the in session auth dialog.
  if (callback_) {
    weak_ptr_factory_.InvalidateWeakPtrs();
    // No code should be run after the callback as the callback could already be
    // destroying `this`.
    std::exchange(callback_, {}).Run(/*success=*/false);
  }
}

void DeviceAuthenticatorChromeOS::OnAuthenticationCompleted(bool success) {
  CHECK(callback_);
  RecordAuthenticationTimeIfSuccessful(success);
  // No code should be run after the callback as the callback could already be
  // destroying `this`.
  std::exchange(callback_, {}).Run(success);
}

void DeviceAuthenticatorChromeOS::OnSkippedAuthenticationCompleted() {
  CHECK(callback_);
  RecordAuthResultSkipped();
  // No code should be run after the callback as the callback could already be
  // destroying `this`.
  std::exchange(callback_, {}).Run(/*success=*/true);
}

// static
void DeviceAuthenticatorChromeOS::CacheIfPinIsAvailable(
    AuthenticatorChromeOSInterface* authenticator) {
  authenticator->CheckIfPinIsAvailable(base::BindOnce([](bool has_pin) {
    g_browser_process->local_state()->SetBoolean(
        password_manager::prefs::kPinAuthenticationAvailableOnChromeOS,
        has_pin);
  }));
}
