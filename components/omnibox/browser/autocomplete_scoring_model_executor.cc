// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/autocomplete_scoring_model_executor.h"

#include <optional>
#include <vector>

#include "base/check_op.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"
#include "third_party/tflite/src/tensorflow/lite/c/common.h"

AutocompleteScoringModelExecutor::AutocompleteScoringModelExecutor() = default;
AutocompleteScoringModelExecutor::~AutocompleteScoringModelExecutor() = default;

bool AutocompleteScoringModelExecutor::Preprocess(
    const std::vector<TfLiteTensor*>& input_tensors,
    ModelInput input) {
  const bool valid_input_size = input.size() == input_tensors.size();
  base::UmaHistogramBoolean(
      "Omnibox.URLScoringModelExecuted.Preprocess.ValidInputSize",
      valid_input_size);
  if (!valid_input_size) {
    return false;
  }
  DCHECK_EQ(kTfLiteFloat32, input_tensors[0]->type);
  for (size_t i = 0; i < input.size(); ++i) {
    if (!optimization_guide::WriteToTensor<float>(input[i], input_tensors[i])) {
      return false;
    }
  }
  return true;
}

std::optional<AutocompleteScoringModelExecutor::ModelOutput>
AutocompleteScoringModelExecutor::Postprocess(
    const std::vector<const TfLiteTensor*>& output_tensors) {
  DCHECK_EQ(1u, output_tensors.size());

  std::optional<ModelOutput> output =
      optimization_guide::VectorFromTensor<float>(output_tensors[0]);
  if (!output) {
    NOTREACHED();
  }
  DCHECK_EQ(1u, output->size());
  return output;
}
