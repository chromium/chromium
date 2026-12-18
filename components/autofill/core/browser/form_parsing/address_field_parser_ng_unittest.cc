// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/form_parsing/address_field_parser_ng.h"

#include <memory>
#include <string_view>

#include "base/memory/ptr_util.h"
#include "base/test/scoped_feature_list.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_parsing/address_field_parser_ng_test_api.h"
#include "components/autofill/core/browser/form_parsing/address_hierarchy_constraints_cache.h"
#include "components/autofill/core/browser/form_parsing/autofill_parsing_util.h"
#include "components/autofill/core/browser/form_parsing/autofill_scanner.h"
#include "components/autofill/core/browser/form_parsing/form_field_parser.h"
#include "components/autofill/core/browser/form_parsing/form_field_parser_test_api.h"
#include "components/autofill/core/browser/form_parsing/parsing_test_util.h"
#include "components/autofill/core/browser/form_parsing/regex_patterns.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/language_code.h"

namespace autofill {
namespace {

void InitFeaturesForIN(base::test::ScopedFeatureList& features) {
  features.InitAndEnableFeature(features::kAutofillUseINAddressModel);
}

class AddressFieldParserTestNG : public FormFieldParserTestBase,
                                 public ::testing::Test {
 public:
  AddressFieldParserTestNG() = default;
  AddressFieldParserTestNG(const AddressFieldParserTestNG&) = delete;
  AddressFieldParserTestNG& operator=(const AddressFieldParserTestNG&) = delete;

 protected:
  std::unique_ptr<FormFieldParser> Parse(ParsingContext& context,
                                         AutofillScanner& scanner) override {
    return AddressFieldParserNG::Parse(context, scanner);
  }
};

TEST_F(AddressFieldParserTestNG, Empty) {
  ClassifyAndVerify(ParseResult::kNotParsed);
}

TEST_F(AddressFieldParserTestNG, NonParse) {
  AddTextFormFieldData("", "", UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed);
}

TEST_F(AddressFieldParserTestNG, ParseOneLineAddress) {
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_STREET_ADDRESS);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTestNG, ParseTwoLineAddress) {
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_LINE1);
  AddTextFormFieldData("address2", "Address", ADDRESS_HOME_LINE2);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTestNG, ParseThreeLineAddress) {
  AddTextFormFieldData("Address1", "Address Line 1", ADDRESS_HOME_LINE1);
  AddTextFormFieldData("Address1", "Address Line 2", ADDRESS_HOME_LINE2);
  AddTextFormFieldData("Address1", "Address Line 3", ADDRESS_HOME_LINE3);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTestNG, ParseStreetAddressFromTextArea) {
  AddFormFieldData(FormControlType::kTextArea, "address", "Address",
                   ADDRESS_HOME_STREET_ADDRESS);
  ClassifyAndVerify();
}

