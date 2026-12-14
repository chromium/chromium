// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/page_content_annotations_metrics.h"

#include <string>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/optimization_guide/core/optimization_guide_common.mojom.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/page_content_annotations/core/page_content_annotation_type.h"
#include "components/page_content_annotations/core/page_content_annotations_features.h"
#include "components/ukm/test_ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace page_content_annotations {

namespace {

using ::testing::AllOf;
using ::testing::HasSubstr;

class TestOptimizationGuideLoggerObserver
    : public OptimizationGuideLogger::Observer {
 public:
  void OnLogMessageAdded(base::Time event_time,
                         optimization_guide_common::mojom::LogSource log_source,
                         const std::string& source_file,
                         int source_line,
                         const std::string& message) override {
    if (log_source ==
        optimization_guide_common::mojom::LogSource::PAGE_CONTENT_ANNOTATIONS) {
      messages_.push_back(message);
    }
  }

  const std::vector<std::string>& messages() const { return messages_; }

 private:
  std::vector<std::string> messages_;
};

class PageContentAnnotationsMetricsTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_;
};

TEST_F(PageContentAnnotationsMetricsTest, RecordsUmaAndUkmForAllCategories) {
  base::test::ScopedFeatureList scoped_feature_list;
  // Disable RAPPOR noise so bucketed UKM values are deterministic:
  // 4 bits -> 16 buckets, bucket size = 100.0 / 16 = 6.25.
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kPageContentAnnotationsValidation,
      {{"num_bits_for_rappor_metrics", "4"},
       {"noise_prob_for_rappor_metrics", "0.0"}});

  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  const ukm::SourceId source_id =
      ukm::ConvertToSourceId(1, ukm::SourceIdType::NAVIGATION_ID);

  const std::vector<Category> categories = {
      {CategoryType::kEducation, 0.37f},
      {CategoryType::kShopping, 0.99f},
      {CategoryType::kTravel, 0.65f},
  };

  RecordCategoryClassifierMetrics(GURL("https://example.com/"), source_id,
                                  categories);

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "EducationScore",
      37, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "ShoppingScore",
      99, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "TravelScore",
      65, 1);

  using UkmEntry = ukm::builders::PageContentAnnotations2;
  auto entries = ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  // floor(37 / 6.25) = 5, floor(99 / 6.25) = 15, floor(65 / 6.25) = 10.
  ukm_recorder.ExpectEntryMetric(
      entries[0], UkmEntry::kCategoryClassifier_EducationScoreName, 5);
  ukm_recorder.ExpectEntryMetric(
      entries[0], UkmEntry::kCategoryClassifier_ShoppingScoreName, 15);
  ukm_recorder.ExpectEntryMetric(
      entries[0], UkmEntry::kCategoryClassifier_TravelScoreName, 10);
}

TEST_F(PageContentAnnotationsMetricsTest, RecordsSingleCategoryOnly) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  const ukm::SourceId source_id =
      ukm::ConvertToSourceId(2, ukm::SourceIdType::NAVIGATION_ID);

  const std::vector<Category> categories = {
      {CategoryType::kEducation, 0.5f},
  };

  RecordCategoryClassifierMetrics(GURL("https://example.com/"), source_id,
                                  categories);

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "EducationScore",
      50, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "ShoppingScore",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "TravelScore",
      0);

  using UkmEntry = ukm::builders::PageContentAnnotations2;
  auto entries = ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_TRUE(ukm_recorder.EntryHasMetric(
      entries[0], UkmEntry::kCategoryClassifier_EducationScoreName));
  EXPECT_FALSE(ukm_recorder.EntryHasMetric(
      entries[0], UkmEntry::kCategoryClassifier_ShoppingScoreName));
  EXPECT_FALSE(ukm_recorder.EntryHasMetric(
      entries[0], UkmEntry::kCategoryClassifier_TravelScoreName));
}

TEST_F(PageContentAnnotationsMetricsTest, EmptyCategoriesDoesNotRecordMetrics) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  const ukm::SourceId source_id =
      ukm::ConvertToSourceId(3, ukm::SourceIdType::NAVIGATION_ID);

  RecordCategoryClassifierMetrics(GURL("https://example.com/"), source_id, {});

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "EducationScore",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "ShoppingScore",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentAnnotations.CategoryClassifier."
      "TravelScore",
      0);
  EXPECT_TRUE(
      ukm_recorder
          .GetEntriesByName(ukm::builders::PageContentAnnotations2::kEntryName)
          .empty());
}

TEST_F(PageContentAnnotationsMetricsTest, LogsDebugMessagesWhenLoggerEnabled) {
  OptimizationGuideLogger logger;
  TestOptimizationGuideLoggerObserver observer;
  logger.AddObserver(&observer);

  const std::vector<Category> categories = {
      {CategoryType::kEducation, 0.25f},
      {CategoryType::kShopping, 0.75f},
      {CategoryType::kTravel, 0.5f},
  };

  RecordCategoryClassifierMetrics(
      GURL("https://example.com/page"),
      ukm::ConvertToSourceId(4, ukm::SourceIdType::NAVIGATION_ID), categories,
      &logger);

  ASSERT_EQ(observer.messages().size(), 3u);
  EXPECT_THAT(observer.messages()[0],
              AllOf(HasSubstr("https://example.com/page"), HasSubstr("(0, ")));
  EXPECT_THAT(observer.messages()[1],
              AllOf(HasSubstr("https://example.com/page"), HasSubstr("(1, ")));
  EXPECT_THAT(observer.messages()[2],
              AllOf(HasSubstr("https://example.com/page"), HasSubstr("(2, ")));

  logger.RemoveObserver(&observer);
}

}  // namespace

}  // namespace page_content_annotations
