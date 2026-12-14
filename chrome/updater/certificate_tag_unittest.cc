// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/certificate_tag.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/memory_mapped_file.h"
#include "base/files/scoped_temp_dir.h"
#include "chrome/updater/certificate_tag_internal.h"
#include "chrome/updater/tag.h"
#include "chrome/updater/test/unit_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/zlib/google/compression_utils.h"

namespace updater::tagging {

TEST(CertificateTag, RoundTrip) {
  std::string exe;
  ASSERT_TRUE(base::ReadFileToString(
      updater::test::GetTestFilePath("signed.exe.gz"), &exe));
  ASSERT_TRUE(compression::GzipUncompress(exe, &exe));
  std::unique_ptr<BinaryInterface> bin(CreatePEBinary(base::as_byte_span(exe)));
  ASSERT_TRUE(bin);

  // Binary should be untagged on disk.
  std::optional<std::vector<uint8_t>> orig_tag(bin->tag());
  EXPECT_FALSE(orig_tag);

  static constexpr uint8_t kTag[] = {1, 2, 3, 4, 5};
  std::optional<std::vector<uint8_t>> updated_exe(bin->SetTag(kTag));
  ASSERT_TRUE(updated_exe);

  std::unique_ptr<BinaryInterface> bin2(CreatePEBinary(*updated_exe));
  ASSERT_TRUE(bin2);
  std::optional<std::vector<uint8_t>> parsed_tag(bin2->tag());
  ASSERT_TRUE(parsed_tag);
  EXPECT_THAT(*parsed_tag, ::testing::ElementsAreArray(kTag));

  // Update an existing tag.
  static constexpr uint8_t kTag2[] = {1, 2, 3, 4, 6};
  std::optional<std::vector<uint8_t>> updated_again_exe(bin2->SetTag(kTag2));
  ASSERT_TRUE(updated_again_exe);

  std::unique_ptr<BinaryInterface> bin3(CreatePEBinary(*updated_again_exe));
  ASSERT_TRUE(bin3);
  std::optional<std::vector<uint8_t>> parsed_tag2(bin3->tag());
  ASSERT_TRUE(parsed_tag2);
  EXPECT_THAT(*parsed_tag2, ::testing::ElementsAreArray(kTag2));

  // Updating an existing tag with a tag of the same size should not have grown
  // the binary, i.e. the old tag should have been erased first.
  EXPECT_EQ(sizeof(kTag), sizeof(kTag2));
  EXPECT_EQ(updated_exe->size(), updated_again_exe->size());
}

// Tag string written by `CertificateTagAreaSizeTest`.
constexpr char kAreaSizeTestTagString[] = "brand=QAQA";

// Size of the tag data (`kTagHeaderBytes` + tag string) for
// `kAreaSizeTestTagString`, i.e. the minimum size of the tag area.
constexpr size_t kAreaSizeTestTagDataBytes =
    kTagHeaderBytes + std::string_view(kAreaSizeTestTagString).size();
static_assert(kAreaSizeTestTagDataBytes == 24);

struct CertificateTagAreaSizeTestCase {
  // Optional subdirectory of the test data directory containing `file_name`.
  const std::string subdir;
  const std::string file_name;
  std::unique_ptr<BinaryInterface> (*create_binary)(
      base::span<const uint8_t> contents);
  const int padded_length;
  const size_t expected_tag_area_bytes;
};

class CertificateTagAreaSizeTest
    : public ::testing::TestWithParam<CertificateTagAreaSizeTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    CertificateTagAreaSizeTestCases,
    CertificateTagAreaSizeTest,
    ::testing::ValuesIn(std::vector<CertificateTagAreaSizeTestCase>{
        // Default padding: the total tag area is `kDefaultBinaryTagBytes`.
        {.subdir = "",
         .file_name = "signed.exe",
         .create_binary = &CreatePEBinary,
         .padded_length = kDefaultBinaryTagBytes,
         .expected_tag_area_bytes = kDefaultBinaryTagBytes},
        {.subdir = "tagged_msi",
         .file_name = "GUH-untagged.msi",
         .create_binary = &CreateMSIBinary,
         .padded_length = kDefaultBinaryTagBytes,
         .expected_tag_area_bytes = kDefaultBinaryTagBytes},

        // A padded length of 0 shrinks the tag area to fit the tag data.
        {.subdir = "",
         .file_name = "signed.exe",
         .create_binary = &CreatePEBinary,
         .padded_length = 0,
         .expected_tag_area_bytes = kAreaSizeTestTagDataBytes},
        {.subdir = "tagged_msi",
         .file_name = "GUH-untagged.msi",
         .create_binary = &CreateMSIBinary,
         .padded_length = 0,
         .expected_tag_area_bytes = kAreaSizeTestTagDataBytes},

        // A padded length larger than the tag data but less than
        // `kDefaultBinaryTagBytes` pads the tag area to exactly that length.
        {.subdir = "",
         .file_name = "signed.exe",
         .create_binary = &CreatePEBinary,
         .padded_length = 100,
         .expected_tag_area_bytes = 100},
        {.subdir = "tagged_msi",
         .file_name = "GUH-untagged.msi",
         .create_binary = &CreateMSIBinary,
         .padded_length = 100,
         .expected_tag_area_bytes = 100},

        // A padded length smaller than the tag data does not truncate it.
        {.subdir = "",
         .file_name = "signed.exe",
         .create_binary = &CreatePEBinary,
         .padded_length = 10,
         .expected_tag_area_bytes = kAreaSizeTestTagDataBytes},
        {.subdir = "tagged_msi",
         .file_name = "GUH-untagged.msi",
         .create_binary = &CreateMSIBinary,
         .padded_length = 10,
         .expected_tag_area_bytes = kAreaSizeTestTagDataBytes},
    }));

