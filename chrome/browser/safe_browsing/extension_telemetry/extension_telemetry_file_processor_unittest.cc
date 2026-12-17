// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "chrome/browser/safe_browsing/extension_telemetry/extension_telemetry_file_processor.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/thread_pool.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "base/threading/sequence_bound.h"
#include "build/build_config.h"
#include "content/public/test/browser_task_environment.h"
#include "crypto/hash.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_POSIX)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#endif

namespace safe_browsing {

constexpr char kExtensionId[] = "abcdefghijklmnopabcdefghijklmnop";
constexpr char kExtensionSubDir[] = "folder";
constexpr char kManifestFile[] = "manifest.json";
constexpr char kJavaScriptFile1[] = "js_file_1.js";
constexpr char kJavaScriptFile2[] = "js_file_2.js";
constexpr char kHTMLFile1[] = "html_file_1.html";
constexpr char kHTMLFile2[] = "html_file_2.html";
constexpr char kCSSFile1[] = "css_file_1.css";
constexpr char kCSSFile2[] = "css_file_2.css";
constexpr char kExtensionSubDirHTMLFile1[] = "folder/html_file_1.html";
constexpr char kExtensionSubDirHTMLFile2[] = "folder/html_file_2.html";
constexpr char kExtensionSubDirCSSFile1[] = "folder/css_file_1.css";
constexpr char kExtensionSubDirCSSFile2[] = "folder/css_file_2.css";

std::string HashContent(const std::string& content) {
  return base::HexEncode(crypto::hash::Sha256(content));
}

void WriteExtensionFile(const base::FilePath& path,
                        const std::string& file_name,
                        const std::string& content) {
  ASSERT_TRUE(base::WriteFile(path.AppendASCII(file_name), content));
}

void WriteEmptyFile(const base::FilePath& path, const std::string& file_name) {
  base::FilePath file_path = path.AppendASCII(file_name);
  base::WriteFile(file_path, std::string_view());

  std::optional<int64_t> file_size = base::GetFileSize(file_path);
  ASSERT_TRUE(file_size.has_value());
  ASSERT_EQ(file_size.value(), 0);
}

class ExtensionTelemetryFileProcessorTest : public ::testing::Test {
 public:
  ExtensionTelemetryFileProcessorTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    // Set up temp directory.
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());

    LOG(INFO) << "Setting up tmp extension directory.";

    extension_root_dir_ = temp_dir_.GetPath().AppendASCII(kExtensionId);
    ASSERT_TRUE(base::CreateDirectory(extension_root_dir_));

