// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/composite_selection_classifier.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/features.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/test/bind.h"
#include "base/test/icu_test_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/text_selection/features.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/range/range.h"

namespace text_selection {
namespace {

using ::testing::ElementsAre;
using ::testing::Optional;

struct FakeDetectorRecord {
  std::u16string surrounding_text;
  base::flat_set<SelectionCategory> eligible_categories;
  std::string region_code;
};

class SyncFakeDetector : public SelectionDetector {
 public:
  SyncFakeDetector(base::flat_set<SelectionCategory> supported_categories,
                   std::vector<DetectedSpan> spans,
                   std::vector<FakeDetectorRecord>* records = nullptr)
      : supported_categories_(std::move(supported_categories)),
        spans_(std::move(spans)),
        records_(records) {}

  base::flat_set<SelectionCategory> GetSupportedCategories() const override {
    return supported_categories_;
  }

  void Detect(std::u16string_view surrounding_text,
              const base::flat_set<SelectionCategory>& eligible_categories,
              std::string_view default_region_code,
              DetectCallback callback) override {
    if (records_) {
      records_->push_back({std::u16string(surrounding_text),
                           eligible_categories,
                           std::string(default_region_code)});
    }
    std::move(callback).Run(spans_);
  }

 private:
  base::flat_set<SelectionCategory> supported_categories_;
  std::vector<DetectedSpan> spans_;
  raw_ptr<std::vector<FakeDetectorRecord>> records_;
};

class AsyncFakeDetector : public SelectionDetector {
 public:
  AsyncFakeDetector(base::flat_set<SelectionCategory> supported_categories,
                    std::vector<DetectCallback>& pending_callbacks,
                    std::vector<FakeDetectorRecord>* records = nullptr)
      : supported_categories_(std::move(supported_categories)),
        pending_callbacks_(pending_callbacks),
        records_(records) {}

  base::flat_set<SelectionCategory> GetSupportedCategories() const override {
    return supported_categories_;
  }

  void Detect(std::u16string_view surrounding_text,
              const base::flat_set<SelectionCategory>& eligible_categories,
              std::string_view default_region_code,
              DetectCallback callback) override {
    if (records_) {
      records_->push_back({std::u16string(surrounding_text),
                           eligible_categories,
                           std::string(default_region_code)});
    }
    pending_callbacks_->push_back(std::move(callback));
  }

 private:
  base::flat_set<SelectionCategory> supported_categories_;
  const raw_ref<std::vector<DetectCallback>> pending_callbacks_;
  raw_ptr<std::vector<FakeDetectorRecord>> records_;
};

TEST(CompositeSelectionClassifierTest,
     SkipsIneligibleDetectorsAndPassesFilteredCategoriesAndRegion) {
  std::vector<FakeDetectorRecord> multi_records;
  std::vector<FakeDetectorRecord> address_records;

  const DetectedSpan unit_span(gfx::Range(11, 16),
                               MeasurementUnitData{u"356°F"});

  std::vector<std::unique_ptr<SelectionDetector>> detectors;
  detectors.push_back(std::make_unique<SyncFakeDetector>(
      base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone,
                                        SelectionCategory::kMeasurementUnit},
      std::vector<DetectedSpan>{unit_span}, &multi_records));
  detectors.push_back(std::make_unique<SyncFakeDetector>(
      base::flat_set<SelectionCategory>{SelectionCategory::kStreetAddress},
      std::vector<DetectedSpan>{}, &address_records));

  CompositeSelectionClassifier classifier(std::move(detectors));

  bool callback_invoked = false;
  std::optional<ClassifiedSelection> result;
  classifier.ClassifySelection(
      u"Preheat to 180°C now", gfx::Range(11, 16),
      {SelectionCategory::kMeasurementUnit}, "DE",
      base::BindLambdaForTesting(
          [&](std::optional<ClassifiedSelection> selection) {
            callback_invoked = true;
            result = std::move(selection);
          }));

