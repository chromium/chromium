// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/api/metrics_private/metrics_private_api.h"

#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/statistics_recorder.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "extensions/browser/api_unittest.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {
namespace {

class MetricsPrivateApiTest : public ApiUnitTest {};

TEST_F(MetricsPrivateApiTest, ClampsEnumerationBucketCount) {
  base::HistogramTester histogram_tester;

  auto low_function =
      base::MakeRefCounted<MetricsPrivateRecordEnumerationValueFunction>();
  RunFunction(low_function.get(), R"(["Test.MetricsPrivate.LowEnum", 0, 0])");
  histogram_tester.ExpectUniqueSample("Test.MetricsPrivate.LowEnum", 0, 1);
  base::HistogramBase* low_histogram =
      base::StatisticsRecorder::FindHistogram("Test.MetricsPrivate.LowEnum");
  ASSERT_NE(low_histogram, nullptr);
  EXPECT_TRUE(low_histogram->HasConstructionArguments(1, 2, 3));

  auto negative_function =
      base::MakeRefCounted<MetricsPrivateRecordEnumerationValueFunction>();
  RunFunction(negative_function.get(),
              R"(["Test.MetricsPrivate.NegativeEnum", 0, -1])");
  histogram_tester.ExpectUniqueSample("Test.MetricsPrivate.NegativeEnum", 0, 1);
  base::HistogramBase* negative_histogram =
      base::StatisticsRecorder::FindHistogram(
          "Test.MetricsPrivate.NegativeEnum");
  ASSERT_NE(negative_histogram, nullptr);
  EXPECT_TRUE(negative_histogram->HasConstructionArguments(1, 2, 3));

  auto high_function =
      base::MakeRefCounted<MetricsPrivateRecordEnumerationValueFunction>();
  std::string high_args = base::StringPrintf(
      R"(["Test.MetricsPrivate.HighEnum", 1, %d])",
      static_cast<int>(base::Histogram::kBucketCount_MAX) + 100);
  RunFunction(high_function.get(), high_args);
  histogram_tester.ExpectUniqueSample("Test.MetricsPrivate.HighEnum", 1, 1);
  base::HistogramBase* high_histogram =
      base::StatisticsRecorder::FindHistogram("Test.MetricsPrivate.HighEnum");
  ASSERT_NE(high_histogram, nullptr);
  EXPECT_TRUE(high_histogram->HasConstructionArguments(
      1,
      static_cast<base::HistogramBase::Sample32>(
          base::Histogram::kBucketCount_MAX - 1),
      base::Histogram::kBucketCount_MAX));
}

}  // namespace
}  // namespace extensions
