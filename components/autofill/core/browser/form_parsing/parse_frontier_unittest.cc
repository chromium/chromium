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

// Tests that `FinishStep()` deduplicates states with the same `ParseStateKey`,
// keeping the strictly highest-scoring prefix while breaking ties toward the
// first-seen prefix, and keeps states with distinct `prev_was_line2` values
// separate.
TEST(ParseFrontierTest,
     DeduplicatesEquivalentPrefixesWithHighestScoreAndFirstSeenTieBreak) {
  const std::vector<FormFieldData> fields = CreateFields(3);

  // Higher-scoring second permutation should beat lower-scoring first
  // permutation for {CITY, STATE}.
  {
    ParseFrontier frontier;
    const ParseState initial = frontier.states()[0];
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_CITY, 1.0,
                                     &fields[0], /*field_index=*/0);
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_STATE, 1.0,
                                     &fields[0], /*field_index=*/0);
    frontier.FinishStep();
    ASSERT_EQ(frontier.states().size(), 2u);

    const ParseState after_city = frontier.states()[0];
    const ParseState after_state = frontier.states()[1];
    // Permutation 0: [fields[0]=CITY (1.0), fields[1]=STATE (1.0)] -> 2.0.
    frontier.AddAssignmentTransition(after_city, ADDRESS_HOME_STATE, 1.0,
                                     &fields[1], /*field_index=*/1);
    // Permutation 1: [fields[0]=STATE (1.0), fields[1]=CITY (1.5)] -> 2.5.
    frontier.AddAssignmentTransition(after_state, ADDRESS_HOME_CITY, 1.5,
                                     &fields[1], /*field_index=*/1);
    frontier.FinishStep();

    ASSERT_EQ(frontier.states().size(), 1u);
    EXPECT_DOUBLE_EQ(frontier.states()[0].score, 2.5);
    const std::optional<ParseFrontier::Result> result =
        frontier.BuildBestClassification();
    ASSERT_TRUE(result.has_value());
    EXPECT_THAT(result->assignments,
                UnorderedElementsAre(Pair(ADDRESS_HOME_STATE, &fields[0]),
                                     Pair(ADDRESS_HOME_CITY, &fields[1])));
  }

  // Equal-score permutations should keep the first-seen prefix, and distinct
  // `prev_was_line2` values should not collide.
  {
    ParseFrontier frontier;
    const ParseState initial = frontier.states()[0];
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_LINE1, 1.0,
                                     &fields[0], /*field_index=*/0);
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_LINE2, 1.0,
                                     &fields[0], /*field_index=*/0);
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_CITY, 1.0,
                                     &fields[0], /*field_index=*/0);
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_ZIP, 1.0, &fields[0],
                                     /*field_index=*/0);
    frontier.FinishStep();
    ASSERT_EQ(frontier.states().size(), 4u);

    const ParseState after_line1 = frontier.states()[0];
    const ParseState after_line2 = frontier.states()[1];
    const ParseState after_city = frontier.states()[2];
    const ParseState after_zip = frontier.states()[3];

    // Both reach {LINE1, LINE2}, but one has `prev_was_line2 == true` and the
    // other has `prev_was_line2 == false`, so both must survive.
    frontier.AddAssignmentTransition(after_line1, ADDRESS_HOME_LINE2, 1.0,
                                     &fields[1], /*field_index=*/1);
    frontier.AddAssignmentTransition(after_line2, ADDRESS_HOME_LINE1, 1.0,
                                     &fields[1], /*field_index=*/1);
    // Both reach {CITY, ZIP, prev_was_line2=false} with equal score 2.0; the
    // first-seen ([fields[0]=CITY, fields[1]=ZIP]) must win.
    frontier.AddAssignmentTransition(after_city, ADDRESS_HOME_ZIP, 1.0,
                                     &fields[1], /*field_index=*/1);
    frontier.AddAssignmentTransition(after_zip, ADDRESS_HOME_CITY, 1.0,
                                     &fields[1], /*field_index=*/1);
    frontier.FinishStep();

    ASSERT_EQ(frontier.states().size(), 3u);
    EXPECT_TRUE(frontier.states()[0].key.prev_was_line2);
    EXPECT_FALSE(frontier.states()[1].key.prev_was_line2);
    EXPECT_EQ(frontier.states()[2].key.contained_types,
              FieldTypeSet({ADDRESS_HOME_CITY, ADDRESS_HOME_ZIP}));

    // Extend only {CITY, ZIP} so it wins by field count and verify first-seen
    // mapping was preserved.
    const ParseState city_zip_state = frontier.states()[2];
    frontier.AddAssignmentTransition(city_zip_state, ADDRESS_HOME_COUNTRY, 1.0,
                                     &fields[2], /*field_index=*/2);
    frontier.FinishStep();
    const std::optional<ParseFrontier::Result> result =
        frontier.BuildBestClassification();
    ASSERT_TRUE(result.has_value());
    EXPECT_THAT(result->assignments,
                UnorderedElementsAre(Pair(ADDRESS_HOME_CITY, &fields[0]),
                                     Pair(ADDRESS_HOME_ZIP, &fields[1]),
                                     Pair(ADDRESS_HOME_COUNTRY, &fields[2])));
  }
}

