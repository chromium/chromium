// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/support_tool/support_tool_handler.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/support_tool/data_collector.h"
#include "components/feedback/redaction_tool/pii_types.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/zlib/google/zip_reader.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/system/fake_statistics_provider.h"
#include "chromeos/ash/components/system/statistics_provider.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#include "chrome/browser/support_tool/updater_data_collector.h"
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

using testing::IsSupersetOf;
using testing::Pair;
using testing::UnorderedElementsAre;

const char kTestDataToWriteOnFile[] = "fake data to write to file for testing";

// TestDataCollector implements DataCollector functions for testing.
class TestDataCollector : public DataCollector {
 public:
  explicit TestDataCollector(std::string name, bool error)
      : DataCollector(), name_(name), error_(error) {}
  ~TestDataCollector() override = default;

  // Overrides from DataCollector.
  std::string GetName() const override { return name_; }

  std::string GetDescription() const override {
    return "The data collector that will be used for testing";
  }

  const PIIMap& GetDetectedPII() override { return pii_map_; }

  void CollectDataAndDetectPII(
      DataCollectorDoneCallback on_data_collected_callback,
      scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
      scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container)
      override {
    // Add fake PII for testing and return error to the callback if required.
    PrepareDataCollectionOutput(std::move(on_data_collected_callback));
  }

  void ExportCollectedDataWithPII(
      redaction::PIITypeSet pii_types_to_keep,
      base::FilePath target_directory,
      scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
      scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container,
      DataCollectorDoneCallback on_exported_callback) override {
    on_exported_callback =
        base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                           std::move(on_exported_callback));
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(&TestDataCollector::WriteFileForTesting,
                       base::Unretained(this), target_directory,
                       std::move(on_exported_callback)));
  }

 private:
  // Adds an entry to the PIIMap with the name of the data collector. The
  // PIIType is not significant at this point so we use a random one. Then runs
  // `callback`. Adds errors when running `callback` if this.error_ is true.
  void PrepareDataCollectionOutput(DataCollectorDoneCallback callback) {
    if (error_) {
      std::move(callback).Run(SupportToolError(
          SupportToolErrorCode::kDataCollectorError, /*error_message=*/""));
    } else {
      pii_map_[redaction::PIIType::kUIHierarchyWindowTitles].insert(name_);
      std::move(callback).Run(std::nullopt);
    }
  }

  // Writes fake test data to the given `target_directory` under a file named as
  // `TestDataCollector.name_`.
  void WriteFileForTesting(base::FilePath target_directory,
                           DataCollectorDoneCallback callback) {
    if (error_) {
      std::move(callback).Run(SupportToolError(
          SupportToolErrorCode::kDataCollectorError, /*error_message=*/""));
    } else {
      base::FilePath target_file = target_directory.AppendASCII(name_);
      base::WriteFile(target_file, kTestDataToWriteOnFile);
      std::move(callback).Run(std::nullopt);
    }
  }

  // Name of the TestDataCollector. It will be used to create fake PII inside
  // the PIIMap.
  std::string name_;
  // If error is true, the TestDataCollector will return error messages to the
  // callbacks in the CollectDataAndDetectPII and ExportCollectedDataWithPII
  // functions.
  bool error_;
  PIIMap pii_map_;
  base::WeakPtrFactory<TestDataCollector> weak_ptr_factory_{this};
};

class SupportToolHandlerTest : public ::testing::Test {
 public:
  SupportToolHandlerTest() = default;

  SupportToolHandlerTest(const SupportToolHandlerTest&) = delete;
  SupportToolHandlerTest& operator=(const SupportToolHandlerTest&) = delete;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
#if BUILDFLAG(IS_CHROMEOS)
    // Set serial number for testing.
    fake_statistics_provider_.SetMachineStatistic("serial_number", "000000");
    ash::system::StatisticsProvider::SetTestProvider(
        &fake_statistics_provider_);
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  void TearDown() override {
    if (!temp_dir_.IsValid())
      return;
    EXPECT_TRUE(temp_dir_.Delete());
  }

