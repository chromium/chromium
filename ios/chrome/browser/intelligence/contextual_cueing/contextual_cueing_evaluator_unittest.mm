// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_evaluator.h"

#import <limits>

#import "base/test/scoped_feature_list.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/page_content_annotations/core/page_content_annotation_type.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/features.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace contextual_cueing {

using ContextualCueingEvaluatorTest = PlatformTest;

TEST_F(ContextualCueingEvaluatorTest, EligiblePagePassesAllChecks) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  // Note: 0.4f education is a deliberate below-threshold input to confirm only
  // shopping drives eligibility in this test case.
  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kEducation,
       .score = 0.4f},
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.90f},
  };

  auto result =
      evaluator.Evaluate(GURL("https://example.com/store"), categories);

  EXPECT_TRUE(result.is_eligible());
  EXPECT_EQ(result.decision, ContextualCueingDecision::kSuccess);
  ASSERT_TRUE(result.top_category.has_value());
  EXPECT_EQ(result.top_category->category_type,
            page_content_annotations::CategoryType::kShopping);
  EXPECT_FLOAT_EQ(result.top_category->score, 0.90f);
}

TEST_F(ContextualCueingEvaluatorTest, ScoreBelowThresholdRejected) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  // Score 0.30 is below default 0.50 threshold.
  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.30f},
  };

  auto result =
      evaluator.Evaluate(GURL("https://example.com/product/123"), categories);

  EXPECT_FALSE(result.is_eligible());
  EXPECT_EQ(result.decision,
            ContextualCueingDecision::kFailedCategoryClassification);
  EXPECT_FALSE(result.top_category.has_value());
}

TEST_F(ContextualCueingEvaluatorTest, EmptyCategoriesRejected) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  auto result = evaluator.Evaluate(GURL("https://example.com/product/123"), {});

  EXPECT_FALSE(result.is_eligible());
  EXPECT_EQ(result.decision,
            ContextualCueingDecision::kFailedCategoryClassification);
  EXPECT_FALSE(result.top_category.has_value());
}

TEST_F(ContextualCueingEvaluatorTest, UnsupportedMimeTypeRejected) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.95f},
  };

  auto result = evaluator.Evaluate(GURL("https://example.com/product/123"),
                                   categories, /*mime_type=*/"image/jpeg");

  EXPECT_FALSE(result.is_eligible());
  EXPECT_EQ(result.decision, ContextualCueingDecision::kUrlNotEligible);
}

TEST_F(ContextualCueingEvaluatorTest, GoogleSearchUrlRejected) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.95f},
  };

  auto result = evaluator.Evaluate(
      GURL("https://www.google.com/search?q=shoes"), categories);

  EXPECT_FALSE(result.is_eligible());
  EXPECT_EQ(result.decision, ContextualCueingDecision::kUrlNotEligible);
}

TEST_F(ContextualCueingEvaluatorTest, HomepageUrlRejected) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.95f},
  };

  auto result =
      evaluator.Evaluate(GURL("https://example.com/index.html"), categories);

  EXPECT_FALSE(result.is_eligible());
  EXPECT_EQ(result.decision, ContextualCueingDecision::kUrlNotEligible);
}

TEST_F(ContextualCueingEvaluatorTest, PdfMimeTypeRejected) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.95f},
  };

  auto result =
      evaluator.Evaluate(GURL("https://example.com/catalog.pdf"), categories,
                         /*mime_type=*/"application/pdf");

  // PDFs are unsupported on iOS and rejected as an ineligible MIME type.
  EXPECT_FALSE(result.is_eligible());
  EXPECT_EQ(result.decision, ContextualCueingDecision::kUrlNotEligible);
}

