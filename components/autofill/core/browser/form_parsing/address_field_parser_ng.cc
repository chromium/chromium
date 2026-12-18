// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/form_parsing/address_field_parser_ng.h"

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_parsing/address_hierarchy_constraints.h"
#include "components/autofill/core/browser/form_parsing/address_hierarchy_constraints_cache.h"
#include "components/autofill/core/browser/form_parsing/autofill_parsing_util.h"
#include "components/autofill/core/browser/form_parsing/autofill_scanner.h"
#include "components/autofill/core/browser/form_parsing/field_candidates.h"
#include "components/autofill/core/browser/form_parsing/form_field_parser.h"
#include "components/autofill/core/browser/form_parsing/parse_frontier.h"
#include "components/autofill/core/common/form_field_data.h"

namespace autofill {

namespace {

// Specify `--vmodule=address_field_parser_ng=1` to get insights into the
// classification process.

// Adds a FormControlType to MatchParams.
MatchParams MatchParamsWithFieldType(MatchParams p,
                                     FormControlType field_type) {
  p.field_types.insert(field_type);
  return p;
}

// Removes a MatchAttribute from MatchParams.
MatchParams MatchParamsWithoutAttribute(MatchParams p,
                                        MatchAttribute attribute) {
  p.attributes.erase(attribute);
  return p;
}

std::string ResultToScoreString(const ParseFrontier::Result& result) {
  return base::NumberToString(result.contained_types.size()) + "/" +
         base::NumberToString(result.score);
}

// Returns whether `field_type`'s cross-field ordering prerequisites are
// satisfied given the already-classified `contained_types` and whether the
// immediately preceding field was classified as `ADDRESS_HOME_LINE2`.
bool ArePrerequisitesSatisfied(FieldType field_type,
                               const FieldTypeSet& contained_types,
                               bool prev_was_line2) {
  switch (field_type) {
    case ADDRESS_HOME_LINE2:
      // Address line 2 can follow address line 1 - and, in the legacy model,
      // a street name and house number. For countries explicitly modeled for
      // the i18n address hierarchy, `incompatible_` suppresses combining street
      // name/house number with address line 2.
      return contained_types.contains(ADDRESS_HOME_LINE1) ||
             contained_types.contains_all(
                 {ADDRESS_HOME_STREET_NAME, ADDRESS_HOME_HOUSE_NUMBER});
    case ADDRESS_HOME_LINE3:
      // An address line 3 can only directly follow an address line 2.
      return contained_types.contains_all(
                 {ADDRESS_HOME_LINE1, ADDRESS_HOME_LINE2}) &&
             prev_was_line2;
    case ADDRESS_HOME_BETWEEN_STREETS_2:
      return contained_types.contains(ADDRESS_HOME_BETWEEN_STREETS_1);
    case UNKNOWN_TYPE:
    case ADDRESS_HOME_STREET_ADDRESS:
    case ADDRESS_HOME_LINE1:
    case ADDRESS_HOME_APT_NUM:
    case ADDRESS_HOME_APT:
    case ADDRESS_HOME_APT_TYPE:
    case ADDRESS_HOME_HOUSE_NUMBER_AND_APT:
    case ADDRESS_HOME_CITY:
    case ADDRESS_HOME_STATE:
    case ADDRESS_HOME_ZIP:
    case ADDRESS_HOME_ZIP_PREFIX:
    case ADDRESS_HOME_ZIP_SUFFIX:
    case ADDRESS_HOME_COUNTRY:
    case ADDRESS_HOME_DEPENDENT_LOCALITY:
    case ADDRESS_HOME_DEPENDENT_SUB_LOCALITY:
    case ADDRESS_HOME_STREET_NAME:
    case ADDRESS_HOME_HOUSE_NUMBER:
    case ADDRESS_HOME_STREET_LOCATION:
    case ADDRESS_HOME_LANDMARK:
    case ADDRESS_HOME_BETWEEN_STREETS:
    case ADDRESS_HOME_BETWEEN_STREETS_1:
    case ADDRESS_HOME_ADMIN_LEVEL2:
    case ADDRESS_HOME_OVERFLOW:
    case ADDRESS_HOME_BETWEEN_STREETS_OR_LANDMARK:
    case ADDRESS_HOME_OVERFLOW_AND_LANDMARK:
    case COMPANY_NAME:
    case ADDRESS_HOME_STREET_LOCATION_AND_LOCALITY:
    case ADDRESS_HOME_STREET_LOCATION_AND_LANDMARK:
    case ADDRESS_HOME_DEPENDENT_LOCALITY_AND_LANDMARK:
    case ADDRESS_HOME_ZIP_AND_CITY:
    case DELIVERY_INSTRUCTIONS:
    case ADDRESS_HOME_SUBPREMISE:
    case ADDRESS_HOME_OTHER_SUBUNIT:
    case ADDRESS_HOME_ADDRESS:
    case ADDRESS_HOME_ADDRESS_WITH_NAME:
    case ADDRESS_HOME_FLOOR:
    case ADDRESS_HOME_SORTING_CODE:
    case NAME_HONORIFIC_PREFIX:
    case NAME_FIRST:
    case NAME_MIDDLE:
    case NAME_LAST:
    case NAME_LAST_FIRST:
    case NAME_LAST_CONJUNCTION:
    case NAME_LAST_SECOND:
    case NAME_MIDDLE_INITIAL:
    case NAME_FULL:
    case NAME_SUFFIX:
    case ALTERNATIVE_FULL_NAME:
    case ALTERNATIVE_GIVEN_NAME:
    case ALTERNATIVE_FAMILY_NAME:
    case EMAIL_ADDRESS:
    case USERNAME_AND_EMAIL_ADDRESS:
    case PHONE_HOME_NUMBER:
    case PHONE_HOME_NUMBER_PREFIX:
    case PHONE_HOME_NUMBER_SUFFIX:
    case PHONE_HOME_CITY_CODE:
    case PHONE_HOME_CITY_CODE_WITH_TRUNK_PREFIX:
    case PHONE_HOME_COUNTRY_CODE:
    case PHONE_HOME_CITY_AND_NUMBER:
    case PHONE_HOME_CITY_AND_NUMBER_WITHOUT_TRUNK_PREFIX:
    case PHONE_HOME_WHOLE_NUMBER:
    case PHONE_HOME_EXTENSION:
    case CREDIT_CARD_NAME_FULL:
    case CREDIT_CARD_NAME_FIRST:
    case CREDIT_CARD_NAME_LAST:
    case CREDIT_CARD_NUMBER:
    case CREDIT_CARD_EXP_MONTH:
    case CREDIT_CARD_EXP_2_DIGIT_YEAR:
    case CREDIT_CARD_EXP_4_DIGIT_YEAR:
    case CREDIT_CARD_EXP_DATE_2_DIGIT_YEAR:
    case CREDIT_CARD_EXP_DATE_4_DIGIT_YEAR:
    case CREDIT_CARD_TYPE:
    case CREDIT_CARD_VERIFICATION_CODE:
    case CREDIT_CARD_STANDALONE_VERIFICATION_CODE:
    case IBAN_VALUE:
    case MERCHANT_PROMO_CODE:
    case USERNAME:
    case PASSWORD:
    case ACCOUNT_CREATION_PASSWORD:
    case CONFIRMATION_PASSWORD:
    case SINGLE_USERNAME:
    case SINGLE_USERNAME_FORGOT_PASSWORD:
    case SINGLE_USERNAME_WITH_INTERMEDIATE_VALUES:
    case NOT_PASSWORD:
    case NOT_USERNAME:
    case NOT_ACCOUNT_CREATION_PASSWORD:
    case NEW_PASSWORD:
    case PROBABLY_NEW_PASSWORD:
    case NOT_NEW_PASSWORD:
    case ONE_TIME_CODE:
    case NO_SERVER_DATA:
    case EMPTY_TYPE:
    case AMBIGUOUS_TYPE:
    case MERCHANT_EMAIL_SIGNUP:
    case PRICE:
    case NUMERIC_QUANTITY:
    case SEARCH_TERM:
    case PASSPORT_NUMBER:
    case PASSPORT_ISSUING_COUNTRY:
    case PASSPORT_EXPIRATION_DATE:
    case PASSPORT_ISSUE_DATE:
    case LOYALTY_MEMBERSHIP_PROGRAM:
    case LOYALTY_MEMBERSHIP_PROVIDER:
    case LOYALTY_MEMBERSHIP_ID:
    case VEHICLE_LICENSE_PLATE:
    case VEHICLE_VIN:
    case VEHICLE_MAKE:
    case VEHICLE_MODEL:
    case VEHICLE_YEAR:
    case VEHICLE_PLATE_STATE:
    case DRIVERS_LICENSE_REGION:
    case DRIVERS_LICENSE_NUMBER:
    case DRIVERS_LICENSE_EXPIRATION_DATE:
    case DRIVERS_LICENSE_ISSUE_DATE:
    case EMAIL_OR_LOYALTY_MEMBERSHIP_ID:
    case NATIONAL_ID_CARD_NUMBER:
    case NATIONAL_ID_CARD_EXPIRATION_DATE:
    case NATIONAL_ID_CARD_ISSUE_DATE:
    case NATIONAL_ID_CARD_ISSUING_COUNTRY:
    case REDRESS_NUMBER:
    case KNOWN_TRAVELER_NUMBER:
    case KNOWN_TRAVELER_NUMBER_EXPIRATION_DATE:
    case FLIGHT_RESERVATION_FLIGHT_NUMBER:
    case FLIGHT_RESERVATION_TICKET_NUMBER:
    case FLIGHT_RESERVATION_CONFIRMATION_CODE:
    case FLIGHT_RESERVATION_ARRIVAL_AIRPORT:
    case FLIGHT_RESERVATION_DEPARTURE_AIRPORT:
    case FLIGHT_RESERVATION_DEPARTURE_DATE:
    case ORDER_ID:
    case ORDER_DATE:
    case ORDER_MERCHANT_NAME:
    case SHIPMENT_TRACKING_NUMBER:
    case MAX_VALID_FIELD_TYPE:
      return true;
  }
  NOTREACHED();
}

std::vector<raw_ref<const FormFieldData>> FilterRelevantFields(
    base::span<const FormFieldData> fields,
    bool (*is_relevant)(const FormFieldData&)) {
  std::vector<raw_ref<const FormFieldData>> relevant_fields;
  relevant_fields.reserve(fields.size());
  for (const FormFieldData& field : fields) {
    if (is_relevant(field)) {
      relevant_fields.emplace_back(field);
    }
  }
  return relevant_fields;
}

}  // namespace

// Per-field lazy match cache shared across frontier states and retries within a
// single `ParsePass()` call. Each `(field, FieldType)` pair is evaluated at
// most once, and only when at least one active frontier state satisfies
// incompatibility and prerequisite checks for that type.
struct AddressFieldParserNG::FieldMatchCache {
  // Populated on first `UNKNOWN_TYPE` skip check for this field; an inner
  // `std::nullopt` indicates the field is not an exclusive skip.
  std::optional<std::optional<double>> skip_score;
  // Assignable `FieldType`s already evaluated on this field.
  FieldTypeSet evaluated_types;
  // Subset of `evaluated_types` that matched a rule.
  FieldTypeSet matched_types;
  // Scores for each type in `matched_types`.
  base::flat_map<FieldType, double> matched_scores;
};

AddressFieldParserNG::AddressFieldParserNG(AddressCountryCode client_country)
    : constraints_(AddressHierarchyConstraintsCache::GetInstance().Get(
          std::move(client_country))) {}

AddressFieldParserNG::AddressFieldParserNG(
    AddressCountryCode client_country,
    std::vector<raw_ref<const FormFieldData>> relevant_fields)
    : constraints_(AddressHierarchyConstraintsCache::GetInstance().Get(
          std::move(client_country))),
      relevant_fields_(std::move(relevant_fields)),
      assignable_types_(constraints_->supported_field_types()),
      field_caches_(relevant_fields_.size()) {
  CHECK_EQ(assignable_types_.erase(UNKNOWN_TYPE), 1u);
  for (FieldType field_type : assignable_types_) {
    if (ArePrerequisitesSatisfied(field_type, /*contained_types=*/{},
                                  /*prev_was_line2=*/false)) {
      starting_assignable_types_.insert(field_type);
    }
  }
}

AddressFieldParserNG::~AddressFieldParserNG() = default;

// static
void AddressFieldParserNG::ParsePass(ParsingContext& context,
                                     base::span<const FormFieldData> fields,
                                     bool (*is_relevant)(const FormFieldData&),
                                     FieldCandidatesMap& field_candidates) {
  CHECK(is_relevant);
  std::vector<raw_ref<const FormFieldData>> relevant_fields =
      FilterRelevantFields(fields, is_relevant);
  if (relevant_fields.empty()) {
    return;
  }

  AddressFieldParserNG parser(
      AddressCountryCode(context.client_country.value()),
      std::move(relevant_fields));
  size_t start_index = 0;
  while (start_index < parser.relevant_fields_.size()) {
    if (const std::optional<ParseFrontier::Result> result =
            parser.ParseBlockStartingAt(context, start_index)) {
      DVLOG(1) << "Best classification score=" << ResultToScoreString(*result);
      AddResultClassifications(*result, field_candidates);
      // Advance past the last classified field of this block so trailing
      // unmatched or skipped fields remain eligible for subsequent blocks.
      start_index = result->last_field_index + 1;
    } else {
      ++start_index;
    }
  }
}

// static
std::unique_ptr<FormFieldParser> AddressFieldParserNG::Parse(
    ParsingContext& context,
    AutofillScanner& scanner) {
  if (scanner.IsEnd()) {
    return nullptr;
  }

  const AutofillScanner::Position saved_cursor = scanner.GetPosition();
  std::unique_ptr<AddressFieldParserNG> address_field(new AddressFieldParserNG(
      AddressCountryCode(context.client_country.value())));
  address_field->context_ = &context;
  address_field->scanner_ = &scanner;

  DVLOG(1) << "FindBestClassification starting at " << scanner.GetOffset()
           << " " << scanner.Cursor().label();

  const std::optional<AutofillScanner::Position> last_classified_position =
      address_field->FindBestClassification();

  // These members are used during the parse run and should be cleared because
  // we cannot make any life-cycle assumptions on them beyond the call of Parse.
  address_field->context_ = nullptr;
  address_field->scanner_ = nullptr;

  // As per the contract of parse functions: If a viable classification was
  // found, set the cursor to the last classified field + 1, otherwise return
  // the scanner in the initial state.
  if (last_classified_position.has_value()) {
    scanner.Restore(*last_classified_position);
    scanner.Advance();
    return address_field;
  }
  scanner.Restore(saved_cursor);
  return nullptr;
}

void AddressFieldParserNG::AddClassifications(
    FieldCandidatesMap& field_candidates) const {
  if (!best_classification_.has_value()) {
    return;
  }
  AddResultClassifications(*best_classification_, field_candidates);
}

// static
void AddressFieldParserNG::AddResultClassifications(
    const ParseFrontier::Result& result,
    FieldCandidatesMap& field_candidates) {
  for (const std::pair<FieldType, raw_ptr<const FormFieldData>>& entry :
       result.assignments) {
    CHECK(entry.second);
    // TODO(crbug.com/320965828): Support MatchInfo. The NG parser doesn't track
    // how matches are found. `kHighQualityLabel` is merely a placeholder.
    AddClassification(
        FieldAndMatchInfo(entry.second,
                          {.matched_attribute =
                               MatchInfo::MatchAttribute::kHighQualityLabel}),
        entry.first, HeuristicParser::kAddress, field_candidates);
  }
}

std::optional<ParseFrontier::Result> AddressFieldParserNG::ParseBlockStartingAt(
    ParsingContext& context,
    size_t start_index) {
  if (!CanStartBlock(context, start_index)) {
    return std::nullopt;
  }

  DVLOG(1) << "ParsePass starting at " << start_index << " "
           << relevant_fields_[start_index]->label();

  ParseFrontier frontier;
  for (size_t i = start_index;
       i < relevant_fields_.size() && !frontier.empty(); ++i) {
    if (const std::optional<double> skip_score = GetSkipScore(context, i)) {
      DVLOG(1) << "Cursor " << i << " matched UNKNOWN_TYPE skip ("
               << *skip_score << ")";
      frontier.AdvanceWithSkip(*skip_score);
      continue;
    }

    ExpandFrontierAtField(context, frontier, i);
    frontier.FinishStep();
  }
  return frontier.BuildBestClassification();
}

bool AddressFieldParserNG::CanStartBlock(ParsingContext& context,
                                         size_t start_index) {
  if (GetSkipScore(context, start_index).has_value()) {
    return false;
  }
  for (FieldType field_type : starting_assignable_types_) {
    if (GetTypeScore(context, start_index, field_type).has_value()) {
      return true;
    }
  }
  return false;
}

void AddressFieldParserNG::ExpandFrontierAtField(ParsingContext& context,
                                                 ParseFrontier& frontier,
                                                 size_t index) {
  const FormFieldData& field = relevant_fields_[index].get();
  for (const ParseState& state : frontier.states()) {
    bool found_extra_assignment = false;
    for (FieldType field_type : assignable_types_) {
      if (state.key.contained_types.contains_any(
              constraints_->incompatible_field_types(field_type)) ||
          !ArePrerequisitesSatisfied(field_type, state.key.contained_types,
                                     state.key.prev_was_line2)) {
        continue;
      }
      const std::optional<double> score =
          GetTypeScore(context, index, field_type);
      if (!score.has_value()) {
        continue;
      }
      found_extra_assignment = true;
      frontier.AddAssignmentTransition(state, field_type, *score, &field,
                                       index);
    }
    if (!found_extra_assignment) {
      frontier.MaybeUpdateBest(state);
    }
  }
}

std::optional<double> AddressFieldParserNG::GetSkipScore(
    ParsingContext& context,
    size_t index) {
  FieldMatchCache& cache = field_caches_[index];
  if (!cache.skip_score.has_value()) {
    cache.skip_score.emplace(FindScoreOfBestMatchingRule(
        context, relevant_fields_[index].get(), UNKNOWN_TYPE));
  }
  return *cache.skip_score;
}

std::optional<double> AddressFieldParserNG::GetTypeScore(
    ParsingContext& context,
    size_t index,
    FieldType field_type) {
  CHECK_NE(field_type, UNKNOWN_TYPE);
  FieldMatchCache& cache = field_caches_[index];
  if (cache.evaluated_types.contains(field_type)) {
    if (!cache.matched_types.contains(field_type)) {
      return std::nullopt;
    }
    const double* score = base::FindOrNull(cache.matched_scores, field_type);
    CHECK(score);
    return *score;
  }
  cache.evaluated_types.insert(field_type);
  const std::optional<double> score = FindScoreOfBestMatchingRule(
      context, relevant_fields_[index].get(), field_type);
  if (score.has_value()) {
    cache.matched_types.insert(field_type);
    cache.matched_scores.emplace(field_type, *score);
  }
  return score;
}

std::optional<double> AddressFieldParserNG::FindScoreOfBestMatchingRule(
    ParsingContext& context,
    const FormFieldData& field,
    FieldType field_type) const {
  // Naming convention: In the following code,
  //   auto r =
  // is a short cut for
  //   std::optional<double> result =
  // is used consistently to keep the code readable.

  // Give the label priority over the name to avoid misclassifications when the
  // name has a misleading value (e.g. in MX the input field for
  // "Municipio/Delegación" is sometimes named "city" even though that should be
  // mapped to a "Ciudad").
  bool prefer_label = context.client_country == GeoIpCountryCode("MX");

  auto MatchOnlyLabel = [](const MatchParams& p) {
    return MatchParamsWithoutAttribute(p, MatchAttribute::kName);
  };
  auto MatchOnlyName = [](const MatchParams& p) {
    return MatchParamsWithoutAttribute(p, MatchAttribute::kLabel);
  };
  // Returns `score` if the regex pattern identified by `pattern_name` matches
  // against the label or name of a field. In some countries we prefer matches
  // to labels over matches to field names; in other countries we prefer matches
  // to field names. If a match happens on the preferred attribute, the score is
  // boosted by 0.05.
  auto Match = [&](std::string_view pattern_name, double score,
                   MatchParams (*match_pattern_projection)(const MatchParams&) =
                       nullptr) -> std::optional<double> {
    // Helper function to consecutively match the regex against the label and
    // the name attribute in the desired order and adding a boost in case the
    // preferred attribute match.
    auto MatchAttribute = [&](bool match_label) -> std::optional<double> {
      if (FieldMatchesMatchPatternRef(
              context, field, pattern_name,
              {match_label ? MatchOnlyLabel : MatchOnlyName,
               match_pattern_projection})) {
        return score + (match_label == prefer_label ? 0.05 : 0.0);
      }
      return std::nullopt;
    };
    if (prefer_label) {
      auto r = MatchAttribute(/*match_label=*/true);
      return r ? r : MatchAttribute(/*match_label=*/false);
    } else {
      auto r = MatchAttribute(/*match_label=*/false);
      return r ? r : MatchAttribute(/*match_label=*/true);
    }
  };

  // TOOD(crbug.com/328954153) Consider whether it makes sense to pull the
  // country specific rules out of this big switch statement.
  switch (field_type) {
    case UNKNOWN_TYPE:
      // The following are field types that may occur interspersed in an
      // address form but matches are ignored. Email fields are reported by a
      // different FormFieldParser. The other fields are just ignored.
      for (const char* type : {"ADDRESS_LOOKUP", "ADDRESS_NAME_IGNORED",
                               "EMAIL_ADDRESS", "ATTENTION_IGNORED"}) {
        if (Match(type, 10.0)) {
          return 10;
        }
      }
      return std::nullopt;
    case ADDRESS_HOME_STREET_ADDRESS:
      // The score is a bit higher than the score of an address line 1.
      // This ensures that
      // score(ADDRESS_HOME_STREET_ADDRESS) > score(ADDRESS_HOME_LINE1)
      // but
      // score(ADDRESS_HOME_STREET_ADDRESS) < score(ADDRESS_HOME_LINE1) +
      //                                      score(ADDRESS_HOME_LINE2)
      return Match("ADDRESS_LINE_1", 1.6, [](const MatchParams& p) {
        return MatchParamsWithFieldType(p, FormControlType::kTextArea);
      });
    case ADDRESS_HOME_LINE1:
      return Match("ADDRESS_LINE_1", 1.0);
    case ADDRESS_HOME_LINE2:
      // If the country model does not contain support for an apartment number,
      // we treat a match for the apartment number regex as an address line 2.
      if (!constraints_->supported_field_types().contains(
              ADDRESS_HOME_APT_NUM)) {
        if (auto r = Match("ADDRESS_HOME_APT_NUM", 1.0)) {
          return r;
        }
      }
      return Match("ADDRESS_LINE_2", 1.0);
    case ADDRESS_HOME_LINE3:
      if (auto r = Match("ADDRESS_LINE_2", 1.0)) {
        return r;
      }
      return Match("ADDRESS_LINE_EXTRA", 1.0);
    case ADDRESS_HOME_APT_NUM:
      return Match("ADDRESS_HOME_APT_NUM", 1.0);
    case ADDRESS_HOME_APT:
    case ADDRESS_HOME_APT_TYPE:
    case ADDRESS_HOME_HOUSE_NUMBER_AND_APT:
      // ADDRESS_HOME_APT, ADDRESS_HOME_APT_TYPE and
      // ADDRESS_HOME_HOUSE_NUMBER_AND_APT are currently internal nodes of the
      // address hierarchy that only exist to parse and format an address. They
      // don't exist as recognized field types.
      return std::nullopt;
    case ADDRESS_HOME_CITY:
      return Match("CITY", 1.0);
    case ADDRESS_HOME_STATE:
      return Match("STATE", 1.0);
    case ADDRESS_HOME_ZIP:
      return Match("ZIP_CODE", 1.0);
      // TODO(crbug.com/328954153): ZIP4
    case ADDRESS_HOME_COUNTRY:
      // A bit >1.0 to prefer country over state in "country/region"
      if (auto r = Match("COUNTRY", 1.1)) {
        return r;
      }
      // The occasional page (e.g. google account registration page) calls
      // this a "location". However, this only makes sense for select tags, so
      // a different PatternRef is used.
      return Match("COUNTRY_LOCATION", 1.1);
    case ADDRESS_HOME_DEPENDENT_LOCALITY:
      // In India a special regex is used for the locality (dependent locality).
      if (context.client_country == GeoIpCountryCode("IN")) {
        return Match("IN_DEPENDENT_LOCALITY", 1.0);
      }
      return Match("ADDRESS_HOME_DEPENDENT_LOCALITY", 1.0);
    case ADDRESS_HOME_DEPENDENT_SUB_LOCALITY:
      // TODO(crbug.com/589718241): Add a Match call once a regex is added to
      // legacy_patterns.
      return std::nullopt;
    case ADDRESS_HOME_STREET_NAME:
      // A bit >1.0 to prefer a street name over address line 1.
      return Match("ADDRESS_HOME_STREET_NAME", 1.1);
    case ADDRESS_HOME_HOUSE_NUMBER:
      return Match("ADDRESS_HOME_HOUSE_NUMBER", 1.1);
    case ADDRESS_HOME_STREET_LOCATION:
      // In India a special regex is used for the street location.
      if (context.client_country == GeoIpCountryCode("IN")) {
        return Match("IN_STREET_LOCATION", 1.0);
      }
      // In most countries, street location is a combination of multiple
      // fields. Therefore, the score is higher than the score of each compound.
      return Match("ADDRESS_HOME_STREET_LOCATION", 1.5);
    case ADDRESS_HOME_LANDMARK:
      return Match("LANDMARK", 1.0);
    case ADDRESS_HOME_BETWEEN_STREETS:
      return Match("BETWEEN_STREETS", 1.5);
    case ADDRESS_HOME_BETWEEN_STREETS_1:
      // These are scored a big higher than ADDRESS_HOME_STREET_NAME to give
      // priority to ADDRESS_HOME_BETWEEN_STREETS_1/2. This is fine because the
      // regex is more specific than the regex for ADDRESS_HOME_STREET_NAME.
      return Match("BETWEEN_STREETS_LINE_1", 1.2);
    case ADDRESS_HOME_BETWEEN_STREETS_2:
      return Match("BETWEEN_STREETS_LINE_2", 1.2);
    case ADDRESS_HOME_ADMIN_LEVEL2:
      // The score is a bit higher than city for MX because the term
      // "Municipio/Delegación" should take precedence.
      return Match("ADMIN_LEVEL_2", 1.1);
    case ADDRESS_HOME_OVERFLOW:
      return Match("OVERFLOW", 1.0);
    case ADDRESS_HOME_BETWEEN_STREETS_OR_LANDMARK:
      // Higher score because the field needs to contain hints for both
      // between streets and landmark.
      return Match("BETWEEN_STREETS_OR_LANDMARK", 1.7);
    case ADDRESS_HOME_OVERFLOW_AND_LANDMARK:
      // Higher score because the field needs to contain hints for both
      // overflow and landmark.
      return Match("OVERFLOW_AND_LANDMARK", 1.7);
    case COMPANY_NAME:
      // A bit less than 1.0 to prioritize an address line 2 interpretation.
      // score(street address) + score(company name) <
      //   score(address line 1) + score(address line 2)
      if (!Match("ADDRESS_LINE_1", 1.0) && !Match("ADDRESS_LINE_2", 1.0) &&
          !Match("ADDRESS_HOME_APT_NUM", 1.0)) {
        return Match("COMPANY_NAME", 0.8);
      }
      return std::nullopt;
    case ADDRESS_HOME_STREET_LOCATION_AND_LOCALITY:
      if (context.client_country == GeoIpCountryCode("IN") &&
          Match("IN_STREET_LOCATION", 1.0) &&
          Match("IN_DEPENDENT_LOCALITY", 1.0)) {
        return 1.5;
      }
      return std::nullopt;
    case ADDRESS_HOME_STREET_LOCATION_AND_LANDMARK:
      if (context.client_country == GeoIpCountryCode("IN") &&
          Match("IN_STREET_LOCATION", 1.0) && Match("LANDMARK", 1.0)) {
        return 1.5;
      }
      // Some Location and landmark fields are labeled "Address". We give it
      // a 0.8 score to prefer a classification as a STREET_ADDRESS or
      // ADDRESS_LINE_1, but allow a higher score when combined with a
      // landmark.
      if (context.client_country == GeoIpCountryCode("IN") &&
          Match("ADDRESS_LINE_1", 1.0)) {
        return 0.8;
      }
      return std::nullopt;
    case ADDRESS_HOME_DEPENDENT_LOCALITY_AND_LANDMARK:
      if (context.client_country == GeoIpCountryCode("IN") &&
          Match("IN_DEPENDENT_LOCALITY", 1.0) && Match("LANDMARK", 1.0)) {
        return 1.5;
      }
      return std::nullopt;
    case ADDRESS_HOME_ZIP_AND_CITY:
      if (context.client_country == GeoIpCountryCode("FR") &&
          Match("ZIP_CODE", 1.0) && Match("CITY", 1.0)) {
        return 1.5;
      }
      return std::nullopt;

    // Address related fields that we don't parse (yet).
    case DELIVERY_INSTRUCTIONS:
    case ADDRESS_HOME_SUBPREMISE:
    case ADDRESS_HOME_OTHER_SUBUNIT:
    case ADDRESS_HOME_ADDRESS:
    case ADDRESS_HOME_ADDRESS_WITH_NAME:
    case ADDRESS_HOME_FLOOR:
    case ADDRESS_HOME_SORTING_CODE:
      return std::nullopt;

    // Fields that are not processed by the AddressFieldParserNG.
    case NAME_HONORIFIC_PREFIX:
    case NAME_FIRST:
    case NAME_MIDDLE:
    case NAME_LAST:
    case NAME_LAST_FIRST:
    case NAME_LAST_CONJUNCTION:
    case NAME_LAST_SECOND:
    case NAME_MIDDLE_INITIAL:
    case NAME_FULL:
    case NAME_SUFFIX:
    case ALTERNATIVE_FULL_NAME:
    case ALTERNATIVE_GIVEN_NAME:
    case ALTERNATIVE_FAMILY_NAME:
    case EMAIL_ADDRESS:
    case USERNAME_AND_EMAIL_ADDRESS:
    case PHONE_HOME_NUMBER:
    case PHONE_HOME_NUMBER_PREFIX:
    case PHONE_HOME_NUMBER_SUFFIX:
    case PHONE_HOME_CITY_CODE:
    case PHONE_HOME_CITY_CODE_WITH_TRUNK_PREFIX:
    case PHONE_HOME_COUNTRY_CODE:
    case PHONE_HOME_CITY_AND_NUMBER:
    case PHONE_HOME_CITY_AND_NUMBER_WITHOUT_TRUNK_PREFIX:
    case PHONE_HOME_WHOLE_NUMBER:
    case PHONE_HOME_EXTENSION:
    case CREDIT_CARD_NAME_FULL:
    case CREDIT_CARD_NAME_FIRST:
    case CREDIT_CARD_NAME_LAST:
    case CREDIT_CARD_NUMBER:
    case CREDIT_CARD_EXP_MONTH:
    case CREDIT_CARD_EXP_2_DIGIT_YEAR:
    case CREDIT_CARD_EXP_4_DIGIT_YEAR:
    case CREDIT_CARD_EXP_DATE_2_DIGIT_YEAR:
    case CREDIT_CARD_EXP_DATE_4_DIGIT_YEAR:
    case CREDIT_CARD_TYPE:
    case CREDIT_CARD_VERIFICATION_CODE:
    case CREDIT_CARD_STANDALONE_VERIFICATION_CODE:
    case IBAN_VALUE:
    case MERCHANT_PROMO_CODE:
    case USERNAME:
    case PASSWORD:
    case ACCOUNT_CREATION_PASSWORD:
    case CONFIRMATION_PASSWORD:
    case SINGLE_USERNAME:
    case SINGLE_USERNAME_FORGOT_PASSWORD:
    case SINGLE_USERNAME_WITH_INTERMEDIATE_VALUES:
    case NOT_PASSWORD:
    case NOT_USERNAME:
    case NOT_ACCOUNT_CREATION_PASSWORD:
    case NEW_PASSWORD:
    case PROBABLY_NEW_PASSWORD:
    case NOT_NEW_PASSWORD:
    case ONE_TIME_CODE:
    case NO_SERVER_DATA:
    case EMPTY_TYPE:
    case AMBIGUOUS_TYPE:
    case MERCHANT_EMAIL_SIGNUP:
    case PRICE:
    case NUMERIC_QUANTITY:
    case SEARCH_TERM:
    case PASSPORT_NUMBER:
    case PASSPORT_ISSUING_COUNTRY:
    case PASSPORT_EXPIRATION_DATE:
    case PASSPORT_ISSUE_DATE:
    case LOYALTY_MEMBERSHIP_PROGRAM:
    case LOYALTY_MEMBERSHIP_PROVIDER:
    case LOYALTY_MEMBERSHIP_ID:
    case VEHICLE_LICENSE_PLATE:
    case VEHICLE_VIN:
    case VEHICLE_MAKE:
    case VEHICLE_MODEL:
    case VEHICLE_YEAR:
    case VEHICLE_PLATE_STATE:
    case DRIVERS_LICENSE_REGION:
    case DRIVERS_LICENSE_NUMBER:
    case DRIVERS_LICENSE_EXPIRATION_DATE:
    case DRIVERS_LICENSE_ISSUE_DATE:
    case EMAIL_OR_LOYALTY_MEMBERSHIP_ID:
    case NATIONAL_ID_CARD_NUMBER:
    case NATIONAL_ID_CARD_EXPIRATION_DATE:
    case NATIONAL_ID_CARD_ISSUE_DATE:
    case NATIONAL_ID_CARD_ISSUING_COUNTRY:
    case REDRESS_NUMBER:
    case KNOWN_TRAVELER_NUMBER:
    case KNOWN_TRAVELER_NUMBER_EXPIRATION_DATE:
    case ADDRESS_HOME_ZIP_PREFIX:
    case ADDRESS_HOME_ZIP_SUFFIX:
    case FLIGHT_RESERVATION_FLIGHT_NUMBER:
    case FLIGHT_RESERVATION_TICKET_NUMBER:
    case FLIGHT_RESERVATION_CONFIRMATION_CODE:
    case FLIGHT_RESERVATION_ARRIVAL_AIRPORT:
    case FLIGHT_RESERVATION_DEPARTURE_AIRPORT:
    case FLIGHT_RESERVATION_DEPARTURE_DATE:
    case ORDER_ID:
    case ORDER_DATE:
    case ORDER_MERCHANT_NAME:
    case SHIPMENT_TRACKING_NUMBER:
    case MAX_VALID_FIELD_TYPE:
      return std::nullopt;
  }
}

std::optional<AutofillScanner::Position>
AddressFieldParserNG::FindBestClassification() {
  FieldTypeSet assignable_types = constraints_->supported_field_types();
  CHECK_EQ(assignable_types.erase(UNKNOWN_TYPE), 1u);

  ParseFrontier frontier;
  base::flat_map<FieldType, std::optional<double>> cursor_scores;
  cursor_scores.reserve(assignable_types.size());
  std::vector<AutofillScanner::Position> positions;

  while (!scanner_->IsEnd() && !frontier.empty()) {
    cursor_scores.clear();
    const size_t field_index = positions.size();
    positions.push_back(scanner_->GetPosition());
    const FormFieldData& field = scanner_->Cursor();

    if (const std::optional<double> skip_score =
            FindScoreOfBestMatchingRule(*context_, field, UNKNOWN_TYPE)) {
      DVLOG(1) << "Cursor " << field_index << " matched UNKNOWN_TYPE skip ("
               << *skip_score << ")";
      frontier.AdvanceWithSkip(*skip_score);
      scanner_->Advance();
      continue;
    }

    for (const ParseState& state : frontier.states()) {
      bool found_extra_assignment = false;
      for (FieldType field_type : assignable_types) {
        if (state.key.contained_types.contains_any(
                constraints_->incompatible_field_types(field_type)) ||
            !ArePrerequisitesSatisfied(field_type, state.key.contained_types,
                                       state.key.prev_was_line2)) {
          continue;
        }
        const std::optional<double> extra_score = base::GetOrCreate(
            cursor_scores, field_type, [this, &field, field_type] {
              return FindScoreOfBestMatchingRule(*context_, field, field_type);
            });
        if (!extra_score.has_value()) {
          continue;
        }
        found_extra_assignment = true;
        frontier.AddAssignmentTransition(state, field_type, *extra_score,
                                         &field, field_index);
      }
      if (!found_extra_assignment) {
        frontier.MaybeUpdateBest(state);
      }
    }
    frontier.FinishStep();
    scanner_->Advance();
  }

  best_classification_ = frontier.BuildBestClassification();
  if (!best_classification_.has_value()) {
    return std::nullopt;
  }
  DVLOG(1) << "Best classification score="
           << ResultToScoreString(*best_classification_);
  return positions[best_classification_->last_field_index];
}

}  // namespace autofill
