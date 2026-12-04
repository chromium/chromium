// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/support_tool/updater_data_collector.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/updater/updater_scope.h"
#include "components/feedback/redaction_tool/pii_types.h"
#include "components/feedback/redaction_tool/redaction_tool.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::ContainerEq;
using ::testing::IsEmpty;
using ::testing::Key;
using ::testing::UnorderedElementsAre;

namespace {

// Test data containing PII.
constexpr char kLogFileContent[] =
    "This is a log file with an IP address: 192.168.0.1 and a URL: "
    "http://example.com";
constexpr char kRedactedLogFileContent[] =
    "This is a log file with an IP address: (192.168.0.0/16: 1) and a URL: "
    "(URL: 1)";

constexpr char kPrefsFileContent[] =
    "{\"email\": \"test@example.com\", \"ip\": \"10.0.0.1\"}";
constexpr char kHistoryFileContent[] =
    "{\"event\": \"update\", \"user\": \"pii@example.com\"}\n"
    "{\"event\": \"install\", \"ip\": \"1.2.3.4\"}";

}  // namespace

class UpdaterDataCollectorTest : public ::testing::Test {
 public:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  // Creates a fake updater install directory for the given scope with some
  // test files.
  base::FilePath CreateFakeUpdaterInstall(updater::UpdaterScope scope,
                                          bool create_files = true) {
    base::FilePath install_dir = temp_dir_.GetPath().AppendASCII(
        scope == updater::UpdaterScope::kSystem ? "System" : "User");
    EXPECT_TRUE(base::CreateDirectory(install_dir));

    if (create_files) {
      EXPECT_TRUE(base::WriteFile(install_dir.AppendASCII("updater.log"),
                                  kLogFileContent));
      EXPECT_TRUE(base::WriteFile(install_dir.AppendASCII("prefs.json"),
                                  kPrefsFileContent));
      EXPECT_TRUE(
          base::WriteFile(install_dir.AppendASCII("updater_history.jsonl"),
                          kHistoryFileContent));
      EXPECT_TRUE(
          base::WriteFile(install_dir.AppendASCII("updater_history.jsonl.old"),
                          kHistoryFileContent));
    }
    return install_dir;
  }

  void VerifyExportedData(const base::FilePath& output_dir,
                          updater::UpdaterScope scope,
                          bool expect_files = true) {
    base::FilePath scope_dir = output_dir.AppendASCII("updater").AppendASCII(
        scope == updater::UpdaterScope::kSystem ? "system" : "user");
    EXPECT_TRUE(base::PathExists(scope_dir));

    base::FilePath log_path = scope_dir.AppendASCII("updater.log");
    base::FilePath prefs_path = scope_dir.AppendASCII("prefs.json");
    base::FilePath history_path =
        scope_dir.AppendASCII("updater_history.jsonl");
    base::FilePath old_history_path =
        scope_dir.AppendASCII("updater_history.jsonl.old");

    if (expect_files) {
      std::string log_contents;
      EXPECT_TRUE(base::ReadFileToString(log_path, &log_contents));
      EXPECT_EQ(log_contents, kRedactedLogFileContent);

      std::string prefs_contents;
      EXPECT_TRUE(base::ReadFileToString(prefs_path, &prefs_contents));
      EXPECT_EQ(prefs_contents, kPrefsFileContent);

      std::string history_contents;
      EXPECT_TRUE(base::ReadFileToString(history_path, &history_contents));
      EXPECT_EQ(history_contents, kHistoryFileContent);

      EXPECT_TRUE(base::ReadFileToString(old_history_path, &history_contents));
      EXPECT_EQ(history_contents, kHistoryFileContent);
    } else {
      EXPECT_FALSE(base::PathExists(log_path));
      EXPECT_FALSE(base::PathExists(prefs_path));
      EXPECT_FALSE(base::PathExists(history_path));
      EXPECT_FALSE(base::PathExists(old_history_path));
    }
  }

  base::FilePath CreateOutputDir(std::string_view name = "exported_logs") {
    base::FilePath output_dir = temp_dir_.GetPath().AppendASCII(name);
    EXPECT_TRUE(base::CreateDirectory(output_dir));
    return output_dir;
  }

  std::optional<SupportToolError> Collect(UpdaterDataCollector& collector) {
    base::test::TestFuture<std::optional<SupportToolError>> future;
    collector.CollectDataAndDetectPII(future.GetCallback(),
                                      task_runner_for_redaction_tool_,
                                      redaction_tool_container_);
    return future.Take();
  }

