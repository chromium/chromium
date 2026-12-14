// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/metrics/android_session_durations_service_factory.h"

#include <vector>

#include "base/no_destructor.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/android/metrics/android_session_durations_service.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/profiles/incognito_helpers.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"

namespace {
std::vector<AndroidSessionDurationsService*> GetForAllActiveProfiles() {
  std::vector<AndroidSessionDurationsService*> services;
  ProfileManager* profile_manager =
      g_browser_process ? g_browser_process->profile_manager() : nullptr;
  if (!profile_manager) {
    return services;
  }

  for (Profile* profile : profile_manager->GetLoadedProfiles()) {
    // Per class contract, only regular profiles and their primary OTR
    // (Incognito/Isolated) profiles are measured; primary OTR profiles are not
    // in GetLoadedProfiles() and are queried below.
    if (!profile->IsRegularProfile()) {
      continue;
    }
    // GetForProfile() may return null in tests (ServiceIsNULLWhileTesting()).
    if (auto* service =
            AndroidSessionDurationsServiceFactory::GetForProfile(profile)) {
      services.push_back(service);
    }
    if (Profile* otr_profile =
            profile->GetPrimaryOTRProfile(/*create_if_needed=*/false)) {
      // GetForProfile() may return null in tests (ServiceIsNULLWhileTesting()).
      if (auto* service = AndroidSessionDurationsServiceFactory::GetForProfile(
              otr_profile)) {
        services.push_back(service);
      }
    }
  }
  return services;
}
}  // namespace

// static
AndroidSessionDurationsService*
AndroidSessionDurationsServiceFactory::GetForProfile(Profile* profile) {
  return static_cast<AndroidSessionDurationsService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

// static
AndroidSessionDurationsServiceFactory*
AndroidSessionDurationsServiceFactory::GetInstance() {
  static base::NoDestructor<AndroidSessionDurationsServiceFactory> instance;
  return instance.get();
}

// static
void AndroidSessionDurationsServiceFactory::OnAppEnterForeground(
    base::TimeTicks session_start) {
  for (auto* service : GetForAllActiveProfiles()) {
    service->OnAppEnterForeground(session_start);
  }
}

// static
void AndroidSessionDurationsServiceFactory::OnAppEnterBackground(
    base::TimeDelta session_length) {
  for (auto* service : GetForAllActiveProfiles()) {
    service->OnAppEnterBackground(session_length);
  }
}

AndroidSessionDurationsServiceFactory::AndroidSessionDurationsServiceFactory()
    : ProfileKeyedServiceFactory(
          "AndroidSessionDurationsService",
          // Lifetime metric is only recorded for Regular, Incognito, and
          // Isolated profiles.
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOwnInstance)
              .WithIsolatedMode(ProfileSelection::kOwnInstance)
              .WithGuest(ProfileSelection::kOriginalOnly)
              .WithSystem(ProfileSelection::kOriginalOnly)
              .Build()) {
  DependsOn(SyncServiceFactory::GetInstance());
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(ProfileMetricsServiceFactory::GetInstance());
}

AndroidSessionDurationsServiceFactory::
    ~AndroidSessionDurationsServiceFactory() = default;

std::unique_ptr<KeyedService>
AndroidSessionDurationsServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  Profile* profile = Profile::FromBrowserContext(context);
  if (profile->IsOffTheRecord() &&
      !profile->IsPrimaryOTRProfileWithRegularParent()) {
    return nullptr;
  }

  std::unique_ptr<AndroidSessionDurationsService> service =
      std::make_unique<AndroidSessionDurationsService>();
  if (profile->IsPrimaryOTRProfileWithRegularParent()) {
    AndroidSessionDurationsService::OffTheRecordProfileType
        off_the_record_profile_type =
            profile->IsEnterpriseIsolatedModeProfile()
                ? AndroidSessionDurationsService::OffTheRecordProfileType::
                      kIsolated
                : AndroidSessionDurationsService::OffTheRecordProfileType::
                      kIncognito;
    service->InitializeForIncognitoAndIsolatedProfile(
        off_the_record_profile_type);
  } else {
    service->InitializeForRegularProfile(
        profile->GetPrefs(), SyncServiceFactory::GetForProfile(profile),
        IdentityManagerFactory::GetForProfile(profile),
        ProfileMetricsServiceFactory::GetForProfile(profile));
  }
  return service;
}

bool AndroidSessionDurationsServiceFactory::ServiceIsNULLWhileTesting() const {
  return true;
}

bool AndroidSessionDurationsServiceFactory::ServiceIsCreatedWithBrowserContext()
    const {
  return true;
}
