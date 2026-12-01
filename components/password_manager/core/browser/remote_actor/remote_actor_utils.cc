// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"

#include <algorithm>
#include <string>
#include <string_view>

#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "components/google/core/common/google_util.h"
#include "components/password_manager/core/browser/features/password_manager_features_util.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_sync_util.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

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
  if (domain_or_origin.empty() || domain_or_origin.contains('\0') ||
      std::ranges::any_of(domain_or_origin, &base::IsAsciiWhitespace<char>)) {
    return std::nullopt;
  }

  const bool has_scheme_separator =
      domain_or_origin.contains(url::kStandardSchemeSeparator);
  if (!has_scheme_separator &&
      (domain_or_origin.starts_with('/') ||
       domain_or_origin.starts_with('\\') || domain_or_origin.contains(":/") ||
       domain_or_origin.contains(":\\"))) {
    return std::nullopt;
  }

  const GURL url =
      has_scheme_separator
          ? GURL(domain_or_origin)
          : GURL(base::StrCat({url::kHttpsScheme, url::kStandardSchemeSeparator,
                               domain_or_origin}));
  // Only allow HTTPS non-IP, non-localhost domain origins without embedded
  // userinfo or trailing dots.
  if (!url.is_valid() || !url.SchemeIs(url::kHttpsScheme) ||
      url.has_username() || url.has_password() || url.HostIsIPAddress() ||
      net::IsLocalhost(url)) {
    return std::nullopt;
  }

  const std::string_view host = url.host();
  if (host.empty() || host.ends_with('.')) {
    return std::nullopt;
  }

  url::Origin origin = url::Origin::Create(url);
  if (origin.opaque()) {
    return std::nullopt;
  }

  // Block Google and Gaia origins so remote actors cannot read or inject
  // credentials for Google accounts or properties.
  if (IsGoogleOrGaiaUrl(origin.GetURL())) {
    return std::nullopt;
  }

  return origin;
}

bool VerifyRemoteActorUserIdentityAndSyncState(
    const signin::IdentityManager* identity_manager,
    const syncer::SyncService* sync_service,
    std::string_view gaia_id) {
  if (!identity_manager) {
    return false;
  }
  const CoreAccountInfo primary_account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (primary_account.gaia.empty() ||
      primary_account.gaia != GaiaId(std::string(gaia_id))) {
    return false;
  }

  if (identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account.account_id)) {
    return false;
  }

  if (sync_service) {
    if (sync_service->GetAuthError().IsPersistentError()) {
      return false;
    }
    if (sync_service->GetUserSettings()
            ->IsTrustedVaultKeyRequiredForPreferredDataTypes()) {
      return false;
    }
    if (sync_service->GetUserSettings()
            ->IsPassphraseRequiredForPreferredDataTypes()) {
      return false;
    }
  }

  return true;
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
