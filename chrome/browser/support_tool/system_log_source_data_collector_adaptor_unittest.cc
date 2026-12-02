// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/support_tool/system_log_source_data_collector_adaptor.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/support_tool/data_collector.h"
#include "components/feedback/redaction_tool/pii_types.h"
#include "components/feedback/redaction_tool/redaction_tool.h"
#include "components/feedback/system_logs/system_logs_source.h"
#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::ContainerEq;

struct TestData {
  // Name of the data in the log source and the file that the logs will be
  // exported into.
  std::string data_source_name;
  // The logs that will be collected.
  std::string test_logs;
  // The version of the logs that has PII sensitive data redacted.
  std::string test_logs_pii_redacted;
};

const TestData kTestData[] = {
    {/*data_source_name=*/"test-log-source-ip",
     /*test_logs=*/
     "Collected data for testing:\n"
     "Will contain some PII sensitive info to test functionality.\n"
     "Some IP addresss as PII here: 0.255.255.255, ::ffff:cb0c:10ea\n",
     /*test_logs_pii_redacted=*/
     "Collected data for testing:\n"
     "Will contain some PII sensitive info to test functionality.\n"
     "Some IP addresss as PII here: (0.0.0.0/8: 1), (IPv6: 1)\n"},
    {/*data_source_name=*/"test-log-source-url",
     /*test_logs=*/
     "More data for testing for this log source:\n"
     "For example some URL address that could be visited by user\n"
     "is chrome-extension://nkoccljplnhpfnfiajclkommnmllphnl/foobar.js?bar=x "
     "and this will be considered as PII.\n",
     /*test_logs_pii_redacted=*/
     "More data for testing for this log source:\n"
     "For example some URL address that could be visited by user\n"
     "is (URL: 1) and this will be considered as PII.\n"},
};

// The PII sensitive data that the test data contains.
const PIIMap kPIIInTestData = {
    {redaction::PIIType::kIPAddress, {"0.255.255.255", "::ffff:cb0c:10ea"}},
    {redaction::PIIType::kURL,
     {"chrome-extension://nkoccljplnhpfnfiajclkommnmllphnl/foobar.js?bar=x"}}};

namespace {

class TestLogSource : public system_logs::SystemLogsSource {
 public:
  TestLogSource() : SystemLogsSource("Test Log Source") {}

  TestLogSource(const TestLogSource&) = delete;
  TestLogSource& operator=(const TestLogSource&) = delete;

  ~TestLogSource() override = default;

  // SystemLogsSource override.
  void Fetch(system_logs::SysLogsSourceCallback callback) override {
    std::unique_ptr<system_logs::SystemLogsResponse> response =
        std::make_unique<system_logs::SystemLogsResponse>();
    // Add some test data to the response. We add two entries to make sure all
    // entries are collected by the corresponding DataCollector instance.
    for (const auto& data : kTestData) {
      response->emplace(data.data_source_name, data.test_logs);
    }
    std::move(callback).Run(std::move(response));
  }
};

class CustomKeysLogSource : public system_logs::SystemLogsSource {
 public:
  explicit CustomKeysLogSource(std::map<std::string, std::string> entries)
      : SystemLogsSource("Custom Keys Log Source"),
        entries_(std::move(entries)) {}
  CustomKeysLogSource(const CustomKeysLogSource&) = delete;
  CustomKeysLogSource& operator=(const CustomKeysLogSource&) = delete;
  ~CustomKeysLogSource() override = default;

  void Fetch(system_logs::SysLogsSourceCallback callback) override {
    auto response = std::make_unique<system_logs::SystemLogsResponse>(entries_);
    std::move(callback).Run(std::move(response));
  }

 private:
  std::map<std::string, std::string> entries_;
};

}  // namespace

class SystemLogSourceDataCollectorAdaptorTest : public ::testing::Test {
 public:
  SystemLogSourceDataCollectorAdaptorTest() {
    // Set up task runner and container for RedactionTool. We will use these
    // when creating the SystemLogSourceDataCollector instance for testing.
    task_runner_for_redaction_tool_ =
        base::ThreadPool::CreateSequencedTaskRunner({});
    redaction_tool_container_ =
        base::MakeRefCounted<redaction::RedactionToolContainer>(
            task_runner_for_redaction_tool_);
  }

  SystemLogSourceDataCollectorAdaptorTest(
      const SystemLogSourceDataCollectorAdaptorTest&) = delete;
  SystemLogSourceDataCollectorAdaptorTest& operator=(
      const SystemLogSourceDataCollectorAdaptorTest&) = delete;

  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  void TearDown() override {
    if (!temp_dir_.IsValid())
      return;
    EXPECT_TRUE(temp_dir_.Delete());
  }