TEST_F(ContextualCueingEvaluatorTest, RateLimitedPageRejected) {
  ContextualCueingCapTrackerService::Config config;
  config.global_cap_count = 1;
  config.min_page_count_between_nudges = 0;
  config.min_time_between_nudges = base::TimeDelta();
  ContextualCueingCapTrackerService cap_tracker(config);
  ContextualCueingEvaluator evaluator(&cap_tracker);

  cap_tracker.RecordCueShown(GURL("https://a.com/page"));

  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.95f},
  };

  auto result = evaluator.Evaluate(GURL("https://b.com/page"), categories);

  EXPECT_FALSE(result.is_eligible());
  EXPECT_EQ(result.decision,
            ContextualCueingDecision::kTooManyCuesShownToTheUser);
}

TEST_F(ContextualCueingEvaluatorTest, EvaluatePageEligibilityDirectly) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  EXPECT_EQ(
      evaluator.EvaluatePageEligibility(GURL("https://example.com/store")),
      ContextualCueingDecision::kSuccess);
  EXPECT_EQ(evaluator.EvaluatePageEligibility(GURL("chrome://flags")),
            ContextualCueingDecision::kUrlNotEligible);
  EXPECT_EQ(evaluator.EvaluatePageEligibility(GURL("https://example.com/item"),
                                              "application/pdf"),
            ContextualCueingDecision::kUrlNotEligible);
}

TEST_F(ContextualCueingEvaluatorTest, EvaluateCategoryScoresDirectly) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  std::vector<page_content_annotations::Category> eligible = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.85f},
  };
  auto result = evaluator.EvaluateCategoryScores(eligible);
  EXPECT_TRUE(result.is_eligible());
  EXPECT_EQ(result.decision, ContextualCueingDecision::kSuccess);

  std::vector<page_content_annotations::Category> ineligible = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.20f},
  };
  auto result2 = evaluator.EvaluateCategoryScores(ineligible);
  EXPECT_FALSE(result2.is_eligible());
  EXPECT_EQ(result2.decision,
            ContextualCueingDecision::kFailedCategoryClassification);
}

TEST_F(ContextualCueingEvaluatorTest, FETBlocksEvaluation) {
  ContextualCueingCapTrackerService cap_tracker;
  testing::NiceMock<feature_engagement::test::MockTracker> mock_tracker;
  EXPECT_CALL(mock_tracker,
              WouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillRepeatedly(testing::Return(false));

  ContextualCueingEvaluator evaluator(&cap_tracker, &mock_tracker);

  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.90f},
  };

  auto result =
      evaluator.Evaluate(GURL("https://example.com/store"), categories);
  EXPECT_FALSE(result.is_eligible());
  EXPECT_EQ(result.decision,
            ContextualCueingDecision::kTargetFeatureNotEligible);
}

TEST_F(ContextualCueingEvaluatorTest, FETAllowsEvaluation) {
  ContextualCueingCapTrackerService cap_tracker;
  testing::NiceMock<feature_engagement::test::MockTracker> mock_tracker;
  EXPECT_CALL(mock_tracker,
              WouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillRepeatedly(testing::Return(true));

  ContextualCueingEvaluator evaluator(&cap_tracker, &mock_tracker);

  std::vector<page_content_annotations::Category> categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.90f},
  };

  auto result =
      evaluator.Evaluate(GURL("https://example.com/store"), categories);
  EXPECT_TRUE(result.is_eligible());
  EXPECT_EQ(result.decision, ContextualCueingDecision::kSuccess);
}

