// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_UTILS_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_UTILS_H_

#include <optional>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/types/expected.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace signin {
class IdentityManager;
}  // namespace signin

namespace syncer {
class SyncService;
}  // namespace syncer

namespace password_manager {

class PasswordStoreInterface;

struct RemoteActorSyncedStore {
  raw_ptr<PasswordStoreInterface> store = nullptr;
  PasswordForm::Store store_type = PasswordForm::Store::kNotSet;
};

enum class RemoteActorSyncedStoreError {
  kNoSyncOrAccountStorage,
  kStoreUnavailable,
};

enum class RemoteActorIdentityAndVaultState {
  kReady,
  kNotSignedIn,
  kProfileMismatch,
  kVaultLocked,
};

// Returns whether `url` belongs to a Google or Gaia domain (normalizing any
// trailing dots, including Gmail) that remote actors must not read or inject
// credentials for.
bool IsGoogleOrGaiaUrl(const GURL& url);

// Returns the origin of `domain_or_origin` as sent by a remote actor, or
// `std::nullopt` if it does not form a valid, allowed HTTPS origin.
// `domain_or_origin` may be a bare host ("example.com"), in which case HTTPS is
// assumed, or a full HTTPS URL/origin ("https://example.com:8443"). Rejects
// non-HTTPS schemes, malformed scheme separators, embedded userinfo, IP
// literals, localhost, trailing dots, embedded NULs, ASCII whitespace, and
// Google/Gaia domains.
std::optional<url::Origin> GetOriginFromDomainOrOrigin(
    std::string_view domain_or_origin);

// Inspects `identity_manager` and `sync_service` against `gaia_id` and returns
// `kReady` when the signed-in primary account matches `gaia_id`, has no
// persistent auth error, and (when `sync_service` is non-null) has no
// trusted-vault key or custom passphrase requirement. Both pointers may be
// null: a null `identity_manager` returns `kNotSignedIn`, while a null
// `sync_service` skips sync/vault checks and can still return `kReady`.
RemoteActorIdentityAndVaultState CheckRemoteActorIdentityAndVaultState(
    const signin::IdentityManager* identity_manager,
    const syncer::SyncService* sync_service,
    std::string_view gaia_id);

// Convenience wrapper returning true iff
// `CheckRemoteActorIdentityAndVaultState(...) == kReady`.
bool VerifyRemoteActorUserIdentityAndSyncState(
    const signin::IdentityManager* identity_manager,
    const syncer::SyncService* sync_service,
    std::string_view gaia_id);

// Returns whether `store` is ready to accept password saves (ignoring unrelated
// sync errors such as bookmarks limit exceeded that map to `kInactionable`).
// Both pointers may be null: a null `store` returns false, and a null
// `sync_service` skips the `kInactionable` sync-error fallback.
bool IsRemoteActorStoreReadyForSaving(const PasswordStoreInterface* store,
                                      const syncer::SyncService* sync_service);

// Returns the password store holding credentials synced to the user's Google
// Account (`profile_store` when password sync-the-feature is active, or
// `account_store` when account storage is active), or an error if neither is
// active or the matching store pointer is null. Local-only profile stores are
// never returned.
base::expected<RemoteActorSyncedStore, RemoteActorSyncedStoreError>
GetRemoteActorSyncedStore(const syncer::SyncService* sync_service,
                          PasswordStoreInterface* profile_store,
                          PasswordStoreInterface* account_store);

// Returns the histogram variant token name (e.g. `"Gemini"`, `"Search"`) for
// `actor_type`.
std::string_view GetRemoteActorTypeHistogramToken(RemoteActorType actor_type);

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_REMOTE_ACTOR_REMOTE_ACTOR_UTILS_H_
