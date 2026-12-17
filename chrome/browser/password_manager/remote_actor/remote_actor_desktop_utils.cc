// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_desktop_utils.h"

#include <memory>
#include <string_view>

#include "base/check.h"
#include "base/notreached.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/password_manager/remote_actor/remote_actor_credential_sharing_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_config.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_controller.h"
#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/prefs/pref_service.h"
#include "components/sync/service/sync_service.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "components/password_manager/core/browser/password_manager_blocklist_policy.h"
#include "components/policy/core/browser/url_list/url_blocklist_manager.h"
#endif

namespace password_manager {

bool IsUrlDisallowedByPasswordManagerBlocklist(Profile* profile,
                                               const GURL& url) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  CHECK(profile);
  PrefService* prefs = profile->GetPrefs();
  CHECK(prefs);
  if (!prefs->HasPrefPath(prefs::kPasswordManagerBlocklist)) {
    return false;
  }
  PasswordManagerBlocklistPolicy* blocklist_policy =
      PasswordManagerBlocklistPolicyFactory::GetForBrowserContext(profile);
  return blocklist_policy &&
         blocklist_policy->GetURLBlocklistState(url) ==
             policy::URLBlocklist::URLBlocklistState::URL_IN_BLOCKLIST;
#else
  return false;
#endif
}

bool IsAllowedByRemoteActorPolicy(Profile* profile,
                                  RemoteActorType actor_type) {
  CHECK(profile);
  PrefService* prefs = profile->GetPrefs();
  CHECK(prefs);

  switch (actor_type) {
    case RemoteActorType::kGemini: {
      // Check whether the browser, device, or account is enterprise-managed, or
      // if the preference is explicitly set by enterprise policy.
      bool is_managed =
          glic::GlicEnabling::IsBrowserManaged(profile) ||
          glic::GlicEnabling::IsDeviceManaged() ||
          glic::GlicEnabling::IsEnterpriseAccount(profile) ||
          prefs->IsManagedPreference(glic::prefs::kGlicSparkPolicySettings);

      // Apply policy if managed, unless it's a dogfood client (matching Glic
      // policy behavior).
      if (is_managed && !glic::GlicEnabling::IsLikelyDogfoodClient()) {
        auto policy_state = static_cast<glic::prefs::GlicSparkPolicyState>(
            prefs->GetInteger(glic::prefs::kGlicSparkPolicySettings));
        if (policy_state != glic::prefs::GlicSparkPolicyState::kEnabled) {
          return false;
        }
      }
      return true;
    }
    case RemoteActorType::kSearch:
      return AimEligibilityService::IsAimAllowedByPolicy(prefs);
  }
  NOTREACHED();
}

PasswordStoreInterface* GetReadySyncedPasswordStoreForProfile(
    Profile* profile,
    std::string_view gaia_id) {
  CHECK(profile);
  PrefService* prefs = profile->GetPrefs();
  CHECK(prefs);
  if (!prefs->GetBoolean(prefs::kCredentialsEnableService)) {
    return nullptr;
  }
  const syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile);
  if (!VerifyRemoteActorUserIdentityAndSyncState(
          IdentityManagerFactory::GetForProfile(profile), sync_service,
          gaia_id)) {
    return nullptr;
  }
  const base::expected<RemoteActorSyncedStore, RemoteActorSyncedStoreError>
      store_or_error = GetRemoteActorSyncedStore(
          sync_service,
          ProfilePasswordStoreFactory::GetForProfile(
              profile, ServiceAccessType::EXPLICIT_ACCESS)
              .get(),
          AccountPasswordStoreFactory::GetForProfile(
              profile, ServiceAccessType::EXPLICIT_ACCESS)
              .get());
  if (!store_or_error.has_value() ||
      !IsRemoteActorStoreReadyForSaving(store_or_error->store, sync_service)) {
    return nullptr;
  }
  return store_or_error->store.get();
}

std::unique_ptr<RemoteActorCredentialSavingController>
CreateRemoteActorSavingController(Profile* profile,
                                  const RemoteActorConfig& actor_config) {
  CHECK(profile);
  CHECK(!profile->IsOffTheRecord());
  auto controller = std::make_unique<RemoteActorCredentialSavingController>(
      IdentityManagerFactory::GetForProfile(profile),
      SyncServiceFactory::GetForProfile(profile),
      ProfilePasswordStoreFactory::GetForProfile(
          profile, ServiceAccessType::EXPLICIT_ACCESS)
          .get(),
      AccountPasswordStoreFactory::GetForProfile(
          profile, ServiceAccessType::EXPLICIT_ACCESS)
          .get(),
      RemoteActorCredentialSharingServiceFactory::GetForProfile(profile),
      profile->GetPrefs());
  controller->SetActorParameters(actor_config.actor_type,
                                 actor_config.oauth_client_id,
                                 actor_config.task_namespace_id);
  return controller;
}

}  // namespace password_manager
