// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_ADDRESS_FIELD_PARSER_NG_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_ADDRESS_FIELD_PARSER_NG_H_

#include <memory>
#include <optional>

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

// Address field parser that uses forward dynamic programming to find the
// highest-scoring set of assignments of types to fields while respecting
// hierarchy and ordering constraints.
class AddressFieldParserNG : public FormFieldParser {
 public:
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

  explicit AddressFieldParserNG(AddressCountryCode country_code);

  // Returns the score of the best matching rule that assigns `field_type` to
  // the field at the current cursor position, assuming cross-field ordering
  // prerequisites are satisfied. If no rule matches, std::nullopt is returned.
  //
  // The scores don't correspond to the scores in `autofill::MatchingPattern`
  // to enable a contextual scoring. E.g. the "ADDRESS_LINE_1" patterns are used
  // for ADDRESS_HOME_STREET_ADDRESS and ADDRESS_HOME_LINE1 but matches are
  // assigned different scores.
  std::optional<double> FindScoreOfBestMatchingRule(FieldType field_type) const;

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
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_FORM_PARSING_ADDRESS_FIELD_PARSER_NG_H_