TEST_F(ContextualCueingEvaluatorTest, FinchParamOverrides) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kGeminiContextualSuggestionsCues,
      {
          {kEducationClassifierThreshold.name, "0.85"},
          {kShoppingClassifierThreshold.name, "0.25"},
          {kTravelClassifierThreshold.name, "0.75"},
          {kFilterSearchAndHomepages.name, "false"},
      });

  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator evaluator(&cap_tracker);

  // Education score of 0.70 should fail and 0.90 should pass (threshold set to
  // 0.85).
  std::vector<page_content_annotations::Category> edu_below = {
      {.category_type = page_content_annotations::CategoryType::kEducation,
       .score = 0.70f},
  };
  EXPECT_FALSE(evaluator.EvaluateCategoryScores(edu_below).is_eligible());

  std::vector<page_content_annotations::Category> edu_above = {
      {.category_type = page_content_annotations::CategoryType::kEducation,
       .score = 0.90f},
  };
  ContextualCueingEvaluator::EvaluationResult edu_result =
      evaluator.EvaluateCategoryScores(edu_above);
  EXPECT_TRUE(edu_result.is_eligible());
  ASSERT_TRUE(edu_result.top_category.has_value());
  EXPECT_EQ(edu_result.top_category->category_type,
            page_content_annotations::CategoryType::kEducation);

  // Shopping score of 0.30 should now pass (threshold lowered to 0.25).
  std::vector<page_content_annotations::Category> shopping_categories = {
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.30f},
  };
  EXPECT_TRUE(
      evaluator.EvaluateCategoryScores(shopping_categories).is_eligible());

  // Travel score at 0.75 threshold should fail; above should pass.
  EXPECT_STREQ(kTravelClassifierThreshold.name, "TravelClassifierThreshold");
  std::vector<page_content_annotations::Category> travel_at_threshold = {
      {.category_type = page_content_annotations::CategoryType::kTravel,
       .score = 0.75f},
  };
  EXPECT_FALSE(
      evaluator.EvaluateCategoryScores(travel_at_threshold).is_eligible());

  std::vector<page_content_annotations::Category> travel_above = {
      {.category_type = page_content_annotations::CategoryType::kTravel,
       .score = 0.80f},
  };
  ContextualCueingEvaluator::EvaluationResult travel_result =
      evaluator.EvaluateCategoryScores(travel_above);
  EXPECT_TRUE(travel_result.is_eligible());
  ASSERT_TRUE(travel_result.top_category.has_value());
  EXPECT_EQ(travel_result.top_category->category_type,
            page_content_annotations::CategoryType::kTravel);

  // Root homepage should now be eligible because filter_search_and_homepages is
  // false.
  EXPECT_EQ(evaluator.EvaluatePageEligibility(GURL("https://example.com/")),
            ContextualCueingDecision::kSuccess);
}

// Tests that Travel and Education are disabled by default (2.0 threshold), and
// that when enabled, Travel scores strictly above the threshold are eligible
// while scores at or below the threshold and non-finite scores are rejected.
TEST_F(ContextualCueingEvaluatorTest, TravelCategoryEligibilityAndBoundaries) {
  ContextualCueingCapTrackerService cap_tracker;

  // By default, Education and Travel thresholds are 2.0 so even max score 1.0f
  // (and out-of-range scores > 1.0f) are rejected.
  ContextualCueingEvaluator default_evaluator(&cap_tracker);
  for (page_content_annotations::CategoryType disabled_category :
       {page_content_annotations::CategoryType::kEducation,
        page_content_annotations::CategoryType::kTravel}) {
    for (float score : {1.0f, 2.5f}) {
      std::vector<page_content_annotations::Category> categories = {
          {.category_type = disabled_category, .score = score},
      };
      ContextualCueingEvaluator::EvaluationResult disabled_result =
          default_evaluator.EvaluateCategoryScores(categories);
      EXPECT_FALSE(disabled_result.is_eligible());
      EXPECT_EQ(disabled_result.decision,
                ContextualCueingDecision::kFailedCategoryClassification);
      EXPECT_FALSE(disabled_result.top_category.has_value());
    }
  }

  ContextualCueingEvaluator::EvaluationConfig config;
  config.travel_threshold = 0.50f;
  ContextualCueingEvaluator evaluator(&cap_tracker, config);

  // Just above configured 0.50 threshold.
  std::vector<page_content_annotations::Category> eligible = {
      {.category_type = page_content_annotations::CategoryType::kTravel,
       .score = 0.51f},
  };
  ContextualCueingEvaluator::EvaluationResult result =
      evaluator.Evaluate(GURL("https://example.com/flights"), eligible);
  EXPECT_TRUE(result.is_eligible());
  EXPECT_EQ(result.decision, ContextualCueingDecision::kSuccess);
  ASSERT_TRUE(result.top_category.has_value());
  EXPECT_EQ(result.top_category->category_type,
            page_content_annotations::CategoryType::kTravel);
  EXPECT_FLOAT_EQ(result.top_category->score, 0.51f);

  // Exact threshold boundary (strict `>`), below threshold, out-of-range
  // (< 0.0f or > 1.0f), NaN, and +inf are all rejected.
  for (float rejected_score :
       {0.50f, 0.30f, -0.10f, 1.50f, std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity()}) {
    std::vector<page_content_annotations::Category> categories = {
        {.category_type = page_content_annotations::CategoryType::kTravel,
         .score = rejected_score},
    };
    ContextualCueingEvaluator::EvaluationResult rejected =
        evaluator.EvaluateCategoryScores(categories);
    EXPECT_FALSE(rejected.is_eligible());
    EXPECT_EQ(rejected.decision,
              ContextualCueingDecision::kFailedCategoryClassification);
    EXPECT_FALSE(rejected.top_category.has_value());
  }
}

