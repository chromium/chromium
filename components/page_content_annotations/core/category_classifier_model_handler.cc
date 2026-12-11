// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/category_classifier_model_handler.h"

#include <algorithm>
#include <cstddef>
#include <optional>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "components/optimization_guide/core/delivery/optimization_guide_model_provider.h"
#include "components/optimization_guide/proto/category_classifier_metadata.pb.h"
#include "components/optimization_guide/proto/models.pb.h"
#include "components/page_content_annotations/core/category_classifier_model_executor.h"
#include "components/passage_embeddings/core/passage_embeddings_types.h"

namespace page_content_annotations {

namespace {

std::vector<float> GetMeanPooledVector(
    base::span<const passage_embeddings::Embedding* const> entries) {
  CHECK(!entries.empty());
  CHECK(entries[0]);

  std::vector<float> pooled_vector(entries[0]->GetData().size(), 0.0f);
  for (const passage_embeddings::Embedding* entry : entries) {
    CHECK(entry);
    const std::vector<float>& data = entry->GetData();
    DCHECK_EQ(data.size(), pooled_vector.size());
    for (size_t i = 0; i < data.size(); ++i) {
      pooled_vector[i] += data[i];
    }
  }
  for (float& value : pooled_vector) {
    value /= static_cast<float>(entries.size());
  }
  return pooled_vector;
}

std::vector<float> GetMaxPooledVector(
    base::span<const passage_embeddings::Embedding* const> entries) {
  CHECK(!entries.empty());
  CHECK(entries[0]);

  std::vector<float> pooled_vector(entries[0]->GetData().size(), 0.0f);
  for (const passage_embeddings::Embedding* entry : entries) {
    CHECK(entry);
    const std::vector<float>& data = entry->GetData();
    DCHECK_EQ(data.size(), pooled_vector.size());
    for (size_t i = 0; i < data.size(); ++i) {
      pooled_vector[i] = std::max(pooled_vector[i], data[i]);
    }
  }
  return pooled_vector;
}

}  // namespace

CategoryClassifierModelHandler::CategoryClassifierModelHandler(
    optimization_guide::proto::OptimizationTarget optimization_target,
    optimization_guide::OptimizationGuideModelProvider* model_provider,
    scoped_refptr<base::SequencedTaskRunner> model_executor_task_runner)
    : CategoryClassifierModelHandler(
          model_provider,
          model_executor_task_runner,
          std::make_unique<CategoryClassifierModelExecutor>(),
          /*model_inference_timeout=*/std::nullopt,
          optimization_target,
          std::nullopt) {}

CategoryClassifierModelHandler::~CategoryClassifierModelHandler() = default;

std::optional<int64_t>
CategoryClassifierModelHandler::GetRequiredEmbedderVersion() const {
  auto metadata = ParsedSupportedFeaturesForLoadedModel<
      optimization_guide::proto::CategoryClassifierMetadata>();
  if (metadata && metadata->has_required_embedder_version()) {
    return metadata->required_embedder_version();
  }
  return std::nullopt;
}

std::vector<float> CategoryClassifierModelHandler::ConstructInputVector(
    const passage_embeddings::Embedding& title_url_embedding,
    base::span<const passage_embeddings::Embedding* const> passage_embeddings)
    const {
  auto metadata = ParsedSupportedFeaturesForLoadedModel<
      optimization_guide::proto::CategoryClassifierMetadata>();
  if (!metadata || !metadata->has_passage_embedding_concatenation_strategy()) {
    return title_url_embedding.GetData();
  }

  const auto& concatenation_strategy =
      metadata->passage_embedding_concatenation_strategy();
  if (concatenation_strategy.max_passages() <= 0) {
    return title_url_embedding.GetData();
  }

  bool needs_max = false;
  bool needs_mean = false;
  switch (concatenation_strategy.pooling_strategy()) {
    case optimization_guide::proto::
        CategoryClassifierPassageEmbeddingConcatenationStrategy::
            POOLING_STRATEGY_MAX: {
      needs_max = true;
      break;
    }
    case optimization_guide::proto::
        CategoryClassifierPassageEmbeddingConcatenationStrategy::
            POOLING_STRATEGY_MEAN: {
      needs_mean = true;
      break;
    }
    case optimization_guide::proto::
        CategoryClassifierPassageEmbeddingConcatenationStrategy::
            POOLING_STRATEGY_MEAN_MAX: {
      needs_mean = true;
      needs_max = true;
      break;
    }
    case optimization_guide::proto::
        CategoryClassifierPassageEmbeddingConcatenationStrategy::
            POOLING_STRATEGY_UNKNOWN:
    default:
      return title_url_embedding.GetData();
  }

  const size_t embedding_size = title_url_embedding.GetData().size();
  const base::span<const passage_embeddings::Embedding* const>
      truncated_passage_embeddings = passage_embeddings.first(
          std::min(passage_embeddings.size(),
                   static_cast<size_t>(concatenation_strategy.max_passages())));
  if (!truncated_passage_embeddings.empty()) {
    CHECK(truncated_passage_embeddings[0]);
    DCHECK_EQ(truncated_passage_embeddings[0]->GetData().size(),
              embedding_size);
  }

  // Construct pooled embedding.
  std::vector<float> result_vector;
  result_vector.reserve(embedding_size * (1 + static_cast<size_t>(needs_mean) +
                                          static_cast<size_t>(needs_max)));
  base::Extend(result_vector, title_url_embedding.GetData());

  // The order of mean and max pooling does matter for the mean_max pooling
  // strategy. Make sure that there is no max mean in the pooling strategy.
  // Otherwise, bad times are to be had.
  if (needs_mean) {
    if (truncated_passage_embeddings.empty()) {
      result_vector.resize(result_vector.size() + embedding_size, 0.0f);
    } else {
      base::Extend(result_vector,
                   GetMeanPooledVector(truncated_passage_embeddings));
    }
  }
  if (needs_max) {
    if (truncated_passage_embeddings.empty()) {
      result_vector.resize(result_vector.size() + embedding_size, 0.0f);
    } else {
      base::Extend(result_vector,
                   GetMaxPooledVector(truncated_passage_embeddings));
    }
  }
  return result_vector;
}

}  // namespace page_content_annotations