  EXPECT_TRUE(callback_invoked);
  EXPECT_TRUE(address_records.empty());
  ASSERT_EQ(multi_records.size(), 1u);
  EXPECT_EQ(multi_records[0].surrounding_text, u"Preheat to 180°C now");
  EXPECT_THAT(multi_records[0].eligible_categories,
              ElementsAre(SelectionCategory::kMeasurementUnit));
  EXPECT_EQ(multi_records[0].region_code, "DE");
  EXPECT_THAT(result, Optional(ClassifiedSelection(
                          u"180°C", MeasurementUnitData{u"356°F"})));
}

TEST(CompositeSelectionClassifierTest,
     DropsSpansWithIneligibleCategoriesReturnedByDetector) {
  // Detector emits a higher-priority kForeignTimezone span alongside a
  // kMeasurementUnit span even though only kMeasurementUnit is eligible.
  const base::Time kTestUtc = base::Time::FromSecondsSinceUnixEpoch(1768485600);
  const DetectedSpan ineligible_tz_span(gfx::Range(0, 5),
                                        ForeignTimezoneData{kTestUtc});
  const DetectedSpan eligible_unit_span(gfx::Range(0, 5),
                                        MeasurementUnitData{u"356°F"});

  std::vector<std::unique_ptr<SelectionDetector>> detectors;
  detectors.push_back(std::make_unique<SyncFakeDetector>(
      base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone,
                                        SelectionCategory::kMeasurementUnit},
      std::vector<DetectedSpan>{ineligible_tz_span, eligible_unit_span}));

  CompositeSelectionClassifier classifier(std::move(detectors));

  std::optional<ClassifiedSelection> result;
  classifier.ClassifySelection(
      u"180°C", gfx::Range(0, 5), {SelectionCategory::kMeasurementUnit}, "US",
      base::BindLambdaForTesting(
          [&](std::optional<ClassifiedSelection> selection) {
            result = std::move(selection);
          }));
  EXPECT_THAT(result, Optional(ClassifiedSelection(
                          u"180°C", MeasurementUnitData{u"356°F"})));

  // When a detector returns only an ineligible category, result is nullopt.
  std::vector<std::unique_ptr<SelectionDetector>> only_ineligible_detectors;
  only_ineligible_detectors.push_back(std::make_unique<SyncFakeDetector>(
      base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone,
                                        SelectionCategory::kMeasurementUnit},
      std::vector<DetectedSpan>{ineligible_tz_span}));
  CompositeSelectionClassifier strict_classifier(
      std::move(only_ineligible_detectors));

  bool strict_called = false;
  std::optional<ClassifiedSelection> strict_result;
  strict_classifier.ClassifySelection(
      u"180°C", gfx::Range(0, 5), {SelectionCategory::kMeasurementUnit}, "US",
      base::BindLambdaForTesting(
          [&](std::optional<ClassifiedSelection> selection) {
            strict_called = true;
            strict_result = std::move(selection);
          }));
  EXPECT_TRUE(strict_called);
  EXPECT_EQ(strict_result, std::nullopt);
}

