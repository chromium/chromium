// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/utility/safe_browsing/archive_analyzer.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/common/safe_browsing/archive_analyzer_results.h"
#include "chrome/utility/safe_browsing/archive_analysis_delegate.h"
#include "chrome/utility/safe_browsing/seven_zip_analyzer.h"
#include "chrome/utility/safe_browsing/zip_analyzer.h"
#include "chrome/utility/safe_browsing/zip_writer_delegate.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/lzma_sdk/google/seven_zip_reader.h"
#include "third_party/zlib/google/zip_reader.h"

#if USE_UNRAR
#include "third_party/unrar/google/unrar_delegates.h"
#endif

namespace safe_browsing {
namespace {

struct StoredZipEntry {
  std::string name;
  std::string data;
};

void AppendLittleEndian16(std::string& out, uint16_t value) {
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void AppendLittleEndian32(std::string& out, uint32_t value) {
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
  out.push_back(static_cast<char>((value >> 16) & 0xFF));
  out.push_back(static_cast<char>((value >> 24) & 0xFF));
}

uint32_t ComputeCrc32(std::string_view data) {
  uint32_t crc = 0xFFFFFFFFu;
  for (unsigned char byte : data) {
    crc ^= byte;
    for (int i = 0; i < 8; ++i) {
      crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1u));
    }
  }
  return ~crc;
}

std::string BuildStoredZip(
    const std::vector<StoredZipEntry>& entries,
    std::optional<size_t> corrupt_cd_entry_index = std::nullopt) {
  std::string out;
  std::vector<uint32_t> local_header_offsets;
  std::vector<uint32_t> crcs;
  local_header_offsets.reserve(entries.size());
  crcs.reserve(entries.size());

  for (const StoredZipEntry& entry : entries) {
    local_header_offsets.push_back(base::checked_cast<uint32_t>(out.size()));
    uint32_t crc = ComputeCrc32(entry.data);
    crcs.push_back(crc);
    uint32_t size = base::checked_cast<uint32_t>(entry.data.size());

    AppendLittleEndian32(out, 0x04034B50u);
    AppendLittleEndian16(out, 20);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian32(out, crc);
    AppendLittleEndian32(out, size);
    AppendLittleEndian32(out, size);
    AppendLittleEndian16(out, base::checked_cast<uint16_t>(entry.name.size()));
    AppendLittleEndian16(out, 0);
    out.append(entry.name);
    out.append(entry.data);
  }

  uint32_t cd_offset = base::checked_cast<uint32_t>(out.size());
  for (size_t i = 0; i < entries.size(); ++i) {
    const StoredZipEntry& entry = entries[i];
    uint32_t size = base::checked_cast<uint32_t>(entry.data.size());
    uint32_t signature =
        (corrupt_cd_entry_index.has_value() && *corrupt_cd_entry_index == i)
            ? 0x00000000u
            : 0x02014B50u;

    AppendLittleEndian32(out, signature);
    AppendLittleEndian16(out, 20);
    AppendLittleEndian16(out, 20);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian32(out, crcs[i]);
    AppendLittleEndian32(out, size);
    AppendLittleEndian32(out, size);
    AppendLittleEndian16(out, base::checked_cast<uint16_t>(entry.name.size()));
    AppendLittleEndian16(out, 0);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian16(out, 0);
    AppendLittleEndian32(out, 0);
    AppendLittleEndian32(out, local_header_offsets[i]);
    out.append(entry.name);
  }
  uint32_t cd_size = base::checked_cast<uint32_t>(out.size()) - cd_offset;

  AppendLittleEndian32(out, 0x06054B50u);
  AppendLittleEndian16(out, 0);
  AppendLittleEndian16(out, 0);
  AppendLittleEndian16(out, base::checked_cast<uint16_t>(entries.size()));
  AppendLittleEndian16(out, base::checked_cast<uint16_t>(entries.size()));
  AppendLittleEndian32(out, cd_size);
  AppendLittleEndian32(out, cd_offset);
  AppendLittleEndian16(out, 0);

  return out;
}

class FakeArchiveAnalyzer : public ArchiveAnalyzer {
 public:
  FakeArchiveAnalyzer() = default;
  ~FakeArchiveAnalyzer() override = default;

  void set_init_result(ArchiveAnalysisResult result) { init_result_ = result; }
  void set_resume_result(std::optional<ArchiveAnalysisResult> result) {
    resume_result_ = result;
  }

  void RecordResultForTesting(ArchiveAnalysisResult result) {
    RecordResult(result);
  }
  bool OwnSuccessForTesting() const { return success(); }