// Tests that fields are classified as |ADDRESS_HOME_STREET_NAME| and
// |ADDRESS_HOME_HOUSE_NUMBER| when they are labeled accordingly and
// both are present.
TEST_F(AddressFieldParserTestNG, ParseStreetNameAndHouseNumber) {
  AddTextFormFieldData("street", "Street", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("house-number", "House number",
                       ADDRESS_HOME_HOUSE_NUMBER);
  ClassifyAndVerify();
}

// Tests that fields are classified as |ADDRESS_HOME_STREET_NAME|, and
// |ADDRESS_HOME_HOUSE_NUMBER| |ADDRESS_HOME_APT_NUM| when they are labeled
// accordingly and all are present.
TEST_F(AddressFieldParserTestNG,
       ParseStreetNameAndHouseNumberAndApartmentNumber) {
  AddTextFormFieldData("street", "Street", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("house-number", "House number",
                       ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData("apartment", "apartment", ADDRESS_HOME_APT_NUM);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("XX"),
                    LanguageCode("en"));
}

// Tests that an address field after a |ADDRESS_HOME_STREET_NAME|,
// |ADDRESS_HOME_HOUSE_NUMBER| combination is classified as
// |ADDRESS_HOME_LINE2| instead of |ADDRESS_HOME_LINE1|.
TEST_F(AddressFieldParserTestNG, ParseAsAddressLine2AfterStreetName) {
  AddTextFormFieldData("street", "Street", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("house-number", "House no.", ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_LINE2);
  ClassifyAndVerify();
}

// Tests that the field is not classified as |ADDRESS_HOME_STREET_NAME| when
// it is labeled accordingly but an adjacent field classified as
// |ADDRESS_HOME_HOUSE_NUMBER| is absent.
TEST_F(AddressFieldParserTestNG, NotParseStreetNameWithoutHouseNumber) {
  AddTextFormFieldData("street", "Street", ADDRESS_HOME_STREET_ADDRESS);
  ClassifyAndVerify();
}

// Tests that the field is not classified as |ADDRESS_HOME_HOUSE_NUMBER| when
// it is labeled accordingly but adjacent field classified as
// |ADDRESS_HOME_STREET_NAME| is absent.
TEST_F(AddressFieldParserTestNG, NotParseHouseNumberWithoutStreetName) {
  AddTextFormFieldData("house-number", "House number", UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed);
}

// Tests that the dependent locality is correctly classified with
// an unambiguous field name and label.
TEST_F(AddressFieldParserTestNG, ParseDependentLocality) {
  AddTextFormFieldData("neighborhood", "Neighborhood",
                       ADDRESS_HOME_DEPENDENT_LOCALITY);
  ClassifyAndVerify();
}

// Tests that the landmark is correctly classified.
TEST_F(AddressFieldParserTestNG, ParseLandmark) {
  AddTextFormFieldData("landmark", "Landmark", ADDRESS_HOME_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("BR"),
                    LanguageCode("pt"));
}

// Tests that between streets field is correctly classified.
TEST_F(AddressFieldParserTestNG, ParseBetweenStreets) {
  AddTextFormFieldData("entre-calles", "Entre calles",
                       ADDRESS_HOME_BETWEEN_STREETS);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("MX"),
                    LanguageCode("es"));
}

// Tests that multiple between streets field are correctly classified.
TEST_F(AddressFieldParserTestNG, ParseBetweenStreetsLines) {
  std::vector<std::pair<std::pair<std::string, std::string>,
                        std::pair<std::string, std::string>>>
      // "Name", "Label" for ADDRESS_HOME_BETWEEN_STREETS_1
      // "Name", "Label" for ADDRESS_HOME_BETWEEN_STREETS_2
      instances = {{{"entre-calle1", "Entre calle 1"},
                    {"entre-calle2", "Entre calle 2"}},
                   {{"entre-calle1", ""}, {"entre-calle2", ""}},
                   {{"entre-calle", ""}, {"entre-calle", ""}},
                   {{"entre-calle", ""}, {"y-calle", ""}},
                   {{"", "Entre calle 1"}, {"", "Entre calle 2"}}};

  for (const auto& [first_field, second_field] : instances) {
    ClearFieldsAndExpectations();
    AddTextFormFieldData(first_field.first, first_field.second,
                         ADDRESS_HOME_BETWEEN_STREETS_1);
    AddTextFormFieldData(second_field.first, second_field.second,
                         ADDRESS_HOME_BETWEEN_STREETS_2);
    ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("MX"),
                      LanguageCode("es"));
  }
}

// Tests that address level 2 field is correctly classified.
TEST_F(AddressFieldParserTestNG, ParseAdminLevel2) {
  AddTextFormFieldData("municipio", "Municipio", ADDRESS_HOME_ADMIN_LEVEL2);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("MX"),
                    LanguageCode("es"));
}