TEST(CompositeSelectionClassifierTest,
     MergesSyncAndAsyncDetectorsAndOwnsSurroundingTextAcrossAsyncHop) {
  std::vector<SelectionDetector::DetectCallback> async_callbacks;
  const base::Time kTestUtc = base::Time::FromSecondsSinceUnixEpoch(1768485600);

  const DetectedSpan sync_addr_span(gfx::Range(11, 16),
                                    StreetAddressData{"addr"});
  const DetectedSpan async_tz_span(gfx::Range(11, 16),
                                   ForeignTimezoneData{kTestUtc});

  std::vector<std::unique_ptr<SelectionDetector>> detectors;
  detectors.push_back(std::make_unique<SyncFakeDetector>(
      base::flat_set<SelectionCategory>{SelectionCategory::kStreetAddress},
      std::vector<DetectedSpan>{sync_addr_span}));
  detectors.push_back(std::make_unique<AsyncFakeDetector>(
      base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone},
      async_callbacks));

  CompositeSelectionClassifier classifier(std::move(detectors));

  bool callback_invoked = false;
  std::optional<ClassifiedSelection> result;
  {
    // Destroy the caller's surrounding_text buffer before the async detector
    // completes to verify the classifier owns its copy for SelectBestSpan.
    std::u16string transient_text = u"Meeting at 3pmET now";
    classifier.ClassifySelection(
        transient_text, gfx::Range(11, 16),
        {SelectionCategory::kStreetAddress,
         SelectionCategory::kForeignTimezone},
        "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              callback_invoked = true;
              result = std::move(selection);
            }));
  }

  // Must wait for the pending async detector before invoking callback.
  EXPECT_FALSE(callback_invoked);
  ASSERT_EQ(async_callbacks.size(), 1u);

  std::move(async_callbacks[0]).Run({async_tz_span});

  EXPECT_TRUE(callback_invoked);
  // kForeignTimezone beats kStreetAddress on equal overlap, and matched_text
  // is sliced from the classifier's owned copy of surrounding_text.
  EXPECT_THAT(result, Optional(ClassifiedSelection(
                          u"3pmET", ForeignTimezoneData{kTestUtc})));
}

TEST(CompositeSelectionClassifierTest,
     CompletesWhenDetectorDropsCallbackWithoutInvokingIt) {
  class DroppingDetector : public SelectionDetector {
   public:
    base::flat_set<SelectionCategory> GetSupportedCategories() const override {
      return {SelectionCategory::kForeignTimezone};
    }

    void Detect(std::u16string_view surrounding_text,
                const base::flat_set<SelectionCategory>& eligible_categories,
                std::string_view default_region_code,
                DetectCallback callback) override {
      // Intentionally drop `callback` without invoking it.
    }
  };

  const DetectedSpan unit_span(gfx::Range(0, 5), MeasurementUnitData{u"356°F"});

  // Synchronous drop inside Detect().
  {
    std::vector<std::unique_ptr<SelectionDetector>> detectors;
    detectors.push_back(std::make_unique<DroppingDetector>());
    detectors.push_back(std::make_unique<SyncFakeDetector>(
        base::flat_set<SelectionCategory>{SelectionCategory::kMeasurementUnit},
        std::vector<DetectedSpan>{unit_span}));

    CompositeSelectionClassifier classifier(std::move(detectors));

    bool callback_invoked = false;
    std::optional<ClassifiedSelection> result;
    classifier.ClassifySelection(
        u"180°C", gfx::Range(0, 5),
        {SelectionCategory::kForeignTimezone,
         SelectionCategory::kMeasurementUnit},
        "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              callback_invoked = true;
              result = std::move(selection);
            }));

    EXPECT_TRUE(callback_invoked);
    EXPECT_THAT(result, Optional(ClassifiedSelection(
                            u"180°C", MeasurementUnitData{u"356°F"})));
  }

  // Asynchronous drop after ClassifySelection() returns: destroying the
  // stored DetectCallback itself drives the barrier to completion.
  {
    std::vector<SelectionDetector::DetectCallback> async_callbacks;
    std::vector<std::unique_ptr<SelectionDetector>> detectors;
    detectors.push_back(std::make_unique<AsyncFakeDetector>(
        base::flat_set<SelectionCategory>{SelectionCategory::kForeignTimezone},
        async_callbacks));
    detectors.push_back(std::make_unique<SyncFakeDetector>(
        base::flat_set<SelectionCategory>{SelectionCategory::kMeasurementUnit},
        std::vector<DetectedSpan>{unit_span}));

    CompositeSelectionClassifier classifier(std::move(detectors));

    bool callback_invoked = false;
    std::optional<ClassifiedSelection> result;
    classifier.ClassifySelection(
        u"180°C", gfx::Range(0, 5),
        {SelectionCategory::kForeignTimezone,
         SelectionCategory::kMeasurementUnit},
        "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              callback_invoked = true;
              result = std::move(selection);
            }));

    EXPECT_FALSE(callback_invoked);
    ASSERT_EQ(async_callbacks.size(), 1u);

    async_callbacks.clear();
    EXPECT_TRUE(callback_invoked);
    EXPECT_THAT(result, Optional(ClassifiedSelection(
                            u"180°C", MeasurementUnitData{u"356°F"})));
  }
}

