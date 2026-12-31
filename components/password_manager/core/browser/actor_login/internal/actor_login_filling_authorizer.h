// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_FILLING_AUTHORIZER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_FILLING_AUTHORIZER_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/actor_login/internal/actor_login_credential_utils.h"
#include "components/password_manager/core/browser/form_fetcher.h"
#include "url/origin.h"

namespace affiliations {
class DomainRelationChecker;
}  // namespace affiliations

namespace password_manager {
class PasswordManagerClient;
class PasswordManagerDriver;
class PasswordString;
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
  bool IsFillingAllowed(const url::Origin& origin) const;

  // Runs `on_allowed` if the credential may be used on the current page, i.e.
  // if the main frame is still on the origin the credential was requested for,
  // or on an affiliated one. Otherwise, reports the error right away.
  void CheckMainFrameOrigin(base::OnceClosure on_allowed);
  void OnDomainRelationChecked(base::OnceClosure on_allowed,
                               std::optional<affiliations::MatchType> match);

  // Called when the fetch has completed and the main frame origin is allowed.
  void OnReadyToUseCredential();
  void OnDeviceReauthCompleted(password_manager::PasswordString password,
                               bool authenticated);

  // Returns `password`, unless the frame has gone or navigated to another
  // origin since the checks started.
  void ReturnPassword(const password_manager::PasswordString& password);

  const url::Origin main_frame_origin_;
  const base::WeakPtr<password_manager::PasswordManagerDriver> target_frame_;
  // The origin of `target_frame_` when the checks started.
  url::Origin target_frame_origin_;
  const Credential credential_;
  const raw_ref<password_manager::PasswordManagerClient> client_;
  IsTaskInFocus is_task_in_focus_;
  PasswordOrErrorReply callback_;

  std::unique_ptr<password_manager::FormFetcher> form_fetcher_;
  base::OnceClosure on_fetch_completed_;
  std::unique_ptr<affiliations::DomainRelationChecker> domain_relation_checker_;
  ActorLoginDeviceReauthenticator reauthenticator_;

  base::WeakPtrFactory<ActorLoginFillingAuthorizer> weak_ptr_factory_{this};
};

}  // namespace actor_login

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_FILLING_AUTHORIZER_H_
