// Copyright 2017 The Chromium OS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/path_service.h"
#include "build/build_config.h"
#include "gtest/gtest.h"

#include "puffin/memory_stream.h"
#include "puffin/src/include/puffin/common.h"
#include "puffin/src/include/puffin/puffdiff.h"
#include "puffin/src/include/puffin/puffpatch.h"
#include "puffin/src/include/puffin/utils.h"
#include "puffin/src/logging.h"
#include "puffin/src/puffin_stream.h"
#include "puffin/src/unittest_common.h"

#if defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_POSIX)
#include "base/files/file.h"
#include "zucchini/image_utils.h"
#endif

#define PRINT_SAMPLE 0  // Set to 1 if you want to print the generated samples.

using std::string;
using std::vector;

namespace puffin {

namespace {

base::FilePath GetSrcTestFilePath(const char* file_name) {
  base::FilePath test_data_root;
  CHECK(base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_root));
  return test_data_root
      .Append(FILE_PATH_LITERAL(
          "components/test/data/update_client/puffin_patch_test"))
      .AppendASCII(file_name);
}

class PatchingTest : public ::testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  base::FilePath GetTempPath(std::string_view file_name) {
    return temp_dir_.GetPath().AppendASCII(file_name);
  }

  base::ScopedTempDir temp_dir_;
};

#if PRINT_SAMPLE
// Print an array into hex-format to the output. This can be used to create
// static arrays for unit testing of the puffer/huffer.
void PrintArray(const string& name, const Buffer& array) {
  std::cout << "const Buffer " << name << " = {" << std::endl << " ";
  for (size_t idx = 0; idx < array.size(); idx++) {
    std::cout << " 0x" << std::hex << std::uppercase << std::setfill('0')
              << std::setw(2) << (unsigned int)(array[idx]);
    if (idx == array.size() - 1) {
      std::cout << std::dec << "};" << std::endl;
      return;
    }
    std::cout << ",";
    if ((idx + 1) % 12 == 0) {
      std::cout << std::endl << " ";
    }
  }
}
#endif

const Buffer kPatch1To2 = {
    0x50, 0x55, 0x46, 0x31, 0x00, 0x00, 0x00, 0x53, 0x08, 0x01, 0x12, 0x27,
    0x0A, 0x04, 0x08, 0x10, 0x10, 0x32, 0x0A, 0x04, 0x08, 0x50, 0x10, 0x0A,
    0x0A, 0x04, 0x08, 0x60, 0x10, 0x12, 0x12, 0x04, 0x08, 0x10, 0x10, 0x58,
    0x12, 0x04, 0x08, 0x78, 0x10, 0x28, 0x12, 0x05, 0x08, 0xA8, 0x01, 0x10,
    0x38, 0x18, 0x1F, 0x1A, 0x24, 0x0A, 0x02, 0x10, 0x32, 0x0A, 0x04, 0x08,
    0x48, 0x10, 0x50, 0x0A, 0x05, 0x08, 0x98, 0x01, 0x10, 0x12, 0x12, 0x02,
    0x10, 0x58, 0x12, 0x04, 0x08, 0x70, 0x10, 0x58, 0x12, 0x05, 0x08, 0xC8,
    0x01, 0x10, 0x38, 0x18, 0x21, 0x20, 0x01, 0x17, 0x68, 0x00, 0x00, 0xC4,
    0xFF, 0xF7, 0xF6, 0xF7, 0x6D, 0x6F, 0x38, 0x9B, 0xEF, 0x8C, 0x20, 0xD0,
    0xC2, 0xEF, 0x4F, 0xFB, 0x7B, 0x91, 0x65, 0x12, 0x27, 0x9C, 0xE7, 0x41,
    0x2E, 0x0E, 0x78, 0x60, 0x13, 0x9D, 0xEB, 0x6B, 0x17, 0x41, 0x1E, 0x50,
    0x8E, 0x81, 0xE3, 0xF0, 0xDC, 0x11, 0x49, 0x54, 0x26, 0x7B, 0xDB, 0x0A,
    0x00, 0x76, 0x9E, 0xCA, 0xBB, 0x9D, 0xD6, 0x1B, 0x66, 0x1F, 0xC1, 0x6D,
    0x3B, 0x9B, 0xFD, 0x31, 0x98, 0xA0, 0xF8, 0x42, 0x91, 0x36, 0xFF, 0x00,
    0x1C, 0x4C, 0x42, 0xB2, 0xFA, 0x4F, 0xE0, 0x02, 0x71, 0x05};

