// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/features/password_manager_features_util.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_sync_util.h"
#include "components/password_manager/core/browser/password_ui_utils.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_service.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"
#include "components/password_manager/core/browser/sync/password_proto_utils.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/protocol/password_specifics.pb.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {

RemoteActorCredentialSharingController::RemoteActorCredentialSharingController(
    signin::IdentityManager* identity_manager,
    syncer::SyncService* sync_service,
    PasswordStoreInterface* profile_store,
    PasswordStoreInterface* account_store,
    RemoteActorCredentialSharingService* sharing_service,
    PasswordManagerClient* client,
    Delegate* delegate)
    : identity_manager_(identity_manager),
      sync_service_(sync_service),
      profile_store_(profile_store),
      account_store_(account_store),
      sharing_service_(sharing_service),
      client_(client),
      delegate_(raw_ref<Delegate>::from_ptr(delegate)) {}

RemoteActorCredentialSharingController::
    ~RemoteActorCredentialSharingController() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (device_authenticator_) {
    device_authenticator_->Cancel();
  }
}

void RemoteActorCredentialSharingController::Start(
    std::string_view gaia_id,
    std::string_view domain_or_origin,
    std::string_view task_id,
    ResultCallback callback) {
  CHECK(callback_.is_null());
  CHECK(!result_logged_);
  gaia_id_ = gaia_id;
  task_id_ = task_id;
  callback_ = std::move(callback);

  std::optional<url::Origin> origin =
      GetOriginFromDomainOrOrigin(domain_or_origin);
  if (!client_ || !origin || task_id.empty()) {
    LogResult(RemoteActorCredentialSharingResult::kOtherError);
    RespondWithError(RemoteActorCredentialSharingResult::kOtherError);
    return;
  }
  origin_ = *std::move(origin);

  if (!VerifyUserIdentityAndSyncState(gaia_id)) {
    LogResult(
        RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid);
    RespondWithError(
        RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid);
    return;
  }

  QueryPasswordStores();
}

void RemoteActorCredentialSharingController::SetActorParameters(
    RemoteActorType actor_type,
    std::string_view actor_oauth_client_id,
    std::optional<int> task_namespace_id) {
  CHECK(!IsActive());
  actor_type_ = actor_type;
  actor_oauth_client_id_ = actor_oauth_client_id;
  task_namespace_id_ = task_namespace_id;
}

bool RemoteActorCredentialSharingController::IsActive() const {
  return !callback_.is_null();
}

void RemoteActorCredentialSharingController::Cancel() {
  if (!IsActive()) {
    return;
  }
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (device_authenticator_) {
    device_authenticator_->Cancel();
    device_authenticator_.reset();
  }
  callback_.Reset();
  LogResult(RemoteActorCredentialSharingResult::kUserCancelledDialog);
}

void RemoteActorCredentialSharingController::
    OnGetPasswordStoreResultsOrErrorFrom(
        PasswordStoreInterface* store,
        base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
            results_or_error) {
  if (!IsActive()) {
    return;
  }

  received_callbacks_++;

  if (results_or_error) {
    std::vector<StoredCredential> logins = std::move(*results_or_error);

    bool is_sync_active =
        sync_service_ &&
        sync_util::IsSyncFeatureActiveIncludingPasswords(sync_service_);

    for (StoredCredential& login : logins) {
      if (login.blocked_by_user ||
          login.scheme != PasswordForm::Scheme::kHtml ||
          login.federation_origin.IsValid() || login.password_value.empty()) {
        continue;
      }
      password_manager_util::GetLoginMatchType match_type =
          password_manager_util::GetMatchType(login);
      if (match_type != password_manager_util::GetLoginMatchType::kExact &&
          match_type != password_manager_util::GetLoginMatchType::kAffiliated &&
          match_type != password_manager_util::GetLoginMatchType::kPSL) {
        continue;
      }
      if (login.IsUsingAccountStore() ||
          (login.IsUsingProfileStore() && is_sync_active)) {
        credentials_.push_back(std::move(login));
      }
    }
  }

  if (received_callbacks_ == expected_callbacks_) {
    OnAllLoginsRetrieved();
  }
}