 private:
  void Init() override {
    if (init_result_.has_value()) {
      InitComplete(*init_result_);
    }
  }

  bool ResumeExtraction() override {
    if (resume_result_.has_value()) {
      RecordResult(*resume_result_);
    }
    return true;
  }

  base::WeakPtr<ArchiveAnalyzer> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

  std::optional<ArchiveAnalysisResult> init_result_;
  std::optional<ArchiveAnalysisResult> resume_result_;
  base::WeakPtrFactory<FakeArchiveAnalyzer> weak_factory_{this};
};

class TestFileZipReaderDelegate : public zip::ReaderDelegate {
 public:
  explicit TestFileZipReaderDelegate(base::File file)
      : file_(std::move(file)) {}
  ~TestFileZipReaderDelegate() override = default;

  int64_t ReadBytes(base::span<uint8_t> data) override {
    std::optional<size_t> bytes_read = file_.ReadAtCurrentPos(data);
    return bytes_read.has_value() ? static_cast<int64_t>(*bytes_read) : -1;
  }

  bool Seek(int64_t offset) override {
    return file_.Seek(base::File::FROM_BEGIN, offset) == offset;
  }

  int64_t Tell() override {
    return file_.GetLength() < 0 ? -1 : file_.Seek(base::File::FROM_CURRENT, 0);
  }

  int64_t GetLength() override { return file_.GetLength(); }

 private:
  base::File file_;
};

class TestZipWriterDelegate : public zip::FileWriterDelegate,
                              public SafeBrowsingZipWriterDelegate {
 public:
  TestZipWriterDelegate(base::File file, bool simulate_disk_error)
      : zip::FileWriterDelegate(std::move(file)),
        simulate_disk_error_(simulate_disk_error) {}
  ~TestZipWriterDelegate() override = default;

  bool PrepareOutput() override {
    if (simulate_disk_error_) {
      has_disk_error_ = true;
      return false;
    }
    bool ok = zip::FileWriterDelegate::PrepareOutput();
    has_disk_error_ |= !ok;
    return ok;
  }

  bool WriteBytes(base::span<const uint8_t> data) override {
    if (simulate_disk_error_) {
      has_disk_error_ = true;
      return false;
    }
    bool ok = zip::FileWriterDelegate::WriteBytes(data);
    has_disk_error_ |= !ok;
    return ok;
  }

  bool has_disk_error() const override { return has_disk_error_; }
  int64_t file_length() const override {
    return zip::FileWriterDelegate::file_length_;
  }

 private:
  bool simulate_disk_error_ = false;
  bool has_disk_error_ = false;
};

// `ArchiveAnalysisDelegate` that can inject a simulated disk error on a
// specific nested archive invocation (0 = top-level, 1 = first nested archive,
// etc.).
class TestArchiveAnalysisDelegate : public ArchiveAnalysisDelegate {
 public:
  TestArchiveAnalysisDelegate(std::optional<int> disk_error_on_nested_index,
                              int* nested_counter,
                              bool simulate_disk_error = false)
      : disk_error_on_nested_index_(disk_error_on_nested_index),
        nested_counter_(nested_counter),
        simulate_disk_error_(simulate_disk_error) {}
  ~TestArchiveAnalysisDelegate() override = default;

  std::unique_ptr<zip::ReaderDelegate> CreateZipReaderDelegate(
      base::File file) override {
    return std::make_unique<TestFileZipReaderDelegate>(std::move(file));
  }

  std::unique_ptr<SafeBrowsingZipWriterDelegate> CreateZipWriterDelegate(
      base::File file) override {
    return std::make_unique<TestZipWriterDelegate>(std::move(file),
                                                   simulate_disk_error_);
  }

#if USE_UNRAR
  std::unique_ptr<third_party_unrar::RarReaderDelegate> CreateRarReaderDelegate(
      base::File file) override {
    return nullptr;
  }

  std::unique_ptr<third_party_unrar::RarWriterDelegate> CreateRarWriterDelegate(
      base::File file) override {
    return nullptr;
  }
#endif

  std::unique_ptr<ArchiveAnalysisDelegate> CreateNestedDelegate(
      base::File extracted_file) override {
    int nested_index = ++(*nested_counter_);
    bool fail_this_nested = disk_error_on_nested_index_.has_value() &&
                            *disk_error_on_nested_index_ == nested_index;
    return std::make_unique<TestArchiveAnalysisDelegate>(
        disk_error_on_nested_index_, nested_counter_, fail_this_nested);
  }