// Tests that overflow field is correctly classified.
TEST_F(AddressFieldParserTestNG, ParseOverflow) {
  AddTextFormFieldData("complemento", "Complemento", ADDRESS_HOME_OVERFLOW);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("BR"),
                    LanguageCode("pt"));
}

// Tests that overflow field is correctly classified.
TEST_F(AddressFieldParserTestNG, ParseOverflowAndLandmark) {
  AddTextFormFieldData("additional_info", "Complemento e ponto de referência",
                       ADDRESS_HOME_OVERFLOW_AND_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("BR"),
                    LanguageCode("pt"));
}

TEST_F(AddressFieldParserTestNG, ParseCity) {
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTestNG, ParseState) {
  AddTextFormFieldData("state", "State", ADDRESS_HOME_STATE);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTestNG, ParseZip) {
  AddTextFormFieldData("zip", "Zip", ADDRESS_HOME_ZIP);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTestNG, ParseZipFileExtension) {
  AddTextFormFieldData("filename", "Supported formats: .zip, .rar",
                       UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed);
}

TEST_F(AddressFieldParserTestNG, ParseStateAndZipOneLabel) {
  AddTextFormFieldData("state", "State/Province, Zip/Postal Code",
                       ADDRESS_HOME_STATE);
  AddTextFormFieldData("zip", "State/Province, Zip/Postal Code",
                       ADDRESS_HOME_ZIP);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTestNG, ParseCountry) {
  AddTextFormFieldData("country", "Country", ADDRESS_HOME_COUNTRY);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTestNG, ParseCompany) {
  AddTextFormFieldData("company", "Company", COMPANY_NAME);
  ClassifyAndVerify();
}

// Tests that the dependent locality, city, state, country and zip-code
// fields are correctly classfied with unambiguous field names and labels.
TEST_F(AddressFieldParserTestNG,
       ParseDependentLocalityCityStateCountryZipcodeTogether) {
  AddTextFormFieldData("neighborhood", "Neighborhood",
                       ADDRESS_HOME_DEPENDENT_LOCALITY);
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);
  AddTextFormFieldData("state", "State", ADDRESS_HOME_STATE);
  AddTextFormFieldData("country", "Country", ADDRESS_HOME_COUNTRY);
  AddTextFormFieldData("zip", "Zip", ADDRESS_HOME_ZIP);
  AddTextFormFieldData("landmark", "Landmark", ADDRESS_HOME_LANDMARK);
  AddTextFormFieldData("entre-calles", "Entre calles",
                       ADDRESS_HOME_BETWEEN_STREETS);
  AddTextFormFieldData("municipio", "Municipio", ADDRESS_HOME_ADMIN_LEVEL2);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("MX"),
                    LanguageCode("es"));
}

// Tests that the field is classified as |ADDRESS_HOME_COUNTRY| when the field
// contains 'region'.
TEST_F(AddressFieldParserTestNG, ParseAmbiguousCountryState) {
  // The strings are ambiguous between country and state. Country should be
  // preferred.
  AddTextFormFieldData("country/region", "asdf", ADDRESS_HOME_COUNTRY);
  ClassifyAndVerify();
}
TEST_F(AddressFieldParserTestNG, ParseAmbiguousCountryState2) {
  // The strings are ambiguous between country and state. Country should be
  // preferred.
  AddTextFormFieldData("asdf", "country/region", ADDRESS_HOME_COUNTRY);
  ClassifyAndVerify();
}

// Tests that address name is not misclassified as address.
TEST_F(AddressFieldParserTestNG, NotParseAddressName_TR) {
  AddTextFormFieldData("address", "Adres Başlığı", UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed, GeoIpCountryCode("TR"),
                    LanguageCode("tr"));
}

// Tests that an address name does not lead to a classification even if the
// field mentions the word city.
TEST_F(AddressFieldParserTestNG, NotParseAddressName_BR) {
  AddTextFormFieldData("-", "nombre de la dirección, city", UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed, GeoIpCountryCode("BR"),
                    LanguageCode("es"));
}

