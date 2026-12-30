// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"

#include <memory>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_service.h"
#include "device/fido/public/features.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/trusted_vault/android/trusted_vault_client_android.h"
#else
#include <utility>

#include "base/check_is_test.h"
#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "chrome/browser/browser_process.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/standalone_trusted_vault_client.h"
#include "components/trusted_vault/standalone_trusted_vault_frontend.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/common/chrome_version.h"
#endif

namespace {

#if BUILDFLAG(IS_MAC)
constexpr char kICloudKeychainAccessGroupPrefix[] = MAC_TEAM_IDENTIFIER_STRING;
#endif

#if BUILDFLAG(IS_ANDROID)
std::unique_ptr<trusted_vault::TrustedVaultService> CreateTrustedVaultService(
    Profile* profile) {
  trusted_vault::TrustedVaultClientAndroid::GetAccountInfoByGaiaIdCallback
      account_info_callback = base::BindRepeating(
          [](signin::IdentityManager* identity_manager,
             const GaiaId& gaia_id) -> CoreAccountInfo {
            return identity_manager->FindExtendedAccountInfoByGaiaId(gaia_id)
                .GetCoreAccountInfo();
          },
          IdentityManagerFactory::GetForProfile(profile));

  return std::make_unique<trusted_vault::TrustedVaultService>(
      std::make_unique<trusted_vault::TrustedVaultClientAndroid>(
          trusted_vault::SecurityDomainId::kChromeSync, account_info_callback),
      std::make_unique<trusted_vault::TrustedVaultClientAndroid>(
          trusted_vault::SecurityDomainId::kPasskeys, account_info_callback));
}
#else
const void* const kStandaloneFrontendUserDataKey =
    &kStandaloneFrontendUserDataKey;

// Non-owning handle stored in `Profile::UserData` so other desktop
// KeyedServiceFactories (such as `GpmPinServiceFactory`) can share the same
// `StandaloneTrustedVaultFrontend` without introducing a separate KeyedService
// or changing teardown ordering.
struct StandaloneFrontendUserData : public base::SupportsUserData::Data {
  explicit StandaloneFrontendUserData(
      base::WeakPtr<trusted_vault::StandaloneTrustedVaultFrontend> frontend)
      : frontend(std::move(frontend)) {}
  ~StandaloneFrontendUserData() override = default;

  base::WeakPtr<trusted_vault::StandaloneTrustedVaultFrontend> frontend;
};

std::unique_ptr<trusted_vault::TrustedVaultService>
CreateTrustedVaultServiceWithFrontend(
    Profile* profile,
    scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend> frontend);

std::unique_ptr<trusted_vault::TrustedVaultService> CreateTrustedVaultService(
    Profile* profile) {
  auto frontend =
      base::MakeRefCounted<trusted_vault::StandaloneTrustedVaultFrontend>(
          base::FeatureList::IsEnabled(
              trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption)
              ? g_browser_process->os_crypt_async()
              : nullptr,
#if BUILDFLAG(IS_MAC)
          kICloudKeychainAccessGroupPrefix,
#endif
          /*base_dir=*/profile->GetPath(),
          IdentityManagerFactory::GetForProfile(profile),
          profile->GetDefaultStoragePartition()
              ->GetURLLoaderFactoryForBrowserProcess());

  return CreateTrustedVaultServiceWithFrontend(profile, std::move(frontend));
}

std::unique_ptr<trusted_vault::TrustedVaultService>
CreateTrustedVaultServiceWithFrontend(
    Profile* profile,
    scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend> frontend) {
  CHECK(profile);
  CHECK(!profile->IsOffTheRecord());
  CHECK(frontend);
  const bool local_gpm_passkeys_enabled =
      base::FeatureList::IsEnabled(device::kWebAuthnLocalGpmPasskeys) &&
      base::FeatureList::IsEnabled(
          trusted_vault::kTrustedVaultSharedRecoveryFactorsAndEncryption);
  if (local_gpm_passkeys_enabled) {
    profile->SetUserData(
        kStandaloneFrontendUserDataKey,
        std::make_unique<StandaloneFrontendUserData>(frontend->GetWeakPtr()));
  }

  auto chrome_sync_client =
      std::make_unique<trusted_vault::StandaloneTrustedVaultClient>(
          trusted_vault::SecurityDomainId::kChromeSync, frontend);

  auto passkeys_client =
      local_gpm_passkeys_enabled
          ? std::make_unique<trusted_vault::StandaloneTrustedVaultClient>(
                trusted_vault::SecurityDomainId::kPasskeys, frontend)
          : nullptr;

  return std::make_unique<trusted_vault::TrustedVaultService>(
      std::move(chrome_sync_client), std::move(passkeys_client));
}
#endif

std::unique_ptr<KeyedService> BuildTrustedVaultService(
    content::BrowserContext* context) {
  Profile* profile = Profile::FromBrowserContext(context);
  CHECK(!profile->IsOffTheRecord());
  return CreateTrustedVaultService(profile);
}

}  // namespace