TEST_P(CertificateTagAreaSizeTest, TestCases) {
  base::FilePath in_file =
      GetParam().subdir.empty()
          ? test::GetTestFilePath(GetParam().file_name.c_str())
          : test::GetTestFilePath(GetParam().subdir.c_str())
                .AppendASCII(GetParam().file_name);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath out_file =
      temp_dir.GetPath().AppendASCII(GetParam().file_name);

  ASSERT_TRUE(BinaryWriteTag(in_file, kAreaSizeTestTagString,
                             GetParam().padded_length, out_file));

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(out_file, &contents));
  std::unique_ptr<BinaryInterface> bin =
      GetParam().create_binary(base::as_byte_span(contents));
  ASSERT_TRUE(bin);

  std::optional<std::vector<uint8_t>> tag = bin->tag();
  ASSERT_TRUE(tag);
  EXPECT_EQ(tag->size(), GetParam().expected_tag_area_bytes);
  EXPECT_EQ(ReadTag(*tag), kAreaSizeTestTagString);
}

namespace internal {

struct CertificateTagMsiIsLastInSectorTestCase {
  const int index;

  // 12 for 4096-byte sectors, 9 for 512-byte sectors.
  const uint16_t sector_shift;
  const bool expected_is_last_in_sector;
};

class CertificateTagMsiIsLastInSectorTest
    : public ::testing::TestWithParam<CertificateTagMsiIsLastInSectorTestCase> {
};

INSTANTIATE_TEST_SUITE_P(
    CertificateTagMsiIsLastInSectorTestCases,
    CertificateTagMsiIsLastInSectorTest,
    ::testing::ValuesIn(std::vector<CertificateTagMsiIsLastInSectorTestCase>{
        {.index = 0, .sector_shift = 12, .expected_is_last_in_sector = false},
        {.index = 1, .sector_shift = 12, .expected_is_last_in_sector = false},
        {.index = 107, .sector_shift = 12, .expected_is_last_in_sector = false},
        {.index = 108, .sector_shift = 12, .expected_is_last_in_sector = false},
        {.index = 109, .sector_shift = 12, .expected_is_last_in_sector = false},
        {.index = 1131,
         .sector_shift = 12,
         .expected_is_last_in_sector = false},
        {.index = 1132, .sector_shift = 12, .expected_is_last_in_sector = true},
        {.index = 1133,
         .sector_shift = 12,
         .expected_is_last_in_sector = false},
        {.index = 2156, .sector_shift = 12, .expected_is_last_in_sector = true},
        {.index = 0, .sector_shift = 9, .expected_is_last_in_sector = false},
        {.index = 1, .sector_shift = 9, .expected_is_last_in_sector = false},
        {.index = 107, .sector_shift = 9, .expected_is_last_in_sector = false},
        {.index = 108, .sector_shift = 9, .expected_is_last_in_sector = false},
        {.index = 109, .sector_shift = 9, .expected_is_last_in_sector = false},
        {.index = 236, .sector_shift = 9, .expected_is_last_in_sector = true},
        {.index = 364, .sector_shift = 9, .expected_is_last_in_sector = true},
    }));

TEST_P(CertificateTagMsiIsLastInSectorTest, TestCases) {
  EXPECT_EQ(IsLastInSector(*NewSectorFormat(GetParam().sector_shift),
                           GetParam().index),
            GetParam().expected_is_last_in_sector);
}

struct CertificateTagMsiFirstFreeFatEntryTestCase {
  const int index;
  const uint32_t expected_first_free_fat_entry;
};

class CertificateTagMsiFirstFreeFatEntryTest
    : public ::testing::TestWithParam<
          CertificateTagMsiFirstFreeFatEntryTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    CertificateTagMsiFirstFreeFatEntryTestCases,
    CertificateTagMsiFirstFreeFatEntryTest,
    ::testing::ValuesIn(std::vector<CertificateTagMsiFirstFreeFatEntryTestCase>{
        {.index = 1023, .expected_first_free_fat_entry = 1024},
        {.index = 1000, .expected_first_free_fat_entry = 1001},
        {.index = 10, .expected_first_free_fat_entry = 11},
        {.index = 0, .expected_first_free_fat_entry = 1},
    }));

