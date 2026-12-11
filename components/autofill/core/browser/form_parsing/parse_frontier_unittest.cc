// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/form_parsing/parse_frontier.h"

#include <cstddef>
#include <optional>
#include <vector>

#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

using ::testing::Pair;
using ::testing::UnorderedElementsAre;

std::vector<FormFieldData> CreateFields(size_t count) {
  std::vector<FormFieldData> fields(count);
  for (size_t i = 0; i < count; ++i) {
    fields[i].set_renderer_id(FieldRendererId(i + 1));
  }
  return fields;
}

// Tests that a newly constructed `ParseFrontier` starts with a single empty
// state and returns `std::nullopt` if finalized without any assignments.
TEST(ParseFrontierTest, StartsWithSingleEmptyState) {
  ParseFrontier frontier;
  ASSERT_FALSE(frontier.empty());
  ASSERT_EQ(frontier.states().size(), 1u);
  EXPECT_TRUE(frontier.states()[0].key.contained_types.empty());
  EXPECT_FALSE(frontier.states()[0].key.prev_was_line2);
  EXPECT_DOUBLE_EQ(frontier.states()[0].score, 0.0);
  EXPECT_FALSE(frontier.states()[0].last_step_index.has_value());

  EXPECT_EQ(frontier.BuildBestClassification(), std::nullopt);
}

// Tests that `AdvanceWithSkip()` drops the empty prefix state for an O(1)
// bailout and resets `prev_was_line2` to `false` on non-empty states while
// preserving `contained_types` and `last_step_index`.
TEST(ParseFrontierTest, DropsEmptyStateAndResetsPrevWasLine2OnSkipTransitions) {
  ParseFrontier empty_frontier;
  empty_frontier.AdvanceWithSkip(10.0);
  EXPECT_TRUE(empty_frontier.empty());

  const std::vector<FormFieldData> fields = CreateFields(1);
  ParseFrontier frontier;
  const ParseState initial = frontier.states()[0];
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_LINE2, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.FinishStep();
  ASSERT_EQ(frontier.states().size(), 1u);
  EXPECT_TRUE(frontier.states()[0].key.prev_was_line2);
  const std::optional<size_t> step_before_skip =
      frontier.states()[0].last_step_index;

  frontier.AdvanceWithSkip(10.0);
  ASSERT_EQ(frontier.states().size(), 1u);
  EXPECT_FALSE(frontier.states()[0].key.prev_was_line2);
  EXPECT_DOUBLE_EQ(frontier.states()[0].score, 11.0);
  EXPECT_EQ(frontier.states()[0].last_step_index, step_before_skip);
}

// Tests that `BuildBestClassification()` walks backpointers across interspersed
// and multiple trailing skips to populate `assignments` and sets
// `last_field_index` to the last non-skip assignment's index.
TEST(ParseFrontierTest,
     ReconstructsAssignmentsAndLastFieldIndexViaBackpointers) {
  const std::vector<FormFieldData> fields = CreateFields(5);
  ParseFrontier frontier;
  const ParseState s0 = frontier.states()[0];
  frontier.AddAssignmentTransition(s0, ADDRESS_HOME_LINE1, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.FinishStep();

  // Interspersed skip at field 1.
  frontier.AdvanceWithSkip(10.0);

  const ParseState s2 = frontier.states()[0];
  frontier.AddAssignmentTransition(s2, ADDRESS_HOME_CITY, 1.2, &fields[2],
                                   /*field_index=*/2);
  frontier.FinishStep();

  // Multiple trailing skips at fields 3 and 4 should add to score without
  // advancing `last_field_index` past 2.
  frontier.AdvanceWithSkip(10.0);
  frontier.AdvanceWithSkip(10.0);

  const std::optional<ParseFrontier::Result> result =
      frontier.BuildBestClassification();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->contained_types,
            FieldTypeSet({ADDRESS_HOME_LINE1, ADDRESS_HOME_CITY}));
  EXPECT_DOUBLE_EQ(result->score, 32.2);
  EXPECT_EQ(result->last_field_index, 2u);
  EXPECT_THAT(result->assignments,
              UnorderedElementsAre(Pair(ADDRESS_HOME_LINE1, &fields[0]),
                                   Pair(ADDRESS_HOME_CITY, &fields[2])));
}

