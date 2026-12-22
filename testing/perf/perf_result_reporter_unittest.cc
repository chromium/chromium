// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "testing/perf/perf_result_reporter.h"

#include <string>

#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace perf_test {
namespace {

TEST(PerfResultReporterTest, ValidNames) {
  PerfResultReporter reporter("TextRendering", "100_chars");
  reporter.RegisterImportantMetric(".wall_time", "ms");
  reporter.RegisterFyiMetric(".cpu_time", "ms");

  MetricInfo info;
  ASSERT_TRUE(reporter.GetMetricInfo(".wall_time", &info));
  EXPECT_EQ(info.units, "ms");
  EXPECT_TRUE(info.important);

  ASSERT_TRUE(reporter.GetMetricInfo(".cpu_time", &info));
  EXPECT_EQ(info.units, "ms");
  EXPECT_FALSE(info.important);

  PerfResultReporter empty_reporter("", "");
  empty_reporter.RegisterImportantMetric("", "ms");
  ASSERT_TRUE(empty_reporter.GetMetricInfo("", &info));
  EXPECT_EQ(info.units, "ms");
  EXPECT_TRUE(info.important);
}

struct InvalidCharacterCase {
  const char* test_name;
  char invalid_char;
};

class PerfResultReporterInvalidCharDeathTest
    : public testing::TestWithParam<InvalidCharacterCase> {
 protected:
  static std::string ExpectedErrorMessage(char invalid_char) {
    return std::string("Given invalid character for perf names '") +
           invalid_char + "'";
  }
};

// Each death check runs in its own test case so TSan runs stay well below the
// test launcher timeout.
TEST_P(PerfResultReporterInvalidCharDeathTest, InvalidMetricBasename) {
  const std::string name =
      std::string("bad") + GetParam().invalid_char + "name";
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter(name, "story"),
                          ExpectedErrorMessage(GetParam().invalid_char));
}

TEST_P(PerfResultReporterInvalidCharDeathTest, InvalidStoryName) {
  const std::string story =
      std::string("bad") + GetParam().invalid_char + "story";
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter("metric", story),
                          ExpectedErrorMessage(GetParam().invalid_char));
}

TEST_P(PerfResultReporterInvalidCharDeathTest, InvalidImportantMetricSuffix) {
  PerfResultReporter reporter("metric", "story");
  const std::string suffix =
      std::string("bad") + GetParam().invalid_char + "suffix";
  EXPECT_CHECK_DEATH_WITH(reporter.RegisterImportantMetric(suffix, "ms"),
                          ExpectedErrorMessage(GetParam().invalid_char));
}

TEST_P(PerfResultReporterInvalidCharDeathTest, InvalidFyiMetricSuffix) {
  PerfResultReporter reporter("metric", "story");
  const std::string suffix =
      std::string("bad") + GetParam().invalid_char + "suffix";
  EXPECT_CHECK_DEATH_WITH(reporter.RegisterFyiMetric(suffix, "ms"),
                          ExpectedErrorMessage(GetParam().invalid_char));
}

INSTANTIATE_TEST_SUITE_P(
    ,
    PerfResultReporterInvalidCharDeathTest,
    testing::Values(InvalidCharacterCase{"Slash", '/'},
                    InvalidCharacterCase{"Colon", ':'},
                    InvalidCharacterCase{"Equals", '='}),
    [](const testing::TestParamInfo<InvalidCharacterCase>& info) {
      return info.param.test_name;
    });

TEST(PerfResultReporterDeathTest, MultipleInvalidCharactersReportsFirst) {
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter("a=b:c/d", "story"),
                          "Given invalid character for perf names '='");
}

}  // namespace
}  // namespace perf_test
