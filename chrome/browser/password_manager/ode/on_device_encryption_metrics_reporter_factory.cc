// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/ode/on_device_encryption_metrics_reporter_factory.h"

#include <memory>
#include <utility>

#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "components/password_manager/core/browser/ode/on_device_encryption_metrics_reporter.h"
#include "components/password_manager/core/browser/ode/on_device_encryption_state_tracker.h"
#include "components/password_manager/core/browser/ode/password_trusted_vault_on_device_encryption_state_tracker.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/sync/service/sync_service.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "components/password_manager/core/browser/ode/caching_security_domain_checker.h"
#include "components/password_manager/core/browser/ode/passkey_trusted_vault_on_device_encryption_state_tracker.h"
#include "components/trusted_vault/trusted_vault_service.h"
#else
#include "chrome/browser/password_manager/ode/chrome_passkey_on_device_encryption_state_tracker.h"
#include "chrome/browser/webauthn/enclave_manager_factory.h"
#include "chrome/browser/webauthn/passkey_model_factory.h"
#endif

namespace password_manager {

// static
OnDeviceEncryptionMetricsReporter*
OnDeviceEncryptionMetricsReporterFactory::GetForProfile(Profile* profile) {
  return static_cast<OnDeviceEncryptionMetricsReporter*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
OnDeviceEncryptionMetricsReporterFactory*
OnDeviceEncryptionMetricsReporterFactory::GetInstance() {
  static base::NoDestructor<OnDeviceEncryptionMetricsReporterFactory> instance;
  return instance.get();
}

OnDeviceEncryptionMetricsReporterFactory::
    OnDeviceEncryptionMetricsReporterFactory()
    : ProfileKeyedServiceFactory("OnDeviceEncryptionMetricsReporter",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(SyncServiceFactory::GetInstance());
#if BUILDFLAG(IS_ANDROID)
  DependsOn(TrustedVaultServiceFactory::GetInstance());
#else
  DependsOn(PasskeyModelFactory::GetInstance());
  DependsOn(EnclaveManagerFactory::GetInstance());
#endif
}

OnDeviceEncryptionMetricsReporterFactory::
    ~OnDeviceEncryptionMetricsReporterFactory() = default;

std::unique_ptr<KeyedService>
OnDeviceEncryptionMetricsReporterFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  Profile* profile = Profile::FromBrowserContext(context);
  // TODO(crbug.com/540854648): Handle cases when `GetForProfile()` returns
  // null here and use `CHECK` in the state tracker constructors instead.
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile);

#if BUILDFLAG(IS_ANDROID)
  trusted_vault::TrustedVaultService* trusted_vault_service =
      TrustedVaultServiceFactory::GetForProfile(profile);
  trusted_vault::TrustedVaultClient* passkey_trusted_vault_client =
      trusted_vault_service ? trusted_vault_service->GetTrustedVaultClient(
                                  trusted_vault::SecurityDomainId::kPasskeys)
                            : nullptr;
  std::unique_ptr<OnDeviceEncryptionStateTracker> passkey_tracker;
  if (sync_service && passkey_trusted_vault_client) {
    passkey_tracker =
        std::make_unique<PasskeyTrustedVaultOnDeviceEncryptionStateTracker>(
            sync_service, passkey_trusted_vault_client, profile->GetPrefs());
  } else {
    // Use a no-op tracker when underlying services are unavailable.
    passkey_tracker = std::make_unique<OnDeviceEncryptionStateTracker>();
  }
#else
  // TODO(crbug.com/540854648): Handle cases when `GetForProfile()` returns
  // null here and use `CHECK` in the state tracker constructors instead.
  webauthn::PasskeyModel* passkey_model =
      PasskeyModelFactory::GetForProfile(profile);
  EnclaveManagerInterface* enclave_manager =
      EnclaveManagerFactory::GetForProfile(profile);

  auto passkey_tracker =
      std::make_unique<ChromePasskeyOnDeviceEncryptionStateTracker>(
          sync_service, enclave_manager, passkey_model);
#endif

  auto password_tracker =
      std::make_unique<PasswordTrustedVaultOnDeviceEncryptionStateTracker>(
          sync_service);

  return std::make_unique<OnDeviceEncryptionMetricsReporter>(
      std::move(passkey_tracker), std::move(password_tracker),
      profile->GetPrefs(), IdentityManagerFactory::GetForProfile(profile));
}

void OnDeviceEncryptionMetricsReporterFactory::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  OnDeviceEncryptionMetricsReporter::RegisterProfilePrefs(registry);
#if BUILDFLAG(IS_ANDROID)
  CachingSecurityDomainChecker::RegisterProfilePrefs(registry);
#endif
}

bool OnDeviceEncryptionMetricsReporterFactory::
    ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool OnDeviceEncryptionMetricsReporterFactory::ServiceIsNULLWhileTesting()
    const {
  return true;
}

}  // namespace password_manager
