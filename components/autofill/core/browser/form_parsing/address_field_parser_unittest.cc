// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/form_parsing/address_field_parser.h"

#include <memory>
#include <vector>

#include "base/memory/ptr_util.h"
#include "base/test/scoped_feature_list.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_parsing/parsing_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/language_code.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {

class AddressFieldParserTest : public FormFieldParserTestBase,
                               public ::testing::Test {
 public:
  AddressFieldParserTest() {
    default_features.InitWithFeatures({features::kAutofillUseINAddressModel,
                                       features::kAutofillSupportSplitZipCode},
                                      {});
  }
  AddressFieldParserTest(const AddressFieldParserTest&) = delete;
  AddressFieldParserTest& operator=(const AddressFieldParserTest&) = delete;

 protected:
  std::unique_ptr<FormFieldParser> Parse(ParsingContext& context,
                                         AutofillScanner& scanner) override {
    return AddressFieldParser::Parse(context, scanner);
  }

  base::test::ScopedFeatureList default_features;
};

TEST_F(AddressFieldParserTest, Empty) {
  ClassifyAndVerify(ParseResult::kNotParsed);
}

TEST_F(AddressFieldParserTest, NonParse) {
  AddTextFormFieldData("", "", UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed);
}

TEST_F(AddressFieldParserTest, ParseOneLineAddress) {
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_LINE1);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseTwoLineAddress) {
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_LINE1);
  AddTextFormFieldData("address2", "Address", ADDRESS_HOME_LINE2);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseThreeLineAddress) {
  AddTextFormFieldData("Address1", "Address Line 1", ADDRESS_HOME_LINE1);
  AddTextFormFieldData("Address1", "Address Line 2", ADDRESS_HOME_LINE2);
  AddTextFormFieldData("Address1", "Address Line 3", ADDRESS_HOME_LINE3);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseStreetAddressFromTextArea) {
  AddFormFieldData(FormControlType::kTextArea, "address", "Address",
                   ADDRESS_HOME_STREET_ADDRESS);
  ClassifyAndVerify();
}

// Tests that fields are classified as |ADDRESS_HOME_LINE1|
TEST_F(AddressFieldParserTest, ParseOneLineAddressPL) {
  const std::vector<std::string> line1_examples{
      "nazwa ulicy, numer budynku / numer lokalu", "ulica i nr domu"};

  for (const std::string& line1 : line1_examples) {
    SCOPED_TRACE(line1);
    ClearFieldsAndExpectations();
    AddTextFormFieldData("street", line1, ADDRESS_HOME_LINE1);
    ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("PL"),
                      LanguageCode("pl"));
  }
}

// Tests that fields are classified as |ADDRESS_HOME_STREET_NAME| and
// |ADDRESS_HOME_HOUSE_NUMBER_AND_APT| when they are labeled accordingly and
// both are present.
TEST_F(AddressFieldParserTest, ParseStreetNameAndHouseNumberAptPL) {
  AddTextFormFieldData("street", "ulica", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("house-number", "Nr domu / lokalu",
                       ADDRESS_HOME_HOUSE_NUMBER_AND_APT);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("PL"),
                    LanguageCode("pl"));
}

// Tests that fields are classified as |ADDRESS_HOME_STREET_NAME| and
// |ADDRESS_HOME_HOUSE_NUMBER| when they are labeled accordingly and
// both are present.
TEST_F(AddressFieldParserTest, ParseStreetNameAndHouseNumberPL) {
  AddTextFormFieldData("street", "ulica", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("house-number", "Nr domu", ADDRESS_HOME_HOUSE_NUMBER);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("PL"),
                    LanguageCode("pl"));
}