 private:
  std::optional<int> disk_error_on_nested_index_;
  raw_ptr<int> nested_counter_;
  bool simulate_disk_error_ = false;
};

base::File CreateTempFileInDir(const base::FilePath& dir,
                               int index,
                               bool read_only) {
  base::FilePath path =
      dir.AppendASCII("temp_" + base::NumberToString(index) + ".tmp");
  base::File writable(path, base::File::FLAG_CREATE_ALWAYS |
                                base::File::FLAG_READ | base::File::FLAG_WRITE);
  if (!read_only) {
    return writable;
  }
  writable.Close();
  return base::File(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
}

TEST(ArchiveAnalyzerTest,
     RecordResultPreservesIterationFailureAcrossValidAndInitErrors) {
  ArchiveAnalyzerResults results;
  FakeArchiveAnalyzer analyzer;
  analyzer.SetResultsForTesting(&results);

  analyzer.RecordResultForTesting(
      ArchiveAnalysisResult::kFailedDuringIteration);
  EXPECT_FALSE(analyzer.OwnSuccessForTesting());
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result,
            ArchiveAnalysisResult::kFailedDuringIteration);

  // Subsequent kValid updates the analyzer's own success without overwriting
  // the shared sticky failure.
  analyzer.RecordResultForTesting(ArchiveAnalysisResult::kValid);
  EXPECT_TRUE(analyzer.OwnSuccessForTesting());
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result,
            ArchiveAnalysisResult::kFailedDuringIteration);

  // Subsequent init-time failures also do not overwrite kFailedDuringIteration.
  for (ArchiveAnalysisResult init_error : {
           ArchiveAnalysisResult::kUnknown,
           ArchiveAnalysisResult::kFailedToOpen,
           ArchiveAnalysisResult::kFailedToOpenTempFile,
           ArchiveAnalysisResult::kTooLarge,
       }) {
    analyzer.RecordResultForTesting(init_error);
    EXPECT_FALSE(analyzer.OwnSuccessForTesting());
    EXPECT_FALSE(results.success);
    EXPECT_EQ(results.analysis_result,
              ArchiveAnalysisResult::kFailedDuringIteration);
  }
}

TEST(ArchiveAnalyzerTest,
     RecordResultPreservesDiskErrorAcrossValidInitAndIterationErrors) {
  ArchiveAnalyzerResults results;
  FakeArchiveAnalyzer analyzer;
  analyzer.SetResultsForTesting(&results);

  analyzer.RecordResultForTesting(ArchiveAnalysisResult::kDiskError);
  EXPECT_FALSE(analyzer.OwnSuccessForTesting());
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result, ArchiveAnalysisResult::kDiskError);

  for (ArchiveAnalysisResult subsequent : {
           ArchiveAnalysisResult::kValid,
           ArchiveAnalysisResult::kUnknown,
           ArchiveAnalysisResult::kFailedToOpen,
           ArchiveAnalysisResult::kFailedDuringIteration,
       }) {
    analyzer.RecordResultForTesting(subsequent);
    EXPECT_EQ(analyzer.OwnSuccessForTesting(),
              subsequent == ArchiveAnalysisResult::kValid);
    EXPECT_FALSE(results.success);
    EXPECT_EQ(results.analysis_result, ArchiveAnalysisResult::kDiskError);
  }
}

TEST(ArchiveAnalyzerTest, RecordResultUpgradesIterationFailureToDiskError) {
  ArchiveAnalyzerResults results;
  FakeArchiveAnalyzer analyzer;
  analyzer.SetResultsForTesting(&results);

  analyzer.RecordResultForTesting(
      ArchiveAnalysisResult::kFailedDuringIteration);
  ASSERT_EQ(results.analysis_result,
            ArchiveAnalysisResult::kFailedDuringIteration);

  analyzer.RecordResultForTesting(ArchiveAnalysisResult::kDiskError);
  EXPECT_FALSE(analyzer.OwnSuccessForTesting());
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result, ArchiveAnalysisResult::kDiskError);
}

TEST(ArchiveAnalyzerTest, RecordResultDoesNotMakeInitErrorsSticky) {
  ArchiveAnalyzerResults results;
  FakeArchiveAnalyzer analyzer;
  analyzer.SetResultsForTesting(&results);

  analyzer.RecordResultForTesting(ArchiveAnalysisResult::kFailedToOpen);
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result, ArchiveAnalysisResult::kFailedToOpen);

  analyzer.RecordResultForTesting(ArchiveAnalysisResult::kValid);
  EXPECT_TRUE(analyzer.OwnSuccessForTesting());
  EXPECT_TRUE(results.success);
  EXPECT_EQ(results.analysis_result, ArchiveAnalysisResult::kValid);
}

