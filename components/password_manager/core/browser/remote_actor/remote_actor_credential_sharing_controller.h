// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_CONTROLLER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_CONTROLLER_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "url/origin.h"

namespace device_reauth {
class DeviceAuthenticator;
}  // namespace device_reauth

namespace signin {
class IdentityManager;
}  // namespace signin

namespace syncer {
class SyncService;
}  // namespace syncer

namespace password_manager {

class PasswordStoreInterface;
class RemoteActorCredentialSharingService;

// Platform-agnostic logic for sharing one of the user's saved credentials for
// a domain with a remote actor (e.g. Gemini). Each instance handles a single
// request.
class RemoteActorCredentialSharingController : public PasswordStoreConsumer {
 public:
  // Called with the outcome of `Start()`.
  using ResultCallback =
      base::OnceCallback<void(RemoteActorCredentialSharingResult)>;

  // Platform hooks for the user-facing steps.
  class Delegate {
   public:
    // Selected credential on success, or the failure reason.
    using CredentialOrError =
        base::expected<PasswordForm, RemoteActorCredentialSharingResult>;

    virtual ~Delegate() = default;

    // Shows the credential selection dialog for `credentials` on `origin`.
    virtual void ShowCredentialSelection(
        std::vector<std::unique_ptr<PasswordForm>> credentials,
        const url::Origin& origin,
        base::OnceCallback<void(CredentialOrError)> callback) = 0;

    // Called when a single matching credential is being shared automatically
    // without user selection. Device reauthentication is skipped on iOS, and
    // on Desktop when
    // `kRemoteActorCredentialSharingSkipReauthAlreadyConsented` is enabled
    // (matching `SetUserHasAlreadyConsented()`); otherwise
    // `AuthenticateIfNeeded()` is still executed.
    virtual void OnAutoSharingCredential(const PasswordForm& credential,
                                         const url::Origin& origin);

    // Checks whether device re-authentication is required before sharing a
    // credential and invokes `callback` with the result, either synchronously
    // or asynchronously on the calling sequence. `callback` must be run
    // exactly once, otherwise the sharing request remains active until
    // cancelled or destroyed.
    virtual void CheckIfReauthBeforeFillingRequired(
        base::OnceCallback<void(bool)> callback) = 0;

    // Creates a device authenticator for re-authenticating the user before
    // sharing a credential, or returns null if device authentication isn't
    // supported on this platform (e.g. Linux).
    virtual std::unique_ptr<device_reauth::DeviceAuthenticator>
    GetDeviceAuthenticator() = 0;
  };

  // `identity_manager`, `sync_service`, `profile_store`, `account_store`, and
  // `sharing_service` may be null when unavailable. `delegate` must be
  // non-null. All must outlive this controller.
  RemoteActorCredentialSharingController(
      signin::IdentityManager* identity_manager,
      syncer::SyncService* sync_service,
      PasswordStoreInterface* profile_store,
      PasswordStoreInterface* account_store,
      RemoteActorCredentialSharingService* sharing_service,
      Delegate* delegate);
  RemoteActorCredentialSharingController(
      const RemoteActorCredentialSharingController&) = delete;
  RemoteActorCredentialSharingController& operator=(
      const RemoteActorCredentialSharingController&) = delete;
  ~RemoteActorCredentialSharingController() override;

  // Starts sharing a credential for `domain_or_origin` on behalf of the user
  // identified by `gaia_id`, scoped to `task_id`. `domain_or_origin` may be a
  // bare host ("example.com"), in which case HTTPS is assumed, or a full HTTPS
  // origin ("https://example.com"). Reports `kOtherError` if `domain_or_origin`
  // does not form an allowed HTTPS origin or `task_id` is empty. Must be called
  // at most once.
  void Start(std::string_view gaia_id,
             std::string_view domain_or_origin,
             std::string_view task_id,
             ResultCallback callback);

  // Configures the requesting remote actor type (used for per-actor metrics)
  // and optional per-actor OAuth client ID and task namespace ID overrides to
  // forward when sharing a credential. Must be called before `Start()`. If not
  // set (or empty / `std::nullopt`), only aggregate metrics are recorded and
  // the permission client falls back to default values.
  void SetActorParameters(RemoteActorType actor_type,
                          std::string_view actor_oauth_client_id,
                          std::optional<int> task_namespace_id);

