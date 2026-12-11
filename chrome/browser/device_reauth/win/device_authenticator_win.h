// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEVICE_REAUTH_WIN_DEVICE_AUTHENTICATOR_WIN_H_
#define CHROME_BROWSER_DEVICE_REAUTH_WIN_DEVICE_AUTHENTICATOR_WIN_H_

#include <memory>
#include <string>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/device_reauth/win/authenticator_win.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/device_reauth/device_authenticator_common.h"

class DeviceAuthenticatorWin : public DeviceAuthenticatorCommon {
 public:
  DeviceAuthenticatorWin(
      std::unique_ptr<AuthenticatorWinInterface> authenticator,
      DeviceAuthenticatorProxy* proxy,
      const device_reauth::DeviceAuthParams& params);
  ~DeviceAuthenticatorWin() override;

  // Returns true, when biometrics are available.
  bool CanAuthenticateWithBiometrics() override;

  // Returns true, when biometrics or screen lock is available.
  bool CanAuthenticateWithBiometricOrScreenLock() override;

  // Triggers an authentication flow based on biometrics. Request user to
  // authenticate(a prompt with that information will appear on the screen and
  // the `message` will be displayed there) using their windows hello or if it's
  // not set up, default one with password will appear.
  void AuthenticateWithMessage(const std::u16string& message,
                               AuthenticateCallback callback) override;

  // Cancels the ongoing authentication if present, invoking `callback_` with
  // false. Note that the OS authentication dialog on Windows cannot be
  // dismissed programmatically.
  void Cancel() override;

  // Asks Windows if user has configured and enabled biometrics on
  // their machine. Stores the response in a local state pref for future usage,
  // as that check is very expensive. Prefer using the cached value over calling
  // this for every auth attempt.
  static void CacheIfBiometricsAvailable(
      AuthenticatorWinInterface* authenticator);

 private:
  // Records the OS authentication result and invokes `callback_`.
  void OnAuthenticationCompleted(bool success);

  // Records a skipped authentication and invokes `callback_` with true.
  void OnSkippedAuthenticationCompleted();

  std::unique_ptr<AuthenticatorWinInterface> authenticator_;

  // Callback to be executed after the authentication completes.
  AuthenticateCallback callback_;

  // Whether an OS authentication prompt is currently pending (as opposed to a
  // skipped-auth task).
  bool is_os_auth_pending_ = false;

  // Factory for weak pointers to this class.
  base::WeakPtrFactory<DeviceAuthenticatorWin> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_DEVICE_REAUTH_WIN_DEVICE_AUTHENTICATOR_WIN_H_