const Buffer kPatch2To1 = {
    0x50, 0x55, 0x46, 0x31, 0x00, 0x00, 0x00, 0x53, 0x08, 0x01, 0x12, 0x24,
    0x0A, 0x02, 0x10, 0x32, 0x0A, 0x04, 0x08, 0x48, 0x10, 0x50, 0x0A, 0x05,
    0x08, 0x98, 0x01, 0x10, 0x12, 0x12, 0x02, 0x10, 0x58, 0x12, 0x04, 0x08,
    0x70, 0x10, 0x58, 0x12, 0x05, 0x08, 0xC8, 0x01, 0x10, 0x38, 0x18, 0x21,
    0x1A, 0x27, 0x0A, 0x04, 0x08, 0x10, 0x10, 0x32, 0x0A, 0x04, 0x08, 0x50,
    0x10, 0x0A, 0x0A, 0x04, 0x08, 0x60, 0x10, 0x12, 0x12, 0x04, 0x08, 0x10,
    0x10, 0x58, 0x12, 0x04, 0x08, 0x78, 0x10, 0x28, 0x12, 0x05, 0x08, 0xA8,
    0x01, 0x10, 0x38, 0x18, 0x1F, 0x20, 0x01, 0x17, 0x66, 0x00, 0x00, 0xC4,
    0xE7, 0xBD, 0xF5, 0x37, 0xBF, 0x41, 0xB6, 0x12, 0xCF, 0xE2, 0xA2, 0xF3,
    0x78, 0xDE, 0xFD, 0x3C, 0xB2, 0x99, 0xC4, 0x09, 0xE7, 0x79, 0x3A, 0x39,
    0x3F, 0x3D, 0xB0, 0x44, 0x73, 0x7D, 0xDC, 0xFC, 0x80, 0x79, 0x46, 0x79,
    0x8C, 0x4D, 0x83, 0x90, 0x52, 0xCB, 0x73, 0x9A, 0x28, 0x00, 0x6F, 0xDF,
    0xAC, 0xFE, 0x0C, 0xCF, 0xD3, 0x07, 0x37, 0x81, 0xC7, 0xDB, 0xFA, 0x32,
    0x9A, 0xE3, 0xA5, 0xA1, 0x01, 0x1A, 0x4C, 0x53, 0xF9, 0x76, 0xFF, 0x25,
    0x3B, 0x90, 0x7C, 0x61, 0x82, 0x02};

const Buffer kPatch1ToNoDeflate = {
    0x50, 0x55, 0x46, 0x31, 0x00, 0x00, 0x00, 0x31, 0x08, 0x01, 0x12, 0x27,
    0x0A, 0x04, 0x08, 0x10, 0x10, 0x32, 0x0A, 0x04, 0x08, 0x50, 0x10, 0x0A,
    0x0A, 0x04, 0x08, 0x60, 0x10, 0x12, 0x12, 0x04, 0x08, 0x10, 0x10, 0x58,
    0x12, 0x04, 0x08, 0x78, 0x10, 0x28, 0x12, 0x05, 0x08, 0xA8, 0x01, 0x10,
    0x38, 0x18, 0x1F, 0x1A, 0x02, 0x18, 0x04, 0x20, 0x01, 0x17, 0x55, 0x00,
    0x00, 0xC4, 0x72, 0x77, 0xFF, 0x7B, 0xCB, 0xD3, 0x5F, 0x1E, 0x68, 0xA0,
    0x15, 0x47, 0x6D, 0x3F, 0x2F, 0x49, 0x21, 0x82, 0x38, 0xC0, 0xC8, 0x72,
    0x8C, 0x33, 0x1B, 0x7C, 0xD7, 0x7D, 0x82, 0xFD, 0x7C, 0xE3, 0xC1, 0x71,
    0x78, 0x8C, 0x3D, 0xD1, 0x11, 0x71, 0x5B, 0x66, 0x0C, 0x40, 0x73, 0x7B,
    0x3A, 0x92, 0x7A, 0x7F, 0x57, 0x42, 0xAD, 0x5B, 0x1F, 0xF2, 0x28, 0x73,
    0x7C, 0xCE, 0x87, 0x08, 0x00};

}  // namespace