bool RemoteActorCredentialSharingController::VerifyUserIdentityAndSyncState(
    std::string_view gaia_id) const {
  if (!identity_manager_) {
    return false;
  }
  CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (primary_account.gaia.empty() ||
      primary_account.gaia != GaiaId(std::string(gaia_id))) {
    return false;
  }

  if (sync_service_) {
    if (sync_service_->GetAuthError().IsPersistentError()) {
      return false;
    }
    if (sync_service_->GetUserSettings()
            ->IsTrustedVaultKeyRequiredForPreferredDataTypes()) {
      return false;
    }
  }

  return true;
}

void RemoteActorCredentialSharingController::QueryPasswordStores() {
  const bool is_password_sync_active =
      sync_service_ &&
      sync_util::IsSyncFeatureActiveIncludingPasswords(sync_service_);
  // We only query stores that contain credentials synced to the Google Account.
  // - If password sync is active (sync-the-feature), the profile store contains
  //   the synced credentials.
  // - If sync is inactive but account storage is active (sync-the-transport),
  //   the account store contains the account-scoped credentials.
  // Local-only credentials (profile store when sync is inactive) are excluded
  // from sharing.
  std::vector<PasswordStoreInterface*> stores;
  if (is_password_sync_active) {
    CHECK(profile_store_);
    stores.push_back(profile_store_);
  } else if (sync_service_ &&
             features_util::IsAccountStorageActive(sync_service_)) {
    CHECK(account_store_);
    stores.push_back(account_store_);
  }

  if (stores.empty()) {
    LogResult(
        RemoteActorCredentialSharingResult::kNoSyncOrAccountStorage);
    RespondWithError(
        RemoteActorCredentialSharingResult::kNoSyncOrAccountStorage);
    return;
  }

  expected_callbacks_ = stores.size();

  const GURL url = origin_.GetURL();
  PasswordFormDigest digest(PasswordForm::Scheme::kHtml,
                            password_manager_util::GetSignonRealm(url), url);

  for (PasswordStoreInterface* store : stores) {
    store->GetLogins(digest, weak_ptr_factory_.GetWeakPtr());
  }
}

void RemoteActorCredentialSharingController::OnAllLoginsRetrieved() {
  if (!IsActive()) {
    return;
  }

  std::vector<StoredCredential> best_matches =
      password_manager_util::FindBestMatches(credentials_);
  credentials_.clear();

  if (best_matches.empty()) {
    LogResult(RemoteActorCredentialSharingResult::kNoPasswordsFound);
    std::move(callback_).Run(
        RemoteActorCredentialSharingResult::kNoPasswordsFound);
    return;
  }

  std::vector<std::unique_ptr<PasswordForm>> credentials_ptr;
  credentials_ptr.reserve(best_matches.size());
  for (StoredCredential& match : best_matches) {
    credentials_ptr.push_back(
        std::make_unique<PasswordForm>(ToPasswordForm(std::move(match))));
  }

  delegate_->ShowCredentialSelection(
      std::move(credentials_ptr), origin_,
      base::BindOnce(
          &RemoteActorCredentialSharingController::OnCredentialSelected,
          weak_ptr_factory_.GetWeakPtr()));
}

void RemoteActorCredentialSharingController::OnCredentialSelected(
    Delegate::CredentialOrError selected_form) {
  if (!IsActive()) {
    return;
  }

  if (!selected_form.has_value()) {
    LogResult(selected_form.error());
    RespondWithError(selected_form.error());
    return;
  }

  AuthenticateIfNeeded(std::move(*selected_form));
}