// Tests that when a later duplicate wins on score during `FinishStep()`, it
// stays at its emission index rather than overwriting the earlier slot ahead of
// intervening states, preserving DFS tie-breaking on subsequent steps.
TEST(ParseFrontierTest, PreservesDfsOrderWhenLaterDuplicateWinsScore) {
  const std::vector<FormFieldData> fields = CreateFields(3);

  ParseFrontier frontier;
  const ParseState initial = frontier.states()[0];
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_CITY, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_STATE, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.FinishStep();
  ASSERT_EQ(frontier.states().size(), 2u);

  // Step 1 emits:
  //   idx 0: [CITY, STATE] (score 2.00)
  //   idx 1: [CITY, ZIP]   (score 2.05)
  //   idx 2: [STATE, CITY] (score 2.05) -> beats idx 0 on {CITY, STATE}.
  // Surviving states must remain in DFS emission order: [CITY, ZIP] before
  // [STATE, CITY].
  const ParseState after_city = frontier.states()[0];
  const ParseState after_state = frontier.states()[1];
  frontier.AddAssignmentTransition(after_city, ADDRESS_HOME_STATE, 1.0,
                                   &fields[1], /*field_index=*/1);
  frontier.AddAssignmentTransition(after_city, ADDRESS_HOME_ZIP, 1.05,
                                   &fields[1], /*field_index=*/1);
  frontier.AddAssignmentTransition(after_state, ADDRESS_HOME_CITY, 1.05,
                                   &fields[1], /*field_index=*/1);
  frontier.FinishStep();

  ASSERT_EQ(frontier.states().size(), 2u);
  EXPECT_EQ(frontier.states()[0].key.contained_types,
            FieldTypeSet({ADDRESS_HOME_CITY, ADDRESS_HOME_ZIP}));
  EXPECT_EQ(frontier.states()[1].key.contained_types,
            FieldTypeSet({ADDRESS_HOME_CITY, ADDRESS_HOME_STATE}));

  // Step 2 extends both to {CITY, STATE, ZIP} with tied score 3.05; DFS-first
  // [CITY, ZIP, STATE] must win over [STATE, CITY, ZIP].
  const ParseState city_zip = frontier.states()[0];
  const ParseState state_city = frontier.states()[1];
  frontier.AddAssignmentTransition(city_zip, ADDRESS_HOME_STATE, 1.0,
                                   &fields[2], /*field_index=*/2);
  frontier.AddAssignmentTransition(state_city, ADDRESS_HOME_ZIP, 1.0,
                                   &fields[2], /*field_index=*/2);
  frontier.FinishStep();

  const std::optional<ParseFrontier::Result> result =
      frontier.BuildBestClassification();
  ASSERT_TRUE(result.has_value());
  EXPECT_DOUBLE_EQ(result->score, 3.05);
  EXPECT_THAT(result->assignments,
              UnorderedElementsAre(Pair(ADDRESS_HOME_CITY, &fields[0]),
                                   Pair(ADDRESS_HOME_ZIP, &fields[1]),
                                   Pair(ADDRESS_HOME_STATE, &fields[2])));
}

