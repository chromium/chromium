// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CORE_CATEGORY_CLASSIFIER_MODEL_HANDLER_H_
#define COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CORE_CATEGORY_CLASSIFIER_MODEL_HANDLER_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "components/optimization_guide/core/inference/model_handler.h"

namespace passage_embeddings {
class Embedding;
}  // namespace passage_embeddings

namespace page_content_annotations {

// An interface for category classifier model handlers that provides the
// required embedder version.
class CategoryClassifierModelHandler
    : public optimization_guide::ModelHandler<float,
                                              const std::vector<float>&> {
 public:
  using optimization_guide::ModelHandler<float, const std::vector<float>&>::
      ModelHandler;
  CategoryClassifierModelHandler(
      optimization_guide::proto::OptimizationTarget optimization_target,
      optimization_guide::OptimizationGuideModelProvider* model_provider,
      scoped_refptr<base::SequencedTaskRunner> model_executor_task_runner);
  ~CategoryClassifierModelHandler() override;

  // Disallow copy/assign.
  CategoryClassifierModelHandler(const CategoryClassifierModelHandler&) =
      delete;
  CategoryClassifierModelHandler& operator=(
      const CategoryClassifierModelHandler&) = delete;

  // Returns the version of the embedder model that this classifier model was
  // trained on. Returns std::nullopt if the model or metadata is not available.
  std::optional<int64_t> GetRequiredEmbedderVersion() const;

  // Returns the input vector to use as the input for this classifier model.
  // All elements of `passage_embeddings` must be non-null. Input embeddings are
  // only read synchronously during this call.
  std::vector<float> ConstructInputVector(
      const passage_embeddings::Embedding& title_url_embedding,
      base::span<const passage_embeddings::Embedding* const> passage_embeddings)
      const;
};

}  // namespace page_content_annotations

#endif  // COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CORE_CATEGORY_CLASSIFIER_MODEL_HANDLER_H_
