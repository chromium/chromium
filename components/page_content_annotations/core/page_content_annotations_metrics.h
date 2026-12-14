// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CORE_PAGE_CONTENT_ANNOTATIONS_METRICS_H_
#define COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CORE_PAGE_CONTENT_ANNOTATIONS_METRICS_H_

#include "base/containers/span.h"
#include "components/page_content_annotations/core/page_content_annotation_type.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

class GURL;
class OptimizationGuideLogger;

namespace page_content_annotations {

// Records UMA percentage histograms, RAPPOR-noised UKM metrics
// (`PageContentAnnotations2`), and optional `OptimizationGuideLogger` debug
// logs for the given classified `categories`.
void RecordCategoryClassifierMetrics(
    const GURL& url,
    ukm::SourceId source_id,
    base::span<const Category> categories,
    OptimizationGuideLogger* optimization_guide_logger = nullptr);

}  // namespace page_content_annotations

#endif  // COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CORE_PAGE_CONTENT_ANNOTATIONS_METRICS_H_