  std::optional<SupportToolError> Export(UpdaterDataCollector& collector,
                                         const base::FilePath& output_dir) {
    base::test::TestFuture<std::optional<SupportToolError>> future;
    collector.ExportCollectedDataWithPII(
        /*pii_types_to_keep=*/{}, output_dir, task_runner_for_redaction_tool_,
        redaction_tool_container_, future.GetCallback());
    return future.Take();
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_for_redaction_tool_ =
      base::ThreadPool::CreateSequencedTaskRunner({});
  scoped_refptr<redaction::RedactionToolContainer> redaction_tool_container_ =
      base::MakeRefCounted<redaction::RedactionToolContainer>(
          task_runner_for_redaction_tool_);
};

TEST_F(UpdaterDataCollectorTest, CollectAndExportData) {
  UpdaterDataCollector collector(
      CreateFakeUpdaterInstall(updater::UpdaterScope::kUser),
      CreateFakeUpdaterInstall(updater::UpdaterScope::kSystem));

  ASSERT_EQ(Collect(collector), std::nullopt);
  EXPECT_THAT(collector.GetDetectedPII(),
              UnorderedElementsAre(Key(redaction::PIIType::kIPAddress),
                                   Key(redaction::PIIType::kURL)));

  base::FilePath output_dir = CreateOutputDir();
  ASSERT_EQ(Export(collector, output_dir), std::nullopt);

  VerifyExportedData(output_dir, updater::UpdaterScope::kUser);
  VerifyExportedData(output_dir, updater::UpdaterScope::kSystem);
}

TEST_F(UpdaterDataCollectorTest, EmptyDirectories) {
  UpdaterDataCollector collector(
      CreateFakeUpdaterInstall(updater::UpdaterScope::kUser,
                               /*create_files=*/false),
      CreateFakeUpdaterInstall(updater::UpdaterScope::kSystem,
                               /*create_files=*/false));

  ASSERT_EQ(Collect(collector), std::nullopt);
  EXPECT_THAT(collector.GetDetectedPII(), IsEmpty());

  base::FilePath output_dir = CreateOutputDir();
  ASSERT_EQ(Export(collector, output_dir), std::nullopt);

  VerifyExportedData(output_dir, updater::UpdaterScope::kUser,
                     /*expect_files=*/false);
  VerifyExportedData(output_dir, updater::UpdaterScope::kSystem,
                     /*expect_files=*/false);
}

TEST_F(UpdaterDataCollectorTest, MissingDirectories) {
  UpdaterDataCollector collector(
      temp_dir_.GetPath().AppendASCII("NonExistentUser"),
      temp_dir_.GetPath().AppendASCII("NonExistentSystem"));

  ASSERT_EQ(Collect(collector), std::nullopt);
  EXPECT_THAT(collector.GetDetectedPII(), IsEmpty());

  base::FilePath output_dir = CreateOutputDir();
  ASSERT_EQ(Export(collector, output_dir), std::nullopt);

  VerifyExportedData(output_dir, updater::UpdaterScope::kUser,
                     /*expect_files=*/false);
  VerifyExportedData(output_dir, updater::UpdaterScope::kSystem,
                     /*expect_files=*/false);
}

TEST_F(UpdaterDataCollectorTest, SubsetOfFiles) {
  base::FilePath user_dir = CreateFakeUpdaterInstall(
      updater::UpdaterScope::kUser, /*create_files=*/false);
  // Only write updater.log
  EXPECT_TRUE(
      base::WriteFile(user_dir.AppendASCII("updater.log"), kLogFileContent));

  base::FilePath system_dir = CreateFakeUpdaterInstall(
      updater::UpdaterScope::kSystem, /*create_files=*/false);
  // Only write prefs.json
  EXPECT_TRUE(
      base::WriteFile(system_dir.AppendASCII("prefs.json"), kPrefsFileContent));

  UpdaterDataCollector collector(user_dir, system_dir);

  ASSERT_EQ(Collect(collector), std::nullopt);
  EXPECT_THAT(collector.GetDetectedPII(),
              UnorderedElementsAre(Key(redaction::PIIType::kIPAddress),
                                   Key(redaction::PIIType::kURL)));

  base::FilePath output_dir = CreateOutputDir();
  ASSERT_EQ(Export(collector, output_dir), std::nullopt);

  // Check user dir
  base::FilePath output_user_dir =
      output_dir.AppendASCII("updater").AppendASCII("user");
  EXPECT_TRUE(base::PathExists(output_user_dir.AppendASCII("updater.log")));
  EXPECT_FALSE(base::PathExists(output_user_dir.AppendASCII("prefs.json")));

  // Check system dir
  base::FilePath output_system_dir =
      output_dir.AppendASCII("updater").AppendASCII("system");
  EXPECT_FALSE(base::PathExists(output_system_dir.AppendASCII("updater.log")));
  EXPECT_TRUE(base::PathExists(output_system_dir.AppendASCII("prefs.json")));
}

TEST_F(UpdaterDataCollectorTest, ExportBeforeCollectReturnsError) {
  UpdaterDataCollector collector(
      CreateFakeUpdaterInstall(updater::UpdaterScope::kUser),
      CreateFakeUpdaterInstall(updater::UpdaterScope::kSystem));

  base::FilePath output_dir = temp_dir_.GetPath().AppendASCII("exported_logs");
  std::optional<SupportToolError> error = Export(collector, output_dir);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->error_code, SupportToolErrorCode::kDataCollectorError);
  EXPECT_FALSE(base::PathExists(output_dir));
}