    processor_ = base::SequenceBound<ExtensionTelemetryFileProcessor>(
        base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
             base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN}));
  }

  void SetUpExtensionFiles() {
    // Set up dir structure for extension:
    // |- folder
    //     |- html_file_1.html
    //     |- html_file_2.html
    //     |- css_file_1.css
    //     |- css_file_2.css
    // |- manifest.json
    // |- js_file_1.js
    // |- js_file_2.js

    WriteExtensionFile(extension_root_dir_, kManifestFile, kManifestFile);
    WriteExtensionFile(extension_root_dir_, kJavaScriptFile1, kJavaScriptFile1);
    WriteExtensionFile(extension_root_dir_, kJavaScriptFile2, kJavaScriptFile2);

    extension_sub_dir_ = extension_root_dir_.AppendASCII(kExtensionSubDir);
    ASSERT_TRUE(base::CreateDirectory(extension_sub_dir_));
    WriteExtensionFile(extension_sub_dir_, kHTMLFile1, kHTMLFile1);
    WriteExtensionFile(extension_sub_dir_, kHTMLFile2, kHTMLFile2);
    WriteExtensionFile(extension_sub_dir_, kCSSFile1, kCSSFile1);
    WriteExtensionFile(extension_sub_dir_, kCSSFile2, kCSSFile2);
  }

  void TearDown() override {
    processor_.SynchronouslyResetForTest();
    testing::Test::TearDown();
    EXPECT_TRUE(temp_dir_.Delete());
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath extension_root_dir_;
  base::FilePath extension_sub_dir_;

  base::SequenceBound<safe_browsing::ExtensionTelemetryFileProcessor>
      processor_;
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(ExtensionTelemetryFileProcessorTest, ProcessesExtension) {
  SetUpExtensionFiles();

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());

  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));
  expected_dict.Set(kExtensionSubDirHTMLFile1, HashContent(kHTMLFile1));
  expected_dict.Set(kExtensionSubDirHTMLFile2, HashContent(kHTMLFile2));
  expected_dict.Set(kExtensionSubDirCSSFile1, HashContent(kCSSFile1));
  expected_dict.Set(kExtensionSubDirCSSFile2, HashContent(kCSSFile2));

  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       IgnoresExtensionWithInvalidRootDirectory) {
  // Empty root path
  base::FilePath empty_root;

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(empty_root)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  base::DictValue expected_dict;
  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       IgnoresExtensionWithMissingManifestFile) {
  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  base::DictValue expected_dict;
  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       IgnoresExtensionWithEmptyManifestFile) {
  WriteEmptyFile(extension_root_dir_, "manifest.json");

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  base::DictValue expected_dict;
  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       IgnoresExtensionWithNonUtf8ManifestFile) {
  WriteExtensionFile(extension_root_dir_, kManifestFile, "\xff\xfe");
  WriteExtensionFile(extension_root_dir_, kJavaScriptFile1, kJavaScriptFile1);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());

  EXPECT_EQ(future.Get(), base::DictValue());
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.ValidExtension", false, 1);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       IgnoresExtensionWithOversizedManifestFile) {
  WriteExtensionFile(
      extension_root_dir_, kManifestFile,
      std::string(
          ExtensionTelemetryFileProcessor::kMaxManifestFileSizeBytes + 1, 'a'));
  WriteExtensionFile(extension_root_dir_, kJavaScriptFile1, kJavaScriptFile1);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());

  EXPECT_EQ(future.Get(), base::DictValue());
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.ValidExtension", false, 1);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       ProcessesSameFilenamesButDifferentPaths) {
  SetUpExtensionFiles();
  // Add extension_root_dir/html_file_1.html file
  WriteExtensionFile(extension_root_dir_, kHTMLFile1, kHTMLFile1);

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));
  expected_dict.Set(kHTMLFile1, HashContent(kHTMLFile1));
  expected_dict.Set(kExtensionSubDirHTMLFile1, HashContent(kHTMLFile1));
  expected_dict.Set(kExtensionSubDirHTMLFile2, HashContent(kHTMLFile2));
  expected_dict.Set(kExtensionSubDirCSSFile1, HashContent(kCSSFile1));
  expected_dict.Set(kExtensionSubDirCSSFile2, HashContent(kCSSFile2));

  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest, IgnoresEmptyFiles) {
  SetUpExtensionFiles();
  WriteEmptyFile(extension_root_dir_, "empty_file_1.js");
  WriteEmptyFile(extension_root_dir_, "empty_file_2.js");

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));
  expected_dict.Set(kExtensionSubDirHTMLFile1, HashContent(kHTMLFile1));
  expected_dict.Set(kExtensionSubDirHTMLFile2, HashContent(kHTMLFile2));
  expected_dict.Set(kExtensionSubDirCSSFile1, HashContent(kCSSFile1));
  expected_dict.Set(kExtensionSubDirCSSFile2, HashContent(kCSSFile2));

  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest, IgnoresUnapplicableFiles) {
  SetUpExtensionFiles();
  WriteExtensionFile(extension_root_dir_, "file.txt", "file.txt");
  WriteExtensionFile(extension_root_dir_, "file.json", "file.json");
  WriteExtensionFile(extension_root_dir_, "file", "file");

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));
  expected_dict.Set(kExtensionSubDirHTMLFile1, HashContent(kHTMLFile1));
  expected_dict.Set(kExtensionSubDirHTMLFile2, HashContent(kHTMLFile2));
  expected_dict.Set(kExtensionSubDirCSSFile1, HashContent(kCSSFile1));
  expected_dict.Set(kExtensionSubDirCSSFile2, HashContent(kCSSFile2));

  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest, EnforcesMaxFilesToReadLimit) {
  SetUpExtensionFiles();
  // Set max_file_read limit to 3
  processor_
      .AsyncCall(&ExtensionTelemetryFileProcessor::SetMaxFilesToReadForTest)
      .WithArgs(3);

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  // Only 3 files are read.
  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));

  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest, EnforcesMaxNumFilesLimit) {
  SetUpExtensionFiles();
  // Set max_files_to_process to 4.
  processor_
      .AsyncCall(&ExtensionTelemetryFileProcessor::SetMaxFilesToProcessForTest)
      .WithArgs(4u);

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  // JS/HTML type prioritized.
  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));
  expected_dict.Set(kExtensionSubDirHTMLFile1, HashContent(kHTMLFile1));
  expected_dict.Set(kExtensionSubDirHTMLFile2, HashContent(kHTMLFile2));

  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest, EnforcesMaxFileSizeLimit) {
  SetUpExtensionFiles();
  // Add in file over size limit.
  WriteExtensionFile(
      extension_root_dir_, "over_sized_file.js",
      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

  // Set max_file_size to 50 bytes.
  int64_t max_file_size = 50;
  processor_
      .AsyncCall(&ExtensionTelemetryFileProcessor::SetMaxFilesToProcessForTest)
      .WithArgs(50u);
  processor_
      .AsyncCall(&ExtensionTelemetryFileProcessor::SetMaxFileSizeBytesForTest)
      .WithArgs(max_file_size);

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  std::optional<int64_t> file_size =
      base::GetFileSize(extension_root_dir_.AppendASCII("over_sized_file.js"));
  EXPECT_TRUE(file_size.has_value());
  ASSERT_GT(file_size.value(), max_file_size);

  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));
  expected_dict.Set(kExtensionSubDirHTMLFile1, HashContent(kHTMLFile1));
  expected_dict.Set(kExtensionSubDirHTMLFile2, HashContent(kHTMLFile2));
  expected_dict.Set(kExtensionSubDirCSSFile1, HashContent(kCSSFile1));
  expected_dict.Set(kExtensionSubDirCSSFile2, HashContent(kCSSFile2));

  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       ProcessesUpperCaseFileExtensionsCorrectly) {
  WriteExtensionFile(extension_root_dir_, kManifestFile, kManifestFile);
  WriteExtensionFile(extension_root_dir_, "file_1.Js", kJavaScriptFile1);
  WriteExtensionFile(extension_root_dir_, "file_2.cSS", kCSSFile2);

  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());
  task_environment_.RunUntilIdle();

  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set("file_1.Js", HashContent(kJavaScriptFile1));
  expected_dict.Set("file_2.cSS", HashContent(kCSSFile2));

  EXPECT_EQ(future.Get(), expected_dict);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       PrioritizesJavaScriptOverHtmlAndCss) {
  SetUpExtensionFiles();
  processor_
      .AsyncCall(&ExtensionTelemetryFileProcessor::SetMaxFilesToProcessForTest)
      .WithArgs(2u);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());

  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));

  EXPECT_EQ(future.Get(), expected_dict);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesOverProcessingLimit", 4,
      1);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       SortsFilesDeterministicallyWithinSameType) {
  WriteExtensionFile(extension_root_dir_, kManifestFile, kManifestFile);
  WriteExtensionFile(extension_root_dir_, "c_file.js", "c_file.js");
  WriteExtensionFile(extension_root_dir_, "a_file.js", "a_file.js");
  WriteExtensionFile(extension_root_dir_, "b_file.js", "b_file.js");

  processor_
      .AsyncCall(&ExtensionTelemetryFileProcessor::SetMaxFilesToProcessForTest)
      .WithArgs(2u);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());

  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set("a_file.js", HashContent("a_file.js"));
  expected_dict.Set("b_file.js", HashContent("b_file.js"));

  EXPECT_EQ(future.Get(), expected_dict);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesOverProcessingLimit", 1,
      1);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       RecordsNumFilesOverProcessingLimitZeroWhenBelowLimit) {
  SetUpExtensionFiles();

  base::HistogramTester histogram_tester;
  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());

  EXPECT_EQ(future.Get().size(), 7u);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesOverProcessingLimit", 0,
      1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesFound", 7, 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesProcessed", 7, 1);
}

