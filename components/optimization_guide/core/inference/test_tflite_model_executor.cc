// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/inference/test_tflite_model_executor.h"

#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"

namespace optimization_guide {

bool TestTFLiteModelExecutor::Preprocess(
    const std::vector<TfLiteTensor*>& input_tensors,
    const std::vector<float>& input) {
  return WriteToTensor<float>(input, input_tensors[0]);
}

std::optional<std::vector<float>> TestTFLiteModelExecutor::Postprocess(
    const std::vector<const TfLiteTensor*>& output_tensors) {
  return VectorFromTensor<float>(output_tensors[0]);
}

}  // namespace optimization_guide
