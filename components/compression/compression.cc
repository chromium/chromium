// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/compression/compression.h"

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <ranges>
#include <vector>

#include "base/containers/span.h"
#include "components/compression/compression_rust.h"
#include "third_party/crubit/support/rs_std/slice_ref.h"

namespace compression {

std::optional<std::vector<uint8_t>> Deflate(base::span<const uint8_t> data) {
  auto output = rust::deflate(rs::SliceRef<const uint8_t>(data));
  if (!output.has_value()) {
    return std::nullopt;
  }
  // TODO(crbug.com/465787215): We might be able to avoid copying out of the
  // Rust vector (e.g. by writing directly into a C++ vector via
  // `rust_api_from_cpp` or returning `rs::Vec<uint8_t>` directly).
  return std::vector<uint8_t>(std::from_range, *output);
}

std::optional<std::vector<uint8_t>> Inflate(base::span<const uint8_t> data,
                                            size_t max_uncompressed_size) {
  auto output =
      rust::inflate(rs::SliceRef<const uint8_t>(data), max_uncompressed_size);
  if (!output.has_value()) {
    return std::nullopt;
  }
  // TODO(crbug.com/465787215): We might be able to avoid this copy as well; see
  // comment in `Deflate()`.
  return std::vector<uint8_t>(std::from_range, *output);
}

}  // namespace compression
