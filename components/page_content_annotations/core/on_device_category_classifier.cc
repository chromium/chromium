// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/on_device_category_classifier.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/barrier_callback.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/delivery/optimization_guide_model_provider.h"
#include "components/page_content_annotations/core/category_classifier_model_handler.h"
#include "components/page_content_annotations/core/page_content_annotation_type.h"
#include "components/page_content_annotations/core/page_content_annotations_features.h"

namespace page_content_annotations {

namespace {

// Callback invoked when a single category classifier has completed.
void OnSingleCategoryClassifierComplete(
    CategoryType category_type,
    base::OnceCallback<void(std::pair<CategoryType, std::optional<float>>)>
        callback,
    const std::optional<float>& maybe_score) {
  std::move(callback).Run(std::make_pair(category_type, maybe_score));
}

}  // namespace

OnDeviceCategoryClassifier::OnDeviceCategoryClassifier(
    optimization_guide::OptimizationGuideModelProvider*
        optimization_guide_model_provider,
    passage_embeddings::EmbedderMetadataProvider* embedder_metadata_provider)
    : optimization_guide_model_provider_(optimization_guide_model_provider) {
  if (embedder_metadata_provider) {
    embedder_metadata_observation_.Observe(embedder_metadata_provider);
  }
  scoped_refptr<base::SequencedTaskRunner> model_executor_task_runner =
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::BEST_EFFORT});
  category_classifier_model_handlers_[CategoryType::kEducation] =
      std::make_unique<CategoryClassifierModelHandler>(
          optimization_guide::proto::OPTIMIZATION_TARGET_EDU_CLASSIFIER,
          optimization_guide_model_provider_, model_executor_task_runner);
  category_classifier_model_handlers_[CategoryType::kShopping] =
      std::make_unique<CategoryClassifierModelHandler>(
          optimization_guide::proto::OPTIMIZATION_TARGET_SHOPPING_CLASSIFIER,
          optimization_guide_model_provider_, model_executor_task_runner);
  if (base::FeatureList::IsEnabled(features::kOnDeviceTravelClassifier)) {
    category_classifier_model_handlers_[CategoryType::kTravel] =
        std::make_unique<CategoryClassifierModelHandler>(
            optimization_guide::proto::OPTIMIZATION_TARGET_TRAVEL_CLASSIFIER,
            optimization_guide_model_provider_, model_executor_task_runner);
  }
}

OnDeviceCategoryClassifier::~OnDeviceCategoryClassifier() = default;

void OnDeviceCategoryClassifier::ClassifyTextEmbeddings(
    const passage_embeddings::Embedding* title_url_embedding,
    base::span<const passage_embeddings::Embedding* const> passage_embeddings,
    base::OnceCallback<void(
        base::expected<std::vector<Category>, ClassificationError>)> callback) {
  if (!title_url_embedding || !embedder_version_) {
    // Skip if the title-URL embedding is absent or embedder metadata has not
    // arrived yet.
    std::move(callback).Run(base::unexpected(ClassificationError::kSkipped));
    return;
  }

  std::vector<std::pair<CategoryType, CategoryClassifierModelHandler*>>
      compatible_handlers;
  compatible_handlers.reserve(category_classifier_model_handlers_.size());
  for (const auto& [category_type, model_handler] :
       category_classifier_model_handlers_) {
    // Check if the model is compatible with the current embedder version.
    std::optional<int64_t> required_version =
        model_handler->GetRequiredEmbedderVersion();
    if (required_version && *required_version == *embedder_version_) {
      compatible_handlers.emplace_back(category_type, model_handler.get());
    }
  }

  if (compatible_handlers.empty()) {
    // No compatible classifier model is loaded. Skip classification.
    std::move(callback).Run(base::unexpected(ClassificationError::kSkipped));
    return;
  }

  // Run each compatible category classifier on the returned embedding.
  auto barrier_callback =
      base::BarrierCallback<std::pair<CategoryType, std::optional<float>>>(
          compatible_handlers.size(),
          base::BindOnce(
              &OnDeviceCategoryClassifier::OnCategoryClassifiersCompleted,
              weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
  for (const auto& [category_type, model_handler] : compatible_handlers) {
    // Execute the model with the input vector.
    std::vector<float> input_vector = model_handler->ConstructInputVector(
        *title_url_embedding, passage_embeddings);
    model_handler->ExecuteModelWithInput(
        base::BindOnce(&OnSingleCategoryClassifierComplete, category_type,
                       barrier_callback),
        input_vector);
  }
}

void OnDeviceCategoryClassifier::EmbedderMetadataUpdated(
    passage_embeddings::EmbedderMetadata metadata) {
  embedder_version_ = metadata.model_version;
}

void OnDeviceCategoryClassifier::OnCategoryClassifiersCompleted(
    base::OnceCallback<void(
        base::expected<std::vector<Category>, ClassificationError>)> callback,
    const std::vector<std::pair<CategoryType, std::optional<float>>>&
        classifier_outputs) {
  std::vector<Category> outputs;
  for (const auto& [category_type, maybe_score] : classifier_outputs) {
    if (maybe_score) {
      outputs.push_back(
          {.category_type = category_type, .score = *maybe_score});
    }
  }

  if (outputs.empty()) {
    std::move(callback).Run(base::unexpected(ClassificationError::kFailed));
    return;
  }
  std::move(callback).Run(std::move(outputs));
}

}  // namespace page_content_annotations
