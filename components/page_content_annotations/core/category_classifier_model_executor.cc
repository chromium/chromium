// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/category_classifier_model_executor.h"

#include <optional>
#include <vector>

#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"

namespace page_content_annotations {

CategoryClassifierModelExecutor::CategoryClassifierModelExecutor() = default;
CategoryClassifierModelExecutor::~CategoryClassifierModelExecutor() = default;

bool CategoryClassifierModelExecutor::Preprocess(
    const std::vector<TfLiteTensor*>& input_tensors,
    ModelInput input) {
  if (input_tensors.size() != 1u) {
    return false;
  }

  return optimization_guide::WriteToTensor<float>(input, input_tensors[0]);
}

std::optional<CategoryClassifierModelExecutor::ModelOutput>
CategoryClassifierModelExecutor::Postprocess(
    const std::vector<const TfLiteTensor*>& output_tensors) {
  if (output_tensors.size() != 1u) {
    return std::nullopt;
  }
  return optimization_guide::ValueFromTensor<float>(output_tensors[0]);
}

}  // namespace page_content_annotations
