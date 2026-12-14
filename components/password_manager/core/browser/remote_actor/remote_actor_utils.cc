// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"

#include <string>
#include <string_view>

#include "base/notreached.h"
#include "build/build_config.h"
#include "components/google/core/common/google_util.h"
#include "components/password_manager/core/browser/features/password_manager_features_util.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_store_util.h"
#include "components/password_manager/core/browser/password_sync_util.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "url/gurl.h"

namespace password_manager {

bool IsGoogleOrGaiaUrl(const GURL& url) {
  if (!url.is_valid()) {
    return false;
  }
  // Strip trailing dots so checks like `HasGaiaSchemeHostPort` and
  // `IsGoogleAssociatedDomainUrl` suffixes cannot be bypassed.
  GURL normalized_url = url;
  std::string_view host = url.host();
  if (host.ends_with('.')) {
    while (host.ends_with('.')) {
      host.remove_suffix(1);
    }
    GURL::Replacements replacements;
    replacements.SetHostStr(host);
    normalized_url = url.ReplaceComponents(replacements);
    if (!normalized_url.is_valid()) {
      return false;
    }
  }
  return gaia::HasGaiaSchemeHostPort(normalized_url) ||
         google_util::IsGoogleAssociatedDomainUrl(normalized_url) ||
         normalized_url.DomainIs("gmail.com") ||
         normalized_url.DomainIs("googlemail.com");
}

std::optional<url::Origin> GetOriginFromDomainOrOrigin(
    std::string_view domain_or_origin) {
  std::optional<url::Origin> origin =
      ParseRemoteActorTargetOrigin(domain_or_origin);
  // Block Google and Gaia origins so remote actors cannot read or inject
  // credentials for Google accounts or properties.
  if (!origin || IsGoogleOrGaiaUrl(origin->GetURL())) {
    return std::nullopt;
  }
  return origin;
}

RemoteActorIdentityAndVaultState CheckRemoteActorIdentityAndVaultState(
    const signin::IdentityManager* identity_manager,
    const syncer::SyncService* sync_service,
    std::string_view gaia_id) {
  if (!identity_manager) {
    return RemoteActorIdentityAndVaultState::kNotSignedIn;
  }
  const CoreAccountInfo primary_account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (primary_account.gaia.empty()) {
    return RemoteActorIdentityAndVaultState::kNotSignedIn;
  }
  if (primary_account.gaia != GaiaId(std::string(gaia_id))) {
    return RemoteActorIdentityAndVaultState::kProfileMismatch;
  }
  if (identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account.account_id)) {
    return RemoteActorIdentityAndVaultState::kNotSignedIn;
  }
  if (sync_service) {
    if (sync_service->GetAuthError().IsPersistentError()) {
      return RemoteActorIdentityAndVaultState::kNotSignedIn;
    }
    if (sync_service->GetUserSettings()
            ->IsTrustedVaultKeyRequiredForPreferredDataTypes() ||
        sync_service->GetUserSettings()
            ->IsPassphraseRequiredForPreferredDataTypes()) {
      return RemoteActorIdentityAndVaultState::kVaultLocked;
    }
  }
  return RemoteActorIdentityAndVaultState::kReady;
}

bool VerifyRemoteActorUserIdentityAndSyncState(
    const signin::IdentityManager* identity_manager,
    const syncer::SyncService* sync_service,
    std::string_view gaia_id) {
  return CheckRemoteActorIdentityAndVaultState(identity_manager, sync_service,
                                               gaia_id) ==
         RemoteActorIdentityAndVaultState::kReady;
}

bool IsRemoteActorStoreReadyForSaving(const PasswordStoreInterface* store,
                                      const syncer::SyncService* sync_service) {
  if (!store) {
    return false;
  }
  const ActionableError error = store->GetError();
  if (IsAbleToSavePasswords(error)) {
    return true;
  }
  // `PasswordStoreBuiltInBackend::GetError()` maps unrelated sync errors such
  // as `kBookmarksLimitExceeded` (and `kDeviceManagementError` on iOS) to
  // `ActionableError::kInactionable`, even though password operations are
  // unaffected. Allow `kInactionable` when `sync_service` reports one of those
  // unrelated errors while still failing closed on shut-down or failed-init
  // stores (which report `kInactionable` without those errors).
  if (error == ActionableError::kInactionable && sync_service) {
    using SyncError = syncer::SyncService::UserActionableError;
    const SyncError sync_error = sync_service->GetUserActionableError();
    if (sync_error == SyncError::kBookmarksLimitExceeded
#if BUILDFLAG(IS_IOS)
        || sync_error == SyncError::kDeviceManagementError
#endif
    ) {
      return true;
    }
  }
  return false;
}

base::expected<RemoteActorSyncedStore, RemoteActorSyncedStoreError>
GetRemoteActorSyncedStore(const syncer::SyncService* sync_service,
                          PasswordStoreInterface* profile_store,
                          PasswordStoreInterface* account_store) {
  if (!sync_service || sync_service->IsLocalSyncEnabled()) {
    return base::unexpected(
        RemoteActorSyncedStoreError::kNoSyncOrAccountStorage);
  }
  // Only use stores that hold credentials synced to the Google Account:
  // - If password sync is active (sync-the-feature), the profile store holds
  //   the synced credentials.
  // - If sync is inactive but account storage is active (sync-the-transport),
  //   the account store holds the account-scoped credentials.
  // Local-only profile stores (when sync is inactive) are excluded.
  if (sync_util::IsSyncFeatureActiveIncludingPasswords(sync_service)) {
    if (!profile_store) {
      return base::unexpected(RemoteActorSyncedStoreError::kStoreUnavailable);
    }
    return RemoteActorSyncedStore{profile_store,
                                  PasswordForm::Store::kProfileStore};
  }
  if (features_util::IsAccountStorageActive(sync_service)) {
    if (!account_store) {
      return base::unexpected(RemoteActorSyncedStoreError::kStoreUnavailable);
    }
    return RemoteActorSyncedStore{account_store,
                                  PasswordForm::Store::kAccountStore};
  }
  return base::unexpected(RemoteActorSyncedStoreError::kNoSyncOrAccountStorage);
}

std::string_view GetRemoteActorTypeHistogramToken(RemoteActorType actor_type) {
  // LINT.IfChange(RemoteActorTypeVariants)
  switch (actor_type) {
    case RemoteActorType::kGemini:
      return "Gemini";
    case RemoteActorType::kSearch:
      return "Search";
  }
  // LINT.ThenChange(//tools/metrics/histograms/metadata/password/histograms.xml:RemoteActorTypeVariants)
  NOTREACHED();
}

}  // namespace password_manager