  // Returns the contents of `zip_file` as a map [filename -> file contents].
  std::map<std::string, std::string> ReadZipFileContents(
      base::FilePath zip_file) {
    const int64_t kMaxEntrySize = 10 * 1024;
    std::map<std::string, std::string> result;
    zip::ZipReader reader;
    if (!reader.Open(zip_file)) {
      ADD_FAILURE() << "Could not open " << zip_file;
      return {};
    }
    while (const zip::ZipReader::Entry* const entry = reader.Next()) {
      std::string entry_file_name = entry->path.BaseName().MaybeAsASCII();
      if (entry->original_size > kMaxEntrySize) {
        ADD_FAILURE() << "Zip entry " << entry_file_name
                      << " was too large: " << entry->original_size;
        return {};
      }

      std::string entry_contents;
      if (!reader.ExtractCurrentEntryToString(kMaxEntrySize, &entry_contents)) {
        ADD_FAILURE() << "Can't read zip entry " << entry_file_name
                      << " contents into string";
        return {};
      }
      result[entry_file_name] = entry_contents;
    }
    return result;
  }

 protected:
  base::FilePath GetPathForOutput() { return temp_dir_.GetPath(); }

 private:
  // The temporary directory that we'll store the output files.
  base::ScopedTempDir temp_dir_;
#if BUILDFLAG(IS_CHROMEOS)
  ash::system::FakeStatisticsProvider fake_statistics_provider_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  base::test::TaskEnvironment task_environment;
};

TEST_F(SupportToolHandlerTest, CollectSupportData) {
  // Set-up SupportToolHandler and add DataCollectors.
  std::unique_ptr<SupportToolHandler> handler =
      std::make_unique<SupportToolHandler>();
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_1", false));
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_2", false));

  // Collect support data.
  base::test::TestFuture<PIIMap, std::set<SupportToolError>> test_future;
  handler->CollectSupportData(
      test_future.GetCallback<const PIIMap&, std::set<SupportToolError>>());
  const PIIMap& detected_pii = test_future.Get<0>();
  std::set<SupportToolError> errors = test_future.Get<1>();

  // Check if the detected PII map returned from the SupportToolHandler is
  // empty.
  EXPECT_FALSE(detected_pii.empty());
  // Check if the error message returned is empty.
  EXPECT_TRUE(errors.empty());
}

TEST_F(SupportToolHandlerTest, ExportSupportDataTest) {
  // Set-up SupportToolHandler and add DataCollectors.
  std::unique_ptr<SupportToolHandler> handler =
      std::make_unique<SupportToolHandler>();
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_1", false));
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_2", false));

  // Export collected data into a file in temporary directory.
  base::FilePath target_path = GetPathForOutput().Append(
      FILE_PATH_LITERAL("support-tool-export-success"));
  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  redaction::PIITypeSet pii_types{redaction::PIIType::kUIHierarchyWindowTitles};
  handler->ExportCollectedData(pii_types, target_path,
                               test_future.GetCallback());
  // handler should return the exported path on success.
  base::FilePath exported_path = test_future.Get<0>();
  EXPECT_FALSE(exported_path.empty());
  std::set<SupportToolError> errors = test_future.Get<1>();
  EXPECT_TRUE(errors.empty());

  // SupportToolHandler will achieve the data into a .zip archieve.
  target_path = target_path.AddExtension(FILE_PATH_LITERAL(".zip"));
  EXPECT_TRUE(base::PathExists(target_path));
  // Read the output file contents.
  std::map<std::string, std::string> zip_contents =
      ReadZipFileContents(target_path);
  // Each TestDataCollector should write the output contents on a file in the
  // .zip file which has a same name as the data collector.
  EXPECT_THAT(
      zip_contents,
      IsSupersetOf({Pair("test_data_collector_1", kTestDataToWriteOnFile),
                    Pair("test_data_collector_2", kTestDataToWriteOnFile)}));
  // Check metadata file.
  auto metadata_file_contents = zip_contents.find("metadata.txt");
  EXPECT_TRUE(metadata_file_contents != zip_contents.end());
  // Metadata file should not be empty.
  EXPECT_FALSE(metadata_file_contents->second.empty());
}

