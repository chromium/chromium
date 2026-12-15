// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_credential_sharing_delegate_bridge.h"

#import <utility>

#import "base/check.h"
#import "base/functional/callback.h"
#import "base/not_fatal_until.h"
#import "base/types/expected.h"
#import "components/device_reauth/device_authenticator.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "url/origin.h"

RemoteActorCredentialSharingDelegateBridge::
    RemoteActorCredentialSharingDelegateBridge(
        id<RemoteActorCredentialSharingDelegate> delegate)
    : delegate_(delegate) {}

RemoteActorCredentialSharingDelegateBridge::
    ~RemoteActorCredentialSharingDelegateBridge() = default;

void RemoteActorCredentialSharingDelegateBridge::ShowCredentialSelection(
    std::vector<std::unique_ptr<password_manager::PasswordForm>> credentials,
    const url::Origin& origin,
    base::OnceCallback<void(CredentialOrError)> callback) {
  if (!delegate_) {
    std::move(callback).Run(base::unexpected(
        password_manager::RemoteActorCredentialSharingResult::kOtherError));
    return;
  }
  [delegate_ showCredentialSelectionWithCredentials:std::move(credentials)
                                             origin:origin
                                           callback:std::move(callback)];
}

void RemoteActorCredentialSharingDelegateBridge::OnAutoSharingCredential(
    const password_manager::PasswordForm& credential,
    const url::Origin& origin) {
  [delegate_ didStartAutoSharingCredential:credential origin:origin];
}

void RemoteActorCredentialSharingDelegateBridge::
    CheckIfReauthBeforeFillingRequired(
        base::OnceCallback<void(bool)> callback) {
  if (!delegate_) {
    // Defensively require reauthentication so the controller requests an
    // authenticator and aborts rather than skipping reauthentication.
    std::move(callback).Run(true);
    return;
  }
  [delegate_
      checkIfReauthBeforeFillingRequiredWithCallback:std::move(callback)];
}

std::unique_ptr<device_reauth::DeviceAuthenticator>
RemoteActorCredentialSharingDelegateBridge::GetDeviceAuthenticator() {
  if (!delegate_) {
    return nullptr;
  }
  std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator =
      [delegate_ deviceAuthenticator];
  CHECK(authenticator, base::NotFatalUntil::M165);
  return authenticator;
}