TEST(ArchiveAnalyzerTest, AnalyzeResetsPerAnalyzerResult) {
  ArchiveAnalyzerResults results;
  FakeArchiveAnalyzer analyzer;
  analyzer.set_init_result(ArchiveAnalysisResult::kValid);
  analyzer.Analyze(base::File(), base::FilePath(), std::nullopt,
                   base::DoNothing(), base::DoNothing(), &results);
  ASSERT_TRUE(analyzer.OwnSuccessForTesting());

  // Starting a new Analyze() resets `analysis_result_` before `Init()` runs.
  analyzer.set_init_result(ArchiveAnalysisResult::kFailedToOpen);
  ArchiveAnalyzerResults second_results;
  analyzer.Analyze(base::File(), base::FilePath(), std::nullopt,
                   base::DoNothing(), base::DoNothing(), &second_results);
  EXPECT_FALSE(analyzer.OwnSuccessForTesting());
  EXPECT_FALSE(second_results.success);
  EXPECT_EQ(second_results.analysis_result,
            ArchiveAnalysisResult::kFailedToOpen);
}

TEST(ArchiveAnalyzerTest, ZipAnalyzerNestedDiskErrorPreservedByOuterZip) {
  std::string inner_zip = BuildStoredZip({{"inner.txt", "payload"}});
  std::string outer_zip =
      BuildStoredZip({{"disk_error.zip", inner_zip}, {"benign.txt", "ok"}});

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath outer_path = temp_dir.GetPath().AppendASCII("outer.zip");
  ASSERT_TRUE(base::WriteFile(outer_path, outer_zip));

  int nested_count = 0;
  int temp_file_count = 0;
  bool finished = false;
  ArchiveAnalyzerResults results;

  ZipAnalyzer analyzer;
  analyzer.SetAnalysisDelegate(std::make_unique<TestArchiveAnalysisDelegate>(
      /*disk_error_on_nested_index=*/1, &nested_count));
  analyzer.Analyze(
      base::File(outer_path, base::File::FLAG_OPEN | base::File::FLAG_READ),
      base::FilePath(), std::nullopt,
      base::BindOnce([](bool* done) { *done = true; }, &finished),
      base::BindRepeating(
          [](base::FilePath dir, int* count,
             base::OnceCallback<void(base::File)> cb) {
            std::move(cb).Run(
                CreateTempFileInDir(dir, ++(*count), /*read_only=*/false));
          },
          temp_dir.GetPath(), &temp_file_count),
      &results);

  ASSERT_TRUE(finished);
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result, ArchiveAnalysisResult::kDiskError);
  EXPECT_TRUE(results.has_archive);
  EXPECT_THAT(results.archived_archive_filenames,
              testing::ElementsAre(
                  base::FilePath(FILE_PATH_LITERAL("disk_error.zip"))));
}

TEST(ArchiveAnalyzerTest,
     ZipAnalyzerNestedDiskErrorUpgradesPriorIterationFailure) {
  std::string corrupt_zip =
      BuildStoredZip({{"first.txt", "hello"}, {"second.txt", "world"}},
                     /*corrupt_cd_entry_index=*/1);
  std::string disk_error_zip = BuildStoredZip({{"inner.txt", "payload"}});
  std::string outer_zip = BuildStoredZip(
      {{"corrupt.zip", corrupt_zip}, {"disk_error.zip", disk_error_zip}});

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath outer_path = temp_dir.GetPath().AppendASCII("outer.zip");
  ASSERT_TRUE(base::WriteFile(outer_path, outer_zip));

  int nested_count = 0;
  int temp_file_count = 0;
  bool finished = false;
  ArchiveAnalyzerResults results;

  ZipAnalyzer analyzer;
  // Nested index 1 is `corrupt.zip`; nested index 2 is `disk_error.zip`.
  analyzer.SetAnalysisDelegate(std::make_unique<TestArchiveAnalysisDelegate>(
      /*disk_error_on_nested_index=*/2, &nested_count));
  analyzer.Analyze(
      base::File(outer_path, base::File::FLAG_OPEN | base::File::FLAG_READ),
      base::FilePath(), std::nullopt,
      base::BindOnce([](bool* done) { *done = true; }, &finished),
      base::BindRepeating(
          [](base::FilePath dir, int* count,
             base::OnceCallback<void(base::File)> cb) {
            std::move(cb).Run(
                CreateTempFileInDir(dir, ++(*count), /*read_only=*/false));
          },
          temp_dir.GetPath(), &temp_file_count),
      &results);

  ASSERT_TRUE(finished);
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result, ArchiveAnalysisResult::kDiskError);
  EXPECT_TRUE(results.has_archive);
  EXPECT_THAT(results.archived_archive_filenames,
              testing::ElementsAre(
                  base::FilePath(FILE_PATH_LITERAL("corrupt.zip")),
                  base::FilePath(FILE_PATH_LITERAL("disk_error.zip"))));
}

