// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_content_annotations/page_embeddings_dark_experiment_service_factory.h"

#include <memory>

#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "chrome/browser/page_content_annotations/page_embeddings_dark_experiment_service.h"
#include "chrome/browser/page_content_annotations/page_embeddings_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "components/page_content_annotations/content/page_embeddings_service.h"

namespace page_content_annotations {

// static
PageEmbeddingsDarkExperimentService*
PageEmbeddingsDarkExperimentServiceFactory::GetForProfile(Profile* profile) {
  return static_cast<PageEmbeddingsDarkExperimentService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
PageEmbeddingsDarkExperimentServiceFactory*
PageEmbeddingsDarkExperimentServiceFactory::GetInstance() {
  static base::NoDestructor<PageEmbeddingsDarkExperimentServiceFactory>
      instance;
  return instance.get();
}

PageEmbeddingsDarkExperimentServiceFactory::
    PageEmbeddingsDarkExperimentServiceFactory()
    : ProfileKeyedServiceFactory(
          "PageEmbeddingsDarkExperimentService",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOriginalOnly)
              .Build()) {
  DependsOn(PageEmbeddingsServiceFactory::GetInstance());
}

PageEmbeddingsDarkExperimentServiceFactory::
    ~PageEmbeddingsDarkExperimentServiceFactory() = default;

std::unique_ptr<KeyedService> PageEmbeddingsDarkExperimentServiceFactory::
    BuildServiceInstanceForBrowserContext(
        content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(kPageEmbeddingsDarkExperiment)) {
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(context);
  PageEmbeddingsService* page_embeddings_service =
      PageEmbeddingsServiceFactory::GetForProfile(profile);
  if (!page_embeddings_service) {
    return nullptr;
  }

  PageEmbeddingsService::UsageMode usage_mode =
      kPageEmbeddingsDarkExperimentMode.Get() ==
              PageEmbeddingsDarkExperimentMode::kContinuous
          ? PageEmbeddingsService::kContinuous
          : PageEmbeddingsService::kOnDemand;

  return std::make_unique<PageEmbeddingsDarkExperimentService>(
      page_embeddings_service, usage_mode);
}

bool PageEmbeddingsDarkExperimentServiceFactory::
    ServiceIsCreatedWithBrowserContext() const {
  return true;
}

}  // namespace page_content_annotations
