// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/password_manager_reauth_util.h"

#import <memory>
#import <utility>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/time/time.h"
#import "components/device_reauth/device_authenticator.h"
#import "components/device_reauth/device_reauth_metrics_util.h"
#import "components/password_manager/core/browser/features/password_features.h"
#import "ios/chrome/browser/device_reauth/model/ios_device_auth_availability_checker.h"
#import "ios/chrome/browser/device_reauth/model/ios_device_authenticator.h"
#import "ios/chrome/browser/device_reauth/model/ios_device_authenticator_factory.h"

namespace {

// Validity period during which a previous device authentication can be reused
// for password manager flows.
constexpr base::TimeDelta kPasswordManagerAuthValidityPeriod =
    base::Seconds(60);

std::unique_ptr<IOSDeviceAuthenticator>
CreateIOSPasswordManagerDeviceAuthenticator(
    id<ReauthenticationProtocol> reauth_module,
    DeviceAuthenticatorProxy* proxy) {
  CHECK(reauth_module);
  CHECK(proxy);
  device_reauth::DeviceAuthParams params(
      kPasswordManagerAuthValidityPeriod,
      device_reauth::DeviceAuthSource::kPasswordManager);
  return std::make_unique<IOSDeviceAuthenticator>(reauth_module, proxy, params);
}

}  // namespace

std::unique_ptr<device_reauth::DeviceAuthenticator>
CreatePasswordManagerDeviceAuthenticator(
    id<ReauthenticationProtocol> reauth_module,
    DeviceAuthenticatorProxy* proxy) {
  return CreateIOSPasswordManagerDeviceAuthenticator(reauth_module, proxy);
}

void CheckIfPasswordManagerReauthBeforeFillingRequired(
    id<ReauthenticationProtocol> reauth_module,
    DeviceAuthenticatorProxy* proxy,
    base::OnceCallback<void(bool)> callback) {
  CHECK(reauth_module);
  CHECK(proxy);
  // Keep the temporary checker or authenticator alive until the reply finishes
  // rather than relying on undocumented post-call lifetime behavior.
  if (base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    std::unique_ptr<IOSDeviceAuthAvailabilityChecker> checker =
        CreateIOSDeviceAuthAvailabilityChecker(reauth_module);
    IOSDeviceAuthAvailabilityChecker* checker_ptr = checker.get();
    base::OnceClosure keep_alive =
        base::DoNothingWithBoundArgs(std::move(checker));
    checker_ptr->CanAuthenticateWithBiometricOrScreenLock(
        std::move(callback).Then(std::move(keep_alive)));
    return;
  }
  std::unique_ptr<IOSDeviceAuthenticator> authenticator =
      CreateIOSPasswordManagerDeviceAuthenticator(reauth_module, proxy);
  IOSDeviceAuthenticator* authenticator_ptr = authenticator.get();
  base::OnceClosure keep_alive =
      base::DoNothingWithBoundArgs(std::move(authenticator));
  authenticator_ptr->CanAuthenticateWithBiometricOrScreenLock(
      std::move(callback).Then(std::move(keep_alive)));
}