// Tests that IEEE-754 rounding noise is treated as a score tie in both
// `FinishStep()` deduplication and `MaybeUpdateBest()`, so first-seen DFS
// tie-breaking is preserved regardless of addition order.
TEST(ParseFrontierTest, TreatsFloatingPointRoundingNoiseAsTiedInDfsOrder) {
  const std::vector<FormFieldData> fields = CreateFields(3);

  // Same `ParseStateKey` (`{CITY, STATE, ZIP}`) reached with equal
  // mathematical score `3.1`:
  //   first-seen: `(1.0 + 1.05) + 1.05` (3.0999999999999996 in IEEE-754)
  //   second:     `(1.05 + 1.05) + 1.0` (3.1 in IEEE-754)
  {
    ParseFrontier frontier;
    const ParseState initial = frontier.states()[0];
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_CITY, 1.0,
                                     &fields[0], /*field_index=*/0);
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_STATE, 1.05,
                                     &fields[0], /*field_index=*/0);
    frontier.FinishStep();
    ASSERT_EQ(frontier.states().size(), 2u);

    const ParseState after_city = frontier.states()[0];
    const ParseState after_state = frontier.states()[1];
    frontier.AddAssignmentTransition(after_city, ADDRESS_HOME_STATE, 1.05,
                                     &fields[1], /*field_index=*/1);
    frontier.AddAssignmentTransition(after_state, ADDRESS_HOME_ZIP, 1.05,
                                     &fields[1], /*field_index=*/1);
    frontier.FinishStep();
    ASSERT_EQ(frontier.states().size(), 2u);

    const ParseState city_state = frontier.states()[0];
    const ParseState state_zip = frontier.states()[1];
    frontier.AddAssignmentTransition(city_state, ADDRESS_HOME_ZIP, 1.05,
                                     &fields[2], /*field_index=*/2);
    frontier.AddAssignmentTransition(state_zip, ADDRESS_HOME_CITY, 1.0,
                                     &fields[2], /*field_index=*/2);
    frontier.FinishStep();

    ASSERT_EQ(frontier.states().size(), 1u);
    const std::optional<ParseFrontier::Result> result =
        frontier.BuildBestClassification();
    ASSERT_TRUE(result.has_value());
    EXPECT_THAT(result->assignments,
                UnorderedElementsAre(Pair(ADDRESS_HOME_CITY, &fields[0]),
                                     Pair(ADDRESS_HOME_STATE, &fields[1]),
                                     Pair(ADDRESS_HOME_ZIP, &fields[2])));
  }

  // Distinct `ParseStateKey`s of equal size (`{CITY, STATE, ZIP}` vs
  // `{STATE, ZIP, COUNTRY}`) with the same IEEE-754 ULP discrepancy:
  // `BuildBestClassification()` must keep the first-seen `{CITY, STATE, ZIP}`.
  {
    ParseFrontier frontier;
    const ParseState initial = frontier.states()[0];
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_CITY, 1.0,
                                     &fields[0], /*field_index=*/0);
    frontier.AddAssignmentTransition(initial, ADDRESS_HOME_STATE, 1.05,
                                     &fields[0], /*field_index=*/0);
    frontier.FinishStep();
    ASSERT_EQ(frontier.states().size(), 2u);

    const ParseState after_city = frontier.states()[0];
    const ParseState after_state = frontier.states()[1];
    frontier.AddAssignmentTransition(after_city, ADDRESS_HOME_STATE, 1.05,
                                     &fields[1], /*field_index=*/1);
    frontier.AddAssignmentTransition(after_state, ADDRESS_HOME_ZIP, 1.05,
                                     &fields[1], /*field_index=*/1);
    frontier.FinishStep();
    ASSERT_EQ(frontier.states().size(), 2u);

    const ParseState city_state = frontier.states()[0];
    const ParseState state_zip = frontier.states()[1];
    frontier.AddAssignmentTransition(city_state, ADDRESS_HOME_ZIP, 1.05,
                                     &fields[2], /*field_index=*/2);
    frontier.AddAssignmentTransition(state_zip, ADDRESS_HOME_COUNTRY, 1.0,
                                     &fields[2], /*field_index=*/2);
    frontier.FinishStep();

    ASSERT_EQ(frontier.states().size(), 2u);
    ASSERT_LT(frontier.states()[0].score, frontier.states()[1].score);
    const std::optional<ParseFrontier::Result> result =
        frontier.BuildBestClassification();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->contained_types,
              FieldTypeSet(
                  {ADDRESS_HOME_CITY, ADDRESS_HOME_STATE, ADDRESS_HOME_ZIP}));
  }
}