  // Configures whether the user has already consented to sharing an existing
  // credential via `Start()` when only a single non-weak (exact or affiliated)
  // matching credential exists, skipping credential selection (and device
  // reauthentication on iOS, or on Desktop when
  // `kRemoteActorCredentialSharingSkipReauthAlreadyConsented` is enabled).
  // Ignored when `kRemoteActorCredentialSharingAlreadyConsented` is disabled.
  // Must be called before `Start()`.
  void SetUserHasAlreadyConsented(bool user_has_already_consented);

  // Returns whether `Start()` was called and the result was not reported yet.
  bool IsActive() const;

  // Aborts any active sharing flow, cancelling ongoing device authentication
  // and invalidating pending callbacks without invoking the `Start()` result
  // callback. Records `kUserCancelledDialog` if a result has not yet been
  // logged for this flow. Safe to call when inactive.
  void Cancel();

 private:
  // PasswordStoreConsumer:
  void OnGetPasswordStoreResultsOrErrorFrom(
      PasswordStoreInterface* store,
      base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
          results_or_error) override;

  // Initiates an asynchronous query to the relevant synced password store for
  // `origin_`.
  void QueryPasswordStores();

  // Called when all password store queries have completed.
  void OnAllLoginsRetrieved();

  // Called with the selected credential, or the error if none was selected.
  void OnCredentialSelected(Delegate::CredentialOrError selected_form);

  // Re-authenticates the user if required before proceeding with
  // `selected_form`.
  void AuthenticateIfNeeded(PasswordForm selected_form);

  // Callback triggered when `CheckIfReauthBeforeFillingRequired()` completes.
  void OnReauthRequiredChecked(PasswordForm selected_form,
                               bool reauth_required);

  // Callback triggered when device re-authentication completes.
  void OnAuthenticationResult(PasswordForm selected_form, bool success);

  // Shares `selected_form` via `sharing_service_`.
  void ProceedWithCredential(PasswordForm selected_form);

  // Callback triggered when the sharing service completes the operation.
  void OnShareCompleted(bool success);

  // Asynchronously posts `result` to the result callback.
  void RespondWithError(RemoteActorCredentialSharingResult result);

  // Records `result` at most once to the aggregate and (if known) per-actor
  // histograms.
  void LogResult(RemoteActorCredentialSharingResult result);

  // Runs `callback_` with `result`.
  void RunResultCallback(RemoteActorCredentialSharingResult result);

  const raw_ptr<signin::IdentityManager> identity_manager_;
  const raw_ptr<syncer::SyncService> sync_service_;
  const raw_ptr<PasswordStoreInterface> profile_store_;
  const raw_ptr<PasswordStoreInterface> account_store_;
  const raw_ptr<RemoteActorCredentialSharingService> sharing_service_;
  const raw_ref<Delegate> delegate_;

  // The GAIA ID of the user requesting authentication.
  std::string gaia_id_;
  // The origin for which credentials are requested.
  url::Origin origin_;
  // The ID of the remote actor task requesting credentials.
  std::string task_id_;
  // The requesting remote actor type, if configured.
  std::optional<RemoteActorType> actor_type_;
  // Optional override for the remote actor's OAuth client ID.
  std::string actor_oauth_client_id_;
  // Optional override for the remote actor's task ID namespace.
  std::optional<int> task_namespace_id_;
  // Whether to auto-share a single matching credential without selection or
  // device reauthentication.
  bool user_has_already_consented_ = false;
  // The callback to return the result to the caller.
  ResultCallback callback_;
  // Whether a final result has already been recorded to UMA for this flow.
  bool result_logged_ = false;
  // The number of password store queries started.
  size_t expected_callbacks_ = 0;
  // The number of password store queries that have completed.
  size_t received_callbacks_ = 0;
  // Collected credentials from the stores.
  std::vector<StoredCredential> credentials_;
  // Device authenticator used when re-authentication is required.
  std::unique_ptr<device_reauth::DeviceAuthenticator> device_authenticator_;

  base::WeakPtrFactory<RemoteActorCredentialSharingController>
      weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SHARING_CONTROLLER_H_