// Tests that fields are classified as |ADDRESS_HOME_STREET_NAME|,
// |ADDRESS_HOME_HOUSE_NUMBER| and |ADDRESS_HOME_APT_NUM|  when they are labeled
// accordingly and both are present.
TEST_F(AddressFieldParserTest, ParseStreetNameHouseNumberAndAptNumPL) {
  AddTextFormFieldData("street", "ulica", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("house-number", "Nr domu", ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData("apartment", "Nr lokalu", ADDRESS_HOME_APT_NUM);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("PL"),
                    LanguageCode("pl"));
}

// Tests that fields are classified as |ADDRESS_HOME_STREET_NAME| and
// |ADDRESS_HOME_HOUSE_NUMBER| when they are labeled accordingly and
// both are present.
TEST_F(AddressFieldParserTest, ParseStreetNameAndHouseNumber) {
  AddTextFormFieldData("street", "Street", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("house-number", "House number",
                       ADDRESS_HOME_HOUSE_NUMBER);
  ClassifyAndVerify();
}

// Tests that fields are classified as |ADDRESS_HOME_STREET_NAME|, and
// |ADDRESS_HOME_HOUSE_NUMBER| |ADDRESS_HOME_APT_NUM| when they are labeled
// accordingly and all are present.
TEST_F(AddressFieldParserTest,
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
TEST_F(AddressFieldParserTest, ParseAsAddressLine2AfterStreetName) {
  AddTextFormFieldData("street", "Street", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("house-number", "House no.", ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData("address", "Address", ADDRESS_HOME_LINE2);
  ClassifyAndVerify();
}

// Tests that the field is not classified as |ADDRESS_HOME_STREET_NAME| when
// it is labeled accordingly but an adjacent field classified as
// |ADDRESS_HOME_HOUSE_NUMBER| is absent.
TEST_F(AddressFieldParserTest, NotParseStreetNameWithoutHouseNumber) {
  AddTextFormFieldData("street", "Street", ADDRESS_HOME_LINE1);
  ClassifyAndVerify();
}

// Tests that the field is not classified as |ADDRESS_HOME_HOUSE_NUMBER| when
// it is labeled accordingly but adjacent field classified as
// |ADDRESS_HOME_STREET_NAME| is absent.
TEST_F(AddressFieldParserTest, NotParseHouseNumberWithoutStreetName) {
  AddTextFormFieldData("house-number", "House number", UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed);
}

// Tests that the dependent locality is correctly classified with
// an unambiguous field name and label.
TEST_F(AddressFieldParserTest, ParseDependentLocality) {
  AddTextFormFieldData("neighborhood", "Neighborhood",
                       ADDRESS_HOME_DEPENDENT_LOCALITY);
  ClassifyAndVerify();
}

// Tests that a dependent sub-locality field is classified.
TEST_F(AddressFieldParserTest, ParseDependentSubLocality) {
  base::test::ScopedFeatureList features(features::kAutofillUseCOAddressModel);
  AddTextFormFieldData("barrio", "Barrio", ADDRESS_HOME_DEPENDENT_SUB_LOCALITY);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("CO"),
                    LanguageCode("es"));
}

// Tests that a subpremise field is classified.
TEST_F(AddressFieldParserTest, ParseSubpremise) {
  base::test::ScopedFeatureList features(features::kAutofillUseCOAddressModel);
  AddTextFormFieldData("piso-y-apartamento", "Piso y apartamento",
                       ADDRESS_HOME_SUBPREMISE);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("CO"),
                    LanguageCode("es"));
}

// Tests that a subpremise field is classified inside a structured address
// sequence instead of being consumed as an apartment number.
TEST_F(AddressFieldParserTest, ParseStreetNameHouseNumberAndSubpremise) {
  base::test::ScopedFeatureList features(features::kAutofillUseCOAddressModel);
  AddTextFormFieldData("calle", "Calle", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("num-ext", "No. ext", ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData("piso-o-departamento", "Piso o departamento",
                       ADDRESS_HOME_SUBPREMISE);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("CO"),
                    LanguageCode("es"));
}

// Tests that a subpremise field is not classified for countries other than CO.
TEST_F(AddressFieldParserTest, NotParseSubpremiseForOtherCountry) {
  base::test::ScopedFeatureList features(features::kAutofillUseCOAddressModel);
  AddTextFormFieldData("calle", "Calle", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("num-ext", "No. ext", ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData("piso-y-apartamento", "Piso y apartamento",
                       UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("MX"),
                    LanguageCode("es"));
}

// Tests that the landmark is correctly classified.
TEST_F(AddressFieldParserTest, ParseLandmark) {
  AddTextFormFieldData("landmark", "Landmark", ADDRESS_HOME_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("BR"),
                    LanguageCode("pt"));
}

// Tests that between streets field is correctly classified.
TEST_F(AddressFieldParserTest, ParseBetweenStreets) {
  AddTextFormFieldData("entre-calles", "Entre calles",
                       ADDRESS_HOME_BETWEEN_STREETS);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("MX"),
                    LanguageCode("es"));
}

// Tests that multiple between streets field are correctly classified.
TEST_F(AddressFieldParserTest, ParseBetweenStreetsLines) {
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
TEST_F(AddressFieldParserTest, ParseAdminLevel2) {
  AddTextFormFieldData("municipio", "Municipio", ADDRESS_HOME_ADMIN_LEVEL2);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("MX"),
                    LanguageCode("es"));
}

// Tests that overflow field is correctly classified.
TEST_F(AddressFieldParserTest, ParseOverflow) {
  // TODO(crbug.com/40266693): Remove once launched.
  struct TestCase {
    std::string field_name;
    std::string field_label;
    std::string country_code;
    std::string language_code;
  };
  std::vector<TestCase> testcases = {
      {"complemento", "Complemento", "BR", "pt"},
      {"adresszusatz", "Adresszusatz", "DE", "de"},
  };

  for (const TestCase& test : testcases) {
    SCOPED_TRACE(testing::Message() << "field_name=" << test.field_name
                                    << " field_label=" << test.field_label
                                    << " country_code=" << test.country_code
                                    << " language_code=" << test.language_code);
    AddTextFormFieldData(test.field_name, test.field_label,
                         ADDRESS_HOME_OVERFLOW);
    ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode(test.country_code),
                      LanguageCode(test.language_code));
    ClearFieldsAndExpectations();
  }
}

// Tests that overflow field is correctly classified.
TEST_F(AddressFieldParserTest, ParseOverflowAndLandmark) {
  AddTextFormFieldData("additional_info", "Complemento e ponto de referência",
                       ADDRESS_HOME_OVERFLOW_AND_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("BR"),
                    LanguageCode("pt"));
}

TEST_F(AddressFieldParserTest, ParseCity) {
  AddTextFormFieldData("city", "City", ADDRESS_HOME_CITY);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseCity_IgnoreNonCityWordsEndingInCity) {
  AddTextFormFieldData("opacity", "Opacity", UNKNOWN_TYPE);
  AddTextFormFieldData("ethnicity", "Ethnicity", UNKNOWN_TYPE);
  AddTextFormFieldData("capacity", "Capacity", UNKNOWN_TYPE);
  AddTextFormFieldData("incapacity", "Incapacity", UNKNOWN_TYPE);
  AddTextFormFieldData("electricity", "Electricity", UNKNOWN_TYPE);
  AddTextFormFieldData("velocity", "Velocity", UNKNOWN_TYPE);
  AddTextFormFieldData("publicity", "Publicity", UNKNOWN_TYPE);
  AddTextFormFieldData("simplicity", "Simplicity", UNKNOWN_TYPE);
  AddTextFormFieldData("caloricity", "Caloricity", UNKNOWN_TYPE);
  AddTextFormFieldData("homecity", "Homecity", ADDRESS_HOME_CITY);
  ClassifyAndVerifyWithMultipleParses();
}

TEST_F(AddressFieldParserTest, ParseState) {
  AddTextFormFieldData("state", "State", ADDRESS_HOME_STATE);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseZip) {
  AddTextFormFieldData("zip", "Zip", ADDRESS_HOME_ZIP);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseZipFileExtension) {
  AddTextFormFieldData("filename", "Supported formats: .zip, .rar",
                       UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed);
}

TEST_F(AddressFieldParserTest, ParseStateAndZipOneLabel) {
  AddTextFormFieldData("state", "State/Province, Zip/Postal Code",
                       ADDRESS_HOME_STATE);
  AddTextFormFieldData("zip", "State/Province, Zip/Postal Code",
                       ADDRESS_HOME_ZIP);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseZipAndCityOneLabel) {
  AddTextFormFieldData("zip", "zip, city", ADDRESS_HOME_ZIP);
  AddTextFormFieldData("city", "zip, city", ADDRESS_HOME_CITY);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseCountry) {
  AddTextFormFieldData("country", "Country", ADDRESS_HOME_COUNTRY);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseZipAndZipSuffix1) {
  AddTextFormFieldData("zip", "Zip", ADDRESS_HOME_ZIP);
  AddTextFormFieldData("zip2", "Zip", ADDRESS_HOME_ZIP_SUFFIX);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseZipAndZipSuffix2) {
  AddTextFormFieldData("zip", "Zip", ADDRESS_HOME_ZIP);
  AddTextFormFieldData("zipPlus", "Zip", ADDRESS_HOME_ZIP_SUFFIX);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseZipAndZipSuffix3) {
  AddTextFormFieldData("zip", "Zip extended", ADDRESS_HOME_ZIP);
  AddTextFormFieldData("zip2", "Zip extended", ADDRESS_HOME_ZIP_SUFFIX);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseLonelyZipSuffix) {
  AddTextFormFieldData("zip2", "Zip", ADDRESS_HOME_ZIP);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseCompany) {
  AddTextFormFieldData("company", "Company", COMPANY_NAME);
  ClassifyAndVerify();
}

// Tests that the dependent locality, city, state, country and zip-code
// fields are correctly classfied with unambiguous field names and labels.
TEST_F(AddressFieldParserTest,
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
  AddTextFormFieldData("complemento", "Complemento", ADDRESS_HOME_OVERFLOW);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("MX"),
                    LanguageCode("es"));
}

// Tests that the field is classified as |ADDRESS_HOME_COUNTRY| when the field
// contains 'region'.
TEST_F(AddressFieldParserTest, ParseAmbiguousCountryState) {
  // The strings are ambiguous between country and state. Country should be
  // preferred.
  AddTextFormFieldData("country/region", "asdf", ADDRESS_HOME_COUNTRY);
  ClassifyAndVerify();
}
TEST_F(AddressFieldParserTest, ParseAmbiguousCountryState2) {
  // The strings are ambiguous between country and state. Country should be
  // preferred.
  AddTextFormFieldData("asdf", "country/region", ADDRESS_HOME_COUNTRY);
  ClassifyAndVerify();
}


// Tests that address name is not misclassified as address.
TEST_F(AddressFieldParserTest, NotParseAddressName_TR) {
  AddTextFormFieldData("address", "Adres Başlığı", UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed, GeoIpCountryCode("TR"),
                    LanguageCode("tr"));
}

// Tests that an address name does not lead to a classification even if the
// field mentions the word city.
TEST_F(AddressFieldParserTest, NotParseAddressName_BR) {
  AddTextFormFieldData("-", "nombre de la dirección, city", UNKNOWN_TYPE);
  ClassifyAndVerify(ParseResult::kNotParsed, GeoIpCountryCode("BR"),
                    LanguageCode("es"));
}

// Tests that the address components sequence in a label is classified
// as |ADDRESS_HOME_LINE1|.
TEST_F(AddressFieldParserTest, ParseAddressComponentsSequenceAsAddressLine1) {
  AddTextFormFieldData("detail", "Улица, дом, квартира", ADDRESS_HOME_LINE1);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("RU"),
                    LanguageCode("ru"));
}

// Tests that the address components sequence in a label is classified
// as |ADDRESS_HOME_STREET_ADDRESS|.
TEST_F(AddressFieldParserTest, ParseAddressComponentsSequenceAsStreetAddress) {
  AddFormFieldData(FormControlType::kTextArea, "detail",
                   "Mahalle, sokak, cadde ve diğer bilgilerinizi girin",
                   ADDRESS_HOME_STREET_ADDRESS);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("TR"),
                    LanguageCode("tr"));
}

// Tests that house number, apartment number and street name sequence is
// correctly classified for NL. Misleading labels added to make sure that the
// sequence is parsed correctly.
TEST_F(AddressFieldParserTest, ParseHouseNumberAptNumAndStreetName_NL) {
  AddTextFormFieldData("house number", "Street[0] Huisnummer",
                       ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData("apartment", "Street[1] Toevoeging",
                       ADDRESS_HOME_APT_NUM);
  AddTextFormFieldData("street name", "Street[2] Straatnaam",
                       ADDRESS_HOME_STREET_NAME);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("NL"),
                    LanguageCode("nl"));
}

// Tests that house number and street name sequence is
// correctly classified for NL. Misleading labels added to make sure that the
// sequence is parsed correctly.
TEST_F(AddressFieldParserTest, ParseHouseNumberAndStreetName_NL) {
  AddTextFormFieldData("house number", "Street[0] Huisnummer",
                       ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData("street name", "Street[1]", ADDRESS_HOME_STREET_NAME);
  AddTextFormFieldData("zip code", "Zipcode", ADDRESS_HOME_ZIP);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("NL"),
                    LanguageCode("nl"));
}

// Tests that house number and apartment number sequence is
// correctly classified for NL. Misleading labels added to make sure that the
// sequence is parsed correctly.
TEST_F(AddressFieldParserTest, ParseHouseNumberAndAptNum_NL) {
  AddTextFormFieldData("house number", "Street[0] Huisnummer",
                       ADDRESS_HOME_HOUSE_NUMBER);
  AddTextFormFieldData("apartment", "Street[1] Toevoeging",
                       ADDRESS_HOME_APT_NUM);
  AddTextFormFieldData("zip code", "Zipcode", ADDRESS_HOME_ZIP);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("NL"),
                    LanguageCode("nl"));
}