void RemoteActorCredentialSharingController::AuthenticateIfNeeded(
    PasswordForm selected_form) {
  std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator;
  bool reauth_required = false;
  if (!base::FeatureList::IsEnabled(features::kDeviceReauthRefactor)) {
    authenticator = client_->GetDeviceAuthenticator();
    reauth_required =
        authenticator &&
        client_->IsReauthBeforeFillingRequiredLegacy(authenticator.get());
  } else {
    std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
        client_->GetDeviceAuthAvailabilityChecker();
    if (checker && client_->IsReauthBeforeFillingRequired(checker.get())) {
      authenticator = client_->GetDeviceAuthenticator();
      reauth_required = true;
    }
  }

  if (reauth_required) {
    if (!authenticator) {
      LogResult(
          RemoteActorCredentialSharingResult::kAuthenticatorFailed);
      RespondWithError(
          RemoteActorCredentialSharingResult::kAuthenticatorFailed);
      return;
    }
    device_authenticator_ = std::move(authenticator);
    std::u16string message;
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_IOS)
    const std::u16string origin_str =
        base::UTF8ToUTF16(GetShownOrigin(origin_));
    message = l10n_util::GetStringFUTF16(IDS_PASSWORD_MANAGER_FILLING_REAUTH,
                                         origin_str);
#endif
    device_authenticator_->AuthenticateWithMessage(
        message,
        base::BindOnce(
            &RemoteActorCredentialSharingController::OnAuthenticationResult,
            weak_ptr_factory_.GetWeakPtr(), std::move(selected_form)));
    return;
  }

  ProceedWithCredential(std::move(selected_form));
}

void RemoteActorCredentialSharingController::OnAuthenticationResult(
    PasswordForm selected_form,
    bool success) {
  device_authenticator_.reset();
  if (!IsActive()) {
    return;
  }

  if (!success) {
    LogResult(
        RemoteActorCredentialSharingResult::kAuthenticatorFailed);
    RespondWithError(RemoteActorCredentialSharingResult::kAuthenticatorFailed);
    return;
  }

  ProceedWithCredential(std::move(selected_form));
}

void RemoteActorCredentialSharingController::ProceedWithCredential(
    PasswordForm selected_form) {
  if (!IsActive()) {
    return;
  }

  if (!sharing_service_) {
    LogResult(
        RemoteActorCredentialSharingResult::kSharingServiceUnavailable);
    RespondWithError(
        RemoteActorCredentialSharingResult::kSharingServiceUnavailable);
    return;
  }

  StoredCredential credential = FromPasswordForm(std::move(selected_form));
  sync_pb::PasswordSpecificsData specifics_data =
      SpecificsDataFromStoredCredential(credential);

  static constexpr base::TimeDelta kShareTimeToLive = base::Minutes(10);
  RemoteActorCredentialSharingService::ShareParameters params;
  params.obfuscated_gaia_id = gaia_id_;
  params.web_origin = origin_.Serialize();
  params.password_data = std::move(specifics_data);
  params.time_to_live = kShareTimeToLive;
  params.task_id = task_id_;
  params.actor_oauth_client_id = actor_oauth_client_id_;
  params.task_namespace_id = task_namespace_id_;

  sharing_service_->SharePassword(
      params,
      base::BindOnce(&RemoteActorCredentialSharingController::OnShareCompleted,
                     weak_ptr_factory_.GetWeakPtr()));
}

void RemoteActorCredentialSharingController::OnShareCompleted(bool success) {
  RemoteActorCredentialSharingResult result =
      success ? RemoteActorCredentialSharingResult::kSuccess
              : RemoteActorCredentialSharingResult::kSharingFailed;
  LogResult(result);
  RunResultCallback(result);
}

void RemoteActorCredentialSharingController::RespondWithError(
    RemoteActorCredentialSharingResult result) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&RemoteActorCredentialSharingController::RunResultCallback,
                     weak_ptr_factory_.GetWeakPtr(), result));
}

void RemoteActorCredentialSharingController::RunResultCallback(
    RemoteActorCredentialSharingResult result) {
  std::move(callback_).Run(result);
}

void RemoteActorCredentialSharingController::LogResult(
    RemoteActorCredentialSharingResult result) {
  if (result_logged_) {
    return;
  }
  result_logged_ = true;
  LogRemoteActorCredentialSharingResult(result, actor_type_);
}

}  // namespace password_manager
