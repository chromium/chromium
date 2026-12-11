// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/form_parsing/parse_frontier.h"

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/form_field_data.h"

namespace autofill {

namespace {

// Blocks certain combinations of field types that cannot be expressed by the
// type-incompatibility detection mechanism of `AddressHierarchyConstraints`.
// E.g. we should not assign `ADDRESS_HOME_HOUSE_NUMBER` to a field unless we
// have more evidence that the field is part of a structured address form.
bool IsClassificationPlausible(const FieldTypeSet& contained_types) {
  // The house number is easy to guess wrong (e.g. to mix up with a CC number).
  // Therefore, we require extra evidence.
  if (contained_types.contains(ADDRESS_HOME_HOUSE_NUMBER) &&
      !contained_types.contains_any(
          {ADDRESS_HOME_STREET_NAME, ADDRESS_HOME_OVERFLOW,
           ADDRESS_HOME_LANDMARK, ADDRESS_HOME_OVERFLOW_AND_LANDMARK})) {
    return false;
  }
  if (contained_types.contains(ADDRESS_HOME_APT_NUM) &&
      !contained_types.contains_all(
          {ADDRESS_HOME_STREET_NAME, ADDRESS_HOME_HOUSE_NUMBER})) {
    return false;
  }
  return true;
}

// Returns whether `lhs` is strictly greater than `rhs`, treating scores within
// `1.0e-5` as equal so IEEE-754 rounding differences (e.g.
// `(1.0 + 1.05) + 1.05` vs `(1.05 + 1.05) + 1.0`) do not break first-seen DFS
// tie-breaking. Real score deltas in `AddressFieldParserNG` are multiples of
// `0.05`, well above this threshold.
bool IsScoreStrictlyGreater(double lhs, double rhs) {
  static constexpr double kScoreEpsilon = 1.0e-5;
  return lhs - rhs >= kScoreEpsilon;
}

// Collapses states sharing the same `ParseStateKey` down to the single
// highest-scoring state (breaking score ties toward the earliest element in
// `states`), while keeping the surviving states in their original relative DFS
// emission order so tie-breaking remains deterministic on subsequent steps.
void DeduplicateStatesInDfsOrder(std::vector<ParseState>& states,
                                 std::vector<size_t>& winners) {
  if (states.size() <= 1) {
    return;
  }

  // 1. Group equivalent prefixes together by sorting indices by `(key, index)`
  //    without disturbing `states` itself.
  winners.resize(states.size());
  std::ranges::iota(winners, size_t{0});
  std::ranges::sort(winners, [&](size_t i, size_t j) {
    return std::tie(states[i].key, i) < std::tie(states[j].key, j);
  });

  // 2. Reduce each contiguous `ParseStateKey` group in `winners` to its
  //    highest-scoring index (`contained_types.size()` is identical within a
  //    group, so comparing `score` suffices; `IsScoreStrictlyGreater()` keeps
  //    the first-seen prefix on ties—including IEEE-754 rounding differences
  //    within floating-point tolerance—and a strictly higher later duplicate
  //    keeps its own emission index where DFS first attains that score).
  size_t num_winners = 0;
  for (size_t idx : winners) {
    if (num_winners == 0 ||
        states[idx].key != states[winners[num_winners - 1]].key) {
      winners[num_winners++] = idx;
    } else if (IsScoreStrictlyGreater(states[idx].score,
                                      states[winners[num_winners - 1]].score)) {
      winners[num_winners - 1] = idx;
    }
  }
  if (num_winners == states.size()) {
    return;
  }
  winners.resize(num_winners);

  // 3. Re-sort the winning indices into ascending emission order and compact
  //    `states` in place. Because `winners` is strictly increasing,
  //    `write_idx <= winners[write_idx]` always holds, so no unread winner is
  //    ever overwritten.
  std::ranges::sort(winners);
  for (size_t write_idx = 0; write_idx < winners.size(); ++write_idx) {
    if (write_idx != winners[write_idx]) {
      states[write_idx] = states[winners[write_idx]];
    }
  }
  states.resize(winners.size());
}

}  // namespace

ParseFrontier::Result::Result() = default;
ParseFrontier::Result::Result(const Result&) = default;
ParseFrontier::Result& ParseFrontier::Result::operator=(const Result&) =
    default;
ParseFrontier::Result::Result(Result&&) noexcept = default;
ParseFrontier::Result& ParseFrontier::Result::operator=(Result&&) noexcept =
    default;
ParseFrontier::Result::~Result() = default;

ParseFrontier::ParseFrontier() {
  // Seed the frontier with a single empty prefix (score 0.0) before the first
  // field cursor.
  states_.push_back(ParseState{});
}

ParseFrontier::~ParseFrontier() = default;

void ParseFrontier::MaybeUpdateBest(const ParseState& state) {
  if (state.key.contained_types.empty() || state.score <= 0.0) {
    return;
  }
  // Check `IsBetterThanBest()` first to avoid evaluating
  // `IsClassificationPlausible()` on lower-ranked candidates.
  if (!IsBetterThanBest(state) ||
      !IsClassificationPlausible(state.key.contained_types)) {
    return;
  }
  best_state_ = state;
}

void ParseFrontier::AdvanceWithSkip(double skip_score) {
  CHECK(next_states_.empty());
  bool any_prev_was_line2 = false;
  for (const ParseState& state : states_) {
    // Drop the empty prefix state so a leading `UNKNOWN_TYPE` field bails out
    // in O(1) instead of scanning the rest of the form from cursor 0.
    if (state.key.contained_types.empty()) {
      continue;
    }
    any_prev_was_line2 |= state.key.prev_was_line2;
    // Skipping an interspersed field preserves `contained_types` and the last
    // real assignment (`last_step_index`), while resetting `prev_was_line2`
    // because the next field no longer directly follows `ADDRESS_HOME_LINE2`.
    next_states_.push_back(ParseState{
        .key = ParseStateKey{.contained_types = state.key.contained_types,
                             .prev_was_line2 = false},
        .score = state.score + skip_score,
        .last_step_index = state.last_step_index,
    });
  }
  // `states_` is already deduplicated, so clearing `prev_was_line2` can only
  // introduce duplicate keys if at least one surviving state had
  // `prev_was_line2 == true`.
  if (any_prev_was_line2) {
    FinishStep();
  } else {
    std::swap(states_, next_states_);
    next_states_.clear();
  }
}

void ParseFrontier::AddAssignmentTransition(const ParseState& state,
                                            FieldType field_type,
                                            double extra_score,
                                            const FormFieldData* field,
                                            size_t field_index) {
  CHECK(field);
  CHECK_NE(field_type, UNKNOWN_TYPE);
  CHECK(!state.key.contained_types.contains(field_type));
  CHECK(!state.last_step_index.has_value() ||
        (*state.last_step_index < records_.size() &&
         &records_[*state.last_step_index].field.get() != field &&
         records_[*state.last_step_index].field_index < field_index));

  // Append a backpointer node rather than copying a `FieldType -> field` map on
  // every transition; only the winning chain is materialized at the end.
  const size_t step_index = records_.size();
  records_.push_back(AssignmentRecord{
      .parent_index = state.last_step_index,
      .field_type = field_type,
      .field = raw_ref(*field),
      .field_index = field_index,
  });

  FieldTypeSet next_types = state.key.contained_types;
  next_types.insert(field_type);
  next_states_.push_back(ParseState{
      .key =
          ParseStateKey{.contained_types = next_types,
                        .prev_was_line2 = (field_type == ADDRESS_HOME_LINE2)},
      .score = state.score + extra_score,
      .last_step_index = step_index,
  });
}

void ParseFrontier::FinishStep() {
  DeduplicateStatesInDfsOrder(next_states_, dedup_winners_);
  std::swap(states_, next_states_);
  next_states_.clear();
}

std::optional<ParseFrontier::Result> ParseFrontier::BuildBestClassification() {
  CHECK(next_states_.empty());
  // Consider all states that survived to the end of the form (states that hit
  // a dead end mid-form were already submitted via `MaybeUpdateBest()`).
  for (const ParseState& state : states_) {
    MaybeUpdateBest(state);
  }
  if (!best_state_.has_value()) {
    return std::nullopt;
  }
  CHECK(best_state_->last_step_index.has_value());
  const size_t last_step = *best_state_->last_step_index;
  Result result;
  result.contained_types = best_state_->key.contained_types;
  result.score = best_state_->score;
  // Because `AdvanceWithSkip()` leaves `last_step_index` unchanged,
  // `records_[last_step]` always refers to the last assigned address field,
  // ignoring any trailing `UNKNOWN_TYPE` skips.
  result.last_field_index = records_[last_step].field_index;
  result.assignments = ReconstructAssignments(*best_state_);
  CHECK_EQ(result.assignments.size(), result.contained_types.size());
  return result;
}

bool ParseFrontier::IsBetterThanBest(const ParseState& state) const {
  if (!best_state_.has_value()) {
    return true;
  }
  if (state.key.contained_types.size() !=
      best_state_->key.contained_types.size()) {
    return state.key.contained_types.size() >
           best_state_->key.contained_types.size();
  }
  return IsScoreStrictlyGreater(state.score, best_state_->score);
}

base::flat_map<FieldType, raw_ptr<const FormFieldData>>
ParseFrontier::ReconstructAssignments(const ParseState& winning_state) const {
  std::vector<std::pair<FieldType, raw_ptr<const FormFieldData>>> entries;
  entries.reserve(winning_state.key.contained_types.size());
  for (std::optional<size_t> idx = winning_state.last_step_index;
       idx.has_value(); idx = records_[*idx].parent_index) {
    const AssignmentRecord& record = records_[*idx];
    entries.emplace_back(record.field_type, &record.field.get());
  }
  return base::flat_map<FieldType, raw_ptr<const FormFieldData>>(
      std::move(entries));
}

}  // namespace autofill
