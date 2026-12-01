// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"

#include <cstddef>
#include <cstdint>

namespace optimization_guide::tflite_tensor_conversions_internal {

bool ValidateNumericTensor(const TfLiteTensor* tensor,
                           TfLiteType type,
                           size_t element_size,
                           size_t alignment) {
  if (!tensor || tensor->type != type) {
    return false;
  }
  if (tensor->bytes % element_size != 0) {
    return false;
  }
  if (!tensor->data.raw ||
      reinterpret_cast<uintptr_t>(tensor->data.raw) % alignment != 0) {
    return false;
  }
  return true;
}

}  // namespace optimization_guide::tflite_tensor_conversions_internal
