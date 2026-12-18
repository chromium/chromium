// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_ADDRESS_FIELD_PARSER_NG_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_ADDRESS_FIELD_PARSER_NG_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_parsing/autofill_scanner.h"
#include "components/autofill/core/browser/form_parsing/field_candidates.h"
#include "components/autofill/core/browser/form_parsing/form_field_parser.h"
#include "components/autofill/core/browser/form_parsing/parse_frontier.h"

namespace autofill {

class AddressHierarchyConstraints;
class FormFieldData;

// Address field parser that uses forward dynamic programming to find the
// highest-scoring set of assignments of types to fields while respecting
// hierarchy and ordering constraints.
class AddressFieldParserNG : public FormFieldParser {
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

  // Attempts to parse an address block starting at `scanner`'s current
  // position. Returns `nullptr` (leaving `scanner` unchanged) if no valid
  // classification is found or if the initial field only matches an
  // `UNKNOWN_TYPE` skip rule; callers scanning a full form (such as
  // `FormFieldParser::ParseFormFieldsPass()` or
  // `ClassifyAndVerifyWithMultipleParses()`) advance past leading skipped
  // fields and retry on subsequent cursors.
  static std::unique_ptr<FormFieldParser> Parse(ParsingContext& context,
                                                AutofillScanner& scanner);

  ~AddressFieldParserNG() override;
  AddressFieldParserNG(const AddressFieldParserNG&) = delete;
  AddressFieldParserNG& operator=(const AddressFieldParserNG&) = delete;

 protected:
  // Override of FormFieldParser.
  void AddClassifications(FieldCandidatesMap& field_candidates) const override;

 private:
  friend class AddressFieldParserNGTestApi;
  struct FieldMatchCache;

  explicit AddressFieldParserNG(AddressCountryCode country_code);
  // Constructs a pass-scoped parser for `country_code` operating over
  // `relevant_fields`. The `FormFieldData` objects referenced by
  // `relevant_fields` are retained and must outlive `this`.
  AddressFieldParserNG(
      AddressCountryCode country_code,
      std::vector<raw_ref<const FormFieldData>> relevant_fields);

  // Emits all classifications from `result` into `field_candidates` without
  // clearing existing entries.
  static void AddResultClassifications(const ParseFrontier::Result& result,
                                       FieldCandidatesMap& field_candidates);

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
  // The scores don't correspond to the scores in `autofill::MatchingPattern`
  // to enable a contextual scoring. E.g. the "ADDRESS_LINE_1" patterns are used
  // for `ADDRESS_HOME_STREET_ADDRESS` and `ADDRESS_HOME_LINE1` but matches are
  // assigned different scores.
  std::optional<double> FindScoreOfBestMatchingRule(ParsingContext& context,
                                                    const FormFieldData& field,
                                                    FieldType field_type) const;

  // Advances `scanner_` step-by-step using forward dynamic programming to
  // populate `best_classification_` while collapsing equivalent prefix
  // permutations. Returns the scanner position of the last classified field,
  // or `std::nullopt` if no valid classification was found.
  std::optional<AutofillScanner::Position> FindBestClassification();

  // Prepared work for the address hierarchy corresponding to the country of the
  // client.
  const raw_ref<const AddressHierarchyConstraints> constraints_;

  // The best classification found by `FindBestClassification()`.
  std::optional<ParseFrontier::Result> best_classification_;

  // The following variables are only set and valid while a `Parse()` operation
  // is in progress and must not be accessed afterwards:
  raw_ptr<ParsingContext> context_ = nullptr;
  raw_ptr<AutofillScanner> scanner_ = nullptr;

  // Per-pass state populated only for instances constructed by `ParsePass()`.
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