TEST_F(SupportToolHandlerTest, ErrorMessageOnCollectData) {
  // Set-up SupportToolHandler and add DataCollectors.
  std::unique_ptr<SupportToolHandler> handler =
      std::make_unique<SupportToolHandler>();
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_1", false));
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_2", false));
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_3", true));

  base::test::TestFuture<PIIMap, std::set<SupportToolError>> test_future;
  handler->CollectSupportData(
      test_future.GetCallback<const PIIMap&, std::set<SupportToolError>>());
  const PIIMap& detected_pii = test_future.Get<0>();
  std::set<SupportToolError> errors = test_future.Get<1>();

  // Check if the detected PII map returned from the SupportToolHandler is
  // empty.
  EXPECT_FALSE(detected_pii.empty());
  // Check if the error message returned contains the expected result.
  EXPECT_FALSE(errors.empty());
  // SupportToolErrorCode::kDataCollectorError should be present in the errors
  // returned.
  size_t expected_size = 1;
  EXPECT_EQ(errors.size(), expected_size);
  EXPECT_NE(
      errors.find(SupportToolError(SupportToolErrorCode::kDataCollectorError,
                                   /*error_message=*/"")),
      errors.end());
}

TEST_F(SupportToolHandlerTest, ErrorMessageOnExportSupportData) {
  // Set-up SupportToolHandler and add DataCollectors.
  std::unique_ptr<SupportToolHandler> handler =
      std::make_unique<SupportToolHandler>();
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_1", false));
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_2", false));
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_3", true));

  // Create the path inside a temporary directory to store the output files.
  base::FilePath target_path =
      GetPathForOutput().Append(FILE_PATH_LITERAL("support-tool-export-error"));

  // Export collected data into the target temporary directory.
  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  redaction::PIITypeSet pii_types{redaction::PIIType::kUIHierarchyWindowTitles};
  handler->ExportCollectedData(pii_types, target_path,
                               test_future.GetCallback());
  // Check the error message.
  std::set<SupportToolError> errors = test_future.Get<1>();
  EXPECT_FALSE(errors.empty());
  // SupportToolErrorCode::kDataCollectorError should be present in the errors
  // returned.
  size_t expected_size = 1;
  EXPECT_EQ(errors.size(), expected_size);
  EXPECT_NE(
      errors.find(SupportToolError(SupportToolErrorCode::kDataCollectorError,
                                   /*error_message=*/"")),
      errors.end());

  // SupportToolHandler will archive the data into a .zip archive.
  target_path = target_path.AddExtension(FILE_PATH_LITERAL(".zip"));
  EXPECT_TRUE(base::PathExists(target_path));
  // Read the output file contents.
  std::map<std::string, std::string> zip_contents =
      ReadZipFileContents(target_path);
  // Each TestDataCollector should write the output contents on a file in the
  // .zip file which has a same name as the data collector. The data collectors
  // with error won't create and write to any file.
  EXPECT_THAT(
      zip_contents,
      IsSupersetOf({Pair("test_data_collector_1", kTestDataToWriteOnFile),
                    Pair("test_data_collector_2", kTestDataToWriteOnFile)}));
  // Check metadata file.
  auto metadata_file_contents = zip_contents.find("metadata.txt");
  EXPECT_TRUE(metadata_file_contents != zip_contents.end());
  // Metadata file should not be empty.
  EXPECT_FALSE(metadata_file_contents->second.empty());
}

