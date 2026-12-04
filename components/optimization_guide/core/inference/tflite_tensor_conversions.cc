// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/inference/tflite_tensor_conversions.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/containers/span_reader.h"
#include "base/strings/string_view_util.h"
#include "third_party/tflite/src/tensorflow/lite/string_util.h"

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

namespace optimization_guide {

bool WriteStringToTensor(std::string_view data, TfLiteTensor* tensor) {
  if (!tensor || tensor->type != kTfLiteString) {
    return false;
  }
  constexpr size_t kMaxBytes = std::numeric_limits<int32_t>::max();
  constexpr size_t kSingleStringHeaderBytes = 3 * sizeof(int32_t);
  if (data.size() > kMaxBytes - kSingleStringHeaderBytes) {
    return false;
  }
  tflite::DynamicBuffer buffer;
  CHECK_EQ(buffer.AddString(data.data(), data.size()), kTfLiteOk);
  buffer.WriteToTensorAsVector(tensor);
  return true;
}

std::optional<std::vector<std::string>> StringVectorFromTensor(
    const TfLiteTensor* tensor) {
  if (!tensor || tensor->type != kTfLiteString || !tensor->data.raw ||
      tensor->bytes > std::numeric_limits<int32_t>::max()) {
    return std::nullopt;
  }
  // SAFETY: TFLite owns tensor->bytes bytes starting at data.raw.
  base::span<const uint8_t> bytes = UNSAFE_BUFFERS(base::span(
      reinterpret_cast<const uint8_t*>(tensor->data.raw), tensor->bytes));
  base::SpanReader reader(bytes);
  int32_t count = 0;
  int32_t previous = 0;
  if (!reader.ReadI32NativeEndian(count) || count < 0 ||
      !reader.ReadI32NativeEndian(previous)) {
    return std::nullopt;
  }
  const size_t string_count = static_cast<size_t>(count);
  if (string_count > reader.remaining() / sizeof(int32_t)) {
    return std::nullopt;
  }
  const size_t header_size = reader.num_read() + string_count * sizeof(int32_t);
  if (previous < 0 || static_cast<size_t>(previous) != header_size) {
    return std::nullopt;
  }
  // Validate all offsets before allocating strings for a malformed tensor.
  base::SpanReader offsets(reader.remaining_span());
  for (size_t i = 0; i < string_count; ++i) {
    int32_t next = 0;
    if (!reader.ReadI32NativeEndian(next) || next < previous ||
        static_cast<size_t>(next) > bytes.size()) {
      return std::nullopt;
    }
    previous = next;
  }
  if (static_cast<size_t>(previous) != bytes.size()) {
    return std::nullopt;
  }
  std::vector<std::string> data;
  data.reserve(string_count);
  size_t start = header_size;
  for (size_t i = 0; i < string_count; ++i) {
    const size_t end =
        static_cast<size_t>(offsets.ReadI32NativeEndian().value());
    data.emplace_back(base::as_string_view(bytes.subspan(start, end - start)));
    start = end;
  }
  return data;
}

}  // namespace optimization_guide
