// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autocomplete/on_device_tail_model_service_factory.h"

#include <memory>

#include "base/i18n/language_tag.h"
#include "base/no_destructor.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/optimization_guide/model_execution/optimization_guide_global_state.h"
#include "chrome/browser/optimization_guide/optimization_guide_global_state_holder_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_global_state_holder_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/on_device_tail_model_service.h"

// static
OnDeviceTailModelServiceFactory*
OnDeviceTailModelServiceFactory::GetInstance() {
  static base::NoDestructor<OnDeviceTailModelServiceFactory> instance;
  return instance.get();
}

// static
OnDeviceTailModelService* OnDeviceTailModelServiceFactory::GetForProfile(
    Profile* profile) {
  return static_cast<OnDeviceTailModelService*>(
      GetInstance()->GetServiceForBrowserContext(profile, true));
}

OnDeviceTailModelServiceFactory::OnDeviceTailModelServiceFactory()
    : ProfileKeyedServiceFactory(
          "OnDeviceTailModelService",
          // This service will be accessible for both regular and guest profile
          // in both original and OTR mode.
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOwnInstance)
              .WithGuest(ProfileSelection::kOwnInstance)
              // TODO(crbug.com/41488885): Check if this service is needed for
              // Ash Internals.
              .WithAshInternals(ProfileSelection::kOwnInstance)
              .Build()) {
  DependsOn(
      OptimizationGuideGlobalStateHolderKeyedServiceFactory::GetInstance());
}

OnDeviceTailModelServiceFactory::~OnDeviceTailModelServiceFactory() = default;

std::unique_ptr<KeyedService>
OnDeviceTailModelServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  const base::i18n::LanguageTag& locale =
      g_browser_process->GetFeatures()->application_locale_storage()->GetTag();
  if (!OmniboxFieldTrial::IsOnDeviceTailSuggestEnabled(locale)) {
    return nullptr;
  }
  Profile* profile = Profile::FromBrowserContext(context);
  OptimizationGuideGlobalStateHolderKeyedService* global_state_service =
      OptimizationGuideGlobalStateHolderKeyedServiceFactory::GetForProfile(
          profile);
  return global_state_service
             ? std::make_unique<OnDeviceTailModelService>(
                   &global_state_service->GetGlobalState().model_provider())
             : nullptr;
}

bool OnDeviceTailModelServiceFactory::ServiceIsCreatedWithBrowserContext()
    const {
  return !features::IsLazyOptimizationGuideModelsEnabled();
}

bool OnDeviceTailModelServiceFactory::ServiceIsCreatedAfterStartup() const {
  return features::IsLazyOptimizationGuideModelsEnabled();
}

bool OnDeviceTailModelServiceFactory::ServiceIsNULLWhileTesting() const {
  return true;
}