TEST(CompositeSelectionClassifierTest,
     HandlesConcurrentRequestsWithOutOfOrderAsyncCompletion) {
  std::vector<SelectionDetector::DetectCallback> async_callbacks;
  const base::Time kTestUtc = base::Time::FromSecondsSinceUnixEpoch(1768485600);

  std::vector<std::unique_ptr<SelectionDetector>> detectors;
  detectors.push_back(std::make_unique<AsyncFakeDetector>(
      base::flat_set<SelectionCategory>{SelectionCategory::kMeasurementUnit,
                                        SelectionCategory::kForeignTimezone},
      async_callbacks));

  CompositeSelectionClassifier classifier(std::move(detectors));

  std::optional<ClassifiedSelection> first_result;
  std::optional<ClassifiedSelection> second_result;
  classifier.ClassifySelection(
      u"Preheat 180°C", gfx::Range(8, 13),
      {SelectionCategory::kMeasurementUnit}, "US",
      base::BindLambdaForTesting(
          [&](std::optional<ClassifiedSelection> selection) {
            first_result = std::move(selection);
          }));
  classifier.ClassifySelection(
      u"Call at 3pm CET", gfx::Range(8, 15),
      {SelectionCategory::kForeignTimezone}, "US",
      base::BindLambdaForTesting(
          [&](std::optional<ClassifiedSelection> selection) {
            second_result = std::move(selection);
          }));

  ASSERT_EQ(async_callbacks.size(), 2u);

  // Resolve the second request before the first.
  const ClassifiedSelection expected_second(
      u"3pm CET", ForeignTimezoneData{kTestUtc, /*local_day_offset=*/-1});
  std::move(async_callbacks[1])
      .Run({DetectedSpan(
          gfx::Range(8, 15),
          ForeignTimezoneData{kTestUtc, /*local_day_offset=*/-1})});
  EXPECT_THAT(second_result, Optional(expected_second));
  EXPECT_EQ(first_result, std::nullopt);

  const ClassifiedSelection expected_first(u"180°C",
                                           MeasurementUnitData{u"356°F"});
  std::move(async_callbacks[0])
      .Run({DetectedSpan(gfx::Range(8, 13), MeasurementUnitData{u"356°F"})});
  EXPECT_THAT(first_result, Optional(expected_first));
}

