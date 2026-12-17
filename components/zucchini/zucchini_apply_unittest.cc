// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/zucchini_apply.h"

#include <stddef.h>
#include <stdint.h>

#include <limits>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/numerics/safe_conversions.h"
#include "components/zucchini/buffer_view.h"
#include "components/zucchini/image_utils.h"
#include "components/zucchini/patch_reader.h"
#include "components/zucchini/patch_writer.h"
#include "components/zucchini/test_utils.h"
#include "components/zucchini/zucchini.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace zucchini {

namespace {

// Serializes a raw patch from `old_bytes` to `new_bytes` into `patch_bytes`
// (must be non-null; overwritten and must outlive the returned reader) and
// returns an `EnsemblePatchReader` over it, or `std::nullopt` on failure.
std::optional<EnsemblePatchReader> CreateRawPatchReader(
    base::span<const uint8_t> old_bytes,
    base::span<const uint8_t> new_bytes,
    std::vector<uint8_t>* patch_bytes) {
  ConstBufferView old_image(old_bytes);
  ConstBufferView new_image(new_bytes);
  EnsemblePatchWriter patch_writer(old_image, new_image);
  if (GenerateBufferRaw(old_image, new_image, &patch_writer) !=
      status::kStatusSuccess) {
    return std::nullopt;
  }
  patch_bytes->resize(patch_writer.SerializedSize());
  if (!patch_writer.SerializeInto(
          MutableBufferView(base::span(*patch_bytes)))) {
    return std::nullopt;
  }
  return EnsemblePatchReader::Create(
      ConstBufferView(base::as_byte_span(*patch_bytes)));
}

}  // namespace

TEST(ZucchiniApplyTest, ApplyBufferValidSmallPatch) {
  const std::vector<uint8_t> old_bytes = {0x42};
  std::vector<uint8_t> patch_bytes;
  std::optional<EnsemblePatchReader> patch_reader =
      CreateRawPatchReader(old_bytes, old_bytes, &patch_bytes);
  ASSERT_TRUE(patch_reader.has_value());

  std::vector<uint8_t> new_bytes = {0x00};
  EXPECT_EQ(
      status::kStatusSuccess,
      ApplyBuffer(ConstBufferView(base::as_byte_span(old_bytes)), *patch_reader,
                  MutableBufferView(base::span(new_bytes))));
  EXPECT_EQ(old_bytes, new_bytes);
}

TEST(ZucchiniApplyTest, ApplyBufferRejectsMismatchedNewImageSize) {
  const std::vector<uint8_t> old_bytes = {0x10, 0x20, 0x30, 0x40};
  const std::vector<uint8_t> expected_new_bytes = {0x50, 0x60, 0x70, 0x80};
  std::vector<uint8_t> patch_bytes;
  std::optional<EnsemblePatchReader> patch_reader =
      CreateRawPatchReader(old_bytes, expected_new_bytes, &patch_bytes);
  ASSERT_TRUE(patch_reader.has_value());

  ConstBufferView old_image(base::as_byte_span(old_bytes));

  // `ApplyBuffer()` must reject wrong-sized buffers without writing to them.
  EXPECT_EQ(status::kStatusInvalidNewImage,
            ApplyBuffer(old_image, *patch_reader, MutableBufferView()));

  std::vector<uint8_t> undersized_bytes = {0xAA};
  EXPECT_EQ(status::kStatusInvalidNewImage,
            ApplyBuffer(old_image, *patch_reader,
                        MutableBufferView(base::span(undersized_bytes))));
  EXPECT_EQ(std::vector<uint8_t>{0xAA}, undersized_bytes);

  std::vector<uint8_t> oversized_for_patch(5, 0xBB);
  EXPECT_EQ(status::kStatusInvalidNewImage,
            ApplyBuffer(old_image, *patch_reader,
                        MutableBufferView(base::span(oversized_for_patch))));
  EXPECT_EQ(std::vector<uint8_t>(5, 0xBB), oversized_for_patch);
}

class ZucchiniApplyOversizedImageTest
    : public ::testing::TestWithParam<uint64_t> {};

TEST_P(ZucchiniApplyOversizedImageTest, ApplyBufferRejectsOversizedImages) {
  const uint64_t size = GetParam();
  if (size > std::numeric_limits<size_t>::max()) {
    GTEST_SKIP() << "Size exceeds addressable memory on this platform: "
                 << size;
  }
  std::optional<ScopedVirtualBuffer> oversized =
      ScopedVirtualBuffer::Create(base::checked_cast<size_t>(size));
  if (!oversized) {
    GTEST_SKIP() << "Failed to reserve virtual address space of size " << size;
  }

  const std::vector<uint8_t> small_old_bytes = {0x42};
  std::vector<uint8_t> patch_bytes;
  std::optional<EnsemblePatchReader> patch_reader =
      CreateRawPatchReader(small_old_bytes, small_old_bytes, &patch_bytes);
  ASSERT_TRUE(patch_reader.has_value());

  std::vector<uint8_t> small_new_bytes = {0x00};
  ConstBufferView small_old(base::as_byte_span(small_old_bytes));
  MutableBufferView small_new(base::as_writable_byte_span(small_new_bytes));

  // `EnsemblePatchReader::Initialize()` caps header sizes at `kOffsetBound`
  // (tested in `patch_read_write_unittest.cc` and
  // `zucchini_integration_unittest.cc`), so `CheckOldFile()` and the upfront
  // `new_image.size()` check reject oversized views by size mismatch without
  // dereferencing memory.
  EXPECT_EQ(status::kStatusInvalidOldImage,
            ApplyBuffer(oversized->as_const_view(), *patch_reader, small_new));
  EXPECT_EQ(
      status::kStatusInvalidNewImage,
      ApplyBuffer(small_old, *patch_reader, oversized->as_mutable_view()));
  // `new_image` size is checked before `CheckOldFile()`.
  EXPECT_EQ(status::kStatusInvalidNewImage,
            ApplyBuffer(oversized->as_const_view(), *patch_reader,
                        oversized->as_mutable_view()));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ZucchiniApplyOversizedImageTest,
                         ::testing::Values(uint64_t{kOffsetBound} + 1,
                                           uint64_t{1} << 32,
                                           (uint64_t{1} << 32) + 4096));

}  // namespace zucchini
