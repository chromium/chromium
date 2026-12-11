// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/large_blob_compression.h"

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/compression/compression.h"
#include "components/device_event_log/device_event_log.h"
#include "device/fido/large_blob.h"
#include "device/fido/public/fido_constants.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "services/data_decoder/public/cpp/data_decoder.h"

namespace device {

namespace {

void RecordDeflateMetrics(base::TimeTicks start_time,
                          size_t input_size,
                          bool success) {
  const base::TimeDelta elapsed = base::TimeTicks::Now() - start_time;
  base::UmaHistogramCounts100000(
      "WebAuthentication.LargeBlob.Deflate.InputSize",
      base::saturated_cast<int>(input_size));
  base::UmaHistogramBoolean("WebAuthentication.LargeBlob.Deflate.Success",
                            success);
  base::UmaHistogramMicrosecondsTimes(
      "WebAuthentication.LargeBlob.Deflate.Time", elapsed);
}

void RecordInflateMetrics(base::TimeTicks start_time,
                          std::optional<size_t> output_size) {
  const base::TimeDelta elapsed = base::TimeTicks::Now() - start_time;
  const bool success = output_size.has_value();
  base::UmaHistogramBoolean("WebAuthentication.LargeBlob.Inflate.Success",
                            success);
  base::UmaHistogramMicrosecondsTimes(
      "WebAuthentication.LargeBlob.Inflate.Time", elapsed);
  if (output_size.has_value()) {
    base::UmaHistogramCustomCounts(
        "WebAuthentication.LargeBlob.Inflate.OutputSize",
        base::saturated_cast<int>(*output_size), /*min=*/1,
        /*exclusive_max=*/base::checked_cast<int>(kMaxLargeBlobReadSize + 1),
        /*buckets=*/50);
  }
}

void OnDataDecoderDeflate(
    base::TimeTicks start_time,
    size_t input_size,
    base::OnceCallback<void(std::optional<std::vector<uint8_t>>)> callback,
    base::expected<mojo_base::BigBuffer, std::string> result) {
  RecordDeflateMetrics(start_time, input_size, result.has_value());
  if (!result.has_value()) {
    FIDO_LOG(ERROR) << "Failed to compress large blob: " << result.error();
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::move(callback).Run(base::ToVector(*result));
}

void OnDataDecoderInflate(
    base::TimeTicks start_time,
    base::OnceCallback<void(std::optional<std::vector<uint8_t>>)> callback,
    base::expected<mojo_base::BigBuffer, std::string> result) {
  if (!result.has_value()) {
    RecordInflateMetrics(start_time, /*output_size=*/std::nullopt);
    FIDO_LOG(ERROR) << "Failed to inflate large blob: " << result.error();
    std::move(callback).Run(std::nullopt);
    return;
  }
  RecordInflateMetrics(start_time, result->size());
  std::move(callback).Run(base::ToVector(*result));
}

}  // namespace

std::optional<std::vector<uint8_t>> DeflateLargeBlobSync(
    base::span<const uint8_t> data) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  std::optional<std::vector<uint8_t>> result = compression::Deflate(data);
  RecordDeflateMetrics(start_time, data.size(), result.has_value());
  if (!result.has_value()) {
    FIDO_LOG(ERROR) << "Failed to compress large blob";
  }
  return result;
}

std::optional<std::vector<uint8_t>> InflateLargeBlobSync(
    const LargeBlob& large_blob) {
  CHECK_LE(large_blob.original_size, kMaxLargeBlobReadSize);
  const base::TimeTicks start_time = base::TimeTicks::Now();
  std::optional<std::vector<uint8_t>> result =
      compression::Inflate(large_blob.compressed_data,
                           static_cast<size_t>(large_blob.original_size));
  RecordInflateMetrics(start_time, result.has_value()
                                       ? std::make_optional(result->size())
                                       : std::nullopt);
  if (!result.has_value()) {
    FIDO_LOG(ERROR) << "Failed to inflate large blob";
  }
  return result;
}

void DeflateLargeBlobWithDataDecoder(
    base::span<const uint8_t> data,
    data_decoder::DataDecoder& data_decoder,
    base::OnceCallback<void(std::optional<std::vector<uint8_t>>)> callback) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  data_decoder.Deflate(data, base::BindOnce(&OnDataDecoderDeflate, start_time,
                                            data.size(), std::move(callback)));
}

void InflateLargeBlobWithDataDecoder(
    const LargeBlob& large_blob,
    data_decoder::DataDecoder& data_decoder,
    base::OnceCallback<void(std::optional<std::vector<uint8_t>>)> callback) {
  CHECK_LE(large_blob.original_size, kMaxLargeBlobReadSize);
  const base::TimeTicks start_time = base::TimeTicks::Now();
  data_decoder.Inflate(
      large_blob.compressed_data, large_blob.original_size,
      base::BindOnce(&OnDataDecoderInflate, start_time, std::move(callback)));
}

}  // namespace device
