// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_content_annotations/page_embeddings_dark_experiment_service.h"

#include "base/check.h"

namespace page_content_annotations {

namespace {

constexpr base::FeatureParam<PageEmbeddingsDarkExperimentMode>::Option
    kPageEmbeddingsDarkExperimentModeOptions[] = {
        {PageEmbeddingsDarkExperimentMode::kContinuous, "continuous"},
        {PageEmbeddingsDarkExperimentMode::kOnDemand, "ondemand"},
};

}  // namespace

BASE_FEATURE(kPageEmbeddingsDarkExperiment, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<PageEmbeddingsDarkExperimentMode>
    kPageEmbeddingsDarkExperimentMode{&kPageEmbeddingsDarkExperiment, "mode",
                                      PageEmbeddingsDarkExperimentMode::kOnDemand,
                                      &kPageEmbeddingsDarkExperimentModeOptions};

PageEmbeddingsDarkExperimentService::PageEmbeddingsDarkExperimentService(
    PageEmbeddingsService* page_embeddings_service,
    PageEmbeddingsService::UsageMode usage_mode)
    : usage_mode_(usage_mode) {
  CHECK(page_embeddings_service);
  scoped_observation_.Observe(page_embeddings_service);
}

PageEmbeddingsDarkExperimentService::~PageEmbeddingsDarkExperimentService() =
    default;

PageEmbeddingsService::UsageMode
PageEmbeddingsDarkExperimentService::GetUsageMode() const {
  return usage_mode_;
}

}  // namespace page_content_annotations
