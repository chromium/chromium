// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/gpm_pin_service_factory.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "chrome/browser/webauthn/gpm/local_gpm_passkeys_util.h"
#include "chrome/browser/webauthn/gpm_pin_service.h"
#include "components/trusted_vault/standalone_trusted_vault_frontend.h"
#include "components/trusted_vault/standalone_trusted_vault_gpm_pin_client.h"

namespace webauthn {

// static
GpmPinService* GpmPinServiceFactory::GetForProfile(Profile* profile) {
  if (!IsLocalGpmPasskeysEnabled()) {
    return nullptr;
  }
  return static_cast<GpmPinService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
GpmPinServiceFactory* GpmPinServiceFactory::GetInstance() {
  static base::NoDestructor<GpmPinServiceFactory> instance;
  return instance.get();
}

GpmPinServiceFactory::GpmPinServiceFactory()
    : ProfileKeyedServiceFactory("GpmPinService",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(TrustedVaultServiceFactory::GetInstance());
}

GpmPinServiceFactory::~GpmPinServiceFactory() = default;

std::unique_ptr<KeyedService>
GpmPinServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  CHECK(IsLocalGpmPasskeysEnabled());
  Profile* profile = Profile::FromBrowserContext(context);
  scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend> frontend =
      TrustedVaultServiceFactory::GetFrontendForProfile(profile);
  if (!frontend) {
    return nullptr;
  }
  return std::make_unique<GpmPinService>(
      IdentityManagerFactory::GetForProfile(profile),
      std::make_unique<trusted_vault::StandaloneTrustedVaultGpmPinClient>(
          std::move(frontend)));
}

}  // namespace webauthn
