// Copyright 2017 The Chromium OS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SRC_INCLUDE_PUFFIN_PUFFDIFF_H_
#define SRC_INCLUDE_PUFFIN_PUFFDIFF_H_

#include <string>
#include <vector>

#include "puffin/common.h"
#include "puffin/src/include/puffin/puffpatch.h"
#include "puffin/stream.h"

namespace puffin {

enum class PatchAlgorithm {
  kBsdiff = 0,  // Unsupported by chromium/src's Puffin implementation.
  kZucchini = 1,
};

// Performs a diff operation between input deflate streams `src` and `dst`
// and writes the resulting patch to `patch` for use with `PuffPatch()`.
// `compressors` selects the compression algorithm (only `kBrotli` is used
// with Zucchini). `patchAlgorithm` must be `PatchAlgorithm::kZucchini`;
// `tmp_filepath` is unused. Returns false if `src`, `dst`, or `patch` is null,
// if `patchAlgorithm` is not `PatchAlgorithm::kZucchini`, or if either input or
// puffed stream exceeds `zucchini::kOffsetBound`.
bool PuffDiff(UniqueStreamPtr src,
              UniqueStreamPtr dst,
              const std::vector<BitExtent>& src_deflates,
              const std::vector<BitExtent>& dst_deflates,
              const std::vector<puffin::CompressorType>& compressors,
              PatchAlgorithm patchAlgorithm,
              const std::string& tmp_filepath,
              Buffer* patch);

// Same as above, defaulting `patchAlgorithm` to `PatchAlgorithm::kZucchini`.
bool PuffDiff(UniqueStreamPtr src,
              UniqueStreamPtr dst,
              const std::vector<BitExtent>& src_deflates,
              const std::vector<BitExtent>& dst_deflates,
              const std::vector<puffin::CompressorType>& compressors,
              const std::string& tmp_filepath,
              Buffer* patch);

// Same as above, accepting raw `Buffer` inputs instead of streams.
bool PuffDiff(const Buffer& src,
              const Buffer& dst,
              const std::vector<BitExtent>& src_deflates,
              const std::vector<BitExtent>& dst_deflates,
              const std::vector<puffin::CompressorType>& compressors,
              const std::string& tmp_filepath,
              Buffer* patch);

// Same as above, defaulting `compressors` to `{CompressorType::kBrotli}`.
bool PuffDiff(const Buffer& src,
              const Buffer& dst,
              const std::vector<BitExtent>& src_deflates,
              const std::vector<BitExtent>& dst_deflates,
              const std::string& tmp_filepath,
              Buffer* patch);

// Diffs `src_file_path` to `dest_file_path` and writes the patch to
// `output_patch_path`. Returns `Status::P_UNABLE_TO_GENERATE_PUFFPATCH` if
// either input or puffed stream exceeds `zucchini::kOffsetBound` or if
// patch generation fails, or a stream/file `Status` error on I/O failure.
Status PuffDiff(const std::string& src_file_path,
                const std::string& dest_file_path,
                const std::string& output_patch_path);

}  // namespace puffin

#endif  // SRC_INCLUDE_PUFFIN_PUFFDIFF_H_
