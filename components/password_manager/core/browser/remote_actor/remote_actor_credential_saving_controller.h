// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SAVING_CONTROLLER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SAVING_CONTROLLER_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/types/expected.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_store/password_store_change.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "url/origin.h"

class PrefService;

namespace signin {
class IdentityManager;
}  // namespace signin

namespace syncer {
class SyncService;
}  // namespace syncer

namespace password_manager {

struct RemoteActorSyncedStore;
class RemoteActorCredentialSharingService;

// Coordinates saving a new credential created during a remote actor task to
// Google Password Manager (GPM) and/or sharing it with the remote actor via
// Passbox.
//
// Each controller instance is single-use and handles at most one `Start()`
// call. Behavior depends on `NewCredentialParameters::source`:
// - `Source::kAgentSave`: when `save_to_gpm` is true, fails closed without
//   writing to GPM or uploading to Passbox if the site is on "Never saved"
//   (`kOtherError`) or an entry already exists (`kCredentialAlreadyExists`).
// - `Source::kManualAuthentication`: always requires `save_to_passbox = true`
//   and uploads to Passbox. When `save_to_gpm` is true, updates any stale
//   matching HTML `(signon_realm, username)` entries (or inserts a new entry
//   if none exist), degrading to Passbox-only if GPM saving is disabled by
//   user setting or policy, "Never saved", a locked vault, unavailable synced
//   storage, or a GPM store error.
// When both `save_to_gpm` and `save_to_passbox` are active, Passbox upload
// runs first and GPM is only written after Passbox succeeds.
class RemoteActorCredentialSavingController
    : public PasswordStoreConsumer,
      public PasswordStoreInterface::Observer {
 public:
  using ResultCallback =
      base::OnceCallback<void(RemoteActorCredentialSavingResult)>;

  struct NewCredentialParameters {
    enum class Source {
      // Agent-initiated `saveAgentPassword` flow: non-destructive (fails on
      // existing credentials or "Never saved" sites).
      kAgentSave,
      // User-submitted manual authentication flow: always uploads to Passbox
      // and directly overwrites stale matching HTML entries when opted in.
      kManualAuthentication,
    };

    NewCredentialParameters();
    NewCredentialParameters(NewCredentialParameters&&);
    NewCredentialParameters& operator=(NewCredentialParameters&&);
    NewCredentialParameters(const NewCredentialParameters&) = delete;
    NewCredentialParameters& operator=(const NewCredentialParameters&) = delete;
    ~NewCredentialParameters();

    Source source = Source::kAgentSave;
    std::string gaia_id;
    std::string domain_or_origin;
    // Required when `save_to_passbox` is true.
    std::string task_id;
    std::u16string username;
    PasswordString password;
    bool save_to_gpm = true;
    bool save_to_passbox = false;
  };

  // Any parameter may be null; requests requiring a missing dependency fail
  // closed (e.g., null `identity_manager` fails identity validation, null
  // `pref_service` blocks GPM saves by policy, null `sharing_service` fails
  // Passbox uploads, and null stores or `sync_service` fail GPM saves). All
  // non-null pointers must outlive this controller.
  RemoteActorCredentialSavingController(
      signin::IdentityManager* identity_manager,
      syncer::SyncService* sync_service,
      PasswordStoreInterface* profile_store,
      PasswordStoreInterface* account_store,
      RemoteActorCredentialSharingService* sharing_service,
      const PrefService* pref_service);

  RemoteActorCredentialSavingController(
      const RemoteActorCredentialSavingController&) = delete;
  RemoteActorCredentialSavingController& operator=(
      const RemoteActorCredentialSavingController&) = delete;

  ~RemoteActorCredentialSavingController() override;

  // Starts the save/share flow for `params`. Must be called at most once per
  // controller instance with a non-null `callback`. `callback` is always
  // invoked asynchronously unless `Cancel()` is called or the controller is
  // destroyed.
  void Start(NewCredentialParameters params, ResultCallback callback);

  // Configures the remote actor identity (used for per-actor UMA histograms)
  // and Passbox parameters forwarded on `SharePassword()` calls. Must be called
  // before `Start()`. Omitting `actor_oauth_client_id` or `task_namespace_id`
  // falls back to Gemini defaults in `RemoteActorCredentialPermissionClient`,
  // so non-Gemini actors must pass explicit values.
  void SetActorParameters(RemoteActorType actor_type,
                          std::string_view actor_oauth_client_id,
                          std::optional<int> task_namespace_id);

  // Returns true while a save/share operation is in progress.
  bool IsActive() const;

  // Cancels an in-progress operation without invoking the completion callback.
  void Cancel();

 private:
  // PasswordStoreConsumer:
  void OnGetPasswordStoreResultsOrErrorFrom(
      PasswordStoreInterface* store,
      base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
          results_or_error) override;

  // PasswordStoreInterface::Observer:
  void OnLoginsChanged(PasswordStoreInterface* store,
                       const PasswordStoreChangeList& changes) override;
  void OnLoginsRetained(
      PasswordStoreInterface* store,
      const std::vector<StoredCredential>& retained_credentials) override;

  bool IsManualAuthentication() const;
  // Classifies existing logins for the target `signon_realm` and populates
  // `existing_credentials_to_update_` for manual auth overwrites. Returns an
  // error to finish with for `kAgentSave` conflicts/blocklists, or
  // `std::nullopt` to proceed.
  std::optional<RemoteActorCredentialSavingResult> ProcessExistingLogins(
      const std::vector<StoredCredential>& logins);
  // Checks preconditions for `gaia_id` against `target_store_`. For manual
  // auth, GPM-only failures degrade to Passbox-only (clearing `save_to_gpm_`,
  // `target_store_`, and `existing_credentials_to_update_`) and return
  // `std::nullopt`. `out_synced_store` may be null; when non-null and GPM
  // saving remains enabled, it is overwritten with the resolved synced store.
  std::optional<RemoteActorCredentialSavingResult> CheckOrDegradePreconditions(
      std::string_view gaia_id,
      RemoteActorSyncedStore* out_synced_store = nullptr);
  std::optional<RemoteActorCredentialSavingResult> CheckPreconditions(
      std::string_view gaia_id,
      bool save_to_gpm,
      bool save_to_passbox,
      PasswordStoreInterface* expected_store,
      RemoteActorSyncedStore* out_synced_store) const;

  void StartPassboxShare();
  void OnPassboxShareCompleted(bool success);
  void SaveToPasswordStore();
  void OnCredentialSaved();

  void RespondAsync(RemoteActorCredentialSavingResult result);
  void Finish(RemoteActorCredentialSavingResult result);
  void LogResult(RemoteActorCredentialSavingResult result);

  const raw_ptr<signin::IdentityManager> identity_manager_;
  const raw_ptr<syncer::SyncService> sync_service_;
  const raw_ptr<PasswordStoreInterface> profile_store_;
  const raw_ptr<PasswordStoreInterface> account_store_;
  const raw_ptr<RemoteActorCredentialSharingService> sharing_service_;
  const raw_ptr<const PrefService> pref_service_;

  std::optional<RemoteActorType> actor_type_;
  std::string actor_oauth_client_id_;
  std::optional<int> task_namespace_id_;

  bool has_started_ = false;
  bool result_logged_ = false;
  NewCredentialParameters::Source source_ =
      NewCredentialParameters::Source::kAgentSave;
  std::string gaia_id_;
  std::string task_id_;
  url::Origin origin_;
  bool save_to_gpm_ = false;
  bool save_to_passbox_ = false;
  raw_ptr<PasswordStoreInterface> target_store_ = nullptr;
  std::optional<StoredCredential> pending_credential_;
  std::vector<StoredCredential> existing_credentials_to_update_;
  bool save_confirmed_ = false;
  ResultCallback callback_;

  base::ScopedObservation<PasswordStoreInterface,
                          PasswordStoreInterface::Observer>
      store_observation_{this};

  base::WeakPtrFactory<RemoteActorCredentialSavingController> weak_ptr_factory_{
      this};
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_CREDENTIAL_SAVING_CONTROLLER_H_