TEST_P(CertificateTagMsiFirstFreeFatEntryTest, TestCases) {
  std::vector<uint32_t> entries(1024, kFatFreeSector);
  entries[GetParam().index] = 1;
  EXPECT_EQ(MSIBinary::FirstFreeFatEntry(entries),
            GetParam().expected_first_free_fat_entry);
}

std::vector<uint32_t> GetFatEntries(int sectors, int free_entries) {
  // 1024 int32 entries per sector.
  const int used_entries = 1024 * sectors - free_entries;

  // Initialize `entries` to zeroes. Zero is a valid sector. In a valid file
  // though, the sector number would not repeat zeroes like this, but this works
  // for the unit tests.
  std::vector<uint32_t> entries(used_entries);
  entries.reserve(used_entries + free_entries);

  // Set a non-contiguous free sector before the end, which should not affect
  // anything.
  if (used_entries > 2) {
    entries[used_entries - 2] = kFatFreeSector;
  }
  for (int i = 0; i < free_entries; ++i) {
    entries.push_back(kFatFreeSector);
  }
  return entries;
}

std::vector<uint32_t> GetDifatEntries(int sectors, int free_entries) {
  // Similar to GetFatEntries, but there are always 109 non-sector elements from
  // the header. The last element of any sectors should be `kFatEndOfChain` or a
  // sector number.
  // https://learn.microsoft.com/en-us/openspecs/windows_protocols/
  // ms-cfb/0afa4e43-b18f-432a-9917-4f276eca7a73
  std::vector<uint32_t> entries(kNumDifatHeaderEntries);
  entries.reserve(kNumDifatHeaderEntries + sectors * 1024);

  // Some sector number.
  constexpr uint32_t kSentinel = 123;
  for (; sectors > 0; --sectors) {
    std::vector<uint32_t> new_entries(1024);
    new_entries[1023] = sectors == 1 ? kFatEndOfChain : kSentinel;
    entries.insert(entries.end(), new_entries.begin(), new_entries.end());
  }
  size_t i = entries.size() - 1;
  while (free_entries > 0) {
    if (entries[i] != kFatEndOfChain && entries[i] != kSentinel) {
      entries[i] = kFatFreeSector;
      --free_entries;
    }
    --i;
  }
  return entries;
}

MSIBinary GetMsiBinary(const std::vector<uint32_t>& fat_entries,
                       const std::vector<uint32_t>& difat_entries) {
  // Uses dll version 4, 4096-byte sectors.
  // There are difat sectors only if difat_entries.size() > 109.
  const size_t n =
      difat_entries.size() > kNumDifatHeaderEntries
          ? (difat_entries.size() - kNumDifatHeaderEntries - 1) / 1024 + 1
          : 0;

  MSIBinary bin;
  bin.header_ = {.dll_version = 4,
                 .sector_shift = 12,
                 .num_difat_sectors = static_cast<uint32_t>(n)};
  bin.sector_format_ = *NewSectorFormat(12);
  bin.fat_entries_ = fat_entries;
  bin.difat_entries_ = difat_entries;
  bin.difat_sectors_.resize(n);
  return bin;
}

std::vector<uint32_t> VerifyAndRemoveDifatChaining(
    std::vector<uint32_t> entries) {
  const SectorFormat format = *NewSectorFormat(12);
  for (int i = entries.size() - 1; i >= 0; --i) {
    if (IsLastInSector(format, i)) {
      if (static_cast<size_t>(i) == entries.size() - 1) {
        EXPECT_EQ(entries[i], kFatEndOfChain);
      } else {
        EXPECT_LT(entries[i], kFatReserved);
      }
      entries.erase(entries.begin() + i);
    }
  }
  return entries;
}

