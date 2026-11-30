// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ODE_PASSKEY_TRUSTED_VAULT_ON_DEVICE_ENCRYPTION_STATE_TRACKER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ODE_PASSKEY_TRUSTED_VAULT_ON_DEVICE_ENCRYPTION_STATE_TRACKER_H_

#include <memory>
#include <optional>

#include "base/scoped_observation.h"
#include "components/password_manager/core/browser/ode/caching_security_domain_checker.h"
#include "components/password_manager/core/browser/ode/on_device_encryption_state_tracker.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_observer.h"
#include "components/trusted_vault/trusted_vault_client.h"

class PrefService;

namespace password_manager {

// Monitors the on-device encryption state for passkeys via `TrustedVaultClient`
// of `hw_protected` security domain. Used on Android, where passkey encryption
// keys are managed via GMSCore.
// TODO(crbug.com/540854648): Refactor and consolidate the logic of tracking the
// passkey states (e.g., consider using `TrustedVaultClient` on all platforms:
// desktop, Android, and iOS).
class PasskeyTrustedVaultOnDeviceEncryptionStateTracker
    : public OnDeviceEncryptionStateTracker,
      public syncer::SyncServiceObserver,
      public trusted_vault::TrustedVaultClient::Observer {
 public:
  // `sync_service`, `passkey_trusted_vault_client`, and `pref_service` must be
  // non-null and outlive this instance.
  PasskeyTrustedVaultOnDeviceEncryptionStateTracker(
      syncer::SyncService* sync_service,
      trusted_vault::TrustedVaultClient* passkey_trusted_vault_client,
      PrefService* pref_service);

  // Creates a tracker using a custom `check_is_security_domain_empty` callback
  // instead of the platform security domain check.
  static std::unique_ptr<PasskeyTrustedVaultOnDeviceEncryptionStateTracker>
  CreateForTesting(
      syncer::SyncService* sync_service,
      trusted_vault::TrustedVaultClient* passkey_trusted_vault_client,
      PrefService* pref_service,
      CachingSecurityDomainChecker::CheckIsSecurityDomainEmptyCallback
          check_is_security_domain_empty);

  PasskeyTrustedVaultOnDeviceEncryptionStateTracker(
      const PasskeyTrustedVaultOnDeviceEncryptionStateTracker&) = delete;
  PasskeyTrustedVaultOnDeviceEncryptionStateTracker& operator=(
      const PasskeyTrustedVaultOnDeviceEncryptionStateTracker&) = delete;

  ~PasskeyTrustedVaultOnDeviceEncryptionStateTracker() override;

  // syncer::SyncServiceObserver:
  void OnStateChanged(syncer::SyncService* sync) override;
  void OnSyncShutdown(syncer::SyncService* sync) override;

  // trusted_vault::TrustedVaultClient::Observer:
  void OnTrustedVaultKeysChanged(
      std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger)
      override;
  void OnTrustedVaultRecoverabilityChanged() override;

 private:
  // Used by `CreateForTesting()` to construct the tracker with a custom
  // security domain check callback instead of the platform security domain
  // check.
  PasskeyTrustedVaultOnDeviceEncryptionStateTracker(
      syncer::SyncService* sync_service,
      trusted_vault::TrustedVaultClient* passkey_trusted_vault_client,
      PrefService* pref_service,
      CachingSecurityDomainChecker::CheckIsSecurityDomainEmptyCallback
          check_is_security_domain_empty);

  // Starts observing services and computes the initial state; shared by both
  // constructors to avoid duplicating setup logic.
  void Initialize(
      syncer::SyncService* sync_service,
      trusted_vault::TrustedVaultClient* passkey_trusted_vault_client);
  void ComputeState();

  syncer::SyncService* sync_service();
  trusted_vault::TrustedVaultClient* passkey_trusted_vault_client();

  CachingSecurityDomainChecker security_domain_checker_;

  base::ScopedObservation<syncer::SyncService, syncer::SyncServiceObserver>
      sync_service_observation_{this};
  base::ScopedObservation<trusted_vault::TrustedVaultClient,
                          trusted_vault::TrustedVaultClient::Observer>
      trusted_vault_client_observation_{this};
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ODE_PASSKEY_TRUSTED_VAULT_ON_DEVICE_ENCRYPTION_STATE_TRACKER_H_
