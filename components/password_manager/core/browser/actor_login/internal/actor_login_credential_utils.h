// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_CREDENTIAL_UTILS_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_CREDENTIAL_UTILS_H_

// Helpers for finding a saved password credential and for re-authenticating the
// user before it's used. Shared by the actor login classes that fetch and fill
// credentials.

#include <memory>

#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"

namespace device_reauth {
class DeviceAuthenticator;
}  // namespace device_reauth

namespace password_manager {
class FormFetcher;
class PasswordManagerClient;
struct StoredCredential;
}  // namespace password_manager

namespace url {
class Origin;
}  // namespace url

namespace actor_login {

struct Credential;

// Returns the stored credential in `matches` that has the username and
// signon realm of `credential`, or null if there is none. The result points
// into `matches`. Skips grouped matches and (when
// `credential.has_persistent_permission` is true) PSL matches.
const password_manager::StoredCredential* FindMatchingStoredCredential(
    base::span<const password_manager::StoredCredential> matches,
    const Credential& credential);

// Creates a `FormFetcher` for HTML password credentials on `origin`. `client`
// must not be null and must outlive the returned `FormFetcher`.
std::unique_ptr<password_manager::FormFetcher> CreateFormFetcherForOrigin(
    const url::Origin& origin,
    password_manager::PasswordManagerClient* client);

// Shared helper for checking whether device re-authentication is required
// before using a saved credential and performing the authentication prompt.
class ActorLoginDeviceReauthenticator {
 public:
  // `client` must not be null and must outlive this object.
  explicit ActorLoginDeviceReauthenticator(
      password_manager::PasswordManagerClient* client);
  ActorLoginDeviceReauthenticator(const ActorLoginDeviceReauthenticator&) =
      delete;
  ActorLoginDeviceReauthenticator& operator=(
      const ActorLoginDeviceReauthenticator&) = delete;
  ~ActorLoginDeviceReauthenticator();

  // Returns true if device re-authentication is required before using a saved
  // credential.
  bool IsReauthRequired();

  // Prompts the user for device re-authentication for `origin` and invokes
  // `callback` with whether authentication succeeded. Must only be called after
  // `IsReauthRequired()` returned true.
  void Authenticate(const url::Origin& origin,
                    base::OnceCallback<void(bool authenticated)> callback);

  // Cancels any in-flight authentication prompt.
  void Cancel();

 private:
  const raw_ref<password_manager::PasswordManagerClient> client_;
  std::unique_ptr<device_reauth::DeviceAuthenticator> device_authenticator_;
};

}  // namespace actor_login

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_CREDENTIAL_UTILS_H_
