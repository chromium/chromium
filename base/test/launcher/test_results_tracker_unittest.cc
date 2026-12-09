// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/launcher/test_results_tracker.h"

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/string_util.h"
#include "base/test/launcher/test_launcher.h"
#include "base/test/launcher/test_result.h"
#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::HasSubstr;

namespace base {

TEST(TestResultsTrackerTest, SaveSummaryAsJSONWithLinkInResult) {
  TestResultsTracker tracker;
  TestResult result;
  result.AddLink("link", "http://google.com");
  TestResultsTracker::AggregateTestResult aggregate_result;
  aggregate_result.test_results.push_back(result);
  tracker.per_iteration_data_.emplace_back();
  tracker.per_iteration_data_.back().results["dummy"] = aggregate_result;
  FilePath temp_file;
  CreateTemporaryFile(&temp_file);
  ASSERT_TRUE(tracker.SaveSummaryAsJSON(temp_file, std::vector<std::string>()));
  std::string content;
  ASSERT_TRUE(ReadFileToString(temp_file, &content));
  std::string expected_content = R"raw("links":{"link":)raw"
                                 R"raw({"content":"http://google.com"}})raw";
  EXPECT_TRUE(content.find(expected_content) != std::string::npos)
      << expected_content << " not found in " << content;
}

TEST(TestResultsTrackerTest, SaveSummaryAsJSONWithTagInResult) {
  TestResultsTracker tracker;
  TestResult result;
  result.AddTag("tag_name", "tag_value");
  TestResultsTracker::AggregateTestResult aggregate_result;
  aggregate_result.test_results.push_back(result);
  tracker.per_iteration_data_.emplace_back();
  tracker.per_iteration_data_.back().results["dummy"] = aggregate_result;
  FilePath temp_file;
  CreateTemporaryFile(&temp_file);
  ASSERT_TRUE(tracker.SaveSummaryAsJSON(temp_file, std::vector<std::string>()));
  std::string content;
  ASSERT_TRUE(ReadFileToString(temp_file, &content));
  std::string expected_content = R"raw("tags":{"tag_name":)raw"
                                 R"raw({"values":["tag_value"]}})raw";
  EXPECT_TRUE(content.find(expected_content) != std::string::npos)
      << expected_content << " not found in " << content;
}

TEST(TestResultsTrackerTest, SaveSummaryAsJSONWithMultiTagsInResult) {
  TestResultsTracker tracker;
  TestResult result;
  result.AddTag("tag_name1", "tag_value1");
  result.AddTag("tag_name2", "tag_value2");
  TestResultsTracker::AggregateTestResult aggregate_result;
  aggregate_result.test_results.push_back(result);
  tracker.per_iteration_data_.emplace_back();
  tracker.per_iteration_data_.back().results["dummy"] = aggregate_result;
  FilePath temp_file;
  CreateTemporaryFile(&temp_file);
  ASSERT_TRUE(tracker.SaveSummaryAsJSON(temp_file, std::vector<std::string>()));
  std::string content;
  ASSERT_TRUE(ReadFileToString(temp_file, &content));
  std::string expected_content = R"raw("tags":{"tag_name1":)raw"
                                 R"raw({"values":["tag_value1"]})raw"
                                 R"raw(,"tag_name2":)raw"
                                 R"raw({"values":["tag_value2"]}})raw";
  EXPECT_TRUE(content.find(expected_content) != std::string::npos)
      << expected_content << " not found in " << content;
}

TEST(TestResultsTrackerTest, SaveSummaryAsJSONWithMultiTagsSameNameInResult) {
  TestResultsTracker tracker;
  TestResult result;
  result.AddTag("tag_name", "tag_value1");
  result.AddTag("tag_name", "tag_value2");
  TestResultsTracker::AggregateTestResult aggregate_result;
  aggregate_result.test_results.push_back(result);
  tracker.per_iteration_data_.emplace_back();
  tracker.per_iteration_data_.back().results["dummy"] = aggregate_result;
  FilePath temp_file;
  CreateTemporaryFile(&temp_file);
  ASSERT_TRUE(tracker.SaveSummaryAsJSON(temp_file, std::vector<std::string>()));
  std::string content;
  ASSERT_TRUE(ReadFileToString(temp_file, &content));
  std::string expected_content = R"raw("tags":{"tag_name":)raw"
                                 R"raw({"values":)raw"
                                 R"raw(["tag_value1","tag_value2"]}})raw";
  EXPECT_TRUE(content.find(expected_content) != std::string::npos)
      << expected_content << " not found in " << content;
}

TEST(TestResultsTrackerTest, SaveSummaryAsJSONWithPropertyInResult) {
  TestResultsTracker tracker;
  TestResult result;
  result.AddProperty("test_property_name", "test_property_value");
  TestResultsTracker::AggregateTestResult aggregate_result;
  aggregate_result.test_results.push_back(result);
  tracker.per_iteration_data_.emplace_back();
  tracker.per_iteration_data_.back().results["dummy"] = aggregate_result;
  FilePath temp_file;
  CreateTemporaryFile(&temp_file);
  ASSERT_TRUE(tracker.SaveSummaryAsJSON(temp_file, std::vector<std::string>()));
  std::string content;
  ASSERT_TRUE(ReadFileToString(temp_file, &content));
  std::string expected_content = R"raw("properties":{"test_property_name":)raw"
                                 R"raw({"value":"test_property_value"}})raw";
  EXPECT_TRUE(content.find(expected_content) != std::string::npos)
      << expected_content << " not found in " << content;
}

TEST(TestResultsTrackerTest, SaveSummaryAsJSONWithOutTimestampInResult) {
  TestResultsTracker tracker;
  TestResult result;
  result.full_name = "A.B";

  TestResultsTracker::AggregateTestResult aggregate_result;
  aggregate_result.test_results.push_back(result);
  tracker.per_iteration_data_.emplace_back();
  tracker.per_iteration_data_.back().results["dummy"] = aggregate_result;
  FilePath temp_file;
  CreateTemporaryFile(&temp_file);
  ASSERT_TRUE(tracker.SaveSummaryAsJSON(temp_file, std::vector<std::string>()));
  std::string content;
  ASSERT_TRUE(ReadFileToString(temp_file, &content));

  for (auto* not_expected_content : {"thread_id", "process_num", "timestamp"}) {
    EXPECT_THAT(content, ::testing::Not(HasSubstr(not_expected_content)));
  }
}

TEST(TestResultsTrackerTest, SaveSummaryAsJSONWithTimestampInResult) {
  TestResultsTracker tracker;
  TestResult result;
  result.full_name = "A.B";
  result.thread_id = base::PlatformThreadId::ForTest(123);
  result.process_num = 456;
  result.timestamp = Time::Now();

  TestResultsTracker::AggregateTestResult aggregate_result;
  aggregate_result.test_results.push_back(result);
  tracker.per_iteration_data_.emplace_back();
  tracker.per_iteration_data_.back().results["dummy"] = aggregate_result;
  FilePath temp_file;
  CreateTemporaryFile(&temp_file);
  ASSERT_TRUE(tracker.SaveSummaryAsJSON(temp_file, std::vector<std::string>()));
  std::string content;
  ASSERT_TRUE(ReadFileToString(temp_file, &content));

  EXPECT_THAT(content, HasSubstr(R"raw("thread_id":123)raw"));
  EXPECT_THAT(content, HasSubstr(R"raw("process_num":456)raw"));
  EXPECT_THAT(content, HasSubstr(R"raw("timestamp":)raw"));
}

TEST(TestResultsTrackerTest, SaveSummaryAsJSONWithSubTestResult) {
  SubTestResult sub_test_result;
  sub_test_result.classname = "classname";
  sub_test_result.name = "name";
  sub_test_result.subname = "subname";
  sub_test_result.failure_message = "failure message";

  TestResult result;
  result.AddSubTestResult(std::move(sub_test_result));

  TestResultsTracker::AggregateTestResult aggregate_result;
  aggregate_result.test_results.push_back(std::move(result));

  TestResultsTracker tracker;
  tracker.per_iteration_data_.emplace_back();
  tracker.per_iteration_data_.back().results["dummy"] = aggregate_result;

  FilePath temp_file;
  ASSERT_TRUE(CreateTemporaryFile(&temp_file));
  ASSERT_TRUE(tracker.SaveSummaryAsJSON(temp_file, std::vector<std::string>()));

  std::string content;
  ASSERT_TRUE(ReadFileToString(temp_file, &content));

  // There should a test result with name matching the SubTestResult.
  EXPECT_THAT(content, HasSubstr(R"raw("classname.name__subname":[{)raw"));
  // There should be a failed test result.
  EXPECT_THAT(content, HasSubstr(R"raw("status":"FAILURE")raw"));
  // result_parts should be a non-empty list with an object at the front.
  EXPECT_THAT(content, HasSubstr(R"raw("result_parts":[{)raw"));
}

TEST(TestResultsTrackerTest, RepeatDisabledTests) {
  constexpr char TEST_NAME[] = "DISABLED_Test1";
  constexpr char TEST_NAME_WITHOUT_PREFIX[] = "Test1";
  TestResultsTracker tracker;
  tracker.AddTestPlaceholder(TEST_NAME);
  tracker.OnTestIterationStarting();
  tracker.GeneratePlaceholderIteration();
  TestResult result;
  result.full_name = TEST_NAME;
  result.status = TestResult::TEST_SUCCESS;
  for (int i = 0; i < 10; i++) {
    tracker.AddTestResult(result);
  }
  TestResultsTracker::TestStatusMap results =
      tracker.GetTestStatusMapForAllIterations();
  auto it = results.find(TestResult::TEST_SUCCESS);
  ASSERT_NE(it, results.end());
  ASSERT_FALSE(it->second.contains(TEST_NAME));
  ASSERT_TRUE(it->second.contains(TEST_NAME_WITHOUT_PREFIX));
}

TEST(TestResultsTrackerTest, PreTestResults) {
  TestResultsTracker tracker;
  tracker.AddTestPlaceholder("Suite.PassingTest");
  tracker.AddTestPlaceholder("Suite.FailingPreTest");
  tracker.OnTestIterationStarting();
  tracker.GeneratePlaceholderIteration();

  TestResult passing_pre;
  passing_pre.full_name = "Suite.PRE_PassingTest";
  passing_pre.status = TestResult::TEST_SUCCESS;
  tracker.AddTestResult(passing_pre);

  TestResult passing_final;
  passing_final.full_name = "Suite.PassingTest";
  passing_final.status = TestResult::TEST_SUCCESS;
  tracker.AddTestResult(passing_final);

  TestResult failing_pre;
  failing_pre.full_name = "Suite.PRE_FailingPreTest";
  failing_pre.status = TestResult::TEST_FAILURE;
  tracker.AddTestResult(failing_pre);

  TestResult passing_after_failing_pre;
  passing_after_failing_pre.full_name = "Suite.FailingPreTest";
  passing_after_failing_pre.status = TestResult::TEST_SUCCESS;
  tracker.AddTestResult(passing_after_failing_pre);

  TestResultsTracker::TestStatusMap results =
      tracker.GetTestStatusMapForCurrentIteration();
  auto success_it = results.find(TestResult::TEST_SUCCESS);
  ASSERT_NE(success_it, results.end());
  EXPECT_TRUE(success_it->second.contains("Suite.PassingTest"));
  EXPECT_FALSE(success_it->second.contains("Suite.FailingPreTest"));

  auto failure_it = results.find(TestResult::TEST_FAILURE);
  ASSERT_NE(failure_it, results.end());
  EXPECT_TRUE(failure_it->second.contains("Suite.FailingPreTest"));
}

TEST(TestResultsTrackerTest, WriteXmlOutputOnDestruction) {
  ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  FilePath xml_path = temp_dir.GetPath().AppendASCII("results.xml");

  CommandLine command_line(CommandLine::NO_PROGRAM);
  command_line.AppendSwitchPath(
      kGTestOutputFlag, FilePath(FILE_PATH_LITERAL("xml:") + xml_path.value()));

  Time::Exploded exploded = {
      .year = 2026,
      .month = 1,
      .day_of_month = 2,
      .hour = 3,
      .minute = 4,
      .second = 5,
  };
  Time fixed_time;
  ASSERT_TRUE(Time::FromUTCExploded(exploded, &fixed_time));

  {
    TestResultsTracker tracker;
    ASSERT_TRUE(tracker.Init(command_line));
    tracker.AddTestPlaceholder("SuiteA.PassWithTimestamp");
    tracker.AddTestPlaceholder("SuiteA.FailWithoutTimestamp");
    tracker.AddTestPlaceholder("SuiteB.RetryPass");
    tracker.OnTestIterationStarting();
    tracker.GeneratePlaceholderIteration();

    TestResult pass_result;
    pass_result.full_name = "SuiteA.PassWithTimestamp";
    pass_result.status = TestResult::TEST_SUCCESS;
    pass_result.elapsed_time = Milliseconds(150);
    pass_result.timestamp = fixed_time;
    tracker.AddTestResult(pass_result);

    TestResult fail_result;
    fail_result.full_name = "SuiteA.FailWithoutTimestamp";
    fail_result.status = TestResult::TEST_FAILURE;
    fail_result.elapsed_time = Milliseconds(200);
    tracker.AddTestResult(fail_result);

    TestResult retry_first;
    retry_first.full_name = "SuiteB.RetryPass";
    retry_first.status = TestResult::TEST_FAILURE;
    retry_first.elapsed_time = Milliseconds(100);
    tracker.AddTestResult(retry_first);

    TestResult retry_second;
    retry_second.full_name = "SuiteB.RetryPass";
    retry_second.status = TestResult::TEST_SUCCESS;
    retry_second.elapsed_time = Milliseconds(250);
    tracker.AddTestResult(retry_second);
  }

  std::string content;
  ASSERT_TRUE(ReadFileToString(xml_path, &content));
  // OpenFile(path, "w") writes CRLF line endings on Windows, while
  // ReadFileToString reads in binary mode.
  ReplaceSubstringsAfterOffset(&content, 0, "\r\n", "\n");

  EXPECT_THAT(content,
              HasSubstr("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"));
  EXPECT_THAT(
      content,
      HasSubstr("<testsuites name=\"AllTests\" tests=\"3\" failures=\"1\""
                " disabled=\"0\" errors=\"0\" time=\"0.600\" timestamp=\""));
  EXPECT_THAT(
      content,
      HasSubstr("  <testsuite name=\"SuiteA\" tests=\"2\" failures=\"1\""
                " disabled=\"0\" errors=\"0\" time=\"0.350\" timestamp=\""));
  EXPECT_THAT(
      content,
      HasSubstr("    <testcase name=\"PassWithTimestamp\" status=\"run\""
                " time=\"0.150\" timestamp=\"2026-01-02T03:04:05\""
                " classname=\"SuiteA\">\n"
                "    </testcase>\n"));
  EXPECT_THAT(
      content,
      HasSubstr("    <testcase name=\"FailWithoutTimestamp\" status=\"run\""
                " time=\"0.200\" classname=\"SuiteA\">\n"
                "      <failure message=\"\" type=\"\"></failure>\n"
                "    </testcase>\n"));
  EXPECT_THAT(
      content,
      HasSubstr("  <testsuite name=\"SuiteB\" tests=\"1\" failures=\"0\""
                " disabled=\"0\" errors=\"0\" time=\"0.250\" timestamp=\""));
  EXPECT_THAT(content,
              HasSubstr("    <testcase name=\"RetryPass\" status=\"run\""
                        " time=\"0.250\" classname=\"SuiteB\">\n"
                        "    </testcase>\n"));
  EXPECT_THAT(content, HasSubstr("</testsuites>\n"));
}

}  // namespace base
