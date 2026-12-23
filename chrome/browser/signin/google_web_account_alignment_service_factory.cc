// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/google_web_account_alignment_service_factory.h"

#include <memory>

#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/metrics/tab_stats/tab_stats_tracker.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/google_web_account_alignment_service.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/google_web_account_alignment_recorder.h"

namespace {

std::unique_ptr<KeyedService> BuildGoogleWebAccountAlignmentService(
    content::BrowserContext* context) {
  if (!base::FeatureList::IsEnabled(
          switches::kMeasureGoogleWebAccountAlignment)) {
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(context);
  return std::make_unique<GoogleWebAccountAlignmentService>(
      CHECK_DEREF(profile), CHECK_DEREF(profile->GetPrefs()),
      CHECK_DEREF(IdentityManagerFactory::GetForProfile(profile)),
      AccountPreviewDataServiceFactory::GetForProfile(profile),
      CHECK_DEREF(ProfileMetricsServiceFactory::GetForProfile(profile)),
      metrics::TabStatsTracker::HasInstance()
          ? metrics::TabStatsTracker::GetInstance()
          : nullptr,
      ProfileBrowserCollection::GetForProfile(profile));
}

}  // namespace

// static
GoogleWebAccountAlignmentService*
GoogleWebAccountAlignmentServiceFactory::GetForProfile(Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  return static_cast<GoogleWebAccountAlignmentService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
GoogleWebAccountAlignmentServiceFactory*
GoogleWebAccountAlignmentServiceFactory::GetInstance() {
  static base::NoDestructor<GoogleWebAccountAlignmentServiceFactory> instance;
  return instance.get();
}

// static
BrowserContextKeyedServiceFactory::TestingFactory
GoogleWebAccountAlignmentServiceFactory::GetDefaultFactoryForTesting() {
  return base::BindRepeating(&BuildGoogleWebAccountAlignmentService);
}

GoogleWebAccountAlignmentServiceFactory::
    GoogleWebAccountAlignmentServiceFactory()
    : ProfileKeyedServiceFactory("GoogleWebAccountAlignmentService",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(IdentityManagerFactory::GetInstance());
  DependsOn(AccountPreviewDataServiceFactory::GetInstance());
  DependsOn(ProfileMetricsServiceFactory::GetInstance());
  DependsOn(BrowserManagerServiceFactory::GetInstance());
}

GoogleWebAccountAlignmentServiceFactory::
    ~GoogleWebAccountAlignmentServiceFactory() = default;

std::unique_ptr<KeyedService>
GoogleWebAccountAlignmentServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  return BuildGoogleWebAccountAlignmentService(context);
}

bool GoogleWebAccountAlignmentServiceFactory::
    ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool GoogleWebAccountAlignmentServiceFactory::ServiceIsNULLWhileTesting()
    const {
  return true;
}

void GoogleWebAccountAlignmentServiceFactory::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  signin::GoogleWebAccountAlignmentRecorder::RegisterProfilePrefs(registry);
}
