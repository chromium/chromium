// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ODE_CACHING_SECURITY_DOMAIN_CHECKER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ODE_CACHING_SECURITY_DOMAIN_CHECKER_H_

#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "components/signin/public/identity_manager/account_info.h"

class PrefRegistrySimple;
class PrefService;

namespace trusted_vault {
class TrustedVaultClient;
struct TrustedVaultKeyAndVersion;
}  // namespace trusted_vault

namespace password_manager {

// Checks and caches the passkey (`hw_protected`) security domain state in
// profile prefs for 24 hours per account. Used on Android and iOS: if
// `TrustedVaultClient::FetchKeys()` returns no keys, falls back to the
// platform security domain check (Android JNI `PasskeySecurityDomainChecker`,
// or `TrustedVaultClient::IsEnrolled()` elsewhere).
//
// On Android and iOS, `OnTrustedVaultKeysChanged()` only fires from Chrome UI
// flows, so unlocking passkeys outside Chrome (for example, directly in GMSCore
// on Android or via the Credential Provider Extension on iOS) can leave
// `kNoKeysDomainNotEmpty` cached for up to 24 hours. This tradeoff keeps
// backend request volume low across Chrome restarts.
class CachingSecurityDomainChecker {
 public:
  // Persisted in `prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState`.
  // Entries should not be renumbered and numeric values should never be reused.
  enum class CachedState {
    kHasKeys = 0,
    kNoKeysDomainEmpty = 1,
    kNoKeysDomainNotEmpty = 2,
    // No keys were returned and the domain-emptiness check failed or is
    // unsupported.
    kUnknown = 3,
  };

  // Checks whether the passkeys security domain is empty for a given account;
  // invokes the result callback with `true` (empty), `false` (not empty), or
  // `std::nullopt` (error or unsupported).
  using CheckIsSecurityDomainEmptyCallback = base::RepeatingCallback<void(
      const CoreAccountInfo&,
      base::OnceCallback<void(std::optional<bool>)>)>;

  // Registers prefs used to persist the cached security domain state.
  static void RegisterProfilePrefs(PrefRegistrySimple* registry);

  // `pref_service` and `trusted_vault_client` must be non-null and outlive this
  // instance. Clears cached prefs if `initial_account_info` has no Gaia ID.
  // `check_is_security_domain_empty` overrides the platform security domain
  // check for testing when non-null.
  CachingSecurityDomainChecker(
      PrefService* pref_service,
      trusted_vault::TrustedVaultClient* trusted_vault_client,
      const CoreAccountInfo& initial_account_info,
      CheckIsSecurityDomainEmptyCallback check_is_security_domain_empty =
          base::NullCallback());

  CachingSecurityDomainChecker(const CachingSecurityDomainChecker&) = delete;
  CachingSecurityDomainChecker& operator=(const CachingSecurityDomainChecker&) =
      delete;
  ~CachingSecurityDomainChecker();

  // Sets the tracked account; clears cache and cancels pending fetch when the
  // Gaia ID changes.
  void SetCurrentAccount(const CoreAccountInfo& account_info);

  // Returns the cached state for the tracked account if valid (within 24
  // hours). The tracked account must have a non-empty Gaia ID.
  std::optional<CachedState> GetCachedState() const;

  // Starts an async fetch and invokes `on_fetched_callback` upon completion if
  // no fetch is already in flight (only the call that starts the fetch invokes
  // `on_fetched_callback`). The tracked account must have a non-empty Gaia ID.
  // Completed fetches (including `kUnknown`) are cached for 24 hours; canceled
  // ones are not.
  void FetchState(base::OnceCallback<void(CachedState)> on_fetched_callback);

  // Clears persisted cache prefs and cancels any in-flight fetch.
  void ClearCache();

  // Cancels any in-flight fetch while keeping persisted cache prefs intact.
  void CancelPendingFetch();

 private:
  using OnFetchedCallback = base::OnceCallback<void(CachedState)>;

  void OnKeysFetched(
      OnFetchedCallback on_fetched_callback,
      const std::vector<trusted_vault::TrustedVaultKeyAndVersion>& keys);
  void CompleteFetch(OnFetchedCallback on_fetched_callback, CachedState state);

  void CacheState(CachedState state);

  const raw_ref<PrefService> pref_service_;
  const raw_ref<trusted_vault::TrustedVaultClient> trusted_vault_client_;
  // Account for which state is currently being checked or cached.
  CoreAccountInfo current_account_info_;
  // Checks whether the security domain is empty; stored as a member so tests
  // can override the platform check.
  const CheckIsSecurityDomainEmptyCallback check_is_security_domain_empty_;
  bool is_fetching_ = false;
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<CachingSecurityDomainChecker> weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ODE_CACHING_SECURITY_DOMAIN_CHECKER_H_
