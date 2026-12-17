// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/zucchini_integration.h"

#include <stddef.h>
#include <stdint.h>

#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "build/build_config.h"
#include "components/zucchini/buffer_view.h"
#include "components/zucchini/image_utils.h"
#include "components/zucchini/patch_reader.h"
#include "components/zucchini/patch_utils.h"
#include "components/zucchini/patch_writer.h"
#include "components/zucchini/version_info.h"
#include "components/zucchini/zucchini.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <winioctl.h>
#endif  // BUILDFLAG(IS_WIN)

namespace zucchini {

TEST(ZucchiniIntegrationTest, ApplyOversizedNewHeader) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath old_path = temp_dir.GetPath().AppendASCII("old");
  base::FilePath patch_path = temp_dir.GetPath().AppendASCII("patch");
  base::FilePath invalid_out_path =
      temp_dir.GetPath().AppendASCII("missing_dir").AppendASCII("out");

  ASSERT_TRUE(base::WriteFile(old_path, std::vector<uint8_t>{0x42}));

  // `kHeader.old_size` must be `kOffsetBound` so one equivalence plus 1 byte
  // of extra data covers `kOversizedSize` without a 2 GiB patch file.
  static constexpr uint32_t kOversizedSize = kOffsetBound + 1;
  static constexpr PatchHeader kHeader = {.magic = PatchHeader::kMagic,
                                          .major_version = kMajorVersion,
                                          .minor_version = kMinorVersion,
                                          .old_size = kOffsetBound,
                                          .new_size = kOversizedSize};
  EnsemblePatchWriter patch_writer(kHeader);
  PatchElementWriter element_writer(
      {{{0, kOffsetBound}, kExeTypeNoOp}, {{0, kOversizedSize}, kExeTypeNoOp}});
  EquivalenceSink equivalence_sink;
  equivalence_sink.PutNext({0, 0, kOffsetBound});
  element_writer.SetEquivalenceSink(std::move(equivalence_sink));
  element_writer.SetExtraDataSink(ExtraDataSink({0x00}));
  element_writer.SetRawDeltaSink({});
  element_writer.SetReferenceDeltaSink({});
  patch_writer.AddElement(std::move(element_writer));

  std::vector<uint8_t> patch_bytes(patch_writer.SerializedSize());
  ASSERT_TRUE(
      patch_writer.SerializeInto(MutableBufferView(base::span(patch_bytes))));
  EXPECT_FALSE(EnsemblePatchReader::Create(
                   ConstBufferView(base::as_byte_span(patch_bytes)))
                   .has_value());
  ASSERT_TRUE(base::WriteFile(patch_path, patch_bytes));

  EXPECT_EQ(status::kStatusPatchReadError, VerifyPatch(patch_path));
  // `Apply()` cannot create `invalid_out_path`, so `kStatusPatchReadError`
  // (rather than `kStatusFileWriteError`) confirms rejection before
  // `MappedFileWriter` maps or extends the output file.
  EXPECT_EQ(status::kStatusPatchReadError,
            Apply(old_path, patch_path, invalid_out_path));
}

TEST(ZucchiniIntegrationTest, ApplyOversizedOldHeader) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath old_path = temp_dir.GetPath().AppendASCII("old");
  base::FilePath patch_path = temp_dir.GetPath().AppendASCII("patch");
  base::FilePath invalid_out_path =
      temp_dir.GetPath().AppendASCII("missing_dir").AppendASCII("out");

  ASSERT_TRUE(base::WriteFile(old_path, std::vector<uint8_t>{0x42}));

  static constexpr uint32_t kOversizedSize = kOffsetBound + 1;
  static constexpr PatchHeader kHeader = {.magic = PatchHeader::kMagic,
                                          .major_version = kMajorVersion,
                                          .minor_version = kMinorVersion,
                                          .old_size = kOversizedSize,
                                          .new_size = 1};
  EnsemblePatchWriter patch_writer(kHeader);
  PatchElementWriter element_writer(
      {{{0, 1}, kExeTypeNoOp}, {{0, 1}, kExeTypeNoOp}});
  EquivalenceSink equivalence_sink;
  equivalence_sink.PutNext({0, 0, 1});
  element_writer.SetEquivalenceSink(std::move(equivalence_sink));
  element_writer.SetExtraDataSink({});
  element_writer.SetRawDeltaSink({});
  element_writer.SetReferenceDeltaSink({});
  patch_writer.AddElement(std::move(element_writer));

  std::vector<uint8_t> patch_bytes(patch_writer.SerializedSize());
  ASSERT_TRUE(
      patch_writer.SerializeInto(MutableBufferView(base::span(patch_bytes))));
  EXPECT_FALSE(EnsemblePatchReader::Create(
                   ConstBufferView(base::as_byte_span(patch_bytes)))
                   .has_value());
  ASSERT_TRUE(base::WriteFile(patch_path, patch_bytes));

  EXPECT_EQ(status::kStatusPatchReadError, VerifyPatch(patch_path));
  EXPECT_EQ(status::kStatusPatchReadError,
            Apply(old_path, patch_path, invalid_out_path));
}