void VerifyEntries(size_t added,
                   const std::vector<uint32_t>& changed_entries,
                   std::vector<uint32_t> old_entries,
                   std::vector<uint32_t> new_entries,
                   bool is_difat) {
  ASSERT_EQ(new_entries.size() - old_entries.size(), added);

  // If this is difat, check and remove the chaining entries. This simplifies
  // the checks below.
  if (is_difat) {
    // If there is an error in `old_entries`, the test case was not set up
    // correctly.
    old_entries = VerifyAndRemoveDifatChaining(old_entries);
    new_entries = VerifyAndRemoveDifatChaining(new_entries);
  }

  // Can be past end of slice.
  size_t first_free = old_entries.size();
  while (first_free > 0 && old_entries[first_free - 1] == kFatFreeSector) {
    --first_free;
  }
  auto span_new_entries = base::span(new_entries);
  const std::vector<uint32_t> same_entries =
      base::ToVector(span_new_entries.first(first_free));
  const std::vector<uint32_t> diff_entries = base::ToVector(
      span_new_entries.subspan(first_free, changed_entries.size()));
  const std::vector<uint32_t> free_entries = base::ToVector(
      span_new_entries.subspan(first_free + changed_entries.size()));
  for (size_t i = 0; i < same_entries.size(); ++i) {
    EXPECT_EQ(old_entries[i], same_entries[i]);
  }
  for (size_t i = 0; i < diff_entries.size(); ++i) {
    EXPECT_EQ(changed_entries[i], diff_entries[i]);
  }
  for (size_t i = 0; i < free_entries.size(); ++i) {
    EXPECT_EQ(free_entries[i], kFatFreeSector);
  }
}

struct CertificateTagMsiEnsureFreeDifatEntryTestCase {
  const int difat_sectors;
  const int num_free_difat_entries;
  const std::vector<uint32_t> expected_changed_difat_entries;
  const size_t expected_num_difat_entries_added;
  const int num_fat_sectors;
  const int num_free_fat_entries;
  const std::vector<uint32_t> expected_changed_fat_entries;
  const size_t expected_num_fat_entries_added;
};

class CertificateTagMsiEnsureFreeDifatEntryTest
    : public ::testing::TestWithParam<
          CertificateTagMsiEnsureFreeDifatEntryTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    CertificateTagMsiEnsureFreeDifatEntryTestCases,
    CertificateTagMsiEnsureFreeDifatEntryTest,
    ::testing::ValuesIn(
        std::vector<CertificateTagMsiEnsureFreeDifatEntryTestCase>{
            // Note: The number of difat used entries should imply the # of fat
            // sectors.
            // But that inconsistency doesn't affect these tests.

            // Free difat entry in header, no change.
            {.difat_sectors = 0,
             .num_free_difat_entries = 108,
             .expected_changed_difat_entries = {},
             .expected_num_difat_entries_added = 0,
             .num_fat_sectors = 1,
             .num_free_fat_entries = 40,
             .expected_changed_fat_entries = {},
             .expected_num_fat_entries_added = 0},

            // No free difat entry, add a difat sector (1024 entries).
            {.difat_sectors = 0,
             .num_free_difat_entries = 0,
             .expected_changed_difat_entries = {},
             .expected_num_difat_entries_added = 1024,
             .num_fat_sectors = 1,
             .num_free_fat_entries = 40,
             .expected_changed_fat_entries = {kFatDifSector},
             .expected_num_fat_entries_added = 0},

            // Free difat entry in sector, no change.
            {.difat_sectors = 1,
             .num_free_difat_entries = 1,
             .expected_changed_difat_entries = {},
             .expected_num_difat_entries_added = 0,
             .num_fat_sectors = 1,
             .num_free_fat_entries = 40,
             .expected_changed_fat_entries = {},
             .expected_num_fat_entries_added = 0},

            // No free difat entry, add a difat sector.
            {.difat_sectors = 1,
             .num_free_difat_entries = 0,
             .expected_changed_difat_entries = {},
             .expected_num_difat_entries_added = 1024,
             .num_fat_sectors = 1,
             .num_free_fat_entries = 40,
             .expected_changed_fat_entries = {kFatDifSector},
             .expected_num_fat_entries_added = 0},

            // Additional sector is completely empty, no change.
            {.difat_sectors = 1,
             .num_free_difat_entries = 1023,
             .expected_changed_difat_entries = {},
             .expected_num_difat_entries_added = 0,
             .num_fat_sectors = 1,
             .num_free_fat_entries = 40,
             .expected_changed_fat_entries = {},
             .expected_num_fat_entries_added = 0},

            // Free difat entry; No free fat entry. No change to either.
            {.difat_sectors = 0,
             .num_free_difat_entries = 10,
             .expected_changed_difat_entries = {},
             .expected_num_difat_entries_added = 0,
             .num_fat_sectors = 1,
             .num_free_fat_entries = 0,
             .expected_changed_fat_entries = {},
             .expected_num_fat_entries_added = 0},

            // No free difat entry; add a difat sector. No free fat entry; add a
            // fat sector.
            {.difat_sectors = 0,
             .num_free_difat_entries = 0,
             .expected_changed_difat_entries = {1024},
             .expected_num_difat_entries_added = 1024,
             .num_fat_sectors = 1,
             .num_free_fat_entries = 0,
             .expected_changed_fat_entries = {kFatFatSector, kFatDifSector},
             .expected_num_fat_entries_added = 1024},
            {.difat_sectors = 1,
             .num_free_difat_entries = 0,
             .expected_changed_difat_entries = {1024},
             .expected_num_difat_entries_added = 1024,
             .num_fat_sectors = 1,
             .num_free_fat_entries = 0,
             .expected_changed_fat_entries = {kFatFatSector, kFatDifSector},
             .expected_num_fat_entries_added = 1024},
        }));

