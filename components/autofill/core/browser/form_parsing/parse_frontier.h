// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_PARSE_FRONTIER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_PARSE_FRONTIER_H_

#include <compare>
#include <cstddef>
#include <optional>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/stack_allocated.h"
#include "components/autofill/core/browser/field_types.h"

namespace autofill {

class FormFieldData;

// Prefix properties that determine legal continuations and score deltas on all
// subsequent fields in `AddressFieldParserNG`: hierarchy incompatibilities and
// plausibility depend only on `contained_types`, while ordering prerequisites
// only additionally depend on whether the immediately preceding field was
// `ADDRESS_HOME_LINE2` (for `ADDRESS_HOME_LINE3`). Any two partial
// classifications covering the same prefix with the same `ParseStateKey` are
// therefore prefix-equivalent, so only the highest-scoring one is retained.
struct ParseStateKey {
  FieldTypeSet contained_types;
  bool prev_was_line2 = false;

  friend bool operator==(const ParseStateKey&, const ParseStateKey&) = default;
  friend auto operator<=>(const ParseStateKey&, const ParseStateKey&) = default;
};

// Active forward dynamic-programming state at a field cursor.
struct ParseState {
  ParseStateKey key;
  double score = 0.0;
  // Backpointer index of the most recent non-skip assignment along this prefix
  // (`std::nullopt` for the initial empty prefix).
  std::optional<size_t> last_step_index;
};

// Stack-scoped helper for `AddressFieldParserNG` that advances active
// `ParseState` layers step-by-step across a form, deduplicating
// prefix-equivalent states and reconstructing the winning field classification
// via flat backpointer records.
//
// Per-field lifecycle:
// - Either call `AdvanceWithSkip()` (when the field matches an exclusive
//   `UNKNOWN_TYPE` skip), or iterate `states()` calling
//   `AddAssignmentTransition()` for compatible types and `MaybeUpdateBest()`
//   for states with no outgoing assignments, followed by `FinishStep()` to
//   deduplicate and commit the step's transitions.
// - Once scanning ends, call `BuildBestClassification()`.
class ParseFrontier {
  STACK_ALLOCATED();

 public:
  // Reconstructed winning classification returned by
  // `BuildBestClassification()`.
  struct Result {
    Result();
    Result(const Result&);
    Result& operator=(const Result&);
    Result(Result&&) noexcept;
    Result& operator=(Result&&) noexcept;
    ~Result();

    base::flat_map<FieldType, raw_ptr<const FormFieldData>> assignments;
    FieldTypeSet contained_types;
    // Zero-based index of the last field assigned a real `FieldType` (ignoring
    // any trailing skips).
    size_t last_field_index = 0;
    double score = 0.0;
  };

  ParseFrontier();
  ParseFrontier(const ParseFrontier&) = delete;
  ParseFrontier& operator=(const ParseFrontier&) = delete;
  ~ParseFrontier();

  bool empty() const { return states_.empty(); }
  base::span<const ParseState> states() const LIFETIME_BOUND { return states_; }

  // Considers `state` as a candidate for the best overall classification if it
  // is non-empty, positive-score, and plausible.
  void MaybeUpdateBest(const ParseState& state);

  // Advances all non-empty active states across an exclusive `UNKNOWN_TYPE`
  // skip and commits the step, dropping the empty prefix state for an O(1)
  // bailout before an address block starts (the outer pass advances to the next
  // field). Must not be called with uncommitted assignment transitions staged.
  void AdvanceWithSkip(double skip_score);

  // Appends a transition assigning `field_type` (must not be `UNKNOWN_TYPE` or
  // already present in `state.key.contained_types`) to `field` at `field_index`
  // (`field` must be non-null and differ from, and `field_index` must strictly
  // follow, `state`'s preceding assigned field, if any). `field` must outlive
  // this `ParseFrontier` and any `Result` returned by
  // `BuildBestClassification()`.
  void AddAssignmentTransition(const ParseState& state,
                               FieldType field_type,
                               double extra_score,
                               const FormFieldData* field,
                               size_t field_index);

  // Deduplicates the current step's staged transitions by `ParseStateKey`,
  // retaining the highest-score prefix for each key (breaking ties
  // deterministically toward the first-seen prefix), and promotes the survivors
  // to the active `states()`.
  void FinishStep();

  // Submits surviving end-of-form states to `MaybeUpdateBest()` and
  // reconstructs the winning `Result` from its backpointer chain, or returns
  // `std::nullopt` if no valid classification was found. All staged transitions
  // must have been committed via `FinishStep()` first.
  std::optional<Result> BuildBestClassification();

 private:
  // Node in the flat per-run backpointer DAG, recording a single field-to-type
  // assignment and pointing back to the parent state's previous assignment (if
  // any).
  struct AssignmentRecord {
    std::optional<size_t> parent_index;
    FieldType field_type = UNKNOWN_TYPE;
    raw_ref<const FormFieldData> field;
    size_t field_index = 0;
  };

  bool IsBetterThanBest(const ParseState& state) const;

  // Walks the `parent_index` chain of `winning_state` to materialize the
  // `FieldType -> FormFieldData` map.
  base::flat_map<FieldType, raw_ptr<const FormFieldData>>
  ReconstructAssignments(const ParseState& winning_state) const;

  // Active states at the current field cursor.
  std::vector<ParseState> states_;
  // Scratch buffer staging transitions for the current step until
  // `FinishStep()`.
  std::vector<ParseState> next_states_;
  // Reusable scratch buffer for `FinishStep()` deduplication indices.
  std::vector<size_t> dedup_winners_;
  // Append-only backpointer DAG of field assignments across all steps.
  std::vector<AssignmentRecord> records_;
  // Highest-ranked plausible state observed at a dead end or end of form.
  std::optional<ParseState> best_state_;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_PARSE_FRONTIER_H_