// static
trusted_vault::TrustedVaultService* TrustedVaultServiceFactory::GetForProfile(
    Profile* profile) {
  return static_cast<trusted_vault::TrustedVaultService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

#if !BUILDFLAG(IS_ANDROID)
// static
scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend>
TrustedVaultServiceFactory::GetFrontendForProfile(Profile* profile) {
  if (!GetForProfile(profile)) {
    return nullptr;
  }
  auto* data = static_cast<StandaloneFrontendUserData*>(
      profile->GetUserData(kStandaloneFrontendUserDataKey));
  return data && data->frontend ? base::WrapRefCounted(data->frontend.get())
                                : nullptr;
}

// static
std::unique_ptr<KeyedService>
TrustedVaultServiceFactory::BuildServiceWithFrontendForTesting(
    Profile* profile,
    scoped_refptr<trusted_vault::StandaloneTrustedVaultFrontend> frontend) {
  CHECK_IS_TEST();
  return CreateTrustedVaultServiceWithFrontend(profile, std::move(frontend));
}
#endif

// static
TrustedVaultServiceFactory* TrustedVaultServiceFactory::GetInstance() {
  static base::NoDestructor<TrustedVaultServiceFactory> instance;
  return instance.get();
}

// static
BrowserContextKeyedServiceFactory::TestingFactory
TrustedVaultServiceFactory::GetDefaultFactory() {
  return base::BindRepeating(&BuildTrustedVaultService);
}

TrustedVaultServiceFactory::TrustedVaultServiceFactory()
    : ProfileKeyedServiceFactory(
          "TrustedVaultService",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOriginalOnly)
              // TODO(crbug.com/40257657): Check if this service is needed in
              // Guest mode. Currently it is required due to dependent services
              // (e.g. SyncService) that have similar TODO, if they stop being
              // used in Guest mode, this service could stop to be used as well.
              .WithGuest(ProfileSelection::kOriginalOnly)
              // TODO(crbug.com/41488885): Check if this service is needed for
              // Ash Internals.
              .WithAshInternals(ProfileSelection::kOriginalOnly)
              .Build()) {
  DependsOn(IdentityManagerFactory::GetInstance());
}

TrustedVaultServiceFactory::~TrustedVaultServiceFactory() = default;

std::unique_ptr<KeyedService>
TrustedVaultServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  return BuildTrustedVaultService(context);
}

#if !BUILDFLAG(IS_ANDROID)
void TrustedVaultServiceFactory::BrowserContextShutdown(
    content::BrowserContext* context) {
  // `TrustedVaultService` (and external `scoped_refptr` holders) can keep the
  // frontend alive past shutdown start or `SetTestingFactory()` replacement, so
  // stop exposing it via `UserData` as soon as shutdown begins.
  context->RemoveUserData(kStandaloneFrontendUserDataKey);
  BrowserContextKeyedServiceFactory::BrowserContextShutdown(context);
}
#endif

bool TrustedVaultServiceFactory::ServiceIsNULLWhileTesting() const {
  return true;
}