// Tests that custom EvaluationConfig::travel_threshold is respected when
// evaluating heterogeneous per-category thresholds.
TEST_F(ContextualCueingEvaluatorTest, CustomEvaluationConfigTravelThreshold) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator::EvaluationConfig config;
  config.shopping_threshold = 0.50f;
  config.education_threshold = 0.50f;
  config.travel_threshold = 0.80f;
  ContextualCueingEvaluator evaluator(&cap_tracker, config);

  // Travel has the highest raw score (0.70f) but fails its 0.80f threshold, so
  // eligible Shopping (0.60f > 0.50f) wins.
  std::vector<page_content_annotations::Category> travel_fails = {
      {.category_type = page_content_annotations::CategoryType::kTravel,
       .score = 0.70f},
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.60f},
  };
  ContextualCueingEvaluator::EvaluationResult shop_result =
      evaluator.EvaluateCategoryScores(travel_fails);
  EXPECT_TRUE(shop_result.is_eligible());
  ASSERT_TRUE(shop_result.top_category.has_value());
  EXPECT_EQ(shop_result.top_category->category_type,
            page_content_annotations::CategoryType::kShopping);

  // Travel above its custom 0.80f threshold wins.
  std::vector<page_content_annotations::Category> travel_passes = {
      {.category_type = page_content_annotations::CategoryType::kTravel,
       .score = 0.85f},
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.60f},
  };
  ContextualCueingEvaluator::EvaluationResult travel_result =
      evaluator.EvaluateCategoryScores(travel_passes);
  EXPECT_TRUE(travel_result.is_eligible());
  ASSERT_TRUE(travel_result.top_category.has_value());
  EXPECT_EQ(travel_result.top_category->category_type,
            page_content_annotations::CategoryType::kTravel);
  EXPECT_FLOAT_EQ(travel_result.top_category->score, 0.85f);
}