TEST_F(SupportToolHandlerTest, ExportContinuesWhenMetadataWriteFails) {
  // Pre-create metadata.txt inside the staging directory via a colliding
  // collector so SupportPacketMetadata::WriteMetadataFile fails exclusively;
  // export should still archive the collected files without overwriting it.
  std::unique_ptr<SupportToolHandler> handler =
      std::make_unique<SupportToolHandler>();
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("metadata.txt", false));
  handler->AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_1", false));

  base::FilePath output_dir =
      GetPathForOutput().AppendASCII("metadata_collision_dir");
  ASSERT_TRUE(base::CreateDirectory(output_dir));
  base::FilePath target_path =
      output_dir.Append(FILE_PATH_LITERAL("support-tool-metadata-collision"));
  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  handler->ExportCollectedData(/*pii_types_to_keep=*/{}, target_path,
                               test_future.GetCallback());

  base::FilePath exported_path = test_future.Get<0>();
  EXPECT_EQ(exported_path, target_path.AddExtension(FILE_PATH_LITERAL(".zip")));
  EXPECT_TRUE(test_future.Get<1>().empty());

  std::map<std::string, std::string> zip_contents =
      ReadZipFileContents(exported_path);
  EXPECT_THAT(
      zip_contents,
      IsSupersetOf({Pair("metadata.txt", kTestDataToWriteOnFile),
                    Pair("test_data_collector_1", kTestDataToWriteOnFile)}));
}

namespace {

// A DataCollector that executes a custom action on the ThreadPool during
// export (e.g. writing nested files or planting symlinks).
class CustomExportDataCollector : public DataCollector {
 public:
  using ExportAction = base::OnceCallback<std::optional<SupportToolError>(
      const base::FilePath&)>;

  explicit CustomExportDataCollector(ExportAction action)
      : action_(std::move(action)) {}
  ~CustomExportDataCollector() override = default;

  std::string GetName() const override { return "custom_export_collector"; }
  std::string GetDescription() const override {
    return "Custom test collector";
  }
  const PIIMap& GetDetectedPII() override { return pii_map_; }

  void CollectDataAndDetectPII(
      DataCollectorDoneCallback on_data_collected_callback,
      scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
      scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container)
      override {
    std::move(on_data_collected_callback).Run(std::nullopt);
  }

  void ExportCollectedDataWithPII(
      redaction::PIITypeSet pii_types_to_keep,
      base::FilePath target_directory,
      scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool,
      scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container,
      DataCollectorDoneCallback on_exported_callback) override {
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(std::move(action_), target_directory),
        std::move(on_exported_callback));
  }

 private:
  ExportAction action_;
  PIIMap pii_map_;
};

}  // namespace

TEST_F(SupportToolHandlerTest, ExportCleansUpStagingDirBeforeCallback) {
  SupportToolHandler handler;
  handler.AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_1", false));

  base::FilePath output_dir = GetPathForOutput().AppendASCII("export_dir");
  ASSERT_TRUE(base::CreateDirectory(output_dir));
  base::FilePath target_path = output_dir.AppendASCII("packet");

  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  handler.ExportCollectedData(/*pii_types_to_keep=*/{}, target_path,
                              test_future.GetCallback());
  base::FilePath exported_path = test_future.Get<0>();
  ASSERT_FALSE(exported_path.empty());
  EXPECT_TRUE(test_future.Get<1>().empty());

  // Immediately when the callback runs (before RunUntilIdle), only the zip
  // archive should exist in `output_dir`; the staging directory must already be
  // removed.
  std::vector<base::FilePath> entries;
  base::FileEnumerator enumerator(
      output_dir, /*recursive=*/false,
      base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES);
  for (base::FilePath entry = enumerator.Next(); !entry.empty();
       entry = enumerator.Next()) {
    entries.push_back(entry.BaseName());
  }
  EXPECT_THAT(entries, UnorderedElementsAre(exported_path.BaseName()));
}

