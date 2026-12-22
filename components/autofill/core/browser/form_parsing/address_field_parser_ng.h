// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_ADDRESS_FIELD_PARSER_NG_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_ADDRESS_FIELD_PARSER_NG_H_

#include <cstddef>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_parsing/field_candidates.h"
#include "components/autofill/core/browser/form_parsing/parse_frontier.h"

namespace autofill {

class AddressHierarchyConstraints;
class FormFieldData;
struct ParsingContext;

// Address field parser that uses forward dynamic programming to find the
// highest-scoring set of assignments of types to fields while respecting
// hierarchy and ordering constraints.
class AddressFieldParserNG {
 public:
  // Runs a full address parsing pass across `fields` (considering only fields
  // where `is_relevant` returns true) and adds all classified address blocks to
  // `field_candidates` without clearing existing entries. `is_relevant` must be
  // non-null. Lazily caches per-`(field, FieldType)` rule matches across
  // frontier states and retries, evaluating a type on a field only when
  // incompatibility and prerequisite checks allow it.
  static void ParsePass(ParsingContext& context,
                        base::span<const FormFieldData> fields,
                        bool (*is_relevant)(const FormFieldData&),
                        FieldCandidatesMap& field_candidates);

  ~AddressFieldParserNG();
  AddressFieldParserNG(const AddressFieldParserNG&) = delete;
  AddressFieldParserNG& operator=(const AddressFieldParserNG&) = delete;

 private:
  friend class AddressFieldParserNGTestApi;
  struct PatternCache;
  struct FieldMatchCache;

  // Constructs a pass-scoped parser for `country_code` operating over
  // `relevant_fields`. The `FormFieldData` objects referenced by
  // `relevant_fields` are retained and must outlive `this`.
  AddressFieldParserNG(
      AddressCountryCode country_code,
      std::vector<raw_ref<const FormFieldData>> relevant_fields);

  // Runs forward-DP parsing starting at `start_index` and returns the
  // highest-scoring valid address block, or `std::nullopt` if no block can
  // start or be classified at `start_index`.
  std::optional<ParseFrontier::Result> ParseBlockStartingAt(
      ParsingContext& context,
      size_t start_index);

  // Returns whether a new address block can begin at `start_index`, bailing
  // out without initializing `ParseFrontier` when the field matches an
  // exclusive `UNKNOWN_TYPE` skip or zero prerequisite-eligible address rules.
  bool CanStartBlock(ParsingContext& context, size_t start_index);

  // Expands all active states in `frontier` across `assignable_types_` for the
  // field at `index`. States with no valid transition are recorded as terminal
  // candidates via `ParseFrontier::MaybeUpdateBest()`.
  void ExpandFrontierAtField(ParsingContext& context,
                             ParseFrontier& frontier,
                             size_t index);

  // Lazily evaluates and caches the `UNKNOWN_TYPE` skip score for the field at
  // `index`.
  std::optional<double> GetSkipScore(ParsingContext& context, size_t index);

  // Lazily evaluates and caches the rule score for assigning `field_type` to
  // the field at `index`. `field_type` must not be `UNKNOWN_TYPE` (use
  // `GetSkipScore()` for exclusive skips).
  std::optional<double> GetTypeScore(ParsingContext& context,
                                     size_t index,
                                     FieldType field_type);

  // Returns the score of the best matching rule that assigns `field_type` to
  // `field`, assuming cross-field ordering prerequisites are satisfied. If no
  // rule matches, `std::nullopt` is returned.
  //
  // `pattern_cache` must be scoped to `field` (for a single `ParsingContext`);
  // matching lazily reads and populates its cached entries in place without
  // clearing existing state.
  //
  // The scores don't correspond to the scores in `autofill::MatchingPattern`
  // to enable a contextual scoring. E.g. the "ADDRESS_LINE_1" patterns are used
  // for `ADDRESS_HOME_STREET_ADDRESS` and `ADDRESS_HOME_LINE1` but matches are
  // assigned different scores.
  std::optional<double> FindScoreOfBestMatchingRule(
      ParsingContext& context,
      const FormFieldData& field,
      FieldType field_type,
      PatternCache& pattern_cache) const;

  // Prepared work for the address hierarchy corresponding to the country of the
  // client.
  const raw_ref<const AddressHierarchyConstraints> constraints_;

  std::vector<raw_ref<const FormFieldData>> relevant_fields_;
  FieldTypeSet assignable_types_;
  // Subset of `assignable_types_` whose prerequisites hold for an empty prefix
  // (e.g. excludes `ADDRESS_HOME_LINE2`, `ADDRESS_HOME_LINE3`, and
  // `ADDRESS_HOME_BETWEEN_STREETS_2`).
  FieldTypeSet starting_assignable_types_;
  std::vector<FieldMatchCache> field_caches_;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_ADDRESS_FIELD_PARSER_NG_H_