// Tests that the address components sequence in a label is classified
// as |ADDRESS_HOME_STREET_ADDRESS| if no further fields for address line 2
// exist.
TEST_F(AddressFieldParserTestNG, ParseAddressComponentsSequenceAsAddressLine1) {
  AddTextFormFieldData("detail", "Улица, дом, квартира",
                       ADDRESS_HOME_STREET_ADDRESS);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("RU"),
                    LanguageCode("ru"));
}

// Tests that the address components sequence in a label is classified
// as |ADDRESS_HOME_STREET_ADDRESS|.
TEST_F(AddressFieldParserTestNG,
       ParseAddressComponentsSequenceAsStreetAddress) {
  AddFormFieldData(FormControlType::kTextArea, "detail",
                   "Mahalle, sokak, cadde ve diğer bilgilerinizi girin",
                   ADDRESS_HOME_STREET_ADDRESS);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("TR"),
                    LanguageCode("tr"));
}

// Tests that the three street address components are correctly classified.
TEST_F(AddressFieldParserTestNG, IN_Building_Locality_Landmark) {
  base::test::ScopedFeatureList enabled;
  InitFeaturesForIN(enabled);
  AddTextFormFieldData("building", "building", ADDRESS_HOME_STREET_LOCATION);
  AddTextFormFieldData("locality", "locality", ADDRESS_HOME_DEPENDENT_LOCALITY);
  AddTextFormFieldData("landmark", "landmark", ADDRESS_HOME_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("IN"),
                    LanguageCode("en"));
}

// Tests that the three street address components are correctly classified even
// if they are labeled address line 1, 2, and landmark.
TEST_F(AddressFieldParserTestNG, IN_Building_Locality_Landmark_AsAddressLines) {
  base::test::ScopedFeatureList enabled;
  InitFeaturesForIN(enabled);
  AddTextFormFieldData("address1", "Building", ADDRESS_HOME_STREET_LOCATION);
  AddTextFormFieldData("address2", "Locality", ADDRESS_HOME_DEPENDENT_LOCALITY);
  AddTextFormFieldData("landmark", "Landmark", ADDRESS_HOME_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("IN"),
                    LanguageCode("en"));
}

// Tests that the street address in India are correctly classified if the
// locality and landmark are combined in one field.
TEST_F(AddressFieldParserTestNG, IN_Building_LocalityAndLandmark) {
  base::test::ScopedFeatureList enabled;
  InitFeaturesForIN(enabled);
  AddTextFormFieldData("address1", "Building", ADDRESS_HOME_STREET_LOCATION);
  AddTextFormFieldData("address2", "Locality/Landmark",
                       ADDRESS_HOME_DEPENDENT_LOCALITY_AND_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("IN"),
                    LanguageCode("en"));
}

// Tests that the street address in India are correctly classified if the
// building and locality are combined in one field.
TEST_F(AddressFieldParserTestNG, IN_BuildingAndLocality_Landmark) {
  base::test::ScopedFeatureList enabled;
  InitFeaturesForIN(enabled);
  AddTextFormFieldData("address1", "Building/Locality",
                       ADDRESS_HOME_STREET_LOCATION_AND_LOCALITY);
  AddTextFormFieldData("address2", "Landmark", ADDRESS_HOME_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("IN"),
                    LanguageCode("en"));
}

// Tests that the street address in India are correctly classified if the
// building and landmark are combined in one field.
TEST_F(AddressFieldParserTestNG, IN_BuildingAndLandmark_Locality) {
  base::test::ScopedFeatureList enabled;
  InitFeaturesForIN(enabled);
  AddTextFormFieldData("address1", "Building/Landmark",
                       ADDRESS_HOME_STREET_LOCATION_AND_LANDMARK);
  AddTextFormFieldData("address2", "Locality", ADDRESS_HOME_DEPENDENT_LOCALITY);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("IN"),
                    LanguageCode("en"));
}

