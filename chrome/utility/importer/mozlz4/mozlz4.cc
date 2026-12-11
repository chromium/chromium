// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/utility/importer/mozlz4/mozlz4.h"

#include <ranges>

#include "chrome/utility/importer/mozlz4/mozlz4_rs.h"
#include "third_party/crubit/support/rs_std/slice_ref.h"

namespace mozlz4 {

std::optional<std::vector<uint8_t>> Decompress(base::span<const uint8_t> data,
                                               size_t max_size) {
  auto output = rust::decompress(rs::SliceRef<const uint8_t>(data), max_size);
  if (!output.has_value()) {
    return std::nullopt;
  }
  return std::vector<uint8_t>(std::from_range, *output);
}

}  // namespace mozlz4