TEST(CompositeSelectionClassifierTest,
     CancelsPendingCallbackWhenDestroyedMidFlight) {
  // Case 1: Callback stored externally completes after classifier destruction.
  {
    std::vector<SelectionDetector::DetectCallback> async_callbacks;

    std::vector<std::unique_ptr<SelectionDetector>> detectors;
    detectors.push_back(std::make_unique<AsyncFakeDetector>(
        base::flat_set<SelectionCategory>{SelectionCategory::kStreetAddress},
        async_callbacks));

    auto classifier =
        std::make_unique<CompositeSelectionClassifier>(std::move(detectors));

    bool callback_invoked = false;
    classifier->ClassifySelection(
        u"1600 Amphitheatre Pkwy", gfx::Range(0, 22),
        {SelectionCategory::kStreetAddress}, "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              callback_invoked = true;
            }));

    ASSERT_EQ(async_callbacks.size(), 1u);
    classifier.reset();

    // Completing the orphaned detector callback after destruction must be a
    // safe no-op and must not invoke the caller's callback.
    std::move(async_callbacks[0])
        .Run({DetectedSpan(gfx::Range(0, 22),
                           StreetAddressData{"1600 Amphitheatre Pkwy"})});
    EXPECT_FALSE(callback_invoked);
  }

  // Case 2: Detector owns its pending DetectCallback as a member, so
  // destroying `classifier` destroys the callback and triggers its fallback
  // runner during `~CompositeSelectionClassifier()`. `weak_factory_` must
  // already be invalidated so the caller's callback is not invoked.
  {
    class OwningAsyncDetector : public SelectionDetector {
     public:
      base::flat_set<SelectionCategory> GetSupportedCategories()
          const override {
        return {SelectionCategory::kStreetAddress};
      }

      void Detect(std::u16string_view surrounding_text,
                  const base::flat_set<SelectionCategory>& eligible_categories,
                  std::string_view default_region_code,
                  DetectCallback callback) override {
        pending_callback_ = std::move(callback);
      }

     private:
      DetectCallback pending_callback_;
    };

    std::vector<std::unique_ptr<SelectionDetector>> detectors;
    detectors.push_back(std::make_unique<OwningAsyncDetector>());
    auto classifier =
        std::make_unique<CompositeSelectionClassifier>(std::move(detectors));

    bool callback_invoked = false;
    classifier->ClassifySelection(
        u"1600 Amphitheatre Pkwy", gfx::Range(0, 22),
        {SelectionCategory::kStreetAddress}, "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              callback_invoked = true;
            }));

    classifier.reset();
    EXPECT_FALSE(callback_invoked);
  }
}

TEST(CompositeSelectionClassifierTest,
     ShortCircuitsOnMalformedRangeOrNoEligibleDetectors) {
  std::vector<FakeDetectorRecord> records;
  std::vector<std::unique_ptr<SelectionDetector>> detectors;
  detectors.push_back(std::make_unique<SyncFakeDetector>(
      base::flat_set<SelectionCategory>{SelectionCategory::kMeasurementUnit},
      std::vector<DetectedSpan>{
          DetectedSpan(gfx::Range(0, 5), MeasurementUnitData{u"356°F"})},
      &records));

  CompositeSelectionClassifier classifier(std::move(detectors));

  struct Case {
    const char* name;
    std::u16string text;
    gfx::Range range;
    base::flat_set<SelectionCategory> categories;
  };
  const Case cases[] = {
      {"InvalidRange",
       u"180°C",
       gfx::Range::InvalidRange(),
       {SelectionCategory::kMeasurementUnit}},
      {"EmptyRange",
       u"180°C",
       gfx::Range(2, 2),
       {SelectionCategory::kMeasurementUnit}},
      {"ReversedRange",
       u"180°C",
       gfx::Range(4, 1),
       {SelectionCategory::kMeasurementUnit}},
      {"OutOfBoundsRange",
       u"180°C",
       gfx::Range(0, 6),
       {SelectionCategory::kMeasurementUnit}},
      {"EmptyCategories", u"180°C", gfx::Range(0, 5), {}},
      {"NoMatchingDetector",
       u"180°C",
       gfx::Range(0, 5),
       {SelectionCategory::kStreetAddress}},
  };

  for (const auto& tc : cases) {
    SCOPED_TRACE(tc.name);
    bool called = false;
    std::optional<ClassifiedSelection> result;
    classifier.ClassifySelection(
        tc.text, tc.range, tc.categories, "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              called = true;
              result = std::move(selection);
            }));
    EXPECT_TRUE(called);
    EXPECT_EQ(result, std::nullopt);
  }
  EXPECT_TRUE(records.empty());

  // Classifier with zero registered detectors immediately returns nullopt.
  CompositeSelectionClassifier empty_classifier({});
  bool empty_called = false;
  std::optional<ClassifiedSelection> empty_result;
  empty_classifier.ClassifySelection(
      u"180°C", gfx::Range(0, 5), {SelectionCategory::kMeasurementUnit}, "US",
      base::BindLambdaForTesting(
          [&](std::optional<ClassifiedSelection> selection) {
            empty_called = true;
            empty_result = std::move(selection);
          }));
  EXPECT_TRUE(empty_called);
  EXPECT_EQ(empty_result, std::nullopt);
}

