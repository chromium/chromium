// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PASSWORDS_MODEL_PASSWORD_MANAGER_REAUTH_UTIL_H_
#define IOS_CHROME_BROWSER_PASSWORDS_MODEL_PASSWORD_MANAGER_REAUTH_UTIL_H_

#import <Foundation/Foundation.h>

#import <memory>

#import "base/functional/callback_forward.h"

class DeviceAuthenticatorProxy;
@protocol ReauthenticationProtocol;

namespace device_reauth {
class DeviceAuthenticator;
}  // namespace device_reauth

// Creates a `DeviceAuthenticator` configured for password manager filling and
// sharing flows using `reauth_module` and `proxy`. Both arguments must be
// non-null.
std::unique_ptr<device_reauth::DeviceAuthenticator>
CreatePasswordManagerDeviceAuthenticator(
    id<ReauthenticationProtocol> reauth_module,
    DeviceAuthenticatorProxy* proxy);

// Asynchronously checks whether device re-authentication is required before
// filling or sharing a password and invokes `callback` on the calling
// sequence. Both `reauth_module` and `proxy` must be non-null. Keep in sync
// with `IOSChromePasswordManagerClient::IsReauthBeforeFillingRequired()` and
// `IsReauthBeforeFillingRequiredLegacy()`, which implement the same policy.
// TODO(crbug.com/568405852): Remove `proxy` once `kDeviceReauthRefactor` is
// cleaned up.
void CheckIfPasswordManagerReauthBeforeFillingRequired(
    id<ReauthenticationProtocol> reauth_module,
    DeviceAuthenticatorProxy* proxy,
    base::OnceCallback<void(bool)> callback);

#endif  // IOS_CHROME_BROWSER_PASSWORDS_MODEL_PASSWORD_MANAGER_REAUTH_UTIL_H_