// Tests that `MaybeUpdateBest()` and `BuildBestClassification()` reject
// non-positive scores and implausible-only frontiers, rank higher field counts
// ahead of higher scores, and break equal-count ties by score (preserving the
// earlier winner on equal scores).
TEST(ParseFrontierTest,
     RanksCandidatesByFieldCountThenScoreAndRejectsNonPositiveScores) {
  const std::vector<FormFieldData> fields = CreateFields(3);

  // Non-empty states with zero or negative score return `std::nullopt`.
  {
    ParseFrontier frontier;
    const ParseState s0 = frontier.states()[0];
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_CITY, 0.0, &fields[0],
                                     /*field_index=*/0);
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_ZIP, -0.5, &fields[0],
                                     /*field_index=*/0);
    frontier.FinishStep();
    EXPECT_EQ(frontier.BuildBestClassification(), std::nullopt);
  }

  // Implausible-only state submitted at a dead end (leaving an empty frontier)
  // returns `std::nullopt`.
  {
    ParseFrontier frontier;
    const ParseState s0 = frontier.states()[0];
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_HOUSE_NUMBER, 1.1,
                                     &fields[0], /*field_index=*/0);
    frontier.FinishStep();
    frontier.MaybeUpdateBest(frontier.states()[0]);
    frontier.FinishStep();
    ASSERT_TRUE(frontier.empty());
    EXPECT_EQ(frontier.BuildBestClassification(), std::nullopt);
  }

  // Higher `contained_types.size()` beats a higher skip-inflated score.
  {
    ParseFrontier frontier;
    const ParseState s0 = frontier.states()[0];
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_CITY, 1.0, &fields[0],
                                     /*field_index=*/0);
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_ZIP, 1.0, &fields[0],
                                     /*field_index=*/0);
    frontier.FinishStep();

    // `{CITY}` stops after 2 fields with a skip-inflated score of 12.0, while
    // `{ZIP}` reaches 3 fields with score 3.0.
    const ParseState city_state = frontier.states()[0];
    const ParseState zip_state = frontier.states()[1];
    frontier.AddAssignmentTransition(city_state, ADDRESS_HOME_STATE, 11.0,
                                     &fields[1], /*field_index=*/1);
    frontier.AddAssignmentTransition(zip_state, ADDRESS_HOME_STATE, 1.0,
                                     &fields[1], /*field_index=*/1);
    frontier.FinishStep();

    frontier.MaybeUpdateBest(frontier.states()[0]);
    frontier.AddAssignmentTransition(frontier.states()[1], ADDRESS_HOME_COUNTRY,
                                     1.0, &fields[2], /*field_index=*/2);
    frontier.FinishStep();

    const std::optional<ParseFrontier::Result> result =
        frontier.BuildBestClassification();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->contained_types,
              FieldTypeSet({ADDRESS_HOME_ZIP, ADDRESS_HOME_STATE,
                            ADDRESS_HOME_COUNTRY}));
    EXPECT_DOUBLE_EQ(result->score, 3.0);
  }

  // At equal field count, a tied score keeps the earlier winner, whereas a
  // strictly higher score beats an earlier dead-end candidate.
  {
    ParseFrontier frontier;
    const ParseState s0 = frontier.states()[0];
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_CITY, 1.5, &fields[0],
                                     /*field_index=*/0);
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_STATE, 1.5, &fields[0],
                                     /*field_index=*/0);
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_COUNTRY, 1.6, &fields[0],
                                     /*field_index=*/0);
    frontier.FinishStep();

    // Submit `{CITY}` (1.5) and tied `{STATE}` (1.5) first; `{CITY}` must keep
    // the lead on the tie.
    const ParseState country_state = frontier.states()[2];
    frontier.MaybeUpdateBest(frontier.states()[0]);
    frontier.MaybeUpdateBest(frontier.states()[1]);
    frontier.FinishStep();
    const std::optional<ParseFrontier::Result> tied_winner =
        frontier.BuildBestClassification();
    ASSERT_TRUE(tied_winner.has_value());
    EXPECT_EQ(tied_winner->contained_types, FieldTypeSet({ADDRESS_HOME_CITY}));

    // Submitting strictly higher-scoring `{COUNTRY}` (1.6) overrides `{CITY}`.
    frontier.MaybeUpdateBest(country_state);
    const std::optional<ParseFrontier::Result> higher_winner =
        frontier.BuildBestClassification();
    ASSERT_TRUE(higher_winner.has_value());
    EXPECT_EQ(higher_winner->contained_types,
              FieldTypeSet({ADDRESS_HOME_COUNTRY}));
    EXPECT_DOUBLE_EQ(higher_winner->score, 1.6);
  }
}

