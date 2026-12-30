// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TRUSTED_VAULT_TRUSTED_VAULT_SERVICE_FACTORY_H_
#define CHROME_BROWSER_TRUSTED_VAULT_TRUSTED_VAULT_SERVICE_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/memory/scoped_refptr.h"
#endif

namespace trusted_vault {
#if !BUILDFLAG(IS_ANDROID)
class StandaloneTrustedVaultFrontend;
#endif
class TrustedVaultService;
}  // namespace trusted_vault

class Profile;

class TrustedVaultServiceFactory : public ProfileKeyedServiceFactory {
 public:
  static trusted_vault::TrustedVaultService* GetForProfile(Profile* profile);

#if !BUILDFLAG(IS_ANDROID)
  // Returns the shared `StandaloneTrustedVaultFrontend` owned by `profile`'s
  // `TrustedVaultService` clients, or null if `TrustedVaultService` is
  // unavailable (e.g. off-the-record profiles or unit tests without a testing
  // factory), if a testing factory builds `TrustedVaultService` without a
  // frontend, or if local GPM passkeys flags
  // (`device::kWebAuthnLocalGpmPasskeys` and
  // `trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption`) are
  // disabled. `profile` must be non-null.
  //
  // Callers that retain the returned `scoped_refptr` across profile lifetime
  // (such as another `KeyedService`) must declare
  // `DependsOn(TrustedVaultServiceFactory::GetInstance())` and release their
  // reference in `KeyedService::Shutdown()` so `StandaloneTrustedVaultFrontend`
  // is destroyed before `IdentityManager`.
  static scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend>
  GetFrontendForProfile(Profile* profile);

  // Test-only helper that builds a `TrustedVaultService` backed by `frontend`
  // and (when the local GPM passkeys flags are enabled) associates it with
  // `profile` so `GetFrontendForProfile(profile)` returns `frontend`.
  // `profile` must be non-null and not off-the-record, and `frontend` must be
  // non-null (enforced with `CHECK`).
  static std::unique_ptr<KeyedService> BuildServiceWithFrontendForTesting(
      Profile* profile,
      scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend> frontend);
#endif

  static TrustedVaultServiceFactory* GetInstance();

  // Returns the default factory, useful in tests where it's null by default.
  static TestingFactory GetDefaultFactory();

 private:
  friend base::NoDestructor<TrustedVaultServiceFactory>;

  TrustedVaultServiceFactory();
  ~TrustedVaultServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
#if !BUILDFLAG(IS_ANDROID)
  void BrowserContextShutdown(content::BrowserContext* context) override;
#endif
  bool ServiceIsNULLWhileTesting() const override;
};

#endif  // CHROME_BROWSER_TRUSTED_VAULT_TRUSTED_VAULT_SERVICE_FACTORY_H_
