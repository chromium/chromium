// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_PASSWORD_CREDENTIALS_FETCHER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_PASSWORD_CREDENTIALS_FETCHER_H_

#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "components/optimization_guide/proto/features/actor_login.pb.h"
#include "components/password_manager/core/browser/actor_login/actor_login_quality_logger_interface.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/password_manager/core/browser/actor_login/internal/actor_login_credentials_fetcher.h"
#include "components/password_manager/core/browser/actor_login/internal/actor_login_form_finder.h"
#include "components/password_manager/core/browser/form_fetcher.h"
#include "url/origin.h"

namespace password_manager {
class PasswordManagerClient;
class PasswordManagerInterface;
}  // namespace password_manager

namespace actor_login {

class ActorLoginFormFinder;

// Actor Login fetcher implementation for password credentials.
class ActorLoginPasswordCredentialsFetcher
    : public ActorLoginCredentialsFetcher,
      public password_manager::FormFetcher::Consumer {
 public:
  ActorLoginPasswordCredentialsFetcher(
      const url::Origin& origin,
      password_manager::PasswordManagerClient* client,
      password_manager::PasswordManagerInterface* password_manager,
      scoped_refptr<ActorLoginQualityLoggerInterface> mqls_logger);

  ActorLoginPasswordCredentialsFetcher(
      const ActorLoginPasswordCredentialsFetcher&) = delete;
  ActorLoginPasswordCredentialsFetcher& operator=(
      const ActorLoginPasswordCredentialsFetcher&) = delete;

  ~ActorLoginPasswordCredentialsFetcher() override;

  // ActorLoginCredentialsFetcher:
  void Fetch(FetchResultCallback callback) override;

 private:
  void OnEligibleLoginFormManagersRetrieved(
      FormFinderResult form_finder_result);

  // password_manager::FormFetcher::Consumer:
  void OnFetchCompleted() override;

  // Runs synchronously during a non-owned `FormFetcher`'s destruction while
  // still observed; clears `form_fetcher_` directly without calling
  // `RemoveConsumer()` on the dying fetcher.
  void OnFormFetcherDestroyed();

  // Starts an asynchronous fetch using a newly created `owned_form_fetcher_`
  // and clears `immediately_available_to_login_`.
  void StartOwnedFormFetch();

  // Stops observing `form_fetcher_` and clears `form_fetcher_`.
  void ResetFormFetcherObservation();

  // Populates data into `get_credentials_logs_` at the end of credential
  // fetching.
  void BuildGetCredentialsOutcome(const std::vector<Credential>& result);

  url::Origin request_origin_;

  FetchResultCallback callback_;

  raw_ptr<password_manager::PasswordManagerInterface> password_manager_ =
      nullptr;

  raw_ptr<password_manager::PasswordManagerClient> client_ = nullptr;

  // Logs entry to be given to `mqls_logger` when the request ends.
  optimization_guide::proto::ActorLoginQuality_GetCredentialsDetails
      get_credentials_logs_;

  // Helper class that sends MQLS logs about full actor login attempt
  // (GetCredentials + AttemptLogin). Shared with the other participants of the
  // login flow, the log is uploaded once the last of them is gone.
  scoped_refptr<ActorLoginQualityLoggerInterface> mqls_logger_;

  // Used to compute the request duration.
  base::TimeTicks start_time_;

  // Helper object for finding login forms.
  std::unique_ptr<ActorLoginFormFinder> login_form_finder_;

  std::unique_ptr<password_manager::FormFetcher> owned_form_fetcher_;
  // The form fetcher from which credentials will be retrieved. Points to an
  // existing sign-in `PasswordFormManager`'s `FormFetcher` when present, or to
  // `owned_form_fetcher_` when no sign-in form manager exists or as a fallback
  // if the non-owned fetcher is destroyed before delivering results. Cleared
  // synchronously on destruction via `form_fetcher_destruction_subscription_`.
  raw_ptr<password_manager::FormFetcher> form_fetcher_ = nullptr;
  // Active only while observing a non-owned `FormFetcher`, triggering a
  // fallback to an owned fetch if that fetcher is destroyed before delivering
  // results.
  base::CallbackListSubscription form_fetcher_destruction_subscription_;

  bool immediately_available_to_login_ = false;

  base::WeakPtrFactory<ActorLoginPasswordCredentialsFetcher> weak_ptr_factory_{
      this};
};

}  // namespace actor_login

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_INTERNAL_ACTOR_LOGIN_PASSWORD_CREDENTIALS_FETCHER_H_
