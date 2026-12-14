// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/page_content_annotations_metrics.h"

#include <cstdint>

#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/stringprintf.h"
#include "components/optimization_guide/core/optimization_guide_common.mojom.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/page_content_annotations/core/page_content_annotations_common.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "url/gurl.h"

namespace page_content_annotations {

void RecordCategoryClassifierMetrics(
    const GURL& url,
    ukm::SourceId source_id,
    base::span<const Category> categories,
    OptimizationGuideLogger* optimization_guide_logger) {
  ukm::builders::PageContentAnnotations2 builder(source_id);
  bool has_ukm = false;

  for (const Category& category : categories) {
    int64_t score = base::ClampRound(category.score * 100);
    int64_t noisy_score = GenerateRapporNoisedScore(category.score);
    if (optimization_guide_logger &&
        optimization_guide_logger->ShouldEnableDebugLogs()) {
      OPTIMIZATION_GUIDE_LOGGER(
          optimization_guide_common::mojom::LogSource::PAGE_CONTENT_ANNOTATIONS,
          optimization_guide_logger)
          << base::StringPrintf(
                 "URL: %s, Category classifier result (CategoryType, score): "
                 "(%d, %f)",
                 url.spec(), static_cast<int>(category.category_type),
                 category.score);
    }
    switch (category.category_type) {
      case CategoryType::kEducation:
        base::UmaHistogramPercentage(
            "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
            "EducationScore",
            score);
        builder.SetCategoryClassifier_EducationScore(noisy_score);
        has_ukm = true;
        break;
      case CategoryType::kShopping:
        base::UmaHistogramPercentage(
            "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
            "ShoppingScore",
            score);
        builder.SetCategoryClassifier_ShoppingScore(noisy_score);
        has_ukm = true;
        break;
      case CategoryType::kTravel:
        base::UmaHistogramPercentage(
            "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
            "TravelScore",
            score);
        builder.SetCategoryClassifier_TravelScore(noisy_score);
        has_ukm = true;
        break;
    }
  }

  if (has_ukm) {
    builder.Record(ukm::UkmRecorder::Get());
  }
}

}  // namespace page_content_annotations
