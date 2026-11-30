// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/ode/passkey_trusted_vault_on_device_encryption_state_tracker.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"

namespace password_manager {

namespace {

OnDeviceEncryptionState ToOnDeviceEncryptionState(
    CachingSecurityDomainChecker::CachedState cached_state) {
  switch (cached_state) {
    case CachingSecurityDomainChecker::CachedState::kHasKeys:
      return OnDeviceEncryptionState::kDeviceReady;
    case CachingSecurityDomainChecker::CachedState::kNoKeysDomainEmpty:
      return OnDeviceEncryptionState::kOnDeviceEncryptionNotEnabled;
    case CachingSecurityDomainChecker::CachedState::kNoKeysDomainNotEmpty:
      return OnDeviceEncryptionState::kDeviceNotReady;
    case CachingSecurityDomainChecker::CachedState::kUnknown:
      return OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable;
  }
}

}  // namespace

PasskeyTrustedVaultOnDeviceEncryptionStateTracker::
    PasskeyTrustedVaultOnDeviceEncryptionStateTracker(
        syncer::SyncService* sync_service,
        trusted_vault::TrustedVaultClient* passkey_trusted_vault_client,
        PrefService* pref_service)
    : security_domain_checker_(pref_service,
                               CHECK_DEREF(sync_service).GetAccountInfo()) {
  Initialize(sync_service, passkey_trusted_vault_client);
}

// static
std::unique_ptr<PasskeyTrustedVaultOnDeviceEncryptionStateTracker>
PasskeyTrustedVaultOnDeviceEncryptionStateTracker::CreateForTesting(
    syncer::SyncService* sync_service,
    trusted_vault::TrustedVaultClient* passkey_trusted_vault_client,
    PrefService* pref_service,
    CachingSecurityDomainChecker::CheckIsSecurityDomainEmptyCallback
        check_is_security_domain_empty) {
  return base::WrapUnique(new PasskeyTrustedVaultOnDeviceEncryptionStateTracker(
      sync_service, passkey_trusted_vault_client, pref_service,
      std::move(check_is_security_domain_empty)));
}

PasskeyTrustedVaultOnDeviceEncryptionStateTracker::
    PasskeyTrustedVaultOnDeviceEncryptionStateTracker(
        syncer::SyncService* sync_service,
        trusted_vault::TrustedVaultClient* passkey_trusted_vault_client,
        PrefService* pref_service,
        CachingSecurityDomainChecker::CheckIsSecurityDomainEmptyCallback
            check_is_security_domain_empty)
    : security_domain_checker_(pref_service,
                               CHECK_DEREF(sync_service).GetAccountInfo(),
                               std::move(check_is_security_domain_empty)) {
  Initialize(sync_service, passkey_trusted_vault_client);
}

PasskeyTrustedVaultOnDeviceEncryptionStateTracker::
    ~PasskeyTrustedVaultOnDeviceEncryptionStateTracker() = default;

void PasskeyTrustedVaultOnDeviceEncryptionStateTracker::Initialize(
    syncer::SyncService* sync_service,
    trusted_vault::TrustedVaultClient* passkey_trusted_vault_client) {
  CHECK(passkey_trusted_vault_client);
  sync_service_observation_.Observe(sync_service);
  trusted_vault_client_observation_.Observe(passkey_trusted_vault_client);
  ComputeState();
}

void PasskeyTrustedVaultOnDeviceEncryptionStateTracker::OnStateChanged(
    syncer::SyncService* sync) {
  ComputeState();
}

void PasskeyTrustedVaultOnDeviceEncryptionStateTracker::OnSyncShutdown(
    syncer::SyncService* sync) {
  security_domain_checker_.CancelPendingFetch();
  sync_service_observation_.Reset();
  trusted_vault_client_observation_.Reset();
  SetState(OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
}

void PasskeyTrustedVaultOnDeviceEncryptionStateTracker::
    OnTrustedVaultKeysChanged(
        std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA>
            trigger) {
  security_domain_checker_.ClearCache();
  ComputeState();
}

void PasskeyTrustedVaultOnDeviceEncryptionStateTracker::
    OnTrustedVaultRecoverabilityChanged() {}

void PasskeyTrustedVaultOnDeviceEncryptionStateTracker::ComputeState() {
  // The logic of deriving the state based on `sync_service()` is similar for
  // passkey state tracker and for password state tracker.
  // TODO(crbug.com/540854648): Consider moving the common logic to a base
  // class.
  CHECK(sync_service());
  if (sync_service()->HasDisableReason(
          syncer::SyncService::DISABLE_REASON_NOT_SIGNED_IN) ||
      sync_service()->GetAccountInfo().gaia.empty()) {
    security_domain_checker_.ClearCache();
    SetState(OnDeviceEncryptionState::kProfileNotSignedIn);
    return;
  }
  if (sync_service()->GetTransportState() ==
      syncer::SyncService::TransportState::PAUSED) {
    security_domain_checker_.CancelPendingFetch();
    SetState(OnDeviceEncryptionState::kProfileSignInPending);
    return;
  }
  if (!sync_service()->IsEngineInitialized()) {
    security_domain_checker_.CancelPendingFetch();
    SetState(OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
    return;
  }

  syncer::SyncUserSettings* user_settings = sync_service()->GetUserSettings();
  if (!user_settings || !user_settings->GetSelectedTypes().Has(
                            syncer::UserSelectableType::kPasswords)) {
    // TODO(crbug.com/540854648): Consider introducing separate states for
    // cases when sync is disabled by a user or by an enterprise policy.
    security_domain_checker_.CancelPendingFetch();
    SetState(OnDeviceEncryptionState::kPasswordAndPasskeySyncDisabled);
    return;
  }

  // Keep the checker's account up to date before querying it, in case
  // `OnTrustedVaultKeysChanged()` runs before `OnStateChanged()`. If the
  // account's Gaia ID stays the same, `SetCurrentAccount()` does not clear the
  // cache.
  security_domain_checker_.SetCurrentAccount(sync_service()->GetAccountInfo());

  if (std::optional<CachingSecurityDomainChecker::CachedState> cached_state =
          security_domain_checker_.GetCachedState()) {
    SetState(ToOnDeviceEncryptionState(*cached_state));
    return;
  }

  // Set `kOnDeviceEncryptionStateNotAvailable` before starting the fetch so a
  // synchronous `FetchKeys()` completion (which invokes `SetState()` inline) is
  // not overwritten. `base::Unretained(this)` is safe because
  // `security_domain_checker_` is a member whose destructor invalidates all
  // pending callbacks before the `OnDeviceEncryptionStateTracker` base
  // subobject is destroyed.
  SetState(OnDeviceEncryptionState::kOnDeviceEncryptionStateNotAvailable);
  security_domain_checker_.FetchState(
      passkey_trusted_vault_client(),
      base::BindOnce(&ToOnDeviceEncryptionState)
          .Then(base::BindOnce(
              &PasskeyTrustedVaultOnDeviceEncryptionStateTracker::SetState,
              base::Unretained(this))));
}

syncer::SyncService*
PasskeyTrustedVaultOnDeviceEncryptionStateTracker::sync_service() {
  return sync_service_observation_.GetSource();
}

trusted_vault::TrustedVaultClient*
PasskeyTrustedVaultOnDeviceEncryptionStateTracker::
    passkey_trusted_vault_client() {
  return trusted_vault_client_observation_.GetSource();
}

}  // namespace password_manager