TEST(ZucchiniIntegrationTest, ApplyRejectsOldFileSizeMismatch) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath small_path = temp_dir.GetPath().AppendASCII("small");
  base::FilePath wrong_old_path = temp_dir.GetPath().AppendASCII("wrong_old");
  base::FilePath patch_path = temp_dir.GetPath().AppendASCII("patch");
  base::FilePath new_path = temp_dir.GetPath().AppendASCII("new");

  ASSERT_TRUE(base::WriteFile(small_path, std::vector<uint8_t>{0x42}));
  ASSERT_TRUE(
      base::WriteFile(wrong_old_path, std::vector<uint8_t>{0x42, 0x43}));
  ASSERT_EQ(status::kStatusSuccess,
            Generate(small_path, small_path, patch_path, GenerateOptions{}));

  EXPECT_EQ(status::kStatusInvalidOldImage,
            Apply(wrong_old_path, patch_path, new_path,
                  /*force_keep=*/false));
  EXPECT_FALSE(base::PathExists(new_path));
}

class ZucchiniIntegrationOversizedFileTest
    : public ::testing::TestWithParam<int64_t> {};

TEST_P(ZucchiniIntegrationOversizedFileTest, GenerateRejectsOversizedFile) {
  const int64_t oversized_file_size = GetParam();
  if (static_cast<uint64_t>(oversized_file_size) >
      std::numeric_limits<size_t>::max()) {
    GTEST_SKIP() << "Size exceeds addressable memory on this platform: "
                 << oversized_file_size;
  }

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath small_path = temp_dir.GetPath().AppendASCII("small");
  base::FilePath oversized_path = temp_dir.GetPath().AppendASCII("oversized");
  base::FilePath invalid_out_path =
      temp_dir.GetPath().AppendASCII("missing_dir").AppendASCII("out");

  ASSERT_TRUE(base::WriteFile(small_path, std::vector<uint8_t>{0x42}));

  base::File oversized_file(oversized_path, base::File::FLAG_CREATE_ALWAYS |
                                                base::File::FLAG_READ |
                                                base::File::FLAG_WRITE);
  ASSERT_TRUE(oversized_file.IsValid());
#if BUILDFLAG(IS_WIN)
  DWORD bytes_returned = 0;
  if (!::DeviceIoControl(oversized_file.GetPlatformFile(), FSCTL_SET_SPARSE,
                         nullptr, 0, nullptr, 0, &bytes_returned, nullptr)) {
    GTEST_SKIP() << "Filesystem does not support sparse files.";
  }
#endif  // BUILDFLAG(IS_WIN)
  if (!oversized_file.SetLength(oversized_file_size)) {
    GTEST_SKIP() << "Could not extend the file to " << oversized_file_size
                 << " bytes.";
  }
  oversized_file.Close();

  status::Code old_status =
      Generate(oversized_path, small_path, invalid_out_path, GenerateOptions{});
  if (old_status == status::kStatusFileReadError) {
    GTEST_SKIP() << "Failed to map oversized sparse file of size "
                 << oversized_file_size;
  }
  EXPECT_EQ(status::kStatusInvalidOldImage, old_status);
  EXPECT_EQ(status::kStatusInvalidNewImage,
            Generate(small_path, oversized_path, invalid_out_path,
                     GenerateOptions{}));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ZucchiniIntegrationOversizedFileTest,
                         ::testing::Values(int64_t{kOffsetBound} + 1,
                                           (int64_t{1} << 32) + 4096));

}  // namespace zucchini
