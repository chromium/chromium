// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/factories/account_password_store_factory.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/password_manager/factories/credentials_cleaner_runner_factory.h"
#include "chrome/browser/password_manager/factories/password_store_backend_factory.h"
#include "chrome/browser/password_manager/factories/password_store_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/profiles/refcounted_profile_keyed_service_factory.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/password_manager/core/browser/affiliation/password_affiliation_source_adapter.h"
#include "components/password_manager/core/browser/password_store/password_store.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store_factory_util.h"
#include "components/prefs/pref_service.h"
#include "components/sync/base/data_type_histogram.h"
#include "components/sync/base/pref_names.h"
#include "content/public/browser/storage_partition.h"

namespace {

using password_manager::PasswordStore;
using password_manager::PasswordStoreInterface;

network::mojom::NetworkContext* GetNetworkContext(Profile* profile) {
  return g_browser_process->profile_manager()->IsValidProfile(profile)
             ? profile->GetDefaultStoragePartition()->GetNetworkContext()
             : nullptr;
}

#if !BUILDFLAG(IS_ANDROID)
void MaybeClearStatsTableForSyncToSigninMigration(PasswordStoreInterface* store,
                                                  PrefService* prefs) {
  if (!prefs->GetBoolean(
          syncer::prefs::kCleanUpStatsTableFromAccountPasswordStore)) {
    return;
  }
  syncer::RecordSyncToSigninMigrationStatsTableCleanupStep(
      syncer::SyncToSigninMigrationStatsTableCleanupStep::kCleanupStarted);
  base::OnceClosure callback = base::BindOnce(
      [](PrefService* prefs) {
        prefs->ClearPref(
            syncer::prefs::kCleanUpStatsTableFromAccountPasswordStore);
        syncer::RecordSyncToSigninMigrationStatsTableCleanupStep(
            syncer::SyncToSigninMigrationStatsTableCleanupStep::
                kCleanupFinishedAndPrefCleared);
      },
      prefs);
  if (auto* stats_store = store->GetSmartBubbleStatsStore()) {
    stats_store->RemoveStatisticsByOriginAndTime(
        base::NullCallback(), base::Time::Min(), base::Time::Max(),
        std::move(callback));
  } else {
    // Mark the cleanup as finished if there's no stats store.
    std::move(callback).Run();
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

scoped_refptr<RefcountedKeyedService> BuildPasswordStore(
    content::BrowserContext* context) {
  Profile* profile = Profile::FromBrowserContext(context);
  CHECK(!profile->IsOffTheRecord(), base::NotFatalUntil::M163);
  affiliations::AffiliationService* affiliation_service = nullptr;
#if !BUILDFLAG(IS_ANDROID)
  affiliation_service = AffiliationServiceFactory::GetForProfile(profile);
#endif

  scoped_refptr<PasswordStore> ps =
      base::MakeRefCounted<password_manager::PasswordStore>(
          CreatePasswordStoreBackend(password_manager::kAccountStore,
                                     profile->GetPath(), profile->GetPrefs(),
                                     g_browser_process->os_crypt_async(),
                                     affiliation_service));

  ps->Init();
  password_manager::SanitizeAndMigrateCredentials(
      CredentialsCleanerRunnerFactory::GetForProfile(profile), ps.get(),
      password_manager::kAccountStore, profile->GetPrefs(), base::Seconds(60),
      base::BindRepeating(&GetNetworkContext, profile));
#if !BUILDFLAG(IS_ANDROID)
  // Android gets logins with affiliations directly from the backend.
  auto password_affiliation_adapter =
      std::make_unique<password_manager::PasswordAffiliationSourceAdapter>();
  password_affiliation_adapter->RegisterPasswordStore(ps.get());
  CHECK(affiliation_service);
  affiliation_service->RegisterSource(std::move(password_affiliation_adapter));
  // Clear the stats table from the account store, if marked.
  MaybeClearStatsTableForSyncToSigninMigration(ps.get(), profile->GetPrefs());
#endif  // !BUILDFLAG(IS_ANDROID)
  return ps;
}

}  // namespace

// static
scoped_refptr<PasswordStoreInterface>
AccountPasswordStoreFactory::GetForProfile(Profile* profile,
                                           ServiceAccessType access_type) {
  // |profile| gets always redirected to a non-Incognito profile below, so
  // Incognito & IMPLICIT_ACCESS means that incognito browsing session would
  // result in traces in the normal profile without the user knowing it.
  if (access_type == ServiceAccessType::IMPLICIT_ACCESS &&
      profile->IsOffTheRecord()) {
    return nullptr;
  }
  return base::WrapRefCounted(
      static_cast<password_manager::PasswordStoreInterface*>(
          GetInstance()->GetServiceForBrowserContext(profile, true).get()));
}

// static
bool AccountPasswordStoreFactory::HasStore(Profile* profile) {
  return GetInstance()->GetServiceForBrowserContext(
             profile, /*create=*/false) != nullptr;
}

// static
AccountPasswordStoreFactory* AccountPasswordStoreFactory::GetInstance() {
  static base::NoDestructor<AccountPasswordStoreFactory> instance;
  return instance.get();
}

AccountPasswordStoreFactory::AccountPasswordStoreFactory()
    : RefcountedProfileKeyedServiceFactory(
          "AccountPasswordStore",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kRedirectedToOriginal)
              .WithAshInternals(ProfileSelection::kNone)
              .Build()) {
  DependsOn(AffiliationServiceFactory::GetInstance());
  DependsOn(CredentialsCleanerRunnerFactory::GetInstance());
}

AccountPasswordStoreFactory::~AccountPasswordStoreFactory() = default;

AccountPasswordStoreFactory::TestingFactory
AccountPasswordStoreFactory::GetDefaultFactoryForTesting() {
  return base::BindRepeating(&BuildPasswordStore);
}

scoped_refptr<RefcountedKeyedService>
AccountPasswordStoreFactory::BuildServiceInstanceFor(
    content::BrowserContext* context) const {
  return BuildPasswordStore(context);
}

bool AccountPasswordStoreFactory::ServiceIsNULLWhileTesting() const {
  return true;
}

void AccountPasswordStoreFactory::BrowserContextShutdown(
    content::BrowserContext* context) {
  // Only track the context that owns the store, not the ones redirected to it.
  if (GetBrowserContextToUse(context) == context) {
    context_tracker_.OnContextShutdown(
        context,
        static_cast<PasswordStoreInterface*>(
            GetServiceForBrowserContext(context, /*create=*/false).get()));
  }
  RefcountedProfileKeyedServiceFactory::BrowserContextShutdown(context);
}

void AccountPasswordStoreFactory::BrowserContextDestroyed(
    content::BrowserContext* context) {
  context_tracker_.OnContextDestroyed(context);
  RefcountedProfileKeyedServiceFactory::BrowserContextDestroyed(context);
}
