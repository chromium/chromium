// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UTILITY_IMPORTER_MOZLZ4_MOZLZ4_H_
#define CHROME_UTILITY_IMPORTER_MOZLZ4_MOZLZ4_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <vector>

#include "base/containers/span.h"

namespace mozlz4 {

// Decompresses `data`, the contents of a mozlz4 file, in which Firefox keeps
// some of its profile data (e.g. search.json.mozlz4). The file holds the magic
// number "mozLz40\0", the decompressed size as a little-endian uint32, and a
// single LZ4 block:
// https://github.com/lz4/lz4/blob/dev/doc/lz4_Block_format.md
//
// The decoder is written in Rust, so it is safe to run on untrusted data in a
// privileged process. Returns std::nullopt if `data` isn't valid, or if it
// decompresses to more than `max_size` bytes.
std::optional<std::vector<uint8_t>> Decompress(base::span<const uint8_t> data,
                                               size_t max_size);

}  // namespace mozlz4

#endif  // CHROME_UTILITY_IMPORTER_MOZLZ4_MOZLZ4_H_