TEST_P(CertificateTagMsiEnsureFreeDifatEntryTest, TestCases) {
  const std::vector<uint32_t> fat_entries = GetFatEntries(
      GetParam().num_fat_sectors, GetParam().num_free_fat_entries);
  const std::vector<uint32_t> difat_entries = GetDifatEntries(
      GetParam().difat_sectors, GetParam().num_free_difat_entries);
  MSIBinary bin = GetMsiBinary(fat_entries, difat_entries);
  bin.EnsureFreeDifatEntry();

  // Check added entries.
  VerifyEntries(GetParam().expected_num_difat_entries_added,
                GetParam().expected_changed_difat_entries, difat_entries,
                bin.difat_entries_, true);
  VerifyEntries(GetParam().expected_num_fat_entries_added,
                GetParam().expected_changed_fat_entries, fat_entries,
                bin.fat_entries_, false);
}

struct CertificateTagMsiEnsureFreeFatEntriesTestCase {
  const int difat_sectors;
  const int num_free_difat_entries;
  const std::vector<uint32_t> expected_changed_difat_entries;
  const size_t expected_num_difat_entries_added;
  const int num_fat_sectors;
  const int num_free_fat_entries;
  const uint32_t num_fat_entries_requested;
  const std::vector<uint32_t> expected_changed_fat_entries;
  const size_t expected_num_fat_entries_added;
};

