// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_FILLING_AUTHORIZER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_FILLING_AUTHORIZER_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/actor_login/internal/actor_login_credential_utils.h"
#include "components/password_manager/core/browser/form_fetcher.h"
#include "url/origin.h"

namespace password_manager {
class PasswordManagerClient;
class PasswordManagerDriver;
}  // namespace password_manager

namespace actor_login {

// Checks that a `Credential` may be filled into a frame, and returns its
// password if so. Applies the security checks that filling requires:
// - The frame is valid to fill, see `IsValidFrameAndOriginToFill()`.
// - Filling is enabled for the main frame and for `target_frame`, and both are
//   secure contexts.
// - The origin of the main frame is the one the credential was requested for,
//   or is affiliated with it.
// - The credential is saved for the origin of `target_frame`. A PSL match is
//   enough, unless the credential has a persistent permission.
// - The user passes device re-authentication, if it's required.
//
// Doesn't depend on Password Manager finding a login form on the page.
class ActorLoginFillingAuthorizer
    : public password_manager::FormFetcher::Consumer {
 public:
  using IsTaskInFocus = base::RepeatingCallback<bool()>;

  // `client` must not be null and must outlive this object.
  ActorLoginFillingAuthorizer(
      const url::Origin& main_frame_origin,
      base::WeakPtr<password_manager::PasswordManagerDriver> target_frame,
      const Credential& credential,
      password_manager::PasswordManagerClient* client,
      IsTaskInFocus is_task_in_focus,
      PasswordOrErrorReply callback);
  ~ActorLoginFillingAuthorizer() override;

  ActorLoginFillingAuthorizer(const ActorLoginFillingAuthorizer&) = delete;
  ActorLoginFillingAuthorizer& operator=(const ActorLoginFillingAuthorizer&) =
      delete;

  // Starts fetching matching credentials from the password store.
  void Authorize();

  // `password_manager::FormFetcher::Consumer`:
  void OnFetchCompleted() override;

 private:
  const url::Origin main_frame_origin_;
  const base::WeakPtr<password_manager::PasswordManagerDriver> target_frame_;
  const Credential credential_;
  const raw_ref<password_manager::PasswordManagerClient> client_;
  IsTaskInFocus is_task_in_focus_;
  PasswordOrErrorReply callback_;

  ActorLoginDeviceReauthenticator reauthenticator_;
};

}  // namespace actor_login

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_FILLING_AUTHORIZER_H_