TEST(CompositeSelectionClassifierTest,
     AppliesMaxExtraSelectionCharsFeatureParamAndClampsNegative) {
  auto classify_text = [](const std::u16string& text) {
    const size_t pos = text.find(u"180°C");
    CHECK_NE(pos, std::u16string::npos);
    std::vector<std::unique_ptr<SelectionDetector>> detectors;
    detectors.push_back(std::make_unique<SyncFakeDetector>(
        base::flat_set<SelectionCategory>{SelectionCategory::kMeasurementUnit},
        std::vector<DetectedSpan>{DetectedSpan(
            gfx::Range(pos, pos + 5), MeasurementUnitData{u"356°F"})}));
    CompositeSelectionClassifier classifier(std::move(detectors));
    std::optional<ClassifiedSelection> result;
    classifier.ClassifySelection(
        text, gfx::Range(0, text.size()), {SelectionCategory::kMeasurementUnit},
        "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              result = std::move(selection);
            }));
    return result;
  };

  // Default value (15) when enabled without override and when disabled.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kTextSelectionActions, {});
    EXPECT_TRUE(classify_text(u"abcdefghijklmno 180°C").has_value());
    EXPECT_FALSE(classify_text(u"abcdefghijklmnop 180°C").has_value());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({}, {features::kTextSelectionActions,
                                       base::features::kFeatureParamWithCache});
    EXPECT_TRUE(classify_text(u"abcdefghijklmno 180°C").has_value());
    EXPECT_FALSE(classify_text(u"abcdefghijklmnop 180°C").has_value());
  }
  // Non-default positive param override is respected.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kTextSelectionActions,
        {{features::kMaxExtraSelectionChars.name, "4"}});
    EXPECT_TRUE(classify_text(u"Bake 180°C").has_value());
    EXPECT_FALSE(classify_text(u"Baked 180°C").has_value());
  }
  // Negative param value clamps to 0.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kTextSelectionActions,
        {{features::kMaxExtraSelectionChars.name, "-5"}});
    EXPECT_TRUE(classify_text(u"180°C").has_value());
    EXPECT_FALSE(classify_text(u"a 180°C").has_value());
  }
}