TEST_F(AddressFieldParserTest, ParseStreetLocationIN) {
  AddTextFormFieldData("flat", "flat",
                       ADDRESS_HOME_STREET_LOCATION);
  AddTextFormFieldData("area", "area",
                       ADDRESS_HOME_DEPENDENT_LOCALITY);
  AddTextFormFieldData("landmark", "landmark", ADDRESS_HOME_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("IN"),
                    LanguageCode("IN"));
}

TEST_F(AddressFieldParserTest, ParseOnlyStreetLocationIN) {
  AddTextFormFieldData("flat", "flat",
                       ADDRESS_HOME_STREET_LOCATION);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("IN"),
                    LanguageCode("IN"));
}

TEST_F(AddressFieldParserTest, ParseOnlyDependentLocalityIN) {
  AddTextFormFieldData("area", "area",
                       ADDRESS_HOME_DEPENDENT_LOCALITY);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("IN"),
                    LanguageCode("IN"));
}

TEST_F(AddressFieldParserTest, ParseOnlyLandmarkIN) {
  AddTextFormFieldData("landmark", "landmark", ADDRESS_HOME_LANDMARK);
  ClassifyAndVerify(ParseResult::kParsed, GeoIpCountryCode("IN"),
                    LanguageCode("IN"));
}

