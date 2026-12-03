// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_COMPRESSION_COMPRESSION_H_
#define COMPONENTS_COMPRESSION_COMPRESSION_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <vector>

#include "base/component_export.h"
#include "base/containers/span.h"

namespace compression {

// Compresses `data` in memory using raw DEFLATE (RFC 1951, no headers or
// checksum). Returns the deflated data, or std::nullopt on error.
COMPONENT_EXPORT(COMPRESSION)
std::optional<std::vector<uint8_t>> Deflate(base::span<const uint8_t> data);

// Decompresses a single raw DEFLATE (RFC 1951, no headers or checksum) stream
// in memory. Returns std::nullopt if decompression fails, if the input contains
// trailing bytes after the end of the stream, or if the uncompressed data
// exceeds `max_uncompressed_size`.
COMPONENT_EXPORT(COMPRESSION)
std::optional<std::vector<uint8_t>> Inflate(base::span<const uint8_t> data,
                                            size_t max_uncompressed_size);

}  // namespace compression

#endif  // COMPONENTS_COMPRESSION_COMPRESSION_H_