  // Traverses the files in `directory` and returns the contents of the files in
  // a map.
  std::map<base::FilePath, std::string> ReadFileContentsToMap(
      base::FilePath directory) {
    std::map<base::FilePath, std::string> contents;
    base::FileEnumerator file_enumerator(directory, /*recursive=*/false,
                                         base::FileEnumerator::FILES);
    for (base::FilePath path = file_enumerator.Next(); !path.value().empty();
         path = file_enumerator.Next()) {
      std::string logs;
      EXPECT_TRUE(base::ReadFileToString(path, &logs));
      contents[path] = logs;
    }
    return contents;
  }

 protected:
  base::FilePath GetTempDirForOutput() { return temp_dir_.GetPath(); }

  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool_;
  scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container_;
};

TEST_F(SystemLogSourceDataCollectorAdaptorTest, CollectAndExportData) {
  // Initialize SystemLogSourceDataCollector for testing.
  SystemLogSourceDataCollectorAdaptor data_collector(
      "System Log Source Data Collector for testing",
      std::make_unique<TestLogSource>());

  // Test data collection and PII detection.
  base::test::TestFuture<std::optional<SupportToolError>>
      test_future_collect_data;
  data_collector.CollectDataAndDetectPII(test_future_collect_data.GetCallback(),
                                         task_runner_for_redaction_tool_,
                                         redaction_tool_container_);
  // Check if CollectDataAndDetectPII call returned an error.
  std::optional<SupportToolError> error = test_future_collect_data.Get();
  EXPECT_EQ(error, std::nullopt);
  PIIMap detected_pii = data_collector.GetDetectedPII();
  EXPECT_THAT(detected_pii, ContainerEq(kPIIInTestData));

  // Check PII removal and data export.
  base::test::TestFuture<std::optional<SupportToolError>>
      test_future_export_data;
  base::FilePath output_dir = GetTempDirForOutput();
  // Export collected data to a directory and remove all PII from it.
  data_collector.ExportCollectedDataWithPII(
      /*pii_types_to_keep=*/{}, output_dir, task_runner_for_redaction_tool_,
      redaction_tool_container_, test_future_export_data.GetCallback());
  // Check if ExportCollectedDataWithPII call returned an error.
  error = test_future_export_data.Get();
  EXPECT_EQ(error, std::nullopt);
  // Read the output file.
  std::map<base::FilePath, std::string> result_contents =
      ReadFileContentsToMap(output_dir);

  std::map<base::FilePath, std::string> expected_contents;
  for (const auto& data : kTestData) {
    expected_contents[output_dir.AppendASCII(data.data_source_name)
                          .AddExtension(FILE_PATH_LITERAL(".log"))] =
        data.test_logs_pii_redacted;
  }
  EXPECT_THAT(result_contents, ContainerEq(expected_contents));
}

TEST_F(SystemLogSourceDataCollectorAdaptorTest, ExportRefusesExistingFile) {
  SystemLogSourceDataCollectorAdaptor data_collector(
      "System Log Source Data Collector for testing",
      std::make_unique<TestLogSource>());

  base::test::TestFuture<std::optional<SupportToolError>>
      test_future_collect_data;
  data_collector.CollectDataAndDetectPII(test_future_collect_data.GetCallback(),
                                         task_runner_for_redaction_tool_,
                                         redaction_tool_container_);
  ASSERT_EQ(test_future_collect_data.Get(), std::nullopt);

  base::FilePath output_dir = GetTempDirForOutput().AppendASCII("export");
  ASSERT_TRUE(base::CreateDirectory(output_dir));
  base::FilePath existing = output_dir.AppendASCII("test-log-source-ip.log");
  ASSERT_TRUE(base::WriteFile(existing, "ORIGINAL-FILE-CONTENT"));

  base::test::TestFuture<std::optional<SupportToolError>>
      test_future_export_data;
  data_collector.ExportCollectedDataWithPII(
      /*pii_types_to_keep=*/{}, output_dir, task_runner_for_redaction_tool_,
      redaction_tool_container_, test_future_export_data.GetCallback());
  std::optional<SupportToolError> error = test_future_export_data.Get();
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->error_code, SupportToolErrorCode::kDataCollectorError);

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(existing, &contents));
  EXPECT_EQ(contents, "ORIGINAL-FILE-CONTENT");
  // Sibling entry still exports normally.
  EXPECT_TRUE(
      base::PathExists(output_dir.AppendASCII("test-log-source-url.log")));
}

