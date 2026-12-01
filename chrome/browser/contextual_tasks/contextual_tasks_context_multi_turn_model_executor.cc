// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_context_multi_turn_model_executor.h"

#include <string>
#include <utility>

#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"

namespace contextual_tasks {

ContextualTasksContextMultiTurnModelExecutor::
    ContextualTasksContextMultiTurnModelExecutor() = default;
ContextualTasksContextMultiTurnModelExecutor::
    ~ContextualTasksContextMultiTurnModelExecutor() = default;

bool ContextualTasksContextMultiTurnModelExecutor::Preprocess(
    const std::vector<TfLiteTensor*>& input_tensors,
    const MultiTurnModelInput& input) {
  for (TfLiteTensor* tensor : input_tensors) {
    if (!tensor) {
      continue;
    }
    std::string name(tensor->name);
    const std::vector<float>* data = nullptr;
    if (name.find("conversation_history_query_embeddings") !=
        std::string::npos) {
      data = &input.conversation_thread_queries_embeddings;
    } else if (name.find("conversation_history_title_embeddings") !=
               std::string::npos) {
      data = &input.conversation_thread_titles_embeddings;
    } else if (name.find("active_passages_embeddings") != std::string::npos) {
      data = &input.active_passages_embeddings;
    } else if (name.find("candidate_passages_embeddings") !=
               std::string::npos) {
      data = &input.candidate_tab_passages_embeddings;
    } else if (name.find("active_title_embedding") != std::string::npos) {
      data = &input.active_title_embedding;
    } else if (name.find("candidate_title_embedding") != std::string::npos) {
      data = &input.candidate_tab_title_embedding;
    } else if (name.find("query_embedding") != std::string::npos) {
      data = &input.query_embedding;
    } else if (name.find("query_length") != std::string::npos) {
      data = &input.query_length;
    } else if (name.find("lexical_match_score") != std::string::npos) {
      data = &input.query_title_lexical_similarity;
    } else if (name.find("tab_recency") != std::string::npos) {
      data = &input.candidate_tab_recency;
    } else if (name.find("tab_last") != std::string::npos) {
      data = &input.candidate_tab_last_duration;
    }

    if (!data) {
      return false;
    }

    if (!optimization_guide::WriteToTensor<float>(*data, tensor)) {
      return false;
    }
  }
  return true;
}

std::optional<MultiTurnModelOutput>
ContextualTasksContextMultiTurnModelExecutor::Postprocess(
    const std::vector<const TfLiteTensor*>& output_tensors) {
  if (output_tensors.size() < 2) {
    return std::nullopt;
  }

  MultiTurnModelOutput output;

  std::optional<float> score =
      optimization_guide::ValueFromTensor<float>(output_tensors[1]);
  if (!score) {
    return std::nullopt;
  }
  output.score = *score;

  std::optional<std::vector<float>> similarities =
      optimization_guide::VectorFromTensor<float>(output_tensors[0]);
  if (!similarities) {
    return std::nullopt;
  }
  output.cosine_similarities = std::move(*similarities);

  return output;
}

}  // namespace contextual_tasks