TEST_F(UpdaterDataCollectorTest, ExportTwiceReturnsError) {
  UpdaterDataCollector collector(
      CreateFakeUpdaterInstall(updater::UpdaterScope::kUser),
      CreateFakeUpdaterInstall(updater::UpdaterScope::kSystem));

  ASSERT_EQ(Collect(collector), std::nullopt);
  ASSERT_EQ(Export(collector, CreateOutputDir("exported_first")), std::nullopt);

  std::optional<SupportToolError> error =
      Export(collector, CreateOutputDir("exported_second"));
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->error_code, SupportToolErrorCode::kDataCollectorError);
}

TEST_F(UpdaterDataCollectorTest, DestructionDuringExportSuppressesCallback) {
  auto collector = std::make_unique<UpdaterDataCollector>(
      CreateFakeUpdaterInstall(updater::UpdaterScope::kUser),
      CreateFakeUpdaterInstall(updater::UpdaterScope::kSystem));

  ASSERT_EQ(Collect(*collector), std::nullopt);

  base::test::TestFuture<std::optional<SupportToolError>> export_future;
  collector->ExportCollectedDataWithPII(
      /*pii_types_to_keep=*/{}, CreateOutputDir("exported_destroyed"),
      task_runner_for_redaction_tool_, redaction_tool_container_,
      export_future.GetCallback());
  collector.reset();

  base::test::TestFuture<void> redaction_fence;
  task_runner_for_redaction_tool_->PostTaskAndReply(
      FROM_HERE, base::DoNothing(), redaction_fence.GetCallback());
  ASSERT_TRUE(redaction_fence.Wait());
  EXPECT_FALSE(export_future.IsReady());
}

TEST_F(UpdaterDataCollectorTest, NullInstallDirReturnsError) {
  UpdaterDataCollector collector(/*user_install_dir=*/std::nullopt,
                                 /*system_install_dir=*/std::nullopt);

  std::optional<SupportToolError> error = Collect(collector);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->error_code, SupportToolErrorCode::kDataCollectorError);
}

TEST_F(UpdaterDataCollectorTest, CollectRefusesDirectorySourceFile) {
  base::FilePath user_dir = CreateFakeUpdaterInstall(
      updater::UpdaterScope::kUser, /*create_files=*/false);
  base::FilePath system_dir = CreateFakeUpdaterInstall(
      updater::UpdaterScope::kSystem, /*create_files=*/false);
  ASSERT_TRUE(base::CreateDirectory(user_dir.AppendASCII("prefs.json")));

  UpdaterDataCollector collector(user_dir, system_dir);
  std::optional<SupportToolError> error = Collect(collector);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->error_code, SupportToolErrorCode::kDataCollectorError);
}

#if BUILDFLAG(IS_POSIX)
TEST_F(UpdaterDataCollectorTest, CollectRefusesSymlinkSourceFile) {
  base::FilePath user_dir = CreateFakeUpdaterInstall(
      updater::UpdaterScope::kUser, /*create_files=*/false);
  base::FilePath system_dir = CreateFakeUpdaterInstall(
      updater::UpdaterScope::kSystem, /*create_files=*/false);

  base::FilePath target_file = temp_dir_.GetPath().AppendASCII("target.txt");
  ASSERT_TRUE(base::WriteFile(target_file, "data"));
  ASSERT_TRUE(base::CreateSymbolicLink(target_file,
                                       user_dir.AppendASCII("prefs.json")));

  UpdaterDataCollector collector(user_dir, system_dir);
  std::optional<SupportToolError> error = Collect(collector);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->error_code, SupportToolErrorCode::kDataCollectorError);
  EXPECT_TRUE(Export(collector, CreateOutputDir("out")).has_value());
}
#endif  // BUILDFLAG(IS_POSIX)