TEST_F(ExtensionTelemetryFileProcessorTest,
       ProcessesDoubleExtensionJavaScriptFiles) {
  constexpr char kUserScriptFile[] = "script.user.js";
  WriteExtensionFile(extension_root_dir_, kManifestFile, kManifestFile);
  WriteExtensionFile(extension_root_dir_, kUserScriptFile, kUserScriptFile);
  WriteExtensionFile(extension_root_dir_, kHTMLFile1, kHTMLFile1);

  processor_
      .AsyncCall(&ExtensionTelemetryFileProcessor::SetMaxFilesToProcessForTest)
      .WithArgs(1u);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());

  // `script.user.js` is recognized as JS via FinalExtension() and prioritized
  // over `html_file_1.html` despite sorting later lexicographically.
  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kUserScriptFile, HashContent(kUserScriptFile));

  EXPECT_EQ(future.Get(), expected_dict);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesOverProcessingLimit", 1,
      1);
}

#if BUILDFLAG(IS_POSIX)
TEST_F(ExtensionTelemetryFileProcessorTest, SkipsUnreadableFiles) {
  constexpr char kUnreadableFile[] = "a_unreadable.js";
  constexpr char kJavaScriptFile3[] = "js_file_3.js";
  WriteExtensionFile(extension_root_dir_, kManifestFile, kManifestFile);
  WriteExtensionFile(extension_root_dir_, kUnreadableFile, kUnreadableFile);
  WriteExtensionFile(extension_root_dir_, kJavaScriptFile1, kJavaScriptFile1);
  WriteExtensionFile(extension_root_dir_, kJavaScriptFile2, kJavaScriptFile2);
  WriteExtensionFile(extension_root_dir_, kJavaScriptFile3, kJavaScriptFile3);

  const base::FilePath unreadable_path =
      extension_root_dir_.AppendASCII(kUnreadableFile);
  ASSERT_TRUE(base::SetPosixFilePermissions(unreadable_path, 0));
  base::ScopedClosureRunner restore_permissions(base::BindOnce(
      [](const base::FilePath& file_path) {
        base::SetPosixFilePermissions(file_path,
                                      base::FILE_PERMISSION_READ_BY_USER |
                                          base::FILE_PERMISSION_WRITE_BY_USER);
      },
      unreadable_path));
  std::string probe;
  if (base::ReadFileToString(unreadable_path, &probe)) {
    GTEST_SKIP()
        << "Skipping unreadable file test: process can read mode 000 files.";
  }

  processor_
      .AsyncCall(&ExtensionTelemetryFileProcessor::SetMaxFilesToProcessForTest)
      .WithArgs(2u);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());

  // `a_unreadable.js` sorts first and is skipped without consuming a slot;
  // `js_file_1.js` and `js_file_2.js` fill the limit, leaving `js_file_3.js`
  // counted as 1 file over the processing limit.
  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));

  EXPECT_EQ(future.Get(), expected_dict);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesOverProcessingLimit", 1,
      1);
}
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID)
TEST_F(ExtensionTelemetryFileProcessorTest, SkipsNonUtf8FilePaths) {
  WriteExtensionFile(extension_root_dir_, kManifestFile, kManifestFile);
  const base::FilePath non_utf8_path =
      extension_root_dir_.Append(base::FilePath("a_\xff.js"));
  if (!base::WriteFile(non_utf8_path, "non_utf8_content")) {
    GTEST_SKIP()
        << "Skipping non-UTF-8 path test: filesystem rejected non-UTF-8 name.";
  }
  WriteExtensionFile(extension_root_dir_, kJavaScriptFile1, kJavaScriptFile1);
  WriteExtensionFile(extension_root_dir_, kJavaScriptFile2, kJavaScriptFile2);

  processor_
      .AsyncCall(&ExtensionTelemetryFileProcessor::SetMaxFilesToProcessForTest)
      .WithArgs(2u);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<base::DictValue> future;
  processor_.AsyncCall(&ExtensionTelemetryFileProcessor::ProcessExtension)
      .WithArgs(extension_root_dir_)
      .Then(future.GetCallback());

  // `a_\xff.js` sorts first, but is skipped without crashing or consuming a
  // processing slot.
  base::DictValue expected_dict;
  expected_dict.Set(kManifestFile, kManifestFile);
  expected_dict.Set(kJavaScriptFile1, HashContent(kJavaScriptFile1));
  expected_dict.Set(kJavaScriptFile2, HashContent(kJavaScriptFile2));

  EXPECT_EQ(future.Get(), expected_dict);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ExtensionTelemetry.FileData.NumFilesOverProcessingLimit", 0,
      1);
}
#endif  // BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_ANDROID)

}  // namespace safe_browsing