void TestPatching(const Buffer& src_buf,
                  const Buffer& dst_buf,
                  const vector<BitExtent>& src_deflates,
                  const vector<BitExtent>& dst_deflates,
                  const Buffer patch) {
  Buffer patch_out;
  string patch_path;
  ASSERT_TRUE(MakeTempFile(&patch_path));
  ScopedPathUnlinker scoped_unlinker(patch_path);
  ASSERT_TRUE(PuffDiff(src_buf, dst_buf, src_deflates, dst_deflates,
                       {puffin::CompressorType::kBrotli}, patch_path,
                       &patch_out));

#if PRINT_SAMPLE
  PrintArray("kPatchIn", patch);
  PrintArray("kPatchOut", patch_out);
#endif

  EXPECT_EQ(patch_out, patch);

  auto src_stream = MemoryStream::CreateForRead(src_buf);
  Buffer dst_buf_out(dst_buf.size());
  auto dst_stream = MemoryStream::CreateForWrite(&dst_buf_out);
  ASSERT_EQ(PuffPatch(std::move(src_stream), std::move(dst_stream),
                      patch.data(), patch.size()),
            Status::P_OK);
  EXPECT_EQ(dst_buf_out, dst_buf);
}

TEST_F(PatchingTest, Patching1To2Test) {
  TestPatching(kDeflatesSample1, kDeflatesSample2,
               kSubblockDeflateExtentsSample1, kSubblockDeflateExtentsSample2,
               kPatch1To2);
}

TEST_F(PatchingTest, Patching2To1Test) {
  TestPatching(kDeflatesSample2, kDeflatesSample1,
               kSubblockDeflateExtentsSample2, kSubblockDeflateExtentsSample1,
               kPatch2To1);
}

TEST_F(PatchingTest, Patching1ToNoDeflateTest) {
  TestPatching(kDeflatesSample1, {11, 22, 33, 44},
               kSubblockDeflateExtentsSample1, {}, kPatch1ToNoDeflate);
}

TEST_F(PatchingTest, ApplyPuffPatchTest) {
  base::FilePath app_v1_crx = GetSrcTestFilePath("puffin_app_v1.crx3");
  base::FilePath app_v2_crx = GetSrcTestFilePath("puffin_app_v2.crx3");
  base::FilePath patch_v1_to_v2_puff =
      GetSrcTestFilePath("puffin_app_v1_to_v2.puff");
  base::FilePath patch_v2_to_v1_puff =
      GetSrcTestFilePath("puffin_app_v2_to_v1.puff");
  base::FilePath app_v1_to_v2_crx = GetTempPath("puffin_app_v1_to_v2.crx3");
  base::FilePath app_v2_to_v1_crx = GetTempPath("puffin_app_v2_to_v1.crx3");

  // Test patching v1 to v2:
  ASSERT_TRUE(base::DeleteFile(app_v1_to_v2_crx));
  ASSERT_EQ(ApplyPuffPatch(app_v1_crx, patch_v1_to_v2_puff, app_v1_to_v2_crx),
            Status::P_OK);
  EXPECT_TRUE(base::ContentsEqual(app_v2_crx, app_v1_to_v2_crx));

  // Test patching v2 to v1:
  ASSERT_TRUE(base::DeleteFile(app_v2_to_v1_crx));
  ASSERT_EQ(ApplyPuffPatch(app_v2_crx, patch_v2_to_v1_puff, app_v2_to_v1_crx),
            Status::P_OK);
  EXPECT_TRUE(base::ContentsEqual(app_v1_crx, app_v2_to_v1_crx));
}