// Tests that `AddressFieldParserNG` reuses cached `AddressHierarchyConstraints`
// instances from `AddressHierarchyConstraintsCache` for the same country and
// uses distinct instances for countries with different hierarchies.
TEST_F(AddressFieldParserTestNG, ReusesCachedAddressHierarchyConstraints) {
  std::unique_ptr<AddressFieldParserNG> us_first =
      AddressFieldParserNGTestApi::Create(AddressCountryCode("US"));
  std::unique_ptr<AddressFieldParserNG> us_second =
      AddressFieldParserNGTestApi::Create(AddressCountryCode("US"));
  std::unique_ptr<AddressFieldParserNG> mx =
      AddressFieldParserNGTestApi::Create(AddressCountryCode("MX"));

  EXPECT_EQ(&test_api(*us_first).constraints(),
            &AddressHierarchyConstraintsCache::GetInstance().Get(
                AddressCountryCode("US")));
  EXPECT_EQ(&test_api(*us_first).constraints(),
            &test_api(*us_second).constraints());
  EXPECT_NE(&test_api(*us_first).constraints(), &test_api(*mx).constraints());
}

// Tests that forward-DP memoization collapses equivalent prefix permutations on
// a 12-field MX form where every field's `name` matches all 12 mutually
// compatible structured types (which would otherwise explore > 12! DFS nodes),
// while finding the optimal label-boosted assignment.
TEST_F(AddressFieldParserTestNG, MemoizesPermutationsOnManyAmbiguousFields) {
  constexpr std::string_view kAmbiguousName =
      "street house-number apartment landmark entre-calle1 entre-calle2 "
      "neighborhood city municipio state zip country";
  AddTextFormFieldData(kAmbiguousName, "Street", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData(kAmbiguousName, "House number",
                       ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData(kAmbiguousName, "Apartment", ADDRESS_HOME_APT_NUM);
  AddTextFormFieldData(kAmbiguousName, "Landmark", ADDRESS_HOME_LANDMARK);
  AddTextFormFieldData(kAmbiguousName, "Entre calle 1",
                       ADDRESS_HOME_BETWEEN_STREETS_1);
  AddTextFormFieldData(kAmbiguousName, "Entre calle 2",
                       ADDRESS_HOME_BETWEEN_STREETS_2);
  AddTextFormFieldData(kAmbiguousName, "Neighborhood",
                       ADDRESS_HOME_DEPENDENT_LOCALITY);
  AddTextFormFieldData(kAmbiguousName, "City", ADDRESS_HOME_CITY);
  AddTextFormFieldData(kAmbiguousName, "Municipio", ADDRESS_HOME_ADMIN_LEVEL2);
  AddTextFormFieldData(kAmbiguousName, "State", ADDRESS_HOME_STATE);
  AddTextFormFieldData(kAmbiguousName, "Zip", ADDRESS_HOME_ZIP);
  AddTextFormFieldData(kAmbiguousName, "Country", ADDRESS_HOME_COUNTRY);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("MX"),
                    LanguageCode(""));
}

// Tests that `ADDRESS_HOME_LINE3` is not classified if separated from
// `ADDRESS_HOME_LINE2` by either an `UNKNOWN_TYPE` skipped field or another
// classified address field.
TEST_F(AddressFieldParserTestNG,
       AddressLine3RequiresImmediateAddressLine2Predecessor) {
  AddTextFormFieldData("address1", "Address Line 1", ADDRESS_HOME_LINE1);
  AddTextFormFieldData("address2", "Address Line 2", ADDRESS_HOME_LINE2);
  AddTextFormFieldData("email", "Email", UNKNOWN_TYPE);
  AddTextFormFieldData("address3", "Address Line 3", UNKNOWN_TYPE);
  ClassifyAndVerify();

  ClearFieldsAndExpectations();
  AddTextFormFieldData("address1", "Address Line 1", ADDRESS_HOME_LINE1);
  AddTextFormFieldData("address2", "Address Line 2", ADDRESS_HOME_LINE2);
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);
  AddTextFormFieldData("address3", "Address Line 3", UNKNOWN_TYPE);
  ClassifyAndVerify();
}

