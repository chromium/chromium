// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "testing/perf/perf_result_reporter.h"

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

TEST(PerfResultReporterDeathTest, InvalidMetricBasename) {
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter("bad/name", "story"),
                          "Given invalid character for perf names '/'");
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter("bad:name", "story"),
                          "Given invalid character for perf names ':'");
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter("bad=name", "story"),
                          "Given invalid character for perf names '='");
}

TEST(PerfResultReporterDeathTest, InvalidStoryName) {
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter("metric", "bad/story"),
                          "Given invalid character for perf names '/'");
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter("metric", "bad:story"),
                          "Given invalid character for perf names ':'");
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter("metric", "bad=story"),
                          "Given invalid character for perf names '='");
}

TEST(PerfResultReporterDeathTest, InvalidMetricSuffix) {
  PerfResultReporter reporter("metric", "story");
  EXPECT_CHECK_DEATH_WITH(reporter.RegisterImportantMetric("bad/suffix", "ms"),
                          "Given invalid character for perf names '/'");
  EXPECT_CHECK_DEATH_WITH(reporter.RegisterImportantMetric("bad:suffix", "ms"),
                          "Given invalid character for perf names ':'");
  EXPECT_CHECK_DEATH_WITH(reporter.RegisterImportantMetric("bad=suffix", "ms"),
                          "Given invalid character for perf names '='");
  EXPECT_CHECK_DEATH_WITH(reporter.RegisterFyiMetric("bad/suffix", "ms"),
                          "Given invalid character for perf names '/'");
  EXPECT_CHECK_DEATH_WITH(reporter.RegisterFyiMetric("bad:suffix", "ms"),
                          "Given invalid character for perf names ':'");
  EXPECT_CHECK_DEATH_WITH(reporter.RegisterFyiMetric("bad=suffix", "ms"),
                          "Given invalid character for perf names '='");
}

TEST(PerfResultReporterDeathTest, MultipleInvalidCharactersReportsFirst) {
  EXPECT_CHECK_DEATH_WITH(PerfResultReporter("a=b:c/d", "story"),
                          "Given invalid character for perf names '='");
}

}  // namespace
}  // namespace perf_test