class CertificateTagMsiEnsureFreeFatEntriesTest
    : public ::testing::TestWithParam<
          CertificateTagMsiEnsureFreeFatEntriesTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    CertificateTagMsiEnsureFreeFatEntriesTestCases,
    CertificateTagMsiEnsureFreeFatEntriesTest,
    ::testing::ValuesIn(std::vector<
                        CertificateTagMsiEnsureFreeFatEntriesTestCase>{
        // Note: The number of difat used entries should imply the # of fat
        // sectors.
        // But that inconsistency doesn't affect these tests.

        {.difat_sectors = 0,
         .num_free_difat_entries = 1,
         .expected_changed_difat_entries = {},
         .expected_num_difat_entries_added = 0,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 2,
         .expected_changed_fat_entries = {},
         .expected_num_fat_entries_added = 0},
        {.difat_sectors = 0,
         .num_free_difat_entries = 0,
         .expected_changed_difat_entries = {},
         .expected_num_difat_entries_added = 0,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 2,
         .expected_changed_fat_entries = {},
         .expected_num_fat_entries_added = 0},
        {.difat_sectors = 0,
         .num_free_difat_entries = 1,
         .expected_changed_difat_entries = {1022},
         .expected_num_difat_entries_added = 0,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 4,
         .expected_changed_fat_entries = {kFatFatSector},
         .expected_num_fat_entries_added = 1024},
        {.difat_sectors = 0,
         .num_free_difat_entries = 0,
         .expected_changed_difat_entries = {1022},
         .expected_num_difat_entries_added = 1024,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 4,
         .expected_changed_fat_entries = {kFatFatSector, kFatDifSector},
         .expected_num_fat_entries_added = 1024},
        {.difat_sectors = 0,
         .num_free_difat_entries = 1,
         .expected_changed_difat_entries = {1024},
         .expected_num_difat_entries_added = 0,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 0,
         .num_fat_entries_requested = 4,
         .expected_changed_fat_entries = {kFatFatSector},
         .expected_num_fat_entries_added = 1024},
        {.difat_sectors = 0,
         .num_free_difat_entries = 0,
         .expected_changed_difat_entries = {1024},
         .expected_num_difat_entries_added = 1024,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 0,
         .num_fat_entries_requested = 4,
         .expected_changed_fat_entries = {kFatFatSector, kFatDifSector},
         .expected_num_fat_entries_added = 1024},
        {.difat_sectors = 1,
         .num_free_difat_entries = 1,
         .expected_changed_difat_entries = {1022},
         .expected_num_difat_entries_added = 0,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 4,
         .expected_changed_fat_entries = {kFatFatSector},
         .expected_num_fat_entries_added = 1024},
        {.difat_sectors = 1,
         .num_free_difat_entries = 0,
         .expected_changed_difat_entries = {1022},
         .expected_num_difat_entries_added = 1024,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 4,
         .expected_changed_fat_entries = {kFatFatSector, kFatDifSector},
         .expected_num_fat_entries_added = 1024},
        {.difat_sectors = 2,
         .num_free_difat_entries = 1,
         .expected_changed_difat_entries = {2046},
         .expected_num_difat_entries_added = 0,
         .num_fat_sectors = 2,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 4,
         .expected_changed_fat_entries = {kFatFatSector},
         .expected_num_fat_entries_added = 1024},
        {.difat_sectors = 2,
         .num_free_difat_entries = 0,
         .expected_changed_difat_entries = {2046},
         .expected_num_difat_entries_added = 1024,
         .num_fat_sectors = 2,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 4,
         .expected_changed_fat_entries = {kFatFatSector, kFatDifSector},
         .expected_num_fat_entries_added = 1024},

        // These are unlikely cases, but they should work.
        // Request exactly one more sector free. The difat sector will consume
        // a fat entry as well.
        {.difat_sectors = 0,
         .num_free_difat_entries = 1,
         .expected_changed_difat_entries = {1022},
         .expected_num_difat_entries_added = 0,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 1025,
         .expected_changed_fat_entries = {kFatFatSector},
         .expected_num_fat_entries_added = 1024},

        // Request more than one more sector.
        {.difat_sectors = 0,
         .num_free_difat_entries = 2,
         .expected_changed_difat_entries = {1022, 1023},
         .expected_num_difat_entries_added = 0,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 1026,
         .expected_changed_fat_entries = {kFatFatSector, kFatFatSector},
         .expected_num_fat_entries_added = 2048},

        // Request more than one sector because of additional difat sector.
        {.difat_sectors = 0,
         .num_free_difat_entries = 0,
         .expected_changed_difat_entries = {1022, 1024},
         .expected_num_difat_entries_added = 1024,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 2,
         .num_fat_entries_requested = 1025,
         .expected_changed_fat_entries = {kFatFatSector, kFatDifSector,
                                          kFatFatSector},
         .expected_num_fat_entries_added = 2048},
    }));

TEST_P(CertificateTagMsiEnsureFreeFatEntriesTest, TestCases) {
  const std::vector<uint32_t> fat_entries = GetFatEntries(
      GetParam().num_fat_sectors, GetParam().num_free_fat_entries);
  const std::vector<uint32_t> difat_entries = GetDifatEntries(
      GetParam().difat_sectors, GetParam().num_free_difat_entries);
  MSIBinary bin = GetMsiBinary(fat_entries, difat_entries);
  bin.EnsureFreeFatEntries(GetParam().num_fat_entries_requested);

  // Check added entries.
  VerifyEntries(GetParam().expected_num_difat_entries_added,
                GetParam().expected_changed_difat_entries, difat_entries,
                bin.difat_entries_, true);
  VerifyEntries(GetParam().expected_num_fat_entries_added,
                GetParam().expected_changed_fat_entries, fat_entries,
                bin.fat_entries_, false);
}

struct CertificateTagMsiAssignDifatEntryTestCase {
  const int difat_sectors;
  const int num_free_difat_entries;
  const size_t difat_entries_assigned_index;
  const uint32_t difat_entry_assigned_value;
  const int num_fat_sectors;
  const int num_free_fat_entries;
};