// Tests that `ParseStateKey` distinguishes `prev_was_line2` so a higher-scoring
// prefix ending on a non-`ADDRESS_HOME_LINE2` field (`[Line 1, Line 2, City]`)
// does not clobber a prefix with the same `contained_types` ending on
// `ADDRESS_HOME_LINE2` (`[City, Line 1, Line 2]`) needed to unlock `Line 3`.
TEST_F(AddressFieldParserTestNG,
       PreservesDistinctPrevWasLine2StatesAcrossPermutations) {
  AddTextFormFieldData("address1", "City", ADDRESS_HOME_CITY);
  AddTextFormFieldData("address2", "Address Line 1", ADDRESS_HOME_LINE1);
  AddTextFormFieldData("city", "Address Line 2", ADDRESS_HOME_LINE2);
  AddTextFormFieldData("address3", "Address Line 3", ADDRESS_HOME_LINE3);
  ClassifyAndVerify();
}

// Tests that when an address block is followed by an `UNKNOWN_TYPE` skipped
// field and an unmatched field, `Parse()` retains the best address prefix and
// positions `scanner` immediately after the last classified address field.
TEST_F(AddressFieldParserTestNG,
       AdvancesScannerOnlyPastLastClassifiedFieldWhenTrailingFieldsSkipped) {
  AddTextFormFieldData("address1", "Address Line 1",
                       ADDRESS_HOME_STREET_ADDRESS);
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);
  AddTextFormFieldData("email", "Email", UNKNOWN_TYPE);
  AddTextFormFieldData("unmatched", "Unmatched", UNKNOWN_TYPE);

  AutofillScanner scanner(fields_,
                          [](const FormFieldData& field) { return true; });
  ParsingContext context(fields_, GeoIpCountryCode("US"), LanguageCode("en"),
                         *GetActivePatternFile(), GetActiveRegexFeatures(),
                         /*log_manager=*/nullptr);
  std::unique_ptr<FormFieldParser> parser = Parse(context, scanner);
  ASSERT_NE(parser, nullptr);
  ASSERT_FALSE(scanner.IsEnd());
  EXPECT_EQ(scanner.Cursor().global_id(), fields_[2].global_id());
  test_api(*parser).AddClassifications(field_candidates_map_);
  TestClassificationExpectations();
}

// Tests that a single `Parse()` call starting on a leading `UNKNOWN_TYPE`
// skipped field returns `nullptr` leaving `scanner` at index 0, while
// `ClassifyAndVerifyWithMultipleParses()` advances past the leading skip and
// classifies the following address block.
TEST_F(AddressFieldParserTestNG,
       BailsOutOnLeadingSkipAndParsesFollowingBlockWithMultipleParses) {
  AddTextFormFieldData("email", "Email", UNKNOWN_TYPE);
  AddTextFormFieldData("address1", "Address Line 1",
                       ADDRESS_HOME_STREET_ADDRESS);
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);

  AutofillScanner scanner(fields_,
                          [](const FormFieldData& field) { return true; });
  ParsingContext context(fields_, GeoIpCountryCode("US"), LanguageCode("en"),
                         *GetActivePatternFile(), GetActiveRegexFeatures(),
                         /*log_manager=*/nullptr);
  EXPECT_EQ(Parse(context, scanner), nullptr);
  ASSERT_FALSE(scanner.IsEnd());
  EXPECT_EQ(scanner.Cursor().global_id(), fields_[0].global_id());

  ClassifyAndVerifyWithMultipleParses(GeoIpCountryCode("US"),
                                      LanguageCode("en"));
}

