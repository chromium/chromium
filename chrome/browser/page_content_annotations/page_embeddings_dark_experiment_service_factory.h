// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PAGE_CONTENT_ANNOTATIONS_PAGE_EMBEDDINGS_DARK_EXPERIMENT_SERVICE_FACTORY_H_
#define CHROME_BROWSER_PAGE_CONTENT_ANNOTATIONS_PAGE_EMBEDDINGS_DARK_EXPERIMENT_SERVICE_FACTORY_H_

#include "chrome/browser/profiles/profile_keyed_service_factory.h"

namespace base {
template <typename>
class NoDestructor;
}  // namespace base

namespace page_content_annotations {

class PageEmbeddingsDarkExperimentService;

class PageEmbeddingsDarkExperimentServiceFactory
    : public ProfileKeyedServiceFactory {
 public:
  static PageEmbeddingsDarkExperimentService* GetForProfile(Profile* profile);

  static PageEmbeddingsDarkExperimentServiceFactory* GetInstance();

 private:
  friend base::NoDestructor<PageEmbeddingsDarkExperimentServiceFactory>;

  PageEmbeddingsDarkExperimentServiceFactory();
  ~PageEmbeddingsDarkExperimentServiceFactory() override;

  // ProfileKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
};

}  // namespace page_content_annotations

#endif  // CHROME_BROWSER_PAGE_CONTENT_ANNOTATIONS_PAGE_EMBEDDINGS_DARK_EXPERIMENT_SERVICE_FACTORY_H_