class CertificateTagMsiAssignDifatEntryTest
    : public ::testing::TestWithParam<
          CertificateTagMsiAssignDifatEntryTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    CertificateTagMsiAssignDifatEntryTestCases,
    CertificateTagMsiAssignDifatEntryTest,
    ::testing::ValuesIn(std::vector<CertificateTagMsiAssignDifatEntryTestCase>{
        {.difat_sectors = 0,
         .num_free_difat_entries = 1,
         .difat_entries_assigned_index = 108,
         .difat_entry_assigned_value = 1000,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 23},
        {.difat_sectors = 0,
         .num_free_difat_entries = 0,
         .difat_entries_assigned_index = 109,
         .difat_entry_assigned_value = 1000,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 23},
        {.difat_sectors = 1,
         .num_free_difat_entries = 1,
         .difat_entries_assigned_index = 1131,
         .difat_entry_assigned_value = 1000,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 23},
        {.difat_sectors = 1,
         .num_free_difat_entries = 0,
         .difat_entries_assigned_index = 1133,
         .difat_entry_assigned_value = 1000,
         .num_fat_sectors = 1,
         .num_free_fat_entries = 23},
    }));

TEST_P(CertificateTagMsiAssignDifatEntryTest, TestCases) {
  const std::vector<uint32_t> fat_entries = GetFatEntries(
      GetParam().num_fat_sectors, GetParam().num_free_fat_entries);
  const std::vector<uint32_t> difat_entries = GetDifatEntries(
      GetParam().difat_sectors, GetParam().num_free_difat_entries);
  MSIBinary bin = GetMsiBinary(fat_entries, difat_entries);
  bin.AssignDifatEntry(GetParam().difat_entry_assigned_value);

  ASSERT_GE(bin.difat_entries_.size(),
            GetParam().difat_entries_assigned_index + 1);
  ASSERT_EQ(bin.difat_entries_[GetParam().difat_entries_assigned_index],
            GetParam().difat_entry_assigned_value);
}

// Checks the provided `bin` MSIBinary for internal consistency. Additionally,
// if `other` MSIBinary is provided, checks that the data streams in `other` are
// bitwise identical to `bin`.
void Validate(const MSIBinary& bin,
              std::optional<std::reference_wrapper<const MSIBinary>> other) {
  // Check the fat sector entries.
  uint64_t i = 0;
  for (const auto s : bin.difat_entries_) {
    ASSERT_TRUE(s == kFatFreeSector || IsLastInSector(bin.sector_format_, i) ||
                bin.fat_entries_[s] == kFatFatSector);
    ++i;
  }

  // Check the difat sector entries.
  i = kNumDifatHeaderEntries - 1;
  uint32_t num = 0;
  for (uint32_t s = bin.header_.first_difat_sector; s != kFatEndOfChain;
       ++num) {
    ASSERT_EQ(bin.fat_entries_[s], kFatDifSector);
    i += bin.sector_format_.ints;
    s = bin.difat_entries_[i];
  }
  ASSERT_EQ(num, bin.header_.num_difat_sectors);

  // Enumerate the directory entries.
  // * Validate streams in the fat: Walk the chain, validate the stream length,
  //   and mark sectors in a copy of the fat so we can tell if any sectors are
  //   re-used.
  // * Compare bytes in the data streams, to validate none of them changed.
  //   We could match stream names, but the directory entries are not reordered
  //   and the streams are not moved.
  std::vector<uint32_t> fat_entries = bin.fat_entries_;
  uint32_t dir_sector = bin.header_.first_dir_sector;
  MSIDirEntry entry;
  do {
    // Fixed `kNumDirEntryBytes` directory entry size.
    for (size_t entry_index = 0;
         entry_index < bin.sector_format_.size / kNumDirEntryBytes;
         ++entry_index) {
      size_t offset = dir_sector * bin.sector_format_.size +
                      entry_index * kNumDirEntryBytes;
      base::byte_span_from_ref(entry).copy_from_nonoverlapping(
          base::as_byte_span(bin.contents_)
              .subspan(offset, sizeof(MSIDirEntry)));

      // Skip the mini stream and signature entries. As in
      // `MSIBinary::SignedDataDirFromSector()`, the name must match
      // `kSignatureName` exactly, including its length.
      if (entry.stream_size < kMiniStreamCutoffSize ||
          base::as_byte_span(entry.name).first(entry.num_name_bytes) ==
              kSignatureName) {
        continue;
      }
      uint64_t allocated_size = 0;
      uint32_t sector = entry.stream_first_sector;
      uint32_t next = kFatEndOfChain;
      do {
        allocated_size += bin.sector_format_.size;
        ASSERT_TRUE(fat_entries[sector] == kFatEndOfChain ||
                    fat_entries[sector] < kFatReserved);
        if (other) {
          offset = sector * bin.sector_format_.size;
          ASSERT_TRUE(std::equal(
              bin.contents_.begin() + offset,
              bin.contents_.begin() + offset + bin.sector_format_.size,
              other->get().contents_.begin() + offset));
        }
        next = fat_entries[sector];

        // Overwrite the fat entry and detect if the entry is re-used.
        fat_entries[sector] = kFatReserved;
        sector = next;
      } while (next != kFatEndOfChain);
      ASSERT_GE(allocated_size, entry.stream_size);
    }

    // Go to the next directory sector.
    dir_sector = bin.fat_entries_[dir_sector];
  } while (dir_sector != kFatEndOfChain);
}