// Tests that equal-score ties keep the first eligible entry, duplicate Travel
// entries pick the highest score, and non-finite scores do not corrupt
// selection.
TEST_F(ContextualCueingEvaluatorTest, CategoryScoreEdgeCases) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator::EvaluationConfig config;
  config.travel_threshold = 0.50f;
  ContextualCueingEvaluator evaluator(&cap_tracker, config);

  // Equal-score tie preserves input order (first eligible wins).
  ContextualCueingEvaluator::EvaluationResult tie_travel_first =
      evaluator.EvaluateCategoryScores(
          {{page_content_annotations::CategoryType::kTravel, 0.80f},
           {page_content_annotations::CategoryType::kShopping, 0.80f}});
  ASSERT_TRUE(tie_travel_first.top_category.has_value());
  EXPECT_EQ(tie_travel_first.top_category->category_type,
            page_content_annotations::CategoryType::kTravel);

  ContextualCueingEvaluator::EvaluationResult tie_shop_first =
      evaluator.EvaluateCategoryScores(
          {{page_content_annotations::CategoryType::kShopping, 0.80f},
           {page_content_annotations::CategoryType::kTravel, 0.80f}});
  ASSERT_TRUE(tie_shop_first.top_category.has_value());
  EXPECT_EQ(tie_shop_first.top_category->category_type,
            page_content_annotations::CategoryType::kShopping);

  // Duplicate Travel entries select the max score regardless of order.
  for (const auto& duplicates : {
           std::vector<page_content_annotations::Category>{
               {page_content_annotations::CategoryType::kTravel, 0.60f},
               {page_content_annotations::CategoryType::kTravel, 0.85f}},
           std::vector<page_content_annotations::Category>{
               {page_content_annotations::CategoryType::kTravel, 0.85f},
               {page_content_annotations::CategoryType::kTravel, 0.60f}},
       }) {
    ContextualCueingEvaluator::EvaluationResult dup_result =
        evaluator.EvaluateCategoryScores(duplicates);
    ASSERT_TRUE(dup_result.top_category.has_value());
    EXPECT_FLOAT_EQ(dup_result.top_category->score, 0.85f);
  }

  // Non-finite Travel scores mixed with an eligible category do not poison
  // selection in either order.
  for (float bad_score : {std::numeric_limits<float>::quiet_NaN(),
                          std::numeric_limits<float>::infinity()}) {
    for (const auto& mixed : {
             std::vector<page_content_annotations::Category>{
                 {page_content_annotations::CategoryType::kTravel, bad_score},
                 {page_content_annotations::CategoryType::kShopping, 0.80f}},
             std::vector<page_content_annotations::Category>{
                 {page_content_annotations::CategoryType::kShopping, 0.80f},
                 {page_content_annotations::CategoryType::kTravel, bad_score}},
         }) {
      ContextualCueingEvaluator::EvaluationResult mixed_result =
          evaluator.EvaluateCategoryScores(mixed);
      ASSERT_TRUE(mixed_result.top_category.has_value());
      EXPECT_EQ(mixed_result.top_category->category_type,
                page_content_annotations::CategoryType::kShopping);
      EXPECT_FLOAT_EQ(mixed_result.top_category->score, 0.80f);
    }
  }
}

// Tests that the highest-scoring eligible category wins across Education,
// Shopping, and Travel.
TEST_F(ContextualCueingEvaluatorTest, HighestScoreWinsAcrossAllCategories) {
  ContextualCueingCapTrackerService cap_tracker;
  ContextualCueingEvaluator::EvaluationConfig config;
  config.education_threshold = 0.50f;
  config.travel_threshold = 0.50f;
  ContextualCueingEvaluator evaluator(&cap_tracker, config);

  std::vector<page_content_annotations::Category> travel_highest = {
      {.category_type = page_content_annotations::CategoryType::kEducation,
       .score = 0.60f},
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.75f},
      {.category_type = page_content_annotations::CategoryType::kTravel,
       .score = 0.90f},
  };
  ContextualCueingEvaluator::EvaluationResult travel_result =
      evaluator.EvaluateCategoryScores(travel_highest);
  EXPECT_TRUE(travel_result.is_eligible());
  ASSERT_TRUE(travel_result.top_category.has_value());
  EXPECT_EQ(travel_result.top_category->category_type,
            page_content_annotations::CategoryType::kTravel);
  EXPECT_FLOAT_EQ(travel_result.top_category->score, 0.90f);

  std::vector<page_content_annotations::Category> shopping_highest = {
      {.category_type = page_content_annotations::CategoryType::kTravel,
       .score = 0.70f},
      {.category_type = page_content_annotations::CategoryType::kShopping,
       .score = 0.85f},
      {.category_type = page_content_annotations::CategoryType::kEducation,
       .score = 0.65f},
  };
  ContextualCueingEvaluator::EvaluationResult shopping_result =
      evaluator.EvaluateCategoryScores(shopping_highest);
  EXPECT_TRUE(shopping_result.is_eligible());
  ASSERT_TRUE(shopping_result.top_category.has_value());
  EXPECT_EQ(shopping_result.top_category->category_type,
            page_content_annotations::CategoryType::kShopping);
  EXPECT_FLOAT_EQ(shopping_result.top_category->score, 0.85f);
}

}  // namespace contextual_cueing
