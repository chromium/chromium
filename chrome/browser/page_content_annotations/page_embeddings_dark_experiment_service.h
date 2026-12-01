// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PAGE_CONTENT_ANNOTATIONS_PAGE_EMBEDDINGS_DARK_EXPERIMENT_SERVICE_H_
#define CHROME_BROWSER_PAGE_CONTENT_ANNOTATIONS_PAGE_EMBEDDINGS_DARK_EXPERIMENT_SERVICE_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/scoped_observation.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/page_content_annotations/content/page_embeddings_service.h"

namespace page_content_annotations {

BASE_DECLARE_FEATURE(kPageEmbeddingsDarkExperiment);

enum class PageEmbeddingsDarkExperimentMode {
  kContinuous,
  kOnDemand,
};

extern const base::FeatureParam<PageEmbeddingsDarkExperimentMode>
    kPageEmbeddingsDarkExperimentMode;

// A no-op `PageEmbeddingsService::Observer` used to run dark experiments
// exercising `PageEmbeddingsService` in continuous or on-demand mode without an
// active product consumer.
class PageEmbeddingsDarkExperimentService
    : public KeyedService,
      public PageEmbeddingsService::Observer {
 public:
  // `page_embeddings_service` must be non-null and must outlive this service.
  PageEmbeddingsDarkExperimentService(
      PageEmbeddingsService* page_embeddings_service,
      PageEmbeddingsService::UsageMode usage_mode);
  ~PageEmbeddingsDarkExperimentService() override;

  PageEmbeddingsDarkExperimentService(
      const PageEmbeddingsDarkExperimentService&) = delete;
  PageEmbeddingsDarkExperimentService& operator=(
      const PageEmbeddingsDarkExperimentService&) = delete;

  // PageEmbeddingsService::Observer:
  PageEmbeddingsService::UsageMode GetUsageMode() const override;

 private:
  const PageEmbeddingsService::UsageMode usage_mode_;
  base::ScopedObservation<PageEmbeddingsService,
                          PageEmbeddingsService::Observer>
      scoped_observation_{this};
};

}  // namespace page_content_annotations

#endif  // CHROME_BROWSER_PAGE_CONTENT_ANNOTATIONS_PAGE_EMBEDDINGS_DARK_EXPERIMENT_SERVICE_H_
