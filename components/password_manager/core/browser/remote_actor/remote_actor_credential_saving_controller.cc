// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_controller.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_service.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"
#include "components/password_manager/core/browser/sync/password_proto_utils.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "components/prefs/pref_service.h"
#include "components/sync/protocol/password_specifics.pb.h"
#include "url/gurl.h"

namespace password_manager {

namespace {

bool IsPasswordSavingDisabledByPolicy(const PrefService* pref_service) {
  return !pref_service ||
         (pref_service->IsManagedPreference(prefs::kCredentialsEnableService) &&
          !pref_service->GetBoolean(prefs::kCredentialsEnableService));
}

RemoteActorCredentialSavingResult MapStoreError(
    RemoteActorSyncedStoreError error) {
  switch (error) {
    case RemoteActorSyncedStoreError::kNoSyncOrAccountStorage:
      return RemoteActorCredentialSavingResult::kNoSyncOrAccountStorage;
    case RemoteActorSyncedStoreError::kStoreUnavailable:
      return RemoteActorCredentialSavingResult::kOtherError;
  }
}

}  // namespace

RemoteActorCredentialSavingController::NewCredentialParameters::
    NewCredentialParameters() = default;
RemoteActorCredentialSavingController::NewCredentialParameters::
    NewCredentialParameters(NewCredentialParameters&&) = default;
RemoteActorCredentialSavingController::NewCredentialParameters&
RemoteActorCredentialSavingController::NewCredentialParameters::operator=(
    NewCredentialParameters&&) = default;
RemoteActorCredentialSavingController::NewCredentialParameters::
    ~NewCredentialParameters() = default;

RemoteActorCredentialSavingController::RemoteActorCredentialSavingController(
    signin::IdentityManager* identity_manager,
    syncer::SyncService* sync_service,
    PasswordStoreInterface* profile_store,
    PasswordStoreInterface* account_store,
    RemoteActorCredentialSharingService* sharing_service,
    const PrefService* pref_service)
    : identity_manager_(identity_manager),
      sync_service_(sync_service),
      profile_store_(profile_store),
      account_store_(account_store),
      sharing_service_(sharing_service),
      pref_service_(pref_service) {}

RemoteActorCredentialSavingController::
    ~RemoteActorCredentialSavingController() {
  if (IsActive()) {
    LogResult(RemoteActorCredentialSavingResult::kCancelled);
  }
}

void RemoteActorCredentialSavingController::Start(
    NewCredentialParameters params,
    ResultCallback callback) {
  CHECK(!has_started_);
  CHECK(callback);
  has_started_ = true;
  callback_ = std::move(callback);
  source_ = params.source;
  save_to_gpm_ = params.save_to_gpm;
  save_to_passbox_ = params.save_to_passbox;

  const bool is_manual_auth = IsManualAuthentication();
  const bool feature_enabled =
      is_manual_auth
          ? IsRemoteActorManualAuthenticationEnabledForActor(
                actor_type_.value_or(RemoteActorType::kGemini))
          : features::RemoteActorCredentialSharingSaveNewCredentialEnabled();
  if (!feature_enabled) {
    RespondAsync(RemoteActorCredentialSavingResult::kOtherError);
    return;
  }

  std::optional<url::Origin> origin =
      GetOriginFromDomainOrOrigin(params.domain_or_origin);
  if (!origin || params.password.empty() ||
      (!save_to_gpm_ && !save_to_passbox_) ||
      (is_manual_auth && !save_to_passbox_) ||
      (save_to_passbox_ && params.task_id.empty())) {
    RespondAsync(RemoteActorCredentialSavingResult::kOtherError);
    return;
  }

  RemoteActorSyncedStore synced_store;
  if (std::optional<RemoteActorCredentialSavingResult> error =
          CheckOrDegradePreconditions(params.gaia_id, &synced_store)) {
    RespondAsync(*error);
    return;
  }

  gaia_id_ = std::move(params.gaia_id);
  task_id_ = std::move(params.task_id);
  origin_ = *std::move(origin);

  const GURL url = origin_.GetURL();
  pending_credential_.emplace();
  pending_credential_->scheme = PasswordForm::Scheme::kHtml;
  pending_credential_->url = url;
  pending_credential_->signon_realm =
      password_manager_util::GetSignonRealm(url);
  pending_credential_->username_value = std::move(params.username);
  pending_credential_->password_value = std::move(params.password);
  pending_credential_->type = PasswordForm::Type::kManuallyAdded;
  const base::Time now = base::Time::Now();
  pending_credential_->date_created = now;
  pending_credential_->date_password_modified = now;

  if (!save_to_gpm_) {
    StartPassboxShare();
    return;
  }

  target_store_ = synced_store.store;
  pending_credential_->in_store = synced_store.store_type;

  PasswordFormDigest digest(PasswordForm::Scheme::kHtml,
                            pending_credential_->signon_realm,
                            pending_credential_->url);
  target_store_->GetLogins(digest, weak_ptr_factory_.GetWeakPtr());
}

void RemoteActorCredentialSavingController::SetActorParameters(
    RemoteActorType actor_type,
    std::string_view actor_oauth_client_id,
    std::optional<int> task_namespace_id) {
  CHECK(!has_started_);
  actor_type_ = actor_type;
  actor_oauth_client_id_ = actor_oauth_client_id;
  task_namespace_id_ = task_namespace_id;
}

bool RemoteActorCredentialSavingController::IsActive() const {
  return !callback_.is_null();
}

void RemoteActorCredentialSavingController::Cancel() {
  if (!IsActive()) {
    return;
  }
  weak_ptr_factory_.InvalidateWeakPtrs();
  store_observation_.Reset();
  save_confirmed_ = false;
  pending_credential_.reset();
  existing_credentials_to_update_.clear();
  target_store_ = nullptr;
  // Log before resetting `callback_` in case destroying bound callback state
  // destroys `this`.
  LogResult(RemoteActorCredentialSavingResult::kCancelled);
  callback_.Reset();
}

void RemoteActorCredentialSavingController::
    OnGetPasswordStoreResultsOrErrorFrom(
        PasswordStoreInterface* store,
        base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
            results_or_error) {
  if (!IsActive() || !pending_credential_) {
    return;
  }

  const bool is_manual_auth = IsManualAuthentication();
  if (store != target_store_ || !results_or_error.has_value() ||
      !IsRemoteActorStoreReadyForSaving(store, sync_service_)) {
    if (is_manual_auth) {
      // Degrade to Passbox-only when GPM lookup fails during manual auth.
      save_to_gpm_ = false;
      target_store_ = nullptr;
      if (std::optional<RemoteActorCredentialSavingResult> error =
              CheckOrDegradePreconditions(gaia_id_)) {
        Finish(*error);
        return;
      }
      StartPassboxShare();
      return;
    }
    Finish(RemoteActorCredentialSavingResult::kOtherError);
    return;
  }

  if (std::optional<RemoteActorCredentialSavingResult> error =
          ProcessExistingLogins(*results_or_error)) {
    Finish(*error);
    return;
  }

  // Re-verify preconditions before uploading to Passbox or writing to GPM in
  // case identity, sync, policy, or store state degraded while `GetLogins()`
  // was in flight.
  if (std::optional<RemoteActorCredentialSavingResult> error =
          CheckOrDegradePreconditions(gaia_id_)) {
    Finish(*error);
    return;
  }

  if (save_to_passbox_) {
    StartPassboxShare();
    return;
  }

  SaveToPasswordStore();
}

std::optional<RemoteActorCredentialSavingResult>
RemoteActorCredentialSavingController::ProcessExistingLogins(
    const std::vector<StoredCredential>& logins) {
  bool blocked_by_user = false;
  bool credential_already_exists = false;
  std::vector<const StoredCredential*> stale_matching_html_logins;
  for (const StoredCredential& login : logins) {
    // Only consider entries on the exact target signon_realm (ignore
    // affiliated/PSL/grouped matches returned by GetLogins).
    if (login.signon_realm != pending_credential_->signon_realm) {
      continue;
    }
    if (login.blocked_by_user) {
      blocked_by_user = true;
      break;
    }
    const bool is_html_password_entry =
        login.scheme == PasswordForm::Scheme::kHtml &&
        !login.federation_origin.IsValid();
    if (is_html_password_entry &&
        login.username_value == pending_credential_->username_value) {
      credential_already_exists = true;
      if (login.password_value != pending_credential_->password_value) {
        stale_matching_html_logins.push_back(&login);
      }
    } else if (AreStoredCredentialUniqueKeysEqual(login,
                                                  *pending_credential_)) {
      credential_already_exists = true;
    }
  }

  if (!IsManualAuthentication()) {
    if (blocked_by_user) {
      return RemoteActorCredentialSavingResult::kOtherError;
    }
    if (credential_already_exists) {
      return RemoteActorCredentialSavingResult::kCredentialAlreadyExists;
    }
    return std::nullopt;
  }

  if (blocked_by_user) {
    // Respect the user's "Never saved" blocklist while still uploading to
    // Passbox.
    save_to_gpm_ = false;
    target_store_ = nullptr;
  } else if (!stale_matching_html_logins.empty()) {
    // Directly overwrite every stale matching HTML `(site, username)` GPM
    // entry (clearing stale password issues) so no sibling row shadows the
    // updated password.
    const base::Time now = base::Time::Now();
    existing_credentials_to_update_.reserve(stale_matching_html_logins.size());
    for (const StoredCredential* login : stale_matching_html_logins) {
      StoredCredential updated = CloneStoredCredential(*login);
      updated.password_value = pending_credential_->password_value;
      updated.date_password_modified = now;
      updated.password_issues.clear();
      updated.DeletePasswordBackupNote();
      existing_credentials_to_update_.push_back(std::move(updated));
    }
  } else if (credential_already_exists) {
    // Treat exact matches (with no stale siblings) and non-updatable
    // unique-key collisions as a GPM no-op while still uploading to Passbox.
    save_to_gpm_ = false;
    target_store_ = nullptr;
  }
  return std::nullopt;
}

void RemoteActorCredentialSavingController::OnLoginsChanged(
    PasswordStoreInterface* store,
    const PasswordStoreChangeList& changes) {
  if (store != target_store_ || !pending_credential_) {
    return;
  }
  for (const PasswordStoreChange& change : changes) {
    if (change.type() == PasswordStoreChange::ADD &&
        AreStoredCredentialUniqueKeysEqual(change.credential(),
                                           *pending_credential_) &&
        change.credential().password_value ==
            pending_credential_->password_value) {
      save_confirmed_ = true;
      break;
    }
  }
}

void RemoteActorCredentialSavingController::OnLoginsRetained(
    PasswordStoreInterface* store,
    const std::vector<StoredCredential>& retained_credentials) {}

bool RemoteActorCredentialSavingController::IsManualAuthentication() const {
  return source_ == NewCredentialParameters::Source::kManualAuthentication;
}

std::optional<RemoteActorCredentialSavingResult>
RemoteActorCredentialSavingController::CheckOrDegradePreconditions(
    std::string_view gaia_id,
    RemoteActorSyncedStore* out_synced_store) {
  if (IsManualAuthentication()) {
    if (std::optional<RemoteActorCredentialSavingResult> error =
            CheckPreconditions(gaia_id, /*save_to_gpm=*/false, save_to_passbox_,
                               /*expected_store=*/nullptr,
                               /*out_synced_store=*/nullptr)) {
      return error;
    }
    if (save_to_gpm_ &&
        CheckPreconditions(gaia_id, /*save_to_gpm=*/true,
                           /*save_to_passbox=*/false, target_store_.get(),
                           out_synced_store)
            .has_value()) {
      save_to_gpm_ = false;
      target_store_ = nullptr;
      existing_credentials_to_update_.clear();
    }
    return std::nullopt;
  }
  return CheckPreconditions(gaia_id, save_to_gpm_, save_to_passbox_,
                            target_store_.get(), out_synced_store);
}

std::optional<RemoteActorCredentialSavingResult>
RemoteActorCredentialSavingController::CheckPreconditions(
    std::string_view gaia_id,
    bool save_to_gpm,
    bool save_to_passbox,
    PasswordStoreInterface* expected_store,
    RemoteActorSyncedStore* out_synced_store) const {
  const RemoteActorIdentityAndVaultState identity_state =
      CheckRemoteActorIdentityAndVaultState(identity_manager_, sync_service_,
                                            gaia_id);
  // Manual authentication uploads user-entered credentials to Passbox even when
  // the sync vault is locked, degrading only the GPM write path.
  const bool identity_ok =
      identity_state == RemoteActorIdentityAndVaultState::kReady ||
      (IsManualAuthentication() && !save_to_gpm &&
       identity_state == RemoteActorIdentityAndVaultState::kVaultLocked);
  if (!identity_ok) {
    return RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid;
  }

  if (save_to_gpm) {
    const bool gpm_disabled =
        IsManualAuthentication()
            ? (!pref_service_ ||
               !pref_service_->GetBoolean(prefs::kCredentialsEnableService))
            : IsPasswordSavingDisabledByPolicy(pref_service_);
    if (gpm_disabled) {
      return RemoteActorCredentialSavingResult::kBlockedByPolicy;
    }
  }

  if (save_to_passbox) {
    if (!IsManualAuthentication() &&
        !features::RemoteActorCredentialSharingUploadNewCredentialEnabled()) {
      return RemoteActorCredentialSavingResult::kBlockedByPolicy;
    }
    if (!sharing_service_) {
      return RemoteActorCredentialSavingResult::kSharingServiceUnavailable;
    }
  }

  if (save_to_gpm) {
    const base::expected<RemoteActorSyncedStore, RemoteActorSyncedStoreError>
        store_or_error = GetRemoteActorSyncedStore(
            sync_service_, profile_store_, account_store_);
    if (!store_or_error.has_value()) {
      return MapStoreError(store_or_error.error());
    }
    if ((expected_store && store_or_error->store != expected_store) ||
        !IsRemoteActorStoreReadyForSaving(store_or_error->store,
                                          sync_service_)) {
      return RemoteActorCredentialSavingResult::kOtherError;
    }
    if (out_synced_store) {
      *out_synced_store = *store_or_error;
    }
  }

  return std::nullopt;
}

void RemoteActorCredentialSavingController::StartPassboxShare() {
  CHECK(IsActive());
  CHECK(pending_credential_);
  CHECK(sharing_service_);

  static constexpr base::TimeDelta kShareTimeToLive = base::Minutes(10);
  RemoteActorCredentialSharingService::ShareParameters params;
  params.obfuscated_gaia_id = gaia_id_;
  params.web_origin = origin_.Serialize();
  params.password_data =
      SpecificsDataFromStoredCredential(*pending_credential_);
  params.time_to_live = kShareTimeToLive;
  params.task_id = task_id_;
  params.actor_oauth_client_id = actor_oauth_client_id_;
  params.task_namespace_id = task_namespace_id_;

  sharing_service_->SharePassword(
      params,
      base::BindOnce(
          &RemoteActorCredentialSavingController::OnPassboxShareCompleted,
          weak_ptr_factory_.GetWeakPtr()));
}

void RemoteActorCredentialSavingController::OnPassboxShareCompleted(
    bool success) {
  if (!IsActive()) {
    return;
  }

  if (!success) {
    Finish(RemoteActorCredentialSavingResult::kSharingFailed);
    return;
  }

  if (!save_to_gpm_) {
    Finish(RemoteActorCredentialSavingResult::kSuccess);
    return;
  }

  SaveToPasswordStore();
}

void RemoteActorCredentialSavingController::SaveToPasswordStore() {
  CHECK(IsActive());
  CHECK(pending_credential_);

  // Re-validate identity, sync state, user/enterprise saving pref, and synced
  // store in case any precondition changed during async Passbox upload.
  if (std::optional<RemoteActorCredentialSavingResult> error =
          CheckPreconditions(gaia_id_, /*save_to_gpm=*/true,
                             /*save_to_passbox=*/false, target_store_,
                             /*out_synced_store=*/nullptr)) {
    if (IsManualAuthentication()) {
      // Passbox delivery already succeeded; degrade GPM failure to success.
      save_to_gpm_ = false;
      Finish(RemoteActorCredentialSavingResult::kSuccess);
      return;
    }
    Finish(*error);
    return;
  }

  save_confirmed_ = false;
  if (!IsManualAuthentication()) {
    store_observation_.Observe(target_store_);
  }
  if (!existing_credentials_to_update_.empty()) {
    target_store_->UpdateLogins(
        std::move(existing_credentials_to_update_),
        base::BindOnce(
            &RemoteActorCredentialSavingController::OnCredentialSaved,
            weak_ptr_factory_.GetWeakPtr()));
    return;
  }
  target_store_->AddLogin(
      CloneStoredCredential(*pending_credential_),
      base::BindOnce(&RemoteActorCredentialSavingController::OnCredentialSaved,
                     weak_ptr_factory_.GetWeakPtr()));
}

void RemoteActorCredentialSavingController::OnCredentialSaved() {
  if (!IsActive()) {
    return;
  }

  store_observation_.Reset();
  if (!save_confirmed_ && !IsManualAuthentication()) {
    Finish(RemoteActorCredentialSavingResult::kOtherError);
    return;
  }

  Finish(RemoteActorCredentialSavingResult::kSuccess);
}

void RemoteActorCredentialSavingController::RespondAsync(
    RemoteActorCredentialSavingResult result) {
  LogResult(result);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&RemoteActorCredentialSavingController::Finish,
                                weak_ptr_factory_.GetWeakPtr(), result));
}