// Tests that a prefix (`ADDRESS_HOME_ZIP`) extendable by an uncorroborated
// `ADDRESS_HOME_HOUSE_NUMBER` field does not bypass
// `IsClassificationPlausible()` by falling back to the single-field prefix.
TEST_F(AddressFieldParserTestNG, NotParsePrefixBeforeImplausibleHouseNumber) {
  AddTextFormFieldData("zip", "Zip", UNKNOWN_TYPE);
  AddTextFormFieldData("house-number", "House number", UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed);
}

// Tests that `ParsePass()` classifies multiple address blocks in a single form
// while ignoring fields rejected by the `is_relevant` predicate.
TEST_F(AddressFieldParserTestNG,
       ParsePassParsesMultipleBlocksAndSkipsIrrelevantFields) {
  AddTextFormFieldData("billing_address", "Address",
                       ADDRESS_HOME_STREET_ADDRESS);
  AddTextFormFieldData("presentation_city", "City", UNKNOWN_TYPE);
  fields_.back().set_role(FormFieldData::RoleAttribute::kPresentation);
  AddTextFormFieldData("billing_city", "City", ADDRESS_HOME_CITY);
  AddTextFormFieldData("unmatched", "Unmatched", UNKNOWN_TYPE);
  AddTextFormFieldData("shipping_address", "Address",
                       ADDRESS_HOME_STREET_ADDRESS);
  AddTextFormFieldData("shipping_zip", "Zip", ADDRESS_HOME_ZIP);

  ParsingContext context(fields_, GeoIpCountryCode("US"), LanguageCode("en"),
                         *GetActivePatternFile(), GetActiveRegexFeatures(),
                         /*log_manager=*/nullptr);
  AddressFieldParserNG::ParsePass(
      context, fields_,
      [](const FormFieldData& field) {
        return field.role() != FormFieldData::RoleAttribute::kPresentation;
      },
      field_candidates_map_);
  TestClassificationExpectations();

  // When every field in a non-empty form is filtered out by `is_relevant`,
  // `ParsePass()` should return without emitting any classifications.
  field_candidates_map_.clear();
  AddressFieldParserNG::ParsePass(
      context, fields_, [](const FormFieldData& field) { return false; },
      field_candidates_map_);
  EXPECT_TRUE(field_candidates_map_.empty());
}

// Tests that `ParsePass()` skips leading and trailing exclusive `UNKNOWN_TYPE`
// fields (such as email) without dropping subsequent address blocks.
TEST_F(AddressFieldParserTestNG,
       ParsePassBailsOutOnLeadingAndTrailingSkipsBetweenBlocks) {
  AddTextFormFieldData("email1", "Email", UNKNOWN_TYPE);
  AddTextFormFieldData("unmatched", "Unmatched", UNKNOWN_TYPE);
  AddTextFormFieldData("billing_address", "Address",
                       ADDRESS_HOME_STREET_ADDRESS);
  AddTextFormFieldData("billing_city", "City", ADDRESS_HOME_CITY);
  AddTextFormFieldData("email2", "Email", UNKNOWN_TYPE);
  AddTextFormFieldData("shipping_city", "City", ADDRESS_HOME_CITY);
  AddTextFormFieldData("shipping_zip", "Zip", ADDRESS_HOME_ZIP);

  ParsingContext context(fields_, GeoIpCountryCode("US"), LanguageCode("en"),
                         *GetActivePatternFile(), GetActiveRegexFeatures(),
                         /*log_manager=*/nullptr);
  AddressFieldParserNG::ParsePass(
      context, fields_, [](const FormFieldData& field) { return true; },
      field_candidates_map_);
  TestClassificationExpectations();
}