// Tests that `AdvanceWithSkip()` deduplicates states that previously differed
// only in `prev_was_line2` once the skip resets `prev_was_line2` to `false`.
TEST(ParseFrontierTest, DeduplicatesCollidingPrevWasLine2StatesOnSkip) {
  const std::vector<FormFieldData> fields = CreateFields(2);
  ParseFrontier frontier;
  const ParseState initial = frontier.states()[0];
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_LINE1, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_LINE2, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.FinishStep();

  // Both reach `{LINE1, LINE2}` with distinct `prev_was_line2` values and
  // different scores (`2.0` vs `2.5`).
  const ParseState after_line1 = frontier.states()[0];
  const ParseState after_line2 = frontier.states()[1];
  frontier.AddAssignmentTransition(after_line1, ADDRESS_HOME_LINE2, 1.0,
                                   &fields[1], /*field_index=*/1);
  frontier.AddAssignmentTransition(after_line2, ADDRESS_HOME_LINE1, 1.5,
                                   &fields[1], /*field_index=*/1);
  frontier.FinishStep();
  ASSERT_EQ(frontier.states().size(), 2u);

  // Skipping resets `prev_was_line2` on both, so they must collapse to the
  // single higher-scoring prefix (`12.5`).
  frontier.AdvanceWithSkip(10.0);
  ASSERT_EQ(frontier.states().size(), 1u);
  EXPECT_FALSE(frontier.states()[0].key.prev_was_line2);
  EXPECT_DOUBLE_EQ(frontier.states()[0].score, 12.5);
  const std::optional<ParseFrontier::Result> result =
      frontier.BuildBestClassification();
  ASSERT_TRUE(result.has_value());
  EXPECT_THAT(result->assignments,
              UnorderedElementsAre(Pair(ADDRESS_HOME_LINE2, &fields[0]),
                                   Pair(ADDRESS_HOME_LINE1, &fields[1])));
}

// Tests that `AdvanceWithSkip()` preserves multiple distinct non-line2 states
// in DFS order across consecutive skips while updating scores and keeping
// `last_step_index` unchanged.
TEST(ParseFrontierTest, AdvanceWithSkipPreservesDistinctStatesWithoutLine2) {
  const std::vector<FormFieldData> fields = CreateFields(1);
  ParseFrontier frontier;
  const ParseState initial = frontier.states()[0];
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_CITY, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_STATE, 1.5, &fields[0],
                                   /*field_index=*/0);
  frontier.FinishStep();
  ASSERT_EQ(frontier.states().size(), 2u);
  const std::optional<size_t> city_step = frontier.states()[0].last_step_index;
  const std::optional<size_t> state_step = frontier.states()[1].last_step_index;

  frontier.AdvanceWithSkip(10.0);
  frontier.AdvanceWithSkip(10.0);
  ASSERT_EQ(frontier.states().size(), 2u);
  EXPECT_EQ(frontier.states()[0].key.contained_types,
            FieldTypeSet({ADDRESS_HOME_CITY}));
  EXPECT_FALSE(frontier.states()[0].key.prev_was_line2);
  EXPECT_DOUBLE_EQ(frontier.states()[0].score, 21.0);
  EXPECT_EQ(frontier.states()[0].last_step_index, city_step);

  EXPECT_EQ(frontier.states()[1].key.contained_types,
            FieldTypeSet({ADDRESS_HOME_STATE}));
  EXPECT_FALSE(frontier.states()[1].key.prev_was_line2);
  EXPECT_DOUBLE_EQ(frontier.states()[1].score, 21.5);
  EXPECT_EQ(frontier.states()[1].last_step_index, state_step);
}