TEST_F(SystemLogSourceDataCollectorAdaptorTest, ExportRefusesUnsafeLogKeys) {
  std::map<std::string, std::string> entries = {
      {"../escape", "bad"},
      {"/abs_escape", "bad"},
      {"nested/sub", "bad"},
      {"trailing/", "bad"},
      {".", "bad"},
      {"..", "bad"},
      {"", "bad"},
      {"non_ascii_\xc3\xa9", "bad"},
      {std::string("embedded\0nul", 12), "bad"},
      {"valid_key", "good-log"},
  };
#if BUILDFLAG(IS_POSIX)
  // ChromeOS emits keys containing ':' (e.g. "Local State: settings").
  entries["Local State: settings"] = "colon-ok";
#elif BUILDFLAG(IS_WIN)
  entries["C:drive_rel"] = "bad";
  entries["ads:stream"] = "bad";
#endif
  SystemLogSourceDataCollectorAdaptor data_collector(
      "Custom log source",
      std::make_unique<CustomKeysLogSource>(std::move(entries)));

  base::test::TestFuture<std::optional<SupportToolError>> collect_future;
  data_collector.CollectDataAndDetectPII(collect_future.GetCallback(),
                                         task_runner_for_redaction_tool_,
                                         redaction_tool_container_);
  ASSERT_EQ(collect_future.Get(), std::nullopt);

  base::FilePath output_dir = GetTempDirForOutput().AppendASCII("export");
  ASSERT_TRUE(base::CreateDirectory(output_dir));

  base::test::TestFuture<std::optional<SupportToolError>> export_future;
  data_collector.ExportCollectedDataWithPII(
      /*pii_types_to_keep=*/{}, output_dir, task_runner_for_redaction_tool_,
      redaction_tool_container_, export_future.GetCallback());
  std::optional<SupportToolError> error = export_future.Get();
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->error_code, SupportToolErrorCode::kDataCollectorError);

  // None of the unsafe keys should have created files or subdirectories.
  EXPECT_FALSE(
      base::PathExists(GetTempDirForOutput().AppendASCII("escape.log")));
  EXPECT_FALSE(base::PathExists(output_dir.AppendASCII("nested")));
  EXPECT_FALSE(base::PathExists(output_dir.AppendASCII("trailing")));
  EXPECT_FALSE(base::PathExists(output_dir.AppendASCII("embedded.log")));

  // Valid key still wrote cleanly.
  std::string valid_contents;
  ASSERT_TRUE(base::ReadFileToString(output_dir.AppendASCII("valid_key.log"),
                                     &valid_contents));
  EXPECT_EQ(valid_contents, "good-log");
#if BUILDFLAG(IS_POSIX)
  std::string colon_contents;
  ASSERT_TRUE(base::ReadFileToString(
      output_dir.AppendASCII("Local State: settings.log"), &colon_contents));
  EXPECT_EQ(colon_contents, "colon-ok");
#endif
}

#if BUILDFLAG(IS_POSIX)
TEST_F(SystemLogSourceDataCollectorAdaptorTest, ExportRefusesSymlink) {
  SystemLogSourceDataCollectorAdaptor data_collector(
      "System Log Source Data Collector for testing",
      std::make_unique<TestLogSource>());

  base::test::TestFuture<std::optional<SupportToolError>>
      test_future_collect_data;
  data_collector.CollectDataAndDetectPII(test_future_collect_data.GetCallback(),
                                         task_runner_for_redaction_tool_,
                                         redaction_tool_container_);
  ASSERT_EQ(test_future_collect_data.Get(), std::nullopt);

  base::FilePath victim = GetTempDirForOutput().AppendASCII("victim.txt");
  ASSERT_TRUE(base::WriteFile(victim, "ORIGINAL-VICTIM-CONTENT"));

  base::FilePath output_dir = GetTempDirForOutput().AppendASCII("export");
  ASSERT_TRUE(base::CreateDirectory(output_dir));
  base::FilePath symlink_path =
      output_dir.AppendASCII("test-log-source-ip.log");
  ASSERT_TRUE(base::CreateSymbolicLink(victim, symlink_path));

  base::test::TestFuture<std::optional<SupportToolError>>
      test_future_export_data;
  data_collector.ExportCollectedDataWithPII(
      /*pii_types_to_keep=*/{}, output_dir, task_runner_for_redaction_tool_,
      redaction_tool_container_, test_future_export_data.GetCallback());
  std::optional<SupportToolError> error = test_future_export_data.Get();
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->error_code, SupportToolErrorCode::kDataCollectorError);

  std::string victim_contents;
  ASSERT_TRUE(base::ReadFileToString(victim, &victim_contents));
  EXPECT_EQ(victim_contents, "ORIGINAL-VICTIM-CONTENT");
  EXPECT_TRUE(base::IsLink(symlink_path));
  EXPECT_TRUE(
      base::PathExists(output_dir.AppendASCII("test-log-source-url.log")));
}
#endif  // BUILDFLAG(IS_POSIX)