TEST_F(SupportToolHandlerTest, ExportFailsWhenTargetParentDirDoesNotExist) {
  SupportToolHandler handler;
  handler.AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_1", false));

  base::FilePath missing_dir = GetPathForOutput().AppendASCII("does_not_exist");
  base::FilePath target_path = missing_dir.AppendASCII("packet");

  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  handler.ExportCollectedData(/*pii_types_to_keep=*/{}, target_path,
                              test_future.GetCallback());
  EXPECT_TRUE(test_future.Get<0>().empty());
  EXPECT_FALSE(test_future.Get<1>().empty());
  EXPECT_FALSE(base::PathExists(missing_dir));
}

TEST_F(SupportToolHandlerTest, ExportNestedDirectories) {
  SupportToolHandler handler;
  handler.AddDataCollector(std::make_unique<CustomExportDataCollector>(
      base::BindOnce([](const base::FilePath& staging_dir)
                         -> std::optional<SupportToolError> {
        base::FilePath user_dir =
            staging_dir.AppendASCII("updater").AppendASCII("user");
        base::FilePath system_dir =
            staging_dir.AppendASCII("updater").AppendASCII("system");
        EXPECT_TRUE(base::CreateDirectory(user_dir));
        EXPECT_TRUE(base::CreateDirectory(system_dir));
        EXPECT_TRUE(
            base::WriteFile(user_dir.AppendASCII("prefs.json"), "{\"u\":1}"));
        EXPECT_TRUE(
            base::WriteFile(system_dir.AppendASCII("updater.log"), "sys-log"));
        return std::nullopt;
      })));

  base::FilePath target_path = GetPathForOutput().AppendASCII("nested_packet");
  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  handler.ExportCollectedData(/*pii_types_to_keep=*/{}, target_path,
                              test_future.GetCallback());
  base::FilePath exported_path = test_future.Get<0>();
  ASSERT_FALSE(exported_path.empty());
  EXPECT_TRUE(test_future.Get<1>().empty());

  zip::ZipReader reader;
  ASSERT_TRUE(reader.Open(exported_path));
  std::map<std::string, std::string> files_by_rel_path;
  while (const zip::ZipReader::Entry* const entry = reader.Next()) {
    if (entry->is_directory) {
      continue;
    }
    std::string contents;
    ASSERT_TRUE(reader.ExtractCurrentEntryToString(10 * 1024, &contents));
    files_by_rel_path[entry->path.NormalizePathSeparatorsTo('/')
                          .AsUTF8Unsafe()] = std::move(contents);
  }
  EXPECT_EQ(files_by_rel_path["updater/user/prefs.json"], "{\"u\":1}");
  EXPECT_EQ(files_by_rel_path["updater/system/updater.log"], "sys-log");
  EXPECT_TRUE(files_by_rel_path.contains("metadata.txt"));
}