// Tests that within a 3-duplicate key group with scores `(2.5, 3.5, 3.5)`
// interleaved with another key, the second duplicate beats the first, keeps
// its emission slot, and is not overwritten by the tied third duplicate.
TEST(ParseFrontierTest, DeduplicatesThreeDuplicateGroupPreservingMiddleWinner) {
  const std::vector<FormFieldData> fields = CreateFields(3);
  ParseFrontier frontier;
  const ParseState initial = frontier.states()[0];
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_CITY, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_STATE, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.AddAssignmentTransition(initial, ADDRESS_HOME_ZIP, 1.0, &fields[0],
                                   /*field_index=*/0);
  frontier.FinishStep();

  const ParseState after_city = frontier.states()[0];
  const ParseState after_state = frontier.states()[1];
  const ParseState after_zip = frontier.states()[2];
  frontier.AddAssignmentTransition(after_city, ADDRESS_HOME_STATE, 1.0,
                                   &fields[1], /*field_index=*/1);
  frontier.AddAssignmentTransition(after_state, ADDRESS_HOME_ZIP, 1.0,
                                   &fields[1], /*field_index=*/1);
  frontier.AddAssignmentTransition(after_zip, ADDRESS_HOME_CITY, 1.0,
                                   &fields[1], /*field_index=*/1);
  frontier.FinishStep();
  ASSERT_EQ(frontier.states().size(), 3u);

  // Step 2 emits 3 duplicates of `{CITY, STATE, ZIP}` at scores 2.5, 3.5, 3.5
  // interleaved with `{CITY, STATE, COUNTRY}` (score 3.5):
  //   idx 0: [CITY, STATE, ZIP]     (2.5)
  //   idx 1: [CITY, STATE, COUNTRY] (3.5)
  //   idx 2: [STATE, ZIP, CITY]     (3.5) -> beats idx 0
  //   idx 3: [ZIP, CITY, STATE]     (3.5) -> ties idx 2; must NOT overwrite
  const ParseState cs = frontier.states()[0];
  const ParseState sz = frontier.states()[1];
  const ParseState zc = frontier.states()[2];
  frontier.AddAssignmentTransition(cs, ADDRESS_HOME_ZIP, 0.5, &fields[2],
                                   /*field_index=*/2);
  frontier.AddAssignmentTransition(cs, ADDRESS_HOME_COUNTRY, 1.5, &fields[2],
                                   /*field_index=*/2);
  frontier.AddAssignmentTransition(sz, ADDRESS_HOME_CITY, 1.5, &fields[2],
                                   /*field_index=*/2);
  frontier.AddAssignmentTransition(zc, ADDRESS_HOME_STATE, 1.5, &fields[2],
                                   /*field_index=*/2);
  frontier.FinishStep();

  ASSERT_EQ(frontier.states().size(), 2u);
  EXPECT_EQ(frontier.states()[0].key.contained_types,
            FieldTypeSet(
                {ADDRESS_HOME_CITY, ADDRESS_HOME_STATE, ADDRESS_HOME_COUNTRY}));
  EXPECT_EQ(
      frontier.states()[1].key.contained_types,
      FieldTypeSet({ADDRESS_HOME_CITY, ADDRESS_HOME_STATE, ADDRESS_HOME_ZIP}));
  // Submit the `{CITY, STATE, ZIP}` survivor directly to verify idx 2
  // (`[STATE, ZIP, CITY]`) won over both idx 0 and tied idx 3.
  frontier.MaybeUpdateBest(frontier.states()[1]);
  frontier.FinishStep();
  const std::optional<ParseFrontier::Result> result =
      frontier.BuildBestClassification();
  ASSERT_TRUE(result.has_value());
  EXPECT_DOUBLE_EQ(result->score, 3.5);
  EXPECT_THAT(result->assignments,
              UnorderedElementsAre(Pair(ADDRESS_HOME_STATE, &fields[0]),
                                   Pair(ADDRESS_HOME_ZIP, &fields[1]),
                                   Pair(ADDRESS_HOME_CITY, &fields[2])));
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