TEST(CompositeSelectionClassifierTest,
     HandlesReEntrantDestructionInsideSynchronousCallback) {
  const DetectedSpan unit_span(gfx::Range(0, 5), MeasurementUnitData{u"356°F"});

  // Verifies the detector stays alive until after its own Detect() frame
  // returns, even when the caller destroys the classifier synchronously inside
  // ClassifyCallback.
  class PostRunCheckingSyncDetector : public SelectionDetector {
   public:
    PostRunCheckingSyncDetector(std::vector<DetectedSpan> spans,
                                bool& destroyed_during_detect)
        : spans_(std::move(spans)),
          destroyed_during_detect_(destroyed_during_detect) {}

    ~PostRunCheckingSyncDetector() override {
      if (in_detect_) {
        *destroyed_during_detect_ = true;
      }
    }

    base::flat_set<SelectionCategory> GetSupportedCategories() const override {
      return {SelectionCategory::kMeasurementUnit};
    }

    void Detect(std::u16string_view surrounding_text,
                const base::flat_set<SelectionCategory>& eligible_categories,
                std::string_view default_region_code,
                DetectCallback callback) override {
      in_detect_ = true;
      std::move(callback).Run(spans_);
      in_detect_ = false;
    }

   private:
    std::vector<DetectedSpan> spans_;
    bool in_detect_ = false;
    const raw_ref<bool> destroyed_during_detect_;
  };

  bool first_destroyed_during_detect = false;
  bool second_destroyed_during_detect = false;
  std::vector<std::unique_ptr<SelectionDetector>> detectors;
  detectors.push_back(std::make_unique<PostRunCheckingSyncDetector>(
      std::vector<DetectedSpan>{unit_span}, first_destroyed_during_detect));
  detectors.push_back(std::make_unique<PostRunCheckingSyncDetector>(
      std::vector<DetectedSpan>{}, second_destroyed_during_detect));

  auto classifier =
      std::make_unique<CompositeSelectionClassifier>(std::move(detectors));

  std::optional<ClassifiedSelection> result;
  classifier->ClassifySelection(
      u"180°C", gfx::Range(0, 5), {SelectionCategory::kMeasurementUnit}, "US",
      base::BindLambdaForTesting(
          [&](std::optional<ClassifiedSelection> selection) {
            result = std::move(selection);
            classifier.reset();
          }));

  EXPECT_EQ(classifier, nullptr);
  EXPECT_FALSE(first_destroyed_during_detect);
  EXPECT_FALSE(second_destroyed_during_detect);
  EXPECT_THAT(result, Optional(ClassifiedSelection(
                          u"180°C", MeasurementUnitData{u"356°F"})));
}

TEST(
    CompositeSelectionClassifierTest,
    StopsFanOutWhenPriorRequestDestroysClassifierAndPreservesInputsOnMutation) {
  // Detector 0 stores the first request's callback, then on the second request
  // synchronously resolves the first request before returning.
  class PriorResolvingDetector : public SelectionDetector {
   public:
    base::flat_set<SelectionCategory> GetSupportedCategories() const override {
      return {SelectionCategory::kMeasurementUnit};
    }

    void Detect(std::u16string_view surrounding_text,
                const base::flat_set<SelectionCategory>& eligible_categories,
                std::string_view default_region_code,
                DetectCallback callback) override {
      if (!prior_callback_) {
        prior_callback_ = std::move(callback);
        return;
      }
      DetectCallback prior = std::move(prior_callback_);
      std::move(prior).Run({});
      std::move(callback).Run({});
    }

   private:
    DetectCallback prior_callback_;
  };

  // Case 1: Prior callback destroys the classifier mid-loop -> detector 1 is
  // not invoked for the second request.
  {
    std::vector<FakeDetectorRecord> second_detector_records;
    std::vector<std::unique_ptr<SelectionDetector>> detectors;
    detectors.push_back(std::make_unique<PriorResolvingDetector>());
    detectors.push_back(std::make_unique<SyncFakeDetector>(
        base::flat_set<SelectionCategory>{SelectionCategory::kMeasurementUnit},
        std::vector<DetectedSpan>{}, &second_detector_records));

    auto classifier =
        std::make_unique<CompositeSelectionClassifier>(std::move(detectors));

    bool first_callback_invoked = false;
    classifier->ClassifySelection(
        u"180°C", gfx::Range(0, 5), {SelectionCategory::kMeasurementUnit}, "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              first_callback_invoked = true;
              classifier.reset();
            }));
    EXPECT_FALSE(first_callback_invoked);
    EXPECT_EQ(second_detector_records.size(), 1u);

    bool second_callback_invoked = false;
    classifier->ClassifySelection(
        u"200°C", gfx::Range(0, 5), {SelectionCategory::kMeasurementUnit}, "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              second_callback_invoked = true;
            }));

    EXPECT_TRUE(first_callback_invoked);
    EXPECT_EQ(classifier, nullptr);
    EXPECT_FALSE(second_callback_invoked);
    EXPECT_EQ(second_detector_records.size(), 1u);
  }

  // Case 2: Prior callback mutates/clears the caller's input buffers mid-loop
  // without destroying `classifier` -> detector 1 still receives the original
  // surrounding text and region code.
  {
    std::vector<FakeDetectorRecord> second_detector_records;
    std::vector<std::unique_ptr<SelectionDetector>> detectors;
    detectors.push_back(std::make_unique<PriorResolvingDetector>());
    detectors.push_back(std::make_unique<SyncFakeDetector>(
        base::flat_set<SelectionCategory>{SelectionCategory::kMeasurementUnit},
        std::vector<DetectedSpan>{}, &second_detector_records));

    CompositeSelectionClassifier classifier(std::move(detectors));

    std::u16string caller_text = u"200°C";
    std::string caller_region = "DE";
    classifier.ClassifySelection(
        u"180°C", gfx::Range(0, 5), {SelectionCategory::kMeasurementUnit}, "US",
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              caller_text.assign(1024, u'X');
              caller_text.clear();
              caller_region.assign(1024, 'Z');
              caller_region.clear();
            }));
    ASSERT_EQ(second_detector_records.size(), 1u);

    bool second_callback_invoked = false;
    classifier.ClassifySelection(
        caller_text, gfx::Range(0, 5), {SelectionCategory::kMeasurementUnit},
        caller_region,
        base::BindLambdaForTesting(
            [&](std::optional<ClassifiedSelection> selection) {
              second_callback_invoked = true;
            }));

    EXPECT_TRUE(second_callback_invoked);
    ASSERT_EQ(second_detector_records.size(), 2u);
    EXPECT_EQ(second_detector_records[1].surrounding_text, u"200°C");
    EXPECT_EQ(second_detector_records[1].region_code, "DE");
  }
}

