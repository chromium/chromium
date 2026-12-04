// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_TFLITE_TENSOR_CONVERSIONS_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_TFLITE_TENSOR_CONVERSIONS_H_

#include <concepts>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "third_party/tflite/src/tensorflow/lite/c/common.h"
#include "third_party/tflite/src/tensorflow/lite/type_to_tflitetype.h"

namespace optimization_guide {

namespace tflite_tensor_conversions_internal {

// Checks the type, storage, element size and alignment before numeric access.
[[nodiscard]] bool ValidateNumericTensor(const TfLiteTensor* tensor,
                                         TfLiteType type,
                                         size_t element_size,
                                         size_t alignment);

template <typename T>
concept SupportedNumericTensorType =
    !std::is_const_v<T> && std::is_arithmetic_v<T> &&
    tflite::typeToTfLiteType<T>() != kTfLiteNoType;

}  // namespace tflite_tensor_conversions_internal

// Returns a checked view, or nullopt for invalid storage, type or extent.
// For an allocated tensor, data.raw must point to at least tensor->bytes bytes.
// The view is valid only while the tensor's storage remains allocated and
// unchanged; callers must not retain it across tensor reallocation.
template <tflite_tensor_conversions_internal::SupportedNumericTensorType T,
          size_t kExtent = std::dynamic_extent>
[[nodiscard]] std::optional<base::span<const T, kExtent>> TensorData(
    const TfLiteTensor* tensor) {
  if (!tflite_tensor_conversions_internal::ValidateNumericTensor(
          tensor, tflite::typeToTfLiteType<T>(), sizeof(T), alignof(T))) {
    return std::nullopt;
  }
  // SAFETY: TFLite supplies the buffer and its byte length. Validation checks
  // the pointer, alignment, element type and that the last element fits.
  auto data = UNSAFE_BUFFERS(base::span(
      reinterpret_cast<const T*>(tensor->data.raw), tensor->bytes / sizeof(T)));
  if constexpr (kExtent == std::dynamic_extent) {
    return data;
  } else {
    return data.template to_fixed_extent<kExtent>();
  }
}

// As TensorData(), but allows modifying the tensor's existing elements.
template <tflite_tensor_conversions_internal::SupportedNumericTensorType T,
          size_t kExtent = std::dynamic_extent>
[[nodiscard]] std::optional<base::span<T, kExtent>> MutableTensorData(
    TfLiteTensor* tensor) {
  if (!tflite_tensor_conversions_internal::ValidateNumericTensor(
          tensor, tflite::typeToTfLiteType<T>(), sizeof(T), alignof(T))) {
    return std::nullopt;
  }
  // SAFETY: TFLite supplies the buffer and its byte length. Validation checks
  // the pointer, alignment, element type and that the last element fits.
  auto data = UNSAFE_BUFFERS(base::span(reinterpret_cast<T*>(tensor->data.raw),
                                        tensor->bytes / sizeof(T)));
  if constexpr (kExtent == std::dynamic_extent) {
    return data;
  } else {
    return data.template to_fixed_extent<kExtent>();
  }
}

// Returns the value of a tensor with exactly one numeric element.
template <tflite_tensor_conversions_internal::SupportedNumericTensorType T>
[[nodiscard]] std::optional<T> ValueFromTensor(const TfLiteTensor* tensor) {
  std::optional<base::span<const T, 1>> data = TensorData<T, 1>(tensor);
  return data ? std::optional((*data)[0]) : std::nullopt;
}

// Copies the tensor's elements. std::vector<bool> is not supported.
template <tflite_tensor_conversions_internal::SupportedNumericTensorType T>
  requires(!std::same_as<T, bool>)
[[nodiscard]] std::optional<std::vector<T>> VectorFromTensor(
    const TfLiteTensor* tensor) {
  std::optional<base::span<const T>> data = TensorData<T>(tensor);
  return data ? std::optional(base::ToVector(*data)) : std::nullopt;
}

// Copies into a tensor of matching type and size, leaving it unchanged on
// failure. Specify T explicitly so literals cannot deduce the wrong type.
template <tflite_tensor_conversions_internal::SupportedNumericTensorType T>
[[nodiscard]] bool WriteToTensor(base::span<const std::type_identity_t<T>> src,
                                 TfLiteTensor* tensor) {
  std::optional<base::span<T>> data = MutableTensorData<T>(tensor);
  if (!data || data->size() != src.size()) {
    return false;
  }
  data->copy_from(src);
  return true;
}

// Copies one value into a tensor with exactly one element.
template <tflite_tensor_conversions_internal::SupportedNumericTensorType T>
[[nodiscard]] bool WriteToTensor(std::type_identity_t<T> value,
                                 TfLiteTensor* tensor) {
  return WriteToTensor<T>(base::span_from_ref(value), tensor);
}

// Replaces a string tensor's contents and shape with a one-element vector.
[[nodiscard]] bool WriteStringToTensor(std::string_view data,
                                       TfLiteTensor* tensor);

// Returns the tensor's strings, or nullopt if its type or storage is invalid.
[[nodiscard]] std::optional<std::vector<std::string>> StringVectorFromTensor(
    const TfLiteTensor* tensor);

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_INFERENCE_TFLITE_TENSOR_CONVERSIONS_H_