// The label originates from kLabelTag, which represents the high quality label.
// When there is no match with such a label, the parsing logic should fall back
// to the placeholder.
TEST_F(AddressFieldParserTest,
       ParseBasedOnPlaceholderWhenHighQualityLabelDoesntMatch) {
  base::test::ScopedFeatureList feature{
      features::kAutofillBetterLocalHeuristicPlaceholderSupport};

  AddFormFieldData(FormControlType::kInputText, /*name=*/"",
                   /*label=*/"Non-matching label",
                   /*placeholder=*/"Country", /*max_length=*/0,
                   /*expected_type=*/FieldType::ADDRESS_HOME_COUNTRY);
  fields_.back().set_label_source(FormFieldData::LabelSource::kLabelTag);
  ClassifyAndVerify();
}

// There is no match with the high-quality label. The classification is based on
// the name and placeholder matches.
TEST_F(AddressFieldParserTest, ParseBasedOnNameAndPlaceholder) {
  base::test::ScopedFeatureList feature{
      features::kAutofillBetterLocalHeuristicPlaceholderSupport};

  AddFormFieldData(FormControlType::kInputText, /*name=*/"Country",
                   /*label=*/"Non-matching label",
                   /*placeholder=*/"Country", /*max_length=*/0,
                   /*expected_type=*/FieldType::ADDRESS_HOME_COUNTRY);
  fields_.back().set_label_source(FormFieldData::LabelSource::kLabelTag);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseBasedOnHighQualityLabel) {
  base::test::ScopedFeatureList feature{
      features::kAutofillBetterLocalHeuristicPlaceholderSupport};

  AddFormFieldData(FormControlType::kInputText, /*name=*/"",
                   /*label=*/"Country",
                   /*placeholder=*/"Non-matching placeholder", /*max_length=*/0,
                   /*expected_type=*/FieldType::ADDRESS_HOME_COUNTRY);
  fields_.back().set_label_source(FormFieldData::LabelSource::kLabelTag);
  ClassifyAndVerify();
}