TEST(ArchiveAnalyzerTest, SevenZipAnalyzerEntryDoneMapsDiskFullToDiskError) {
  ArchiveAnalyzerResults results;
  results.success = true;
  results.analysis_result = ArchiveAnalysisResult::kValid;

  SevenZipAnalyzer analyzer;
  analyzer.SetResultsForTesting(&results);

  seven_zip::EntryInfo entry;
  entry.file_path = base::FilePath(FILE_PATH_LITERAL("payload.bin"));
  entry.file_size = 16;
  entry.is_encrypted = false;

  EXPECT_TRUE(analyzer.EntryDone(seven_zip::Result::kDiskFull, entry));
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result, ArchiveAnalysisResult::kDiskError);

  // Also verify kDiskFull upgrades an existing kFailedDuringIteration.
  ArchiveAnalyzerResults prior_iteration_failure;
  prior_iteration_failure.success = false;
  prior_iteration_failure.analysis_result =
      ArchiveAnalysisResult::kFailedDuringIteration;
  analyzer.SetResultsForTesting(&prior_iteration_failure);

  EXPECT_TRUE(analyzer.EntryDone(seven_zip::Result::kDiskFull, entry));
  EXPECT_FALSE(prior_iteration_failure.success);
  EXPECT_EQ(prior_iteration_failure.analysis_result,
            ArchiveAnalysisResult::kDiskError);
}

TEST(ArchiveAnalyzerTest,
     ZipAnalyzerNestedSevenZipOnEntryReadOnlyTempFilePreservesError) {
  base::FilePath src_test_data_root;
  ASSERT_TRUE(base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT,
                                     &src_test_data_root));
  std::string seven_zip_bytes;
  ASSERT_TRUE(base::ReadFileToString(
      src_test_data_root.AppendASCII(
          "third_party/lzma_sdk/google/test_data/file_folder_file.7z"),
      &seven_zip_bytes));

  std::string outer_zip =
      BuildStoredZip({{"nested.7z", seven_zip_bytes}, {"benign.txt", "ok"}});

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath outer_path = temp_dir.GetPath().AppendASCII("outer.zip");
  ASSERT_TRUE(base::WriteFile(outer_path, outer_zip));

  int nested_count = 0;
  int temp_file_count = 0;
  bool finished = false;
  ArchiveAnalyzerResults results;

  ZipAnalyzer analyzer;
  analyzer.SetAnalysisDelegate(std::make_unique<TestArchiveAnalysisDelegate>(
      std::nullopt, &nested_count));
  analyzer.Analyze(
      base::File(outer_path, base::File::FLAG_OPEN | base::File::FLAG_READ),
      base::FilePath(), std::nullopt,
      base::BindOnce([](bool* done) { *done = true; }, &finished),
      base::BindRepeating(
          [](base::FilePath dir, int* count,
             base::OnceCallback<void(base::File)> cb) {
            int idx = ++(*count);
            // Temp file 1 belongs to outer `ZipAnalyzer`; temp file 2 is
            // `SevenZipAnalyzer::temp_file_`. Making it read-only causes
            // `MemoryMappedFile::Initialize(..., READ_WRITE_EXTEND)` in
            // `SevenZipAnalyzer::OnEntry()` to fail cleanly on all 32-bit and
            // 64-bit platforms without allocating a large file.
            std::move(cb).Run(
                CreateTempFileInDir(dir, idx, /*read_only=*/idx == 2));
          },
          temp_dir.GetPath(), &temp_file_count),
      &results);

  ASSERT_TRUE(finished);
  EXPECT_FALSE(results.success);
  EXPECT_EQ(results.analysis_result,
            ArchiveAnalysisResult::kFailedDuringIteration);
  EXPECT_TRUE(results.has_archive);
  EXPECT_THAT(
      results.archived_archive_filenames,
      testing::ElementsAre(base::FilePath(FILE_PATH_LITERAL("nested.7z"))));
}

}  // namespace
}  // namespace safe_browsing
