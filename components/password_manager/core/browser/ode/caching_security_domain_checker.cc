// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/ode/caching_security_domain_checker.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/gaia_id_hash.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/callback_android.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "components/password_manager/core/browser/ode/jni_headers/PasskeySecurityDomainChecker_jni.h"
#endif

namespace password_manager {

namespace {

inline constexpr base::TimeDelta kKeyCheckCacheValidity = base::Days(1);
inline constexpr int kNoCachedSecurityDomainState = -1;

CachingSecurityDomainChecker::CachedState ToCachedState(
    std::optional<bool> is_security_domain_empty) {
  if (!is_security_domain_empty.has_value()) {
    return CachingSecurityDomainChecker::CachedState::kUnknown;
  }
  return *is_security_domain_empty
             ? CachingSecurityDomainChecker::CachedState::kNoKeysDomainEmpty
             : CachingSecurityDomainChecker::CachedState::kNoKeysDomainNotEmpty;
}

#if !BUILDFLAG(IS_ANDROID)
std::optional<bool> IsEnrolledToIsSecurityDomainEmpty(
    bool is_enrolled,
    trusted_vault::TrustedVaultClient::Staleness staleness) {
  if (staleness != trusted_vault::TrustedVaultClient::Staleness::kFresh) {
    return std::nullopt;
  }
  return !is_enrolled;
}
#endif

void QueryIsSecurityDomainEmpty(
    [[maybe_unused]] trusted_vault::TrustedVaultClient* trusted_vault_client,
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(std::optional<bool>)> callback) {
#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/597660361): Remove the Android JNI fallback and
  // `CheckIsSecurityDomainEmptyCallback` test override once
  // `TrustedVaultClient::IsEnrolled()` is implemented on Android.
  Java_PasskeySecurityDomainChecker_getIsSecurityDomainEmpty(
      jni_zero::AttachCurrentThread(), account_info, std::move(callback));
#else
  trusted_vault_client->IsEnrolled(
      account_info, base::BindOnce(&IsEnrolledToIsSecurityDomainEmpty)
                        .Then(std::move(callback)));
#endif
}

}  // namespace

// static
void CachingSecurityDomainChecker::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterTimePref(prefs::kOnDeviceEncryptionPasskeyLastKeyCheckTime,
                             base::Time());
  registry->RegisterIntegerPref(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState,
      kNoCachedSecurityDomainState);
  registry->RegisterStringPref(
      prefs::kOnDeviceEncryptionPasskeyCachedAccountGaiaIdHash, "");
}

CachingSecurityDomainChecker::CachingSecurityDomainChecker(
    PrefService* pref_service,
    trusted_vault::TrustedVaultClient* trusted_vault_client,
    const CoreAccountInfo& initial_account_info,
    CheckIsSecurityDomainEmptyCallback check_is_security_domain_empty)
    : pref_service_(CHECK_DEREF(pref_service)),
      trusted_vault_client_(CHECK_DEREF(trusted_vault_client)),
      current_account_info_(initial_account_info),
      check_is_security_domain_empty_(
          check_is_security_domain_empty
              ? std::move(check_is_security_domain_empty)
              : base::BindRepeating(&QueryIsSecurityDomainEmpty,
                                    base::Unretained(trusted_vault_client))) {
  if (current_account_info_.gaia.empty()) {
    // Clearing the cached preferences for signed-out accounts on startup.
    ClearCache();
  }
}

CachingSecurityDomainChecker::~CachingSecurityDomainChecker() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void CachingSecurityDomainChecker::SetCurrentAccount(
    const CoreAccountInfo& account_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (current_account_info_.gaia == account_info.gaia) {
    return;
  }
  ClearCache();
  current_account_info_ = account_info;
}

void CachingSecurityDomainChecker::FetchState(
    base::OnceCallback<void(CachedState)> on_fetched_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!current_account_info_.gaia.empty());
  if (is_fetching_) {
    return;
  }
  ClearCache();
  is_fetching_ = true;
  trusted_vault_client_->FetchKeys(
      current_account_info_,
      base::BindOnce(&CachingSecurityDomainChecker::OnKeysFetched,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(on_fetched_callback)));
}

void CachingSecurityDomainChecker::ClearCache() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CancelPendingFetch();
  pref_service_->ClearPref(prefs::kOnDeviceEncryptionPasskeyLastKeyCheckTime);
  pref_service_->ClearPref(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState);
  pref_service_->ClearPref(
      prefs::kOnDeviceEncryptionPasskeyCachedAccountGaiaIdHash);
}

void CachingSecurityDomainChecker::CancelPendingFetch() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  is_fetching_ = false;
}

void CachingSecurityDomainChecker::OnKeysFetched(
    OnFetchedCallback on_fetched_callback,
    const std::vector<trusted_vault::TrustedVaultKeyAndVersion>& keys) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!keys.empty()) {
    CompleteFetch(std::move(on_fetched_callback), CachedState::kHasKeys);
    return;
  }
  check_is_security_domain_empty_.Run(
      current_account_info_,
      base::BindOnce(&ToCachedState)
          .Then(base::BindOnce(&CachingSecurityDomainChecker::CompleteFetch,
                               weak_ptr_factory_.GetWeakPtr(),
                               std::move(on_fetched_callback))));
}

void CachingSecurityDomainChecker::CompleteFetch(
    OnFetchedCallback on_fetched_callback,
    CachedState state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_fetching_ = false;
  CacheState(state);
  std::move(on_fetched_callback).Run(state);
}

std::optional<CachingSecurityDomainChecker::CachedState>
CachingSecurityDomainChecker::GetCachedState() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!current_account_info_.gaia.empty());
  if (pref_service_->GetString(
          prefs::kOnDeviceEncryptionPasskeyCachedAccountGaiaIdHash) !=
      signin::GaiaIdHash::FromGaiaId(current_account_info_.gaia).ToBase64()) {
    return std::nullopt;
  }
  const base::Time last_check_time =
      pref_service_->GetTime(prefs::kOnDeviceEncryptionPasskeyLastKeyCheckTime);
  const base::Time now = base::Time::Now();
  if (last_check_time.is_null() || now < last_check_time ||
      now - last_check_time >= kKeyCheckCacheValidity) {
    return std::nullopt;
  }

  switch (pref_service_->GetInteger(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState)) {
    case static_cast<int>(CachedState::kHasKeys):
      return CachedState::kHasKeys;
    case static_cast<int>(CachedState::kNoKeysDomainEmpty):
      return CachedState::kNoKeysDomainEmpty;
    case static_cast<int>(CachedState::kNoKeysDomainNotEmpty):
      return CachedState::kNoKeysDomainNotEmpty;
    case static_cast<int>(CachedState::kUnknown):
      return CachedState::kUnknown;
    default:
      return std::nullopt;
  }
}

void CachingSecurityDomainChecker::CacheState(CachedState state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!current_account_info_.gaia.empty());
  pref_service_->SetTime(prefs::kOnDeviceEncryptionPasskeyLastKeyCheckTime,
                         base::Time::Now());
  pref_service_->SetInteger(
      prefs::kOnDeviceEncryptionPasskeyCachedSecurityDomainState,
      static_cast<int>(state));
  pref_service_->SetString(
      prefs::kOnDeviceEncryptionPasskeyCachedAccountGaiaIdHash,
      signin::GaiaIdHash::FromGaiaId(current_account_info_.gaia).ToBase64());
}

}  // namespace password_manager