TEST(CompositeSelectionClassifierTest,
     CreateDefaultClassifiesAndSnapsForeignTimezones) {
  base::test::ScopedRestoreDefaultTimezone scoped_tz("America/Los_Angeles");
  std::unique_ptr<CompositeSelectionClassifier> classifier =
      CompositeSelectionClassifier::CreateDefault();

  // Clipped highlight ("3:00 PM CE") with a preceding label ("Time: ") snaps
  // to "3:00 PM CET" and normalizes to UTC (14:00:00Z) end-to-end.
  const std::u16string text = u"Time: 3:00 PM CET tomorrow";
  std::optional<ClassifiedSelection> result;
  classifier->ClassifySelection(
      text, gfx::Range(0, 16), {SelectionCategory::kForeignTimezone}, "US",
      base::BindLambdaForTesting(
          [&](std::optional<ClassifiedSelection> selection) {
            result = std::move(selection);
          }));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->category(), SelectionCategory::kForeignTimezone);
  EXPECT_EQ(result->matched_text, u"3:00 PM CET");
  const auto* tz_data = std::get_if<ForeignTimezoneData>(&result->payload);
  ASSERT_NE(tz_data, nullptr);
  base::Time::Exploded utc_exploded = {};
  tz_data->utc_time.UTCExplode(&utc_exploded);
  EXPECT_EQ(utc_exploded.hour, 14);
  EXPECT_EQ(utc_exploded.minute, 0);
  EXPECT_EQ(utc_exploded.second, 0);
  EXPECT_EQ(tz_data->local_day_offset, 0);

  // Ineligible category skips `ForeignTimezoneDetector` and yields
  // `std::nullopt`.
  bool ineligible_called = false;
  std::optional<ClassifiedSelection> ineligible_result;
  classifier->ClassifySelection(
      text, gfx::Range(0, 16), {SelectionCategory::kMeasurementUnit}, "US",
      base::BindLambdaForTesting(
          [&](std::optional<ClassifiedSelection> selection) {
            ineligible_called = true;
            ineligible_result = std::move(selection);
          }));
  EXPECT_TRUE(ineligible_called);
  EXPECT_EQ(ineligible_result, std::nullopt);
}

}  // namespace
}  // namespace text_selection