void RemoteActorCredentialSavingController::Finish(
    RemoteActorCredentialSavingResult result) {
  LogResult(result);
  store_observation_.Reset();
  save_confirmed_ = false;
  pending_credential_.reset();
  existing_credentials_to_update_.clear();
  target_store_ = nullptr;
  CHECK(callback_);
  ResultCallback callback = std::move(callback_);
  std::move(callback).Run(result);
}

void RemoteActorCredentialSavingController::LogResult(
    RemoteActorCredentialSavingResult result) {
  if (result_logged_) {
    return;
  }
  result_logged_ = true;
  // Manual authentication records dedicated
  // `PasswordManager.RemoteActorManualAuthentication.*` histograms in
  // `RemoteActorManualAuthFlow` instead of mixing into `saveAgentPassword`.
  if (IsManualAuthentication()) {
    return;
  }
  std::optional<RemoteActorCredentialSavingMode> save_mode;
  if (save_to_gpm_ && save_to_passbox_) {
    save_mode = RemoteActorCredentialSavingMode::kGpmAndPassbox;
  } else if (save_to_gpm_) {
    save_mode = RemoteActorCredentialSavingMode::kGpmOnly;
  } else if (save_to_passbox_) {
    save_mode = RemoteActorCredentialSavingMode::kPassboxOnly;
  }
  LogRemoteActorCredentialSavingResult(result, actor_type_, save_mode);
}

}  // namespace password_manager
