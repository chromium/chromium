// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/selection_span_selector.h"

#include <stddef.h>

#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/range/range.h"

namespace text_selection {
namespace {

using ::testing::Optional;

constexpr size_t kDefaultMaxExtraChars = 15;

DetectedSpan MakeSpan(std::u16string_view surrounding_text,
                      std::u16string_view substring,
                      SelectionCategory category,
                      std::string normalized_value) {
  const size_t pos = surrounding_text.find(substring);
  CHECK_NE(pos, std::u16string_view::npos);
  return DetectedSpan(gfx::Range(pos, pos + substring.size()), category,
                      std::move(normalized_value));
}

TEST(SelectionSpanSelectorTest,
     SelectBestSpanSnapsClippedBoundariesWithinTwoCodeUnits) {
  const std::u16string text = u"Preheat to 180°C now";
  const size_t ent_start = text.find(u"180°C");
  const size_t ent_end = ent_start + 5;
  const std::vector<DetectedSpan> candidates = {
      MakeSpan(text, u"180°C", SelectionCategory::kMeasurementUnit, "356°F"),
  };

  struct TestCase {
    const char* name;
    size_t sel_start;
    size_t sel_end;
    bool should_match;
  };
  const TestCase cases[] = {
      {"ExactMatch", ent_start, ent_end, true},
      {"Clipped1Trailing", ent_start, ent_end - 1, true},
      {"Clipped2Trailing", ent_start, ent_end - 2, true},
      {"Clipped1Leading", ent_start + 1, ent_end, true},
      {"Clipped2Leading", ent_start + 2, ent_end, true},
      {"Clipped2BothEnds", ent_start + 2, ent_end - 2, true},
      {"Clipped3TrailingRejected", ent_start, ent_end - 3, false},
      {"Clipped3LeadingRejected", ent_start + 3, ent_end, false},
      {"NonOverlappingNearbyRejected", 0, 7, false},
  };

  for (const auto& tc : cases) {
    SCOPED_TRACE(tc.name);
    const std::optional<ClassifiedSelection> result =
        SelectBestSpan(text, gfx::Range(tc.sel_start, tc.sel_end), candidates,
                       kDefaultMaxExtraChars);
    if (tc.should_match) {
      EXPECT_THAT(result,
                  Optional(ClassifiedSelection(
                      SelectionCategory::kMeasurementUnit, u"180°C", "356°F")));
    } else {
      EXPECT_EQ(result, std::nullopt);
    }
  }
}

TEST(SelectionSpanSelectorTest,
     SelectBestSpanEnforcesLeewayAndWholeWordLabelPrefix) {
  struct TestCase {
    const char* name;
    std::u16string surrounding;
    std::u16string selection;
    std::u16string entity;
    size_t max_extra;
    bool should_match;
  };
  const TestCase cases[] = {
      {"DefaultLimitAtBoundaryPasses", u"abcdefghijklmno 180°C",
       u"abcdefghijklmno 180°C", u"180°C", 15, true},
      {"DefaultLimitOverBoundaryRejected", u"abcdefghijklmnop 180°C",
       u"abcdefghijklmnop 180°C", u"180°C", 15, false},
      {"ExactLabelPrefixStripped", u"Temperature: 180°C", u"Temperature: 180°C",
       u"180°C", 0, true},
      {"NonZeroSelStartWithLeftFillerBoundaryStripped", u"foo time: 3pm",
       u"time: 3pm", u"3pm", 0, true},
      {"UnicodeDashAndQuotesIgnored", u"Temp \u2014 \u201C180°C\u201D",
       u"Temp \u2014 \u201C180°C\u201D", u"180°C", 0, true},
      {"UnicodeEnDashAndSingleQuotesIgnored", u"Temp \u2013 \u2018180°C\u2019",
       u"Temp \u2013 \u2018180°C\u2019", u"180°C", 0, true},
      {"LabelBeforeNegativeEntityStripped", u"temp-10°C", u"temp-10°C",
       u"-10°C", 0, true},
      {"GluedLabelWithoutBoundaryNotStripped", u"temp180°C", u"temp180°C",
       u"180°C", 0, false},
      {"MidWordSelectionLeftBoundaryNotStripped", u"overtime 180°C",
       u"time 180°C", u"180°C", 0, false},
      {"WholeWordBoundaryPreventsPartialStrip", u"Temporary: 180°C",
       u"Temporary: 180°C", u"180°C", 5, false},
      {"EarlierLabelWordInSentenceNotStripped", u"Time to bake at 180°C",
       u"Time to bake at 180°C", u"180°C", 5, false},
      {"PrefixAtExactLimitPasses", u"Bake 180°C!", u"Bake 180°C!", u"180°C", 4,
       true},
      {"PrefixOverLimitRejected", u"Baked 180°C!", u"Baked 180°C!", u"180°C", 4,
       false},
      {"SuffixAtExactLimitPasses", u"180°C bake", u"180°C bake", u"180°C", 4,
       true},
      {"SuffixOverLimitRejected", u"180°C baked", u"180°C baked", u"180°C", 4,
       false},
      {"CombinedPrefixAndSuffixAtExactLimitPasses", u"Bake 180°C now",
       u"Bake 180°C now", u"180°C", 7, true},
      {"CombinedPrefixAndSuffixOverLimitRejected", u"Bake 180°C now",
       u"Bake 180°C now", u"180°C", 6, false},
      {"SuffixLabelNotStripped", u"180°C Temperature", u"180°C Temperature",
       u"180°C", 5, false},
      {"PrecedingWordPlusMaxLengthLabelAtExactLimitPasses",
       u"Bake Temperature: 180°C", u"Bake Temperature: 180°C", u"180°C", 4,
       true},
      {"PrecedingWordPlusMaxLengthLabelOverLimitRejected",
       u"Baked Temperature: 180°C", u"Baked Temperature: 180°C", u"180°C", 4,
       false},
      {"PrecedingWordPlusLabelCountsPrecedingWordOnly", u"Oven Temp: 180°C",
       u"Oven Temp: 180°C", u"180°C", 4, true},
      {"LongSentenceRejected",
       u"Please preheat the oven to 180°C before baking",
       u"Please preheat the oven to 180°C before baking", u"180°C", 15, false},
      {"MaxSizeTBudgetDoesNotOverflow", u"Bake 180°C", u"Bake 180°C", u"180°C",
       std::numeric_limits<size_t>::max(), true},
  };

  for (const auto& tc : cases) {
    SCOPED_TRACE(tc.name);
    const size_t sel_start = tc.surrounding.find(tc.selection);
    ASSERT_NE(sel_start, std::u16string::npos);
    const std::vector<DetectedSpan> candidates = {
        MakeSpan(tc.surrounding, tc.entity, SelectionCategory::kMeasurementUnit,
                 "356°F"),
    };
    const std::optional<ClassifiedSelection> result = SelectBestSpan(
        tc.surrounding, gfx::Range(sel_start, sel_start + tc.selection.size()),
        candidates, tc.max_extra);
    if (tc.should_match) {
      EXPECT_THAT(result, Optional(ClassifiedSelection(
                              SelectionCategory::kMeasurementUnit, tc.entity,
                              "356°F")));
    } else {
      EXPECT_EQ(result, std::nullopt);
    }
  }
}

TEST(SelectionSpanSelectorTest,
     SelectBestSpanTieBreaksDeterministicallyRegardlessOfOrder) {
  const std::u16string text = u"100 Main St!!";
  const gfx::Range sel(0, 11);

  // Larger overlap wins regardless of input ordering.
  const DetectedSpan short_tz(gfx::Range(0, 6),
                              SelectionCategory::kForeignTimezone, "tz");
  const DetectedSpan long_addr(gfx::Range(0, 11),
                               SelectionCategory::kStreetAddress, "addr");
  const ClassifiedSelection expected_addr(SelectionCategory::kStreetAddress,
                                          u"100 Main St", "addr");
  EXPECT_THAT(
      SelectBestSpan(text, sel, std::vector<DetectedSpan>{short_tz, long_addr},
                     kDefaultMaxExtraChars),
      Optional(expected_addr));
  EXPECT_THAT(
      SelectBestSpan(text, sel, std::vector<DetectedSpan>{long_addr, short_tz},
                     kDefaultMaxExtraChars),
      Optional(expected_addr));

  // Equal overlap breaks ties by enum priority:
  // kForeignTimezone > kMeasurementUnit > kStreetAddress.
  const DetectedSpan equal_addr(gfx::Range(0, 11),
                                SelectionCategory::kStreetAddress, "addr");
  const DetectedSpan equal_unit(gfx::Range(0, 11),
                                SelectionCategory::kMeasurementUnit, "unit");
  const DetectedSpan equal_tz(gfx::Range(0, 11),
                              SelectionCategory::kForeignTimezone, "tz");
  const ClassifiedSelection expected_unit(SelectionCategory::kMeasurementUnit,
                                          u"100 Main St", "unit");
  const ClassifiedSelection expected_tz(SelectionCategory::kForeignTimezone,
                                        u"100 Main St", "tz");

  EXPECT_THAT(SelectBestSpan(text, sel,
                             std::vector<DetectedSpan>{equal_addr, equal_unit},
                             kDefaultMaxExtraChars),
              Optional(expected_unit));
  EXPECT_THAT(SelectBestSpan(text, sel,
                             std::vector<DetectedSpan>{equal_unit, equal_addr},
                             kDefaultMaxExtraChars),
              Optional(expected_unit));
  EXPECT_THAT(SelectBestSpan(
                  text, sel,
                  std::vector<DetectedSpan>{equal_tz, equal_unit, equal_addr},
                  kDefaultMaxExtraChars),
              Optional(expected_tz));

  // Equal overlap and same category prefers fewer clipped code units (exact
  // match [0, 11) beats clipped [0, 13) regardless of candidate order).
  const DetectedSpan clipped_addr(gfx::Range(0, 13),
                                  SelectionCategory::kStreetAddress, "clipped");
  EXPECT_THAT(
      SelectBestSpan(text, sel,
                     std::vector<DetectedSpan>{clipped_addr, equal_addr},
                     kDefaultMaxExtraChars),
      Optional(expected_addr));
  EXPECT_THAT(
      SelectBestSpan(text, sel,
                     std::vector<DetectedSpan>{equal_addr, clipped_addr},
                     kDefaultMaxExtraChars),
      Optional(expected_addr));

  // Tie-breaker 4 (fewer extra non-filler chars) beats tie-breaker 5 (start):
  // in "180°C Temp: 200°C", "200°C" strips "Temp" (5 extra chars) while
  // "180°C" keeps "Temp" + "200°C" (9 extra chars), so "200°C" wins despite
  // its larger start offset.
  {
    const std::u16string multi_text = u"180°C Temp: 200°C";
    const gfx::Range full_sel(0, multi_text.size());
    const DetectedSpan first_temp = MakeSpan(
        multi_text, u"180°C", SelectionCategory::kMeasurementUnit, "356°F");
    const DetectedSpan second_temp = MakeSpan(
        multi_text, u"200°C", SelectionCategory::kMeasurementUnit, "392°F");
    const ClassifiedSelection expected_second(
        SelectionCategory::kMeasurementUnit, u"200°C", "392°F");
    EXPECT_THAT(
        SelectBestSpan(multi_text, full_sel,
                       std::vector<DetectedSpan>{first_temp, second_temp},
                       kDefaultMaxExtraChars),
        Optional(expected_second));
    EXPECT_THAT(
        SelectBestSpan(multi_text, full_sel,
                       std::vector<DetectedSpan>{second_temp, first_temp},
                       kDefaultMaxExtraChars),
        Optional(expected_second));
  }

  // Tie-breaker 5: lexicographically smaller (start, normalized_value)
  // regardless of candidate order.
  {
    const std::u16string pair_text = u"180°C 200°C";
    const gfx::Range pair_sel(0, pair_text.size());
    const DetectedSpan left = MakeSpan(
        pair_text, u"180°C", SelectionCategory::kMeasurementUnit, "356°F");
    const DetectedSpan right = MakeSpan(
        pair_text, u"200°C", SelectionCategory::kMeasurementUnit, "392°F");
    const ClassifiedSelection expected_left(SelectionCategory::kMeasurementUnit,
                                            u"180°C", "356°F");
    EXPECT_THAT(SelectBestSpan(pair_text, pair_sel,
                               std::vector<DetectedSpan>{right, left},
                               kDefaultMaxExtraChars),
                Optional(expected_left));
    EXPECT_THAT(SelectBestSpan(pair_text, pair_sel,
                               std::vector<DetectedSpan>{left, right},
                               kDefaultMaxExtraChars),
                Optional(expected_left));

    const DetectedSpan norm_a(gfx::Range(0, 5),
                              SelectionCategory::kMeasurementUnit, "356°F");
    const DetectedSpan norm_b(gfx::Range(0, 5),
                              SelectionCategory::kMeasurementUnit, "357°F");
    EXPECT_THAT(SelectBestSpan(pair_text, gfx::Range(0, 5),
                               std::vector<DetectedSpan>{norm_b, norm_a},
                               kDefaultMaxExtraChars),
                Optional(expected_left));
    EXPECT_THAT(SelectBestSpan(pair_text, gfx::Range(0, 5),
                               std::vector<DetectedSpan>{norm_a, norm_b},
                               kDefaultMaxExtraChars),
                Optional(expected_left));
  }
}

TEST(SelectionSpanSelectorTest, SelectBestSpanRejectsMalformedRanges) {
  const std::u16string text = u"180°C";
  const DetectedSpan valid_candidate =
      MakeSpan(text, u"180°C", SelectionCategory::kMeasurementUnit, "356°F");
  const ClassifiedSelection expected_valid(SelectionCategory::kMeasurementUnit,
                                           u"180°C", "356°F");

  EXPECT_EQ(SelectBestSpan(text, gfx::Range::InvalidRange(),
                           std::vector<DetectedSpan>{valid_candidate},
                           kDefaultMaxExtraChars),
            std::nullopt);
  EXPECT_EQ(SelectBestSpan(text, gfx::Range(2, 2),
                           std::vector<DetectedSpan>{valid_candidate},
                           kDefaultMaxExtraChars),
            std::nullopt);
  EXPECT_EQ(SelectBestSpan(text, gfx::Range(4, 1),
                           std::vector<DetectedSpan>{valid_candidate},
                           kDefaultMaxExtraChars),
            std::nullopt);
  EXPECT_EQ(SelectBestSpan(text, gfx::Range(0, text.size() + 1),
                           std::vector<DetectedSpan>{valid_candidate},
                           kDefaultMaxExtraChars),
            std::nullopt);

  const std::vector<DetectedSpan> candidates = {
      DetectedSpan(gfx::Range::InvalidRange(), valid_candidate.category,
                   valid_candidate.normalized_value),
      DetectedSpan(gfx::Range(1, 1), valid_candidate.category,
                   valid_candidate.normalized_value),
      DetectedSpan(gfx::Range(4, 1), valid_candidate.category,
                   valid_candidate.normalized_value),
      DetectedSpan(gfx::Range(0, text.size() + 5), valid_candidate.category,
                   valid_candidate.normalized_value),
      valid_candidate,
  };
  EXPECT_THAT(SelectBestSpan(text, gfx::Range(0, text.size()), candidates,
                             kDefaultMaxExtraChars),
              Optional(expected_valid));
}

}  // namespace
}  // namespace text_selection
