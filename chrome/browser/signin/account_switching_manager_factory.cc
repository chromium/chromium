// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_switching_manager_factory.h"

#include <memory>

#include "chrome/browser/browser_process.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/account_reconcilor_factory.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/signin/dice_migration_service_factory.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/signin/public/base/signin_prefs.h"

// static
signin::AccountSwitchingManager* AccountSwitchingManagerFactory::GetForProfile(
    Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  return static_cast<signin::AccountSwitchingManager*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
AccountSwitchingManagerFactory* AccountSwitchingManagerFactory::GetInstance() {
  static base::NoDestructor<AccountSwitchingManagerFactory> instance;
  return instance.get();
}

AccountSwitchingManagerFactory::AccountSwitchingManagerFactory()
    : ProfileKeyedServiceFactory("AccountSwitchingManager",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(ChromeSigninClientFactory::GetInstance());
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(AccountPreviewDataServiceFactory::GetInstance());
  DependsOn(SyncServiceFactory::GetInstance());
  DependsOn(AccountReconcilorFactory::GetInstance());
  DependsOn(ProfileMetricsServiceFactory::GetInstance());
  DependsOn(TemplateURLServiceFactory::GetInstance());
  DependsOn(BrowserManagerServiceFactory::GetInstance());
  DependsOn(DiceMigrationServiceFactory::GetInstance());
}

AccountSwitchingManagerFactory::~AccountSwitchingManagerFactory() = default;

std::unique_ptr<KeyedService>
AccountSwitchingManagerFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  Profile* profile = Profile::FromBrowserContext(context);
  if (!signin::AccountSwitchingManager::IsFeatureEnabled()) {
    // Clear any persisted switching tags and switch-back window when the
    // feature is disabled or rolled back so stale tags do not keep emitting
    // metrics without an active manager and a stale switch-back row cannot
    // reappear without tags if re-enabled (no-op if absent).
    if (PrefService* prefs = profile->GetPrefs()) {
      SigninPrefs signin_prefs(*prefs);
      signin_prefs.ClearAllAccountSwitchingTags();
      signin_prefs.ClearAllAccountSwitchingSwitchBackWindows();
    }
    return nullptr;
  }

  return std::make_unique<signin::AccountSwitchingManager>(
      profile->GetPrefs(),
      g_browser_process ? g_browser_process->local_state() : nullptr,
      ChromeSigninClientFactory::GetForProfile(profile),
      IdentityManagerFactory::GetForProfile(profile),
      AccountPreviewDataServiceFactory::GetForProfile(profile),
      SyncServiceFactory::GetForProfile(profile),
      AccountReconcilorFactory::GetForProfile(profile),
      ProfileMetricsServiceFactory::GetForProfile(profile),
      TemplateURLServiceFactory::GetForProfile(profile),
      ProfileBrowserCollection::GetForProfile(profile), profile->GetPath());
}

bool AccountSwitchingManagerFactory::ServiceIsCreatedWithBrowserContext()
    const {
  return true;
}

void AccountSwitchingManagerFactory::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  signin::AccountSwitchingManager::RegisterProfilePrefs(registry);
}