// Tests that when a parse attempt fails plausibility on a 1-field or 2-field
// prefix, `ParsePass()` retries from the next field and classifies the
// following address block. Uses `"XX"` where `ADDRESS_HOME_HOUSE_NUMBER` is in
// the hierarchy.
TEST_F(AddressFieldParserTestNG, ParsePassRecoversAfterImplausiblePrefix) {
  AddTextFormFieldData("house-number", "House number", UNKNOWN_TYPE);
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_STREET_ADDRESS);
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);

  {
    ParsingContext context(fields_, GeoIpCountryCode("XX"), LanguageCode("en"),
                           *GetActivePatternFile(), GetActiveRegexFeatures(),
                           /*log_manager=*/nullptr);
    AddressFieldParserNG::ParsePass(
        context, fields_, [](const FormFieldData& field) { return true; },
        field_candidates_map_);
    TestClassificationExpectations();
  }

  // Two-field implausible prefix (`zip` + `house-number`) fails attempts at
  // both index 0 and index 1 before classifying the trailing address block.
  ClearFieldsAndExpectations();
  AddTextFormFieldData("zip", "Zip", UNKNOWN_TYPE);
  AddTextFormFieldData("house-number", "House number", UNKNOWN_TYPE);
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_STREET_ADDRESS);
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);

  {
    ParsingContext context(fields_, GeoIpCountryCode("XX"), LanguageCode("en"),
                           *GetActivePatternFile(), GetActiveRegexFeatures(),
                           /*log_manager=*/nullptr);
    AddressFieldParserNG::ParsePass(
        context, fields_, [](const FormFieldData& field) { return true; },
        field_candidates_map_);
    TestClassificationExpectations();
  }
}

// Tests that when the starting field only matches a prerequisite-gated type
// (`ADDRESS_HOME_LINE2` via `"apartment"` in `"US"`, where
// `ADDRESS_HOME_APT_NUM` is not in the hierarchy), `ParsePass()` bails out via
// the starting-type prerequisite pre-check before constructing `ParseFrontier`,
// then classifies the following address block—including a follow-up
// `"apartment2"` field that lazily evaluates `ADDRESS_HOME_LINE2` once its
// prerequisite is satisfied by `ADDRESS_HOME_LINE1`.
TEST_F(AddressFieldParserTestNG,
       ParsePassRecoversAfterPrerequisiteBlockedLeadingField) {
  AddTextFormFieldData("apartment", "Apartment", UNKNOWN_TYPE);
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_LINE1);
  AddTextFormFieldData("apartment2", "Apartment", ADDRESS_HOME_LINE2);
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);

  ParsingContext context(fields_, GeoIpCountryCode("US"), LanguageCode("en"),
                         *GetActivePatternFile(), GetActiveRegexFeatures(),
                         /*log_manager=*/nullptr);
  AddressFieldParserNG::ParsePass(
      context, fields_, [](const FormFieldData& field) { return true; },
      field_candidates_map_);
  TestClassificationExpectations();
}

// Tests that `FormFieldParser::ParseFormFields()` routes the address pass
// through `AddressFieldParserNG::ParsePass()` when
// `kAutofillEnableAddressFieldParserNG` is enabled.
TEST_F(AddressFieldParserTestNG, FormFieldParserUsesParsePassWhenNgEnabled) {
  base::test::ScopedFeatureList enabled_features(
      features::kAutofillEnableAddressFieldParserNG);
  AddTextFormFieldData("email", "Email", EMAIL_ADDRESS);
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_STREET_ADDRESS);
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);
  AddTextFormFieldData("zip", "Zip", ADDRESS_HOME_ZIP);

  ParsingContext context(fields_, GeoIpCountryCode("US"), LanguageCode("en"),
                         *GetActivePatternFile(), GetActiveRegexFeatures(),
                         /*log_manager=*/nullptr);
  FormFieldParser::ParseFormFields(context, fields_, field_candidates_map_);
  TestClassificationExpectations();
}

}  // namespace
}  // namespace autofill