TEST_F(PatchingTest, PuffDiffTest) {
  base::FilePath app_v1_crx = GetSrcTestFilePath("puffin_app_v1.crx3");
  base::FilePath app_v2_crx = GetSrcTestFilePath("puffin_app_v2.crx3");
  base::FilePath expected_patch_v1_to_v2_puff =
      GetSrcTestFilePath("puffin_app_v1_to_v2.puff");
  base::FilePath expected_patch_v2_to_v1_puff =
      GetSrcTestFilePath("puffin_app_v2_to_v1.puff");
  base::FilePath actual_patch_v1_to_v2_puff =
      GetTempPath("actual_puffin_app_v1_to_v2.puff");
  base::FilePath actual_patch_v2_to_v1_puff =
      GetTempPath("actual_puffin_app_v2_to_v1.puff");
  // Test patching v1 to v2:
  ASSERT_TRUE(base::DeleteFile(actual_patch_v1_to_v2_puff));
  ASSERT_EQ(PuffDiff(app_v1_crx.MaybeAsASCII(), app_v2_crx.MaybeAsASCII(),
                     actual_patch_v1_to_v2_puff.MaybeAsASCII()),
            Status::P_OK);
  EXPECT_TRUE(base::ContentsEqual(expected_patch_v1_to_v2_puff,
                                  actual_patch_v1_to_v2_puff));

  // Test patching v2 to v1:
  ASSERT_TRUE(base::DeleteFile(actual_patch_v2_to_v1_puff));
  ASSERT_EQ(PuffDiff(app_v2_crx.MaybeAsASCII(), app_v1_crx.MaybeAsASCII(),
                     actual_patch_v2_to_v1_puff.MaybeAsASCII()),
            Status::P_OK);
  EXPECT_TRUE(base::ContentsEqual(expected_patch_v2_to_v1_puff,
                                  actual_patch_v2_to_v1_puff));
}

// Restricted to 64-bit POSIX builds: 32-bit `size_t` / address space truncates
// 4+ GiB buffer allocations, Windows NTFS allocates physical disk blocks on
// `base::File::SetLength()` unless marked sparse, and Fuchsia is excluded by
// `IS_POSIX`.
#if defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_POSIX)
TEST_F(PatchingTest, PuffDiffFileRejectsOversizedFilesTest) {
  static constexpr int64_t kOversizedMin = int64_t{zucchini::kOffsetBound} + 1;
  static constexpr int64_t kFourGiBPlus4KiB = (int64_t{1} << 32) + 4096;

  const base::FilePath small_path = GetTempPath("small");
  ASSERT_TRUE(base::WriteFile(small_path, "a"));
  const base::FilePath patch_path = GetTempPath("patch");

  // Probe the larger size first before any `EXPECT_*` assertions so
  // `GTEST_SKIP()` never fires mid-test.
  const base::FilePath oversized_4gib_path = GetTempPath("oversized_4gib");
  base::File oversized_4gib_file(
      oversized_4gib_path, base::File::FLAG_CREATE_ALWAYS |
                               base::File::FLAG_READ | base::File::FLAG_WRITE);
  ASSERT_TRUE(oversized_4gib_file.IsValid());
  if (!oversized_4gib_file.SetLength(kFourGiBPlus4KiB)) {
    GTEST_SKIP() << "Could not extend the file to " << kFourGiBPlus4KiB
                 << " bytes";
  }
  oversized_4gib_file.Close();

  EXPECT_EQ(PuffDiff(oversized_4gib_path.MaybeAsASCII(),
                     small_path.MaybeAsASCII(), patch_path.MaybeAsASCII()),
            Status::P_UNABLE_TO_GENERATE_PUFFPATCH);
  EXPECT_EQ(
      PuffDiff(small_path.MaybeAsASCII(), oversized_4gib_path.MaybeAsASCII(),
               patch_path.MaybeAsASCII()),
      Status::P_UNABLE_TO_GENERATE_PUFFPATCH);

  // `kOversizedMin` checks the result at the `kOffsetBound + 1` boundary.
  const base::FilePath oversized_min_path = GetTempPath("oversized_min");
  base::File oversized_min_file(
      oversized_min_path, base::File::FLAG_CREATE_ALWAYS |
                              base::File::FLAG_READ | base::File::FLAG_WRITE);
  ASSERT_TRUE(oversized_min_file.IsValid());
  ASSERT_TRUE(oversized_min_file.SetLength(kOversizedMin));
  oversized_min_file.Close();

  EXPECT_EQ(PuffDiff(oversized_min_path.MaybeAsASCII(),
                     small_path.MaybeAsASCII(), patch_path.MaybeAsASCII()),
            Status::P_UNABLE_TO_GENERATE_PUFFPATCH);
  EXPECT_EQ(
      PuffDiff(small_path.MaybeAsASCII(), oversized_min_path.MaybeAsASCII(),
               patch_path.MaybeAsASCII()),
      Status::P_UNABLE_TO_GENERATE_PUFFPATCH);
}
#endif  // defined(ARCH_CPU_64_BITS) && BUILDFLAG(IS_POSIX)

// TODO(ahassani): add tests for:
//   TestPatchingNoDeflateTo2

// TODO(ahassani): Change tests data if you decided to compress the header of
// the patch.

}  // namespace puffin
