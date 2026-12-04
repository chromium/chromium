// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_policy_util.h"

#import <string>

#import "components/policy/core/common/management/management_service.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "components/variations/service/variations_service.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/policy/model/browser_management_service.h"
#import "ios/chrome/browser/policy/model/browser_management_service_factory.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_storage_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"

namespace {

// Policy integer value for `prefs::kGeminiActOnWebSettings`.
constexpr int kGeminiActOnWebSettingsEnabled = 0;

// Returns whether `profile`'s primary account is enterprise-managed. Queries
// `IdentityManager` directly rather than `AuthenticationService` because this
// helper can run re-entrantly during `AuthenticationService::Initialize()`,
// when `AuthenticationServiceFactory::GetForProfile()` returns nullptr.
bool IsPrimaryAccountManaged(ProfileIOS* profile) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  return identity_manager &&
         identity_manager
                 ->FindExtendedAccountInfo(
                     identity_manager->GetPrimaryAccountInfo(
                         signin::ConsentLevel::kSignin))
                 .IsManaged() == signin::Tribool::kTrue;
}

// Returns whether `profile` is a non-personal (work) profile. Non-personal
// profiles on iOS are enterprise-managed, so treating them as managed prevents
// a transient fail-open while `AccountInfo` or user cloud policies are still
// loading.
bool IsNonPersonalProfile(ProfileIOS* profile) {
  ProfileManagerIOS* profile_manager =
      GetApplicationContext()->GetProfileManager();
  ProfileAttributesStorageIOS* storage =
      profile_manager ? profile_manager->GetProfileAttributesStorage()
                      : nullptr;
  if (!storage) {
    return false;
  }
  const std::string& personal_profile_name = storage->GetPersonalProfileName();
  return !personal_profile_name.empty() &&
         profile->GetProfileName() != personal_profile_name;
}

// Returns whether the browser, device, profile, or account is
// enterprise-managed, or `kGeminiSparkSettings` is explicitly managed by
// policy.
bool IsManaged(ProfileIOS* profile, const PrefService* prefs) {
  policy::BrowserManagementService* browser_management =
      policy::BrowserManagementServiceFactory::GetForProfile(profile);
  policy::ManagementService* platform_management =
      policy::BrowserManagementServiceFactory::GetForPlatform();

  return (browser_management && browser_management->IsManaged()) ||
         (platform_management && platform_management->IsManaged()) ||
         IsPrimaryAccountManaged(profile) || IsNonPersonalProfile(profile) ||
         prefs->IsManagedPreference(prefs::kGeminiSparkSettings);
}

// Returns whether the client is a likely Google dogfood client.
bool IsLikelyDogfoodClient() {
  ApplicationContext* app_context = GetApplicationContext();
  variations::VariationsService* variations_service =
      app_context ? app_context->GetVariationsService() : nullptr;
  return variations_service && variations_service->IsLikelyDogfoodClient();
}

}  // namespace

bool IsRemoteActorCredentialSharingAllowedByPolicy(ProfileIOS* profile) {
  if (!profile || profile->IsOffTheRecord()) {
    return false;
  }

  PrefService* prefs = profile->GetPrefs();
  if (!prefs || IsIncognitoModeForced(prefs)) {
    return false;
  }

  // Prerequisite Gemini and Act-on-Web policies default to allowed (`0`), so
  // check them directly.
  if (!gemini::GeminiAllowedByPolicy(prefs) ||
      prefs->GetInteger(prefs::kGeminiActOnWebSettings) !=
          kGeminiActOnWebSettingsEnabled) {
    return false;
  }

  // `GeminiSparkSettings` defaults to disabled (`1`) and is enforced only for
  // managed users/devices (exempting dogfood clients, matching Desktop Glic).
  if (!IsManaged(profile, prefs) || IsLikelyDogfoodClient()) {
    return true;
  }

  return prefs->GetInteger(prefs::kGeminiSparkSettings) ==
         static_cast<int>(gemini::SparkSettingsPolicy::kAllowed);
}
