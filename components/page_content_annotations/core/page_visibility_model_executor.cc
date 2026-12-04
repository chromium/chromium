// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/page_visibility_model_executor.h"

#include <concepts>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/functional/bind.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/delivery/model_util.h"
#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"
#include "components/page_content_annotations/core/page_visibility_op_resolver.h"

namespace page_content_annotations {
namespace {

const TfLiteTensor* FindOutputTensor(
    const std::vector<const TfLiteTensor*>& tensors,
    std::string_view name) {
  for (const TfLiteTensor* tensor : tensors) {
    if (tensor && tensor->name && name == tensor->name) {
      return tensor;
    }
  }
  return nullptr;
}

// Match NLClassifier's supported score types and per-tensor dequantization.
template <typename T>
std::optional<std::vector<float>> ReadScores(const TfLiteTensor* tensor) {
  std::optional<base::span<const T>> values =
      optimization_guide::TensorData<T>(tensor);
  if (!values) {
    return std::nullopt;
  }
  std::vector<float> scores;
  scores.reserve(values->size());
  for (T value : *values) {
    if constexpr (std::same_as<T, bool>) {
      scores.push_back(value ? 1.0f : 0.0f);
    } else if constexpr (std::is_integral_v<T>) {
      scores.push_back(tensor->params.scale * (static_cast<int32_t>(value) -
                                               tensor->params.zero_point));
    } else {
      scores.push_back(static_cast<float>(value));
    }
  }
  return scores;
}

std::optional<std::vector<float>> ReadScores(const TfLiteTensor* tensor) {
  if (!tensor) {
    return std::nullopt;
  }
  switch (tensor->type) {
    case kTfLiteUInt8:
      return ReadScores<uint8_t>(tensor);
    case kTfLiteInt8:
      return ReadScores<int8_t>(tensor);
    case kTfLiteInt16:
      return ReadScores<int16_t>(tensor);
    case kTfLiteFloat32:
      return ReadScores<float>(tensor);
    case kTfLiteFloat64:
      return ReadScores<double>(tensor);
    case kTfLiteBool:
      return ReadScores<bool>(tensor);
    default:
      return std::nullopt;
  }
}

}  // namespace

PageVisibilityModelExecutor::PageVisibilityModelExecutor() = default;
PageVisibilityModelExecutor::~PageVisibilityModelExecutor() = default;

std::optional<std::vector<std::pair<std::string, float>>>
PageVisibilityModelExecutor::Execute(
    ModelExecutionTask* execution_task,
    optimization_guide::ExecutionStatus* out_status,
    const std::string& input) {
  if (input.empty()) {
    *out_status =
        optimization_guide::ExecutionStatus::kErrorEmptyOrInvalidInput;
    return std::nullopt;
  }
  TRACE_EVENT2(
      "browser", "PageVisibilityModelExecutor::Execute", "optimization_target",
      optimization_guide::GetStringNameForOptimizationTarget(
          optimization_guide::proto::OPTIMIZATION_TARGET_PAGE_VISIBILITY),
      "input_length", input.size());
  return BaseModelExecutor::Execute(execution_task, out_status, input);
}

bool PageVisibilityModelExecutor::Preprocess(
    const std::vector<TfLiteTensor*>& input_tensors,
    const std::string& input) {
  return input_tensors.size() == 1u &&
         optimization_guide::WriteStringToTensor(input, input_tensors[0]);
}

std::optional<std::vector<std::pair<std::string, float>>>
PageVisibilityModelExecutor::Postprocess(
    const std::vector<const TfLiteTensor*>& output_tensors) {
  const TfLiteTensor* scores_tensor =
      FindOutputTensor(output_tensors, "batched_predictions");
  const TfLiteTensor* labels_tensor =
      FindOutputTensor(output_tensors, "batched_prediction_labels");
  std::optional<std::vector<float>> scores = ReadScores(scores_tensor);
  if (!scores) {
    return std::nullopt;
  }
  std::optional<std::vector<std::string>> labels =
      optimization_guide::StringVectorFromTensor(labels_tensor);
  if (!labels || scores->size() != labels->size()) {
    return std::nullopt;
  }
  std::vector<std::pair<std::string, float>> output;
  output.reserve(scores->size());
  for (size_t i = 0; i < scores->size(); ++i) {
    output.emplace_back(std::move((*labels)[i]), (*scores)[i]);
  }
  return output;
}

PageVisibilityModelExecutor::BuildModelExecutionTaskCallback
PageVisibilityModelExecutor::GetBuildModelExecutionTaskCallback() {
  return base::BindRepeating(
      &PageVisibilityModelExecutor::BuildModelExecutionTask, num_threads());
}

base::expected<std::unique_ptr<PageVisibilityModelExecutor::ModelExecutionTask>,
               optimization_guide::ExecutionStatus>
PageVisibilityModelExecutor::BuildModelExecutionTask(int num_threads,
                                                     base::File& model_file) {
  return BuildModelExecutionTaskWithOpResolver(
      num_threads, model_file, std::make_unique<PageVisibilityOpResolver>());
}

}  // namespace page_content_annotations