TEST_F(SupportToolHandlerTest, ExportOverwritesExistingRegularZip) {
  base::FilePath target_path =
      GetPathForOutput().AppendASCII("overwrite_regular_packet");
  base::FilePath zip_path = target_path.AddExtension(FILE_PATH_LITERAL(".zip"));
  ASSERT_TRUE(base::WriteFile(zip_path, "stale-content"));

  SupportToolHandler handler;
  handler.AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_1", false));

  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  handler.ExportCollectedData(/*pii_types_to_keep=*/{}, target_path,
                              test_future.GetCallback());
  EXPECT_EQ(test_future.Get<0>(), zip_path);
  EXPECT_TRUE(test_future.Get<1>().empty());

  std::map<std::string, std::string> zip_contents =
      ReadZipFileContents(zip_path);
  EXPECT_THAT(
      zip_contents,
      IsSupersetOf({Pair("test_data_collector_1", kTestDataToWriteOnFile)}));
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
TEST_F(SupportToolHandlerTest, ExportWithUpdaterDataCollector) {
  base::FilePath user_dir = GetPathForOutput().AppendASCII("updater_user");
  base::FilePath system_dir = GetPathForOutput().AppendASCII("updater_system");
  ASSERT_TRUE(base::CreateDirectory(user_dir));
  ASSERT_TRUE(base::CreateDirectory(system_dir));
  ASSERT_TRUE(
      base::WriteFile(user_dir.AppendASCII("updater.log"),
                      "log with IP 192.168.0.1 and URL http://example.com"));
  ASSERT_TRUE(base::WriteFile(user_dir.AppendASCII("prefs.json"),
                              "{\"email\":\"test@example.com\"}"));
  ASSERT_TRUE(
      base::WriteFile(system_dir.AppendASCII("updater.log"), "system log"));

  base::FilePath output_dir = GetPathForOutput().AppendASCII("export_out");
  ASSERT_TRUE(base::CreateDirectory(output_dir));

  SupportToolHandler handler;
  handler.AddDataCollector(
      std::make_unique<UpdaterDataCollector>(user_dir, system_dir));

  base::test::TestFuture<PIIMap, std::set<SupportToolError>> collect_future;
  handler.CollectSupportData(
      collect_future.GetCallback<const PIIMap&, std::set<SupportToolError>>());
  EXPECT_FALSE(collect_future.Get<0>().empty());
  EXPECT_TRUE(collect_future.Get<1>().empty());

  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      export_future;
  handler.ExportCollectedData(/*pii_types_to_keep=*/{},
                              output_dir.AppendASCII("support_packet"),
                              export_future.GetCallback());
  base::FilePath exported_path = export_future.Get<0>();
  ASSERT_FALSE(exported_path.empty());
  EXPECT_TRUE(export_future.Get<1>().empty());

  zip::ZipReader reader;
  ASSERT_TRUE(reader.Open(exported_path));
  std::map<std::string, std::string> files_by_rel_path;
  while (const zip::ZipReader::Entry* const entry = reader.Next()) {
    if (entry->is_directory) {
      continue;
    }
    std::string contents;
    ASSERT_TRUE(reader.ExtractCurrentEntryToString(10 * 1024, &contents));
    files_by_rel_path[entry->path.NormalizePathSeparatorsTo('/')
                          .AsUTF8Unsafe()] = std::move(contents);
  }
  EXPECT_EQ(files_by_rel_path["updater/user/updater.log"],
            "log with IP (192.168.0.0/16: 1) and URL (URL: 1)");
  EXPECT_EQ(files_by_rel_path["updater/user/prefs.json"],
            "{\"email\":\"test@example.com\"}");
  EXPECT_EQ(files_by_rel_path["updater/system/updater.log"], "system log");
  EXPECT_TRUE(files_by_rel_path.contains("metadata.txt"));
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

TEST_F(SupportToolHandlerTest, ExportStagesNextToTargetPath) {
  base::FilePath output_dir = GetPathForOutput().AppendASCII("user_downloads");
  ASSERT_TRUE(base::CreateDirectory(output_dir));

  base::FilePath observed_staging_dir;
  SupportToolHandler handler;
  handler.AddDataCollector(
      std::make_unique<CustomExportDataCollector>(base::BindOnce(
          [](base::FilePath* observed, const base::FilePath& staging_dir)
              -> std::optional<SupportToolError> {
            *observed = staging_dir;
            EXPECT_TRUE(
                base::WriteFile(staging_dir.AppendASCII("log.txt"), "ok"));
            return std::nullopt;
          },
          base::Unretained(&observed_staging_dir))));

  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  handler.ExportCollectedData(/*pii_types_to_keep=*/{},
                              output_dir.AppendASCII("packet"),
                              test_future.GetCallback());
  ASSERT_FALSE(test_future.Get<0>().empty());
  EXPECT_TRUE(test_future.Get<1>().empty());
  EXPECT_EQ(observed_staging_dir.DirName(), output_dir);
}

#if BUILDFLAG(IS_POSIX)

TEST_F(SupportToolHandlerTest, ExportRefusesFileSymlinkInStagingDir) {
  base::FilePath secret_file = GetPathForOutput().AppendASCII("fake_id_rsa");
  ASSERT_TRUE(base::WriteFile(secret_file, "SECRET-PRIVATE-KEY"));

  SupportToolHandler handler;
  handler.AddDataCollector(
      std::make_unique<CustomExportDataCollector>(base::BindOnce(
          [](base::FilePath secret, const base::FilePath& staging_dir)
              -> std::optional<SupportToolError> {
            EXPECT_TRUE(base::CreateSymbolicLink(
                secret, staging_dir.AppendASCII("prefs.json")));
            return std::nullopt;
          },
          secret_file)));

  base::FilePath target_path = GetPathForOutput().AppendASCII("symlink_export");
  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  handler.ExportCollectedData(/*pii_types_to_keep=*/{}, target_path,
                              test_future.GetCallback());
  EXPECT_TRUE(test_future.Get<0>().empty());
  ASSERT_FALSE(test_future.Get<1>().empty());
  EXPECT_EQ(test_future.Get<1>().begin()->error_code,
            SupportToolErrorCode::kDataExportError);
  EXPECT_FALSE(
      base::PathExists(target_path.AddExtension(FILE_PATH_LITERAL(".zip"))));
}

TEST_F(SupportToolHandlerTest, ExportRefusesDirectorySymlinkInStagingDir) {
  base::FilePath secret_dir = GetPathForOutput().AppendASCII("secret_dir");
  ASSERT_TRUE(base::CreateDirectory(secret_dir));
  ASSERT_TRUE(
      base::WriteFile(secret_dir.AppendASCII("key.txt"), "SECRET-PRIVATE-KEY"));

  SupportToolHandler handler;
  handler.AddDataCollector(
      std::make_unique<CustomExportDataCollector>(base::BindOnce(
          [](base::FilePath secret, const base::FilePath& staging_dir)
              -> std::optional<SupportToolError> {
            EXPECT_TRUE(base::CreateSymbolicLink(
                secret, staging_dir.AppendASCII("updater")));
            return std::nullopt;
          },
          secret_dir)));

  base::FilePath target_path =
      GetPathForOutput().AppendASCII("dir_symlink_export");
  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  handler.ExportCollectedData(/*pii_types_to_keep=*/{}, target_path,
                              test_future.GetCallback());
  EXPECT_TRUE(test_future.Get<0>().empty());
  ASSERT_FALSE(test_future.Get<1>().empty());
  EXPECT_EQ(test_future.Get<1>().begin()->error_code,
            SupportToolErrorCode::kDataExportError);
  EXPECT_FALSE(
      base::PathExists(target_path.AddExtension(FILE_PATH_LITERAL(".zip"))));
  EXPECT_TRUE(base::PathExists(secret_dir.AppendASCII("key.txt")));
}

TEST_F(SupportToolHandlerTest, ExportRefusesSymlinkDestinationZip) {
  base::FilePath victim = GetPathForOutput().AppendASCII("victim.txt");
  ASSERT_TRUE(base::WriteFile(victim, "ORIGINAL-VICTIM-CONTENT"));

  base::FilePath target_path = GetPathForOutput().AppendASCII("packet");
  base::FilePath zip_link = target_path.AddExtension(FILE_PATH_LITERAL(".zip"));
  ASSERT_TRUE(base::CreateSymbolicLink(victim, zip_link));

  SupportToolHandler handler;
  handler.AddDataCollector(
      std::make_unique<TestDataCollector>("test_data_collector_1", false));

  base::test::TestFuture<base::FilePath, std::set<SupportToolError>>
      test_future;
  handler.ExportCollectedData(/*pii_types_to_keep=*/{}, target_path,
                              test_future.GetCallback());
  EXPECT_TRUE(test_future.Get<0>().empty());
  ASSERT_FALSE(test_future.Get<1>().empty());
  EXPECT_EQ(test_future.Get<1>().begin()->error_code,
            SupportToolErrorCode::kDataExportError);

  std::string victim_contents;
  ASSERT_TRUE(base::ReadFileToString(victim, &victim_contents));
  EXPECT_EQ(victim_contents, "ORIGINAL-VICTIM-CONTENT");
}
#endif  // BUILDFLAG(IS_POSIX)