// Tests that `MaybeUpdateBest()` and `BuildBestClassification()` reject
// implausible combinations (such as `ADDRESS_HOME_HOUSE_NUMBER` without street
// corroboration or `ADDRESS_HOME_APT_NUM` without both street name and house
// number).
TEST(ParseFrontierTest, FiltersImplausibleCandidates) {
  const std::vector<FormFieldData> fields = CreateFields(2);

  {
    ParseFrontier frontier;
    const ParseState s0 = frontier.states()[0];
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_CITY, 1.0, &fields[0],
                                     /*field_index=*/0);
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_ZIP, 1.0, &fields[0],
                                     /*field_index=*/0);
    frontier.FinishStep();

    // `{CITY}` stops at field 1 and is plausible; `{ZIP}` extends to
    // `{ZIP, HOUSE_NUMBER}` (2 fields) which is implausible without street
    // corroboration.
    const ParseState city_state = frontier.states()[0];
    const ParseState zip_state = frontier.states()[1];
    frontier.MaybeUpdateBest(city_state);
    frontier.AddAssignmentTransition(zip_state, ADDRESS_HOME_HOUSE_NUMBER, 1.1,
                                     &fields[1], /*field_index=*/1);
    frontier.FinishStep();

    const std::optional<ParseFrontier::Result> result =
        frontier.BuildBestClassification();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->contained_types, FieldTypeSet({ADDRESS_HOME_CITY}));
    EXPECT_THAT(result->assignments,
                UnorderedElementsAre(Pair(ADDRESS_HOME_CITY, &fields[0])));
  }

  {
    ParseFrontier frontier;
    const ParseState s0 = frontier.states()[0];
    frontier.AddAssignmentTransition(s0, ADDRESS_HOME_STREET_NAME, 1.1,
                                     &fields[0], /*field_index=*/0);
    frontier.FinishStep();

    // `{STREET_NAME}` alone is plausible, whereas `{STREET_NAME, APT_NUM}`
    // without `ADDRESS_HOME_HOUSE_NUMBER` is implausible.
    const ParseState street_state = frontier.states()[0];
    frontier.MaybeUpdateBest(street_state);
    frontier.AddAssignmentTransition(street_state, ADDRESS_HOME_APT_NUM, 1.0,
                                     &fields[1], /*field_index=*/1);
    frontier.FinishStep();

    const std::optional<ParseFrontier::Result> result =
        frontier.BuildBestClassification();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->contained_types,
              FieldTypeSet({ADDRESS_HOME_STREET_NAME}));
    EXPECT_THAT(
        result->assignments,
        UnorderedElementsAre(Pair(ADDRESS_HOME_STREET_NAME, &fields[0])));
  }
}

}  // namespace
}  // namespace autofill