TEST_F(AddressFieldParserTest, ParseBasedOnLowQualityLabel) {
  base::test::ScopedFeatureList feature{
      features::kAutofillBetterLocalHeuristicPlaceholderSupport};

  AddFormFieldData(FormControlType::kInputText, /*name=*/"",
                   /*label=*/"Country",
                   /*placeholder=*/"Non-matching placeholder", /*max_length=*/0,
                   /*expected_type=*/FieldType::ADDRESS_HOME_COUNTRY);
  fields_.back().set_label_source(FormFieldData::LabelSource::kAriaLabel);
  ClassifyAndVerify();
}

// Both high quality label and placeholder are available and provide conflicting
// information. High quality label is preferred over the placeholder.
TEST_F(AddressFieldParserTest,
       ParseBasedOnHighQualityLabelWhenPlaceholderAlsoMatches) {
  base::test::ScopedFeatureList feature{
      features::kAutofillBetterLocalHeuristicPlaceholderSupport};

  AddFormFieldData(FormControlType::kInputText, /*name=*/"",
                   /*label=*/"Country", /*placeholder=*/"City",
                   /*max_length=*/0,
                   /*expected_type=*/FieldType::ADDRESS_HOME_COUNTRY);
  fields_.back().set_label_source(FormFieldData::LabelSource::kLabelTag);
  ClassifyAndVerify();
}

// Both low quality label and placeholder are available and provide conflicting
// information. Placeholder is preferred over low quality label.
TEST_F(AddressFieldParserTest,
       ParseBasedOnPlaceholderWhenLowQualityLabelAlsoMatches) {
  base::test::ScopedFeatureList feature{
      features::kAutofillBetterLocalHeuristicPlaceholderSupport};

  AddFormFieldData(FormControlType::kInputText, /*name=*/"",
                   /*label=*/"Country", /*placeholder=*/"City",
                   /*max_length=*/0,
                   /*expected_type=*/FieldType::ADDRESS_HOME_CITY);
  fields_.back().set_label_source(FormFieldData::LabelSource::kAriaLabel);
  ClassifyAndVerify();
}

}  // namespace autofill