struct CertificateTagMsiValidateTestCase {
  const std::string infile;
  const std::vector<uint8_t> expected_tag;
  const std::vector<uint8_t> new_tag;
};

class CertificateTagMsiValidateTest
    : public ::testing::TestWithParam<CertificateTagMsiValidateTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    CertificateTagMsiValidateTestCases,
    CertificateTagMsiValidateTest,
    ::testing::ValuesIn(std::vector<CertificateTagMsiValidateTestCase>{
        {.infile = "GUH-untagged.msi",
         .expected_tag = {},
         .new_tag = {1, 2, 3, 4, 5}},
        {.infile = "GUH-brand-only.msi",
         .expected_tag =
             [] {
               std::vector<uint8_t> expected_tag = {
                   'G', 'a', 'c', 't',  '2',  '.', '0', 'O', 'm',
                   'a', 'h', 'a', '\0', '\n', 'b', 'r', 'a', 'n',
                   'd', '=', 'Q', 'A',  'Q',  'A', '\0'};
               expected_tag.resize(8240);
               return expected_tag;
             }(),
         .new_tag = {1, 2, 3, 4, 5}},
        {.infile = "GUH-multiple.msi",
         .expected_tag =
             [] {
               std::vector<uint8_t> expected_tag(8632);
               static constexpr char magic[] = "Gact2.0Omaha";
               base::span(expected_tag)
                   .copy_prefix_from(base::as_byte_span(magic));
               static constexpr char tag[] =
                   "appguid={8A69D345-D564-463C-AFF1-A69D9E530F96}&iid={"
                   "2D8C18E9-"
                   "8D3A-4EFC-6D61-AE23E3530EA2}&lang=en&browser=4&usagestats="
                   "0&"
                   "appname=Google%20Chrome&needsadmin=prefers&brand=CHMB&"
                   "installdataindex=defaultbrowser";
               expected_tag[sizeof(magic)] = sizeof(tag) - 1;
               base::span(expected_tag)
                   .subspan(sizeof(magic) + 1)
                   .copy_prefix_from(base::as_byte_span(tag));
               return expected_tag;
             }(),
         .new_tag =
             [] {
               std::vector<uint8_t> new_tag = {
                   'G', 'a', 'c', 't',  '2',  '.', '0', 'O', 'm',
                   'a', 'h', 'a', '\0', '\n', 'b', 'r', 'a', 'n',
                   'd', '=', 'Q', 'A',  'Q',  'A', '\0'};
               new_tag.resize(kDefaultBinaryTagBytes);
               return new_tag;
             }()},
    }));

TEST_P(CertificateTagMsiValidateTest, TestCases) {
  base::MemoryMappedFile mapped_file;
  ASSERT_TRUE(mapped_file.Initialize(
      test::GetTestFilePath("tagged_msi").AppendUTF8(GetParam().infile)));
  const std::unique_ptr<MSIBinary> bin = MSIBinary::Parse(mapped_file.bytes());
  ASSERT_TRUE(bin);

  if (GetParam().expected_tag.empty()) {
    ASSERT_FALSE(bin->tag());
  } else {
    ASSERT_EQ(*bin->tag(), GetParam().expected_tag);
  }
  ASSERT_NO_FATAL_FAILURE(Validate(*bin, {}));

  // Set a new tag on `bin`.
  const std::optional<std::vector<uint8_t>> tagged_bytes =
      bin->SetTag(GetParam().new_tag);
  ASSERT_TRUE(tagged_bytes);
  const std::unique_ptr<MSIBinary> tagged_bin = MSIBinary::Parse(*tagged_bytes);
  ASSERT_TRUE(tagged_bin);

  if (GetParam().new_tag.empty()) {
    ASSERT_FALSE(tagged_bin->tag());
  } else {
    ASSERT_EQ(*tagged_bin->tag(), GetParam().new_tag);
  }
  ASSERT_NO_FATAL_FAILURE(Validate(*bin, *tagged_bin));
}

}  // namespace internal

}  // namespace updater::tagging
